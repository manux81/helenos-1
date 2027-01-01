/*
 * Copyright (c) 2026 Manuele Conti
 * All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 *
 * - Redistributions of source code must retain the above copyright
 *   notice, this list of conditions and the following disclaimer.
 * - Redistributions in binary form must reproduce the above copyright
 *   notice, this list of conditions and the following disclaimer in the
 *   documentation and/or other materials provided with the distribution.
 * - The name of the author may not be used to endorse or promote products
 *   derived from this software without specific prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY THE AUTHOR ``AS IS'' AND ANY EXPRESS OR
 * IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED WARRANTIES
 * OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE DISCLAIMED.
 * IN NO EVENT SHALL THE AUTHOR BE LIABLE FOR ANY DIRECT, INDIRECT,
 * INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT
 * NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
 * DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY
 * THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF
 * THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

/** @addtogroup websrv
 * @{
 */
/**
 * @file Getting of pages from servers and files
 */

/*
 * Every request of NetSurf has its own fibril that uses libhttps. Results wait
 * in memory until NetSurf asks for them, because it is not possible to call it
 * from more fibrils. Certificates are always verified by libhttps and there is
 * no way for a page or the user to go on without it.
 */

#include <errno.h>
#include <fibril.h>
#include <flate.h>
#include <https/https.h>
#include <ipc/webview.h>
#include <macros.h>
#include <mem.h>
#include <nsutils/base64.h>
#include <stdio.h>
#include <stdlib.h>
#include <str.h>
#include <str_error.h>
#include <strbuf.h>
#include <string.h>
#include <time.h>
#include <vfs/vfs.h>
#include "server.h"

#include "content/fetch.h"
#include "content/fetchers.h"
#include "content/urldb.h"
#include "netsurf/fetch.h"
#include "utils/corestrings.h"
#include "utils/file.h"
#include "utils/nsurl.h"
#include "utils/useragent.h"
#include "desktop/gui_internal.h"

enum {
	/** Data that wait for NetSurf, then the server has to wait too */
	max_waiting = 2 * 1024 * 1024,
	/** Greatest size of a decompressed page */
	max_expanded = 64 * 1024 * 1024,
	max_file = 256 * 1024 * 1024,
	max_idle = 8,
	/** Seconds for which a connection is kept for next requests */
	idle_time = 20,
	block_size = 32768,
	max_trackers = 16384
};

typedef struct block {
	struct block *next;
	size_t size;
	uint8_t data[];
} block_t;

typedef struct request {
	struct request *next;
	struct fetch *fetch;
	nsurl *url;
	char *host;
	uint16_t port;
	bool plain;
	char *target;
	strbuf_t headers;
	bool post;
	/** Method of a script or @c NULL */
	char *method;
	/** Function of a script, its request does not belong to NetSurf */
	void (*answered)(void *, const port_answer_t *);
	void *answered_arg;
	bool script;
	char *body;
	size_t body_size;
	bool only_2xx;

	/* Set by the fibril */
	bool running;
	int status;
	/** Headers of the response, each of them ends by zero */
	strbuf_t answer;
	char *location;
	char *realm;
	bool gzip;
	/** The answer never changes, so it can be kept */
	bool immutable;
	bool have_headers;
	block_t *first;
	block_t *last;
	size_t waiting;
	bool done;
	char *error;
	/** Number for tools of developers */
	unsigned trace;

	/* Set by NetSurf */
	volatile bool cancel;
	bool aborted;
	bool locked;
	bool told_headers;
	/** NetSurf does not need it, the fibril has to free it */
	bool orphan;
} request_t;

/** Connection for next requests */
typedef struct idle {
	struct idle *next;
	char *host;
	uint16_t port;
	bool plain;
	https_t *https;
	time_t since;
} idle_t;

static request_t *requests;
static idle_t *idle;

static time_t uptime(void)
{
	struct timespec ts;

	getuptime(&ts);
	return ts.tv_sec;
}

static void free_blocks(request_t *r)
{
	while (r->first != NULL) {
		block_t *next = r->first->next;

		free(r->first);
		r->first = next;
	}
	r->last = NULL;
	r->waiting = 0;
}

static void request_free(request_t *r)
{
	free_blocks(r);
	if (r->url != NULL)
		nsurl_unref(r->url);
	free(r->host);
	free(r->target);
	free(r->method);
	strbuf_free(&r->headers);
	free(r->body);
	strbuf_free(&r->answer);
	free(r->location);
	free(r->realm);
	free(r->error);
	free(r);
}

static void add_block(request_t *r, const void *data, size_t size)
{
	block_t *block = malloc(sizeof(block_t) + size);

	if (block == NULL) {
		r->cancel = true;
		return;
	}
	block->next = NULL;
	block->size = size;
	memcpy(block->data, data, size);
	if (r->last != NULL)
		r->last->next = block;
	else
		r->first = block;
	r->last = block;
	r->waiting += size;
}

/** Take a connection to the same server that is not used.
 *
 * Those which are too old are closed.
 */
static https_t *take_idle(const request_t *r)
{
	https_t *found = NULL;
	idle_t **link = &idle;

	while (*link != NULL) {
		idle_t *item = *link;
		bool same = found == NULL && item->port == r->port &&
		    item->plain == r->plain &&
		    str_cmp(item->host, r->host) == 0;

		if (!same && uptime() - item->since < idle_time) {
			link = &item->next;
			continue;
		}
		*link = item->next;
		if (same && https_reusable(item->https) &&
		    uptime() - item->since < idle_time)
			found = item->https;
		else
			https_close(item->https);
		free(item->host);
		free(item);
	}
	return found;
}

static void put_idle(const request_t *r, https_t *https)
{
	size_t count = 0;
	idle_t *item;

	for (item = idle; item != NULL; item = item->next)
		count++;
	item = calloc(1, sizeof(idle_t));
	if (item != NULL)
		item->host = str_dup(r->host);
	if (item == NULL || item->host == NULL || count >= max_idle ||
	    !https_reusable(https)) {
		if (item != NULL)
			free(item->host);
		free(item);
		https_close(https);
		return;
	}
	https_set_headers(https, NULL, NULL);
	https_set_cancel(https, NULL);
	item->port = r->port;
	item->plain = r->plain;
	item->https = https;
	item->since = uptime();
	item->next = idle;
	idle = item;
}

/** Remember a header of the response. */
static void on_header(void *arg, const char *name, const char *value)
{
	request_t *r = arg;

	if (str_casecmp(name, "Location") == 0) {
		free(r->location);
		r->location = str_dup(value);
	} else if (str_casecmp(name, "WWW-Authenticate") == 0) {
		const char *start = strstr(value, "realm=\"");

		if (start != NULL && r->realm == NULL) {
			start += 7;
			r->realm = str_ndup(start, strcspn(start, "\""));
		}
	} else if (str_casecmp(name, "Content-Encoding") == 0) {
		r->gzip = str_casecmp(value, "gzip") == 0 ||
		    str_casecmp(value, "x-gzip") == 0;
		return;
	} else if (str_casecmp(name, "Content-Type") == 0) {
		str_cpy(trace_request(r->trace)->type,
		    sizeof(trace_request(r->trace)->type), value);
	}
	if (str_casecmp(name, "Cache-Control") == 0) {
		r->immutable = strcasestr(value, "immutable") != NULL &&
		    strcasestr(value, "no-store") == NULL &&
		    strcasestr(value, "private") == NULL;
	}
	strbuf_printf(&r->answer, "%s: %s", name, value);
	strbuf_add_bytes(&r->answer, "", 1);
}

/** Expand data of the format gzip. */
static errno_t expand(const uint8_t *data, size_t size, void **out,
    size_t *out_size)
{
	size_t pos = 10;

	*out = NULL;
	if (size < 18 || data[0] != 0x1f || data[1] != 0x8b || data[2] != 8)
		return EINVAL;
	if ((data[3] & 4) != 0)
		pos += 2 + data[10] + data[11] * 256u;
	/* Name and comment */
	for (int bit = 8; bit <= 16; bit *= 2) {
		if ((data[3] & bit) == 0)
			continue;
		while (pos < size && data[pos] != 0)
			pos++;
		pos++;
	}
	if ((data[3] & 2) != 0)
		pos += 2;
	if (pos >= size)
		return EINVAL;
	return flate_decode(data + pos, size - pos, false, max_expanded, out,
	    out_size);
}

static void set_error(request_t *r, const char *text)
{
	free(r->error);
	r->error = str_dup(text);
}

/** Determine if an answer from the past is good for the request. */
static bool can_reuse(const request_t *r)
{
	const char *headers = strbuf_get(&r->headers);

	return !r->post && r->body == NULL && (r->method == NULL ||
	    str_cmp(r->method, "GET") == 0) &&
	    strcasestr(headers, "Authorization:") == NULL &&
	    strcasestr(headers, "Range:") == NULL &&
	    strcasestr(headers, "no-cache") == NULL;
}

/** Use an answer which was kept.
 *
 * @return @c true if there was one
 */
static bool answer_from_cache(request_t *r)
{
	trace_request_t *trace = trace_request(r->trace);
	uint8_t *data;
	size_t size;

	if (!can_reuse(r) || !cache_find(nsurl_access(r->url), &r->answer,
	    &data, &size))
		return false;
	r->status = 200;
	/* The length in headers is of compressed data */
	r->gzip = true;
	add_block(r, data, size);
	free(data);
	trace->status = r->status;
	trace->kept = true;
	trace->size = size;
	trace->headers = trace_now();
	r->have_headers = true;
	return true;
}

/** Send the request and receive headers of the response. */
static https_t *exchange(request_t *r)
{
	char error[256] = "";
	const char *method = r->method != NULL ? r->method :
	    r->post ? "POST" : "GET";

	for (int attempt = 0; attempt < 2; attempt++) {
		https_t *https = attempt == 0 ? take_idle(r) : NULL;
		bool reused = https != NULL;
		errno_t rc = EOK;

		if (https == NULL) {
			https_params_t params;

			https_params_init(&params);
			params.host = r->host;
			params.port = r->port;
			params.plain = r->plain;
			params.plain_public = true;
			params.encodings = "gzip";
			params.timeout = 60;
			params.cancel = &r->cancel;
			rc = https_connect(&params, &https, error,
			    sizeof(error));
		} else {
			https_set_cancel(https, &r->cancel);
		}
		if (rc != EOK) {
			set_error(r, error);
			return NULL;
		}
		trace_request(r->trace)->reused = reused;
		trace_request(r->trace)->connected = trace_now();
		https_set_headers(https, on_header, r);
		rc = https_request(https, method, r->target,
		    strbuf_get(&r->headers), r->body, r->body_size,
		    &r->status);
		trace_request(r->trace)->status = r->status;
		if (rc == EOK) {
			trace_request(r->trace)->headers = trace_now();
			return https;
		}
		set_error(r, https_error(https));
		https_close(https);
		/* The server could have closed it meanwhile */
		if (!reused || r->cancel)
			return NULL;
		strbuf_clear(&r->answer);
	}
	return NULL;
}

/** Determine if the answer can be used for next requests.
 *
 * It must be the same for everybody.
 */
static bool can_keep(const request_t *r)
{
	const char *p = r->answer.str;
	const char *end = p + r->answer.len;

	if (!r->immutable || r->status != 200 || !can_reuse(r) ||
	    r->answer.failed)
		return false;
	for (; p < end; p += str_size(p) + 1) {
		if (str_lcasecmp(p, "Set-Cookie:", 11) == 0)
			return false;
	}
	return true;
}

/** Receive the body. */
static errno_t receive(request_t *r, https_t *https)
{
	uint8_t *buffer = malloc(block_size);
	strbuf_t packed = { 0 };
	errno_t rc = EOK;
	size_t n;

	if (buffer == NULL)
		return ENOMEM;
	while (!r->cancel) {
		rc = https_read(https, buffer, block_size, &n);
		if (rc != EOK || n == 0)
			break;
		trace_request(r->trace)->received += n;
		if (r->gzip) {
			strbuf_add_bytes(&packed, (char *) buffer, n);
			if (packed.failed || packed.len > max_expanded)
				rc = ELIMIT;
			if (rc != EOK)
				break;
			continue;
		}
		trace_request(r->trace)->size += n;
		add_block(r, buffer, n);
		engine_wake();
		/* Scripts get everything at once */
		if (r->script && r->waiting > max_expanded) {
			rc = ELIMIT;
			break;
		}
		while (!r->script && r->waiting > max_waiting && !r->cancel)
			fibril_usleep(10000);
	}
	free(buffer);
	if (r->gzip && packed.len > 0 && !r->cancel) {
		void *data;
		size_t size = 0;
		errno_t rc2;

		trace_begin(port_work_unpack, nsurl_access(r->url));
		rc2 = expand((uint8_t *) packed.str, packed.len, &data,
		    &size);
		trace_end();
		trace_request(r->trace)->size = size;

		if (rc == EOK && rc2 == EOK && data != NULL && size > 0 &&
		    can_keep(r))
			cache_store(nsurl_access(r->url), &r->answer, data,
			    size);

		/* Show at least what was read */
		if (data != NULL && size > 0)
			add_block(r, data, size);
		else if (rc2 != EOK)
			rc = rc2;
		free(data);
	}
	strbuf_free(&packed);
	return rc;
}

/** Give the answer to a script. */
static void script_answered(void *arg)
{
	request_t *r = arg;
	port_answer_t answer = {
		.status = r->status,
		.error = r->error
	};
	strbuf_t headers = { 0 };
	uint8_t *data = NULL;
	size_t size = 0;

	if (r->answered == NULL) {
		request_free(r);
		return;
	}
	if (r->error == NULL) {
		data = malloc(r->waiting + 1);
		if (data == NULL)
			answer.error = "There is not enough memory";
	}
	for (block_t *b = r->first; data != NULL && b != NULL; b = b->next) {
		memcpy(data + size, b->data, b->size);
		size += b->size;
	}
	for (size_t i = 0; i < r->answer.len;
	    i += str_size(r->answer.str + i) + 1)
		strbuf_printf(&headers, "%s\r\n", r->answer.str + i);
	/* on_header() does not keep it with others */
	if (r->location != NULL && strstr(strbuf_get(&headers),
	    "Location:") == NULL)
		strbuf_printf(&headers, "Location: %s\r\n", r->location);
	answer.headers = strbuf_get(&headers);
	answer.data = data;
	answer.size = size;
	r->answered(r->answered_arg, &answer);
	free(data);
	strbuf_free(&headers);
	request_free(r);
}

static errno_t request_fibril(void *arg)
{
	request_t *r = arg;
	https_t *https = NULL;

	if (!answer_from_cache(r))
		https = exchange(r);
	if (https != NULL) {
		errno_t rc;

		free(r->error);
		r->error = NULL;
		/* NetSurf stops requests that go elsewhere, so wait for their
		 * short end to keep the connection
		 */
		if (r->status / 100 == 3 && !r->script) {
			rc = receive(r, https);
			free_blocks(r);
			r->have_headers = true;
		} else {
			r->have_headers = true;
			engine_wake();
			rc = receive(r, https);
		}
		if (rc != EOK && !r->cancel && (r->script ||
		    (r->first == NULL && r->waiting == 0 &&
		    !r->told_headers)))
			set_error(r, https_error(https));
		if (r->cancel)
			https_close(https);
		else
			put_idle(r, https);
	}
	trace_request_end(r->trace, r->cancel ? "Stopped" : r->error);
	r->running = false;
	r->done = true;
	if (r->script) {
		(void) engine_schedule(0, script_answered, r);
		return EOK;
	}
	if (r->orphan)
		request_free(r);
	engine_wake();
	return EOK;
}

/** Read a file chosen by the user for a form. */
static void add_file(strbuf_t *body, const char *path)
{
	char buffer[4096];
	size_t n;
	FILE *f = fopen(path, "rb");

	if (f == NULL)
		return;
	while ((n = fread(buffer, 1, sizeof(buffer), f)) > 0 &&
	    body->len < max_file)
		strbuf_add_bytes(body, buffer, n);
	fclose(f);
}

/** Put fields of a form to the body. */
static void add_form(request_t *r, const struct fetch_multipart_data *part)
{
	char boundary[40];
	uint8_t random[12] = { 0 };
	char text[20];
	strbuf_t body = { 0 };

	(void) https_random(random, sizeof(random));
	(void) https_base64url(random, sizeof(random), text, sizeof(text));
	snprintf(boundary, sizeof(boundary), "----HelenOS%s", text);
	for (; part != NULL; part = part->next) {
		strbuf_printf(&body, "--%s\r\nContent-Disposition: form-data; "
		    "name=\"%s\"", boundary, part->name);
		if (part->file) {
			const char *name = part->value;
			char *type;

			for (const char *p = name; *p != '\0'; p++) {
				if (*p == '/')
					name = p + 1;
			}
			type = guit->fetch->mimetype(name);
			strbuf_printf(&body, "; filename=\"%s\"\r\n"
			    "Content-Type: %s", name, type != NULL ? type :
			    "application/octet-stream");
			free(type);
		}
		strbuf_add(&body, "\r\n\r\n");
		if (part->file && part->rawfile != NULL &&
		    part->rawfile[0] != '\0')
			add_file(&body, part->rawfile);
		else if (!part->file)
			strbuf_add(&body, part->value);
		strbuf_add(&body, "\r\n");
	}
	strbuf_printf(&body, "--%s--\r\n", boundary);
	strbuf_printf(&r->headers, "Content-Type: multipart/form-data; "
	    "boundary=%s\r\n", boundary);
	r->body = body.str;
	r->body_size = body.len;
}

static bool split_url(request_t *r)
{
	lwc_string *part = nsurl_get_component(r->url, NSURL_HOST);
	const char *host;
	size_t size;

	if (part == NULL)
		return false;
	host = lwc_string_data(part);
	size = lwc_string_length(part);
	/* Address of IPv6 is in brackets */
	if (size > 2 && host[0] == '[')
		r->host = str_ndup(host + 1, size - 2);
	else
		r->host = str_ndup(host, size);
	lwc_string_unref(part);

	r->plain = nsurl_get_scheme_type(r->url) == NSURL_SCHEME_HTTP;
	r->port = r->plain ? 80 : 443;
	part = nsurl_get_component(r->url, NSURL_PORT);
	if (part != NULL) {
		char port[8];

		snprintf(port, sizeof(port), "%.*s",
		    (int) lwc_string_length(part), lwc_string_data(part));
		if (str_uint16_t(port, NULL, 10, true, &r->port) != EOK)
			r->port = r->plain ? 80 : 443;
		lwc_string_unref(part);
	}
	if (nsurl_get(r->url, NSURL_PATH | NSURL_QUERY, &r->target,
	    &size) != NSERROR_OK)
		return false;
	return r->host != NULL && r->target != NULL && r->target[0] == '/';
}

/** Start the header of a request. */
static void add_common_headers(request_t *r, const char *accept)
{
	bool v6 = str_chr(r->host, ':') != NULL;

	strbuf_printf(&r->headers, "Host: %s%s%s", v6 ? "[" : "", r->host,
	    v6 ? "]" : "");
	if (r->port != (r->plain ? 80 : 443))
		strbuf_printf(&r->headers, ":%u", r->port);
	strbuf_printf(&r->headers, "\r\nUser-Agent: %s\r\n%s"
	    "Accept-Language: en, it;q=0.8, *;q=0.5\r\n",
	    user_agent_string(), accept);
}

/** Add cookies and the name of the user. */
static void add_credentials(request_t *r)
{
	char *cookie = urldb_get_cookie(r->url, true);
	const char *auth = urldb_get_auth_details(r->url, NULL);
	uint8_t *text = NULL;
	size_t size = 0;

	if (cookie != NULL && cookie[0] != '\0')
		strbuf_printf(&r->headers, "Cookie: %s\r\n", cookie);
	free(cookie);
	if (auth != NULL && nsu_base64_encode_alloc((const uint8_t *) auth,
	    str_size(auth), &text, &size) == NSUERROR_OK) {
		strbuf_printf(&r->headers, "Authorization: Basic %.*s\r\n",
		    (int) size, (char *) text);
		free(text);
	}
}

static void *http_setup(struct fetch *fetch, nsurl *url, bool only_2xx,
    bool downgrade, const char *post,
    const struct fetch_multipart_data *form, const char **headers)
{
	request_t *r = calloc(1, sizeof(request_t));

	(void) downgrade;
	if (r == NULL)
		return NULL;
	r->fetch = fetch;
	r->url = nsurl_ref(url);
	r->only_2xx = only_2xx;
	if (!split_url(r)) {
		request_free(r);
		return NULL;
	}
	add_common_headers(r, "Accept: text/html,text/css,image/png,"
	    "image/jpeg,image/gif,*/*;q=0.8\r\n");
	for (; *headers != NULL; headers++)
		strbuf_printf(&r->headers, "%s\r\n", *headers);

	add_credentials(r);
	if (post != NULL) {
		r->post = true;
		r->body = str_dup(post);
		r->body_size = str_size(post);
		strbuf_add(&r->headers, "Content-Type: "
		    "application/x-www-form-urlencoded\r\n");
	} else if (form != NULL) {
		r->post = true;
		add_form(r, form);
	}
	if (r->headers.failed || (r->post && r->body == NULL)) {
		request_free(r);
		return NULL;
	}
	return r;
}

static bool http_start(void *arg)
{
	request_t *r = arg;
	fid_t fibril = fibril_create(request_fibril, r);

	if (fibril == 0)
		return false;
	r->trace = trace_request_add(nsurl_access(r->url), r->post);
	r->running = true;
	r->next = requests;
	requests = r;
	fibril_add_ready(fibril);
	return true;
}

static void http_abort(void *arg)
{
	request_t *r = arg;

	/* It is removed when NetSurf polls */
	r->aborted = true;
	r->cancel = true;
}

static void http_free(void *arg)
{
	request_t *r = arg;

	for (request_t **link = &requests; *link != NULL;
	    link = &(*link)->next) {
		if (*link == r) {
			*link = r->next;
			break;
		}
	}
	r->cancel = true;
	if (r->running)
		r->orphan = true;
	else
		request_free(r);
}

/** Call NetSurf, it can stop the request in the meantime.
 *
 * @return @c false if it did
 */
static bool tell(request_t *r, const fetch_msg *msg)
{
	r->locked = true;
	fetch_send_callback(msg, r->fetch);
	r->locked = false;
	return !r->aborted;
}

static bool tell_error(request_t *r, const char *text)
{
	fetch_msg msg = { .type = FETCH_ERROR, .data.error = text };

	(void) tell(r, &msg);
	return false;
}

/** Tell what is in headers.
 *
 * @return @c true if the body should follow
 */
static bool tell_headers(request_t *r)
{
	const char *p = r->answer.str;
	const char *end = p + r->answer.len;
	fetch_msg msg;

	fetch_set_http_code(r->fetch, r->status);
	for (; p < end; p += str_size(p) + 1) {
		/* It is the size of compressed data */
		if (r->gzip && str_lcasecmp(p, "Content-Length:", 15) == 0)
			continue;
		if (str_lcasecmp(p, "Set-Cookie:", 11) == 0) {
			const char *value = p + 11;

			while (*value == ' ')
				value++;
			fetch_set_cookie(r->fetch, value);
		}
		msg.type = FETCH_HEADER;
		msg.data.header_or_data.buf = (const uint8_t *) p;
		msg.data.header_or_data.len = str_size(p);
		if (!tell(r, &msg))
			return false;
	}
	if (r->status == 304 && !r->post) {
		msg.type = FETCH_NOTMODIFIED;
		(void) tell(r, &msg);
		return false;
	}
	if (r->status / 100 == 3 && r->location != NULL) {
		msg.type = FETCH_REDIRECT;
		msg.data.redirect = r->location;
		(void) tell(r, &msg);
		return false;
	}
	if (r->status == 401) {
		msg.type = FETCH_AUTH;
		msg.data.auth.realm = r->realm;
		(void) tell(r, &msg);
		return false;
	}
	if (r->only_2xx && r->status / 100 != 2)
		return tell_error(r, "The server does not have it");
	return true;
}

/** Give everything that was received to NetSurf.
 *
 * @return @c false if the request has ended
 */
static bool deliver(request_t *r)
{
	fetch_msg msg;

	if (r->aborted)
		return false;
	if (!r->told_headers) {
		if (!r->have_headers) {
			return r->done ? tell_error(r, r->error != NULL ?
			    r->error : "The page cannot be loaded") : true;
		}
		r->told_headers = true;
		if (!tell_headers(r))
			return false;
	}
	while (r->first != NULL) {
		block_t *block = r->first;
		bool go_on;

		r->first = block->next;
		if (r->first == NULL)
			r->last = NULL;
		r->waiting -= block->size;
		msg.type = FETCH_DATA;
		msg.data.header_or_data.buf = block->data;
		msg.data.header_or_data.len = block->size;
		go_on = tell(r, &msg);
		free(block);
		if (!go_on)
			return false;
	}
	if (!r->done)
		return true;
	msg.type = FETCH_FINISHED;
	(void) tell(r, &msg);
	return false;
}

static void http_poll(lwc_string *scheme)
{
	bool again;

	(void) scheme;
	/* The list can change in each call of NetSurf */
	do {
		again = false;
		for (request_t *r = requests; r != NULL; r = r->next) {
			struct fetch *fetch = r->fetch;

			if (r->locked || (!r->aborted && !r->done &&
			    r->first == NULL && (r->told_headers ||
			    !r->have_headers)))
				continue;
			if (!deliver(r)) {
				fetch_remove_from_queues(fetch);
				fetch_free(fetch);
			}
			again = true;
			break;
		}
	} while (again);
}

static bool http_initialise(lwc_string *scheme)
{
	(void) scheme;
	return true;
}

/** Determine if the server only collects data about users.
 *
 * Names in the list stand also for all servers below them.
 */
static bool is_tracker(const char *host)
{
	static char *list;
	static bool loaded;
	size_t size = str_size(host);

	if (!loaded) {
		FILE *f = fopen("/usr/share/websrv/trackers.txt", "rb");
		size_t n;

		loaded = true;
		list = calloc(1, max_trackers + 2);
		if (f != NULL && list != NULL) {
			n = fread(list + 1, 1, max_trackers, f);
			list[0] = '\n';
			list[n + 1] = '\0';
		}
		if (f != NULL)
			fclose(f);
	}
	if (list == NULL)
		return false;
	for (const char *p = host; p != NULL; p = strchr(p, '.')) {
		const char *found = list;

		if (*p == '.')
			p++;
		size = str_size(p);
		while ((found = strstr(found, p)) != NULL) {
			if (found[-1] == '\n' && (found[size] == '\n' ||
			    found[size] == '\0'))
				return true;
			found += size;
		}
	}
	return false;
}

static bool http_acceptable(const nsurl *url)
{
	lwc_string *part = nsurl_get_component(url, NSURL_HOST);
	char host[256];

	if (part == NULL)
		return false;
	snprintf(host, sizeof(host), "%.*s", (int) lwc_string_length(part),
	    lwc_string_data(part));
	lwc_string_unref(part);
	return (setup.flags & WEBVIEW_BLOCK_TRACKERS) == 0 ||
	    !is_tracker(host);
}

static void http_finalise(lwc_string *scheme)
{
	(void) scheme;
}

/** Get everything needed for a connection to an address. */
bool http_prepare(nsurl *url, http_target_t *target)
{
	request_t r = { .url = url };
	bool result = http_acceptable(url) && split_url(&r);

	if (result) {
		add_common_headers(&r, "");
		add_credentials(&r);
		target->host = r.host;
		target->port = r.port;
		target->plain = r.plain;
		target->target = r.target;
		target->headers = r.headers.str;
		result = !r.headers.failed && target->headers != NULL;
	}
	if (!result) {
		free(r.host);
		free(r.target);
		strbuf_free(&r.headers);
	}
	return result;
}

void http_target_fini(http_target_t *target)
{
	free(target->host);
	free(target->target);
	free(target->headers);
}

/** Start a request of a script. */
static void *start_script_request(nsurl *url, const char *method,
    const char *headers, const uint8_t *data, size_t size, bool credentials,
    void (*answered)(void *, const port_answer_t *), void *arg)
{
	request_t *r;
	fid_t fibril;

	if (!http_acceptable(url))
		return NULL;
	r = calloc(1, sizeof(request_t));
	if (r == NULL)
		return NULL;
	r->script = true;
	r->answered = answered;
	r->answered_arg = arg;
	r->url = nsurl_ref(url);
	r->method = str_dup(method);
	if (r->method == NULL || !split_url(r)) {
		request_free(r);
		return NULL;
	}
	add_common_headers(r, strcasestr(headers, "Accept:") == NULL ?
	    "Accept: */*\r\n" : "");
	strbuf_add(&r->headers, headers);
	if (credentials)
		add_credentials(r);
	if (data != NULL) {
		r->body = malloc(size + 1);
		if (r->body != NULL) {
			memcpy(r->body, data, size);
			r->body_size = size;
		}
	}
	fibril = fibril_create(request_fibril, r);
	if (r->headers.failed || (data != NULL && r->body == NULL) ||
	    fibril == 0) {
		if (fibril != 0)
			fibril_destroy(fibril);
		request_free(r);
		return NULL;
	}
	r->trace = trace_request_add(nsurl_access(url), str_cmp(method,
	    "GET") != 0);
	r->running = true;
	fibril_add_ready(fibril);
	return r;
}

/** The answer is not needed, but the fibril has to end first. */
static void cancel_script_request(void *arg)
{
	request_t *r = arg;

	r->answered = NULL;
	r->cancel = true;
}

static bool get_random(uint8_t *data, size_t size)
{
	return https_random(data, size) == EOK;
}

nserror http_register(void)
{
	static const struct fetcher_operation_table ops = {
		.initialise = http_initialise,
		.acceptable = http_acceptable,
		.setup = http_setup,
		.start = http_start,
		.abort = http_abort,
		.free = http_free,
		.poll = http_poll,
		.finalise = http_finalise
	};
	nserror ret;

	port_random = get_random;
	if ((setup.flags & WEBVIEW_NETWORK) == 0)
		return NSERROR_OK;
	port_request_start = start_script_request;
	port_request_cancel = cancel_script_request;
	socket_register();
	ret = fetcher_add(lwc_string_ref(corestring_lwc_http), &ops);
	if (ret == NSERROR_OK)
		ret = fetcher_add(lwc_string_ref(corestring_lwc_https), &ops);
	return ret;
}

/** Reading of a file */
typedef struct reading {
	struct reading *next;
	struct fetch *fetch;
	char *path;
	bool aborted;
	bool locked;
} reading_t;

static reading_t *readings;

static void *file_setup(struct fetch *fetch, nsurl *url, bool only_2xx,
    bool downgrade, const char *post,
    const struct fetch_multipart_data *form, const char **headers)
{
	reading_t *r = calloc(1, sizeof(reading_t));

	(void) only_2xx;
	(void) downgrade;
	(void) post;
	(void) form;
	(void) headers;
	if (r == NULL)
		return NULL;
	r->fetch = fetch;
	if (netsurf_nsurl_to_path(url, &r->path) != NSERROR_OK) {
		free(r);
		return NULL;
	}
	return r;
}

static bool file_start(void *arg)
{
	reading_t *r = arg;

	r->next = readings;
	readings = r;
	return true;
}

static void file_abort(void *arg)
{
	reading_t *r = arg;

	r->aborted = true;
}

static void file_free(void *arg)
{
	reading_t *r = arg;

	for (reading_t **link = &readings; *link != NULL;
	    link = &(*link)->next) {
		if (*link == r) {
			*link = r->next;
			break;
		}
	}
	free(r->path);
	free(r);
}

static void file_tell(reading_t *r, const fetch_msg *msg)
{
	if (r->aborted)
		return;
	r->locked = true;
	fetch_send_callback(msg, r->fetch);
	r->locked = false;
}

static void read_file(reading_t *r)
{
	vfs_stat_t stat;
	fetch_msg msg = { .type = FETCH_ERROR };
	char header[128];
	uint8_t *data = NULL;
	size_t size = 0;
	FILE *f = NULL;

	if (vfs_stat_path(r->path, &stat) != EOK)
		msg.data.error = "The file was not found";
	else if (stat.is_directory)
		msg.data.error = "It is a folder, open it in Files";
	else if (stat.size > max_file)
		msg.data.error = "The file is too big";
	else if ((f = fopen(r->path, "rb")) == NULL ||
	    (data = malloc(stat.size + 1)) == NULL)
		msg.data.error = "The file cannot be opened";
	if (f != NULL && data != NULL)
		size = fread(data, 1, stat.size, f);
	if (f != NULL)
		fclose(f);
	if (data == NULL) {
		file_tell(r, &msg);
		return;
	}

	fetch_set_http_code(r->fetch, 200);
	snprintf(header, sizeof(header), "Content-Type: %s",
	    guit->fetch->filetype(r->path));
	msg.type = FETCH_HEADER;
	msg.data.header_or_data.buf = (const uint8_t *) header;
	msg.data.header_or_data.len = str_size(header);
	file_tell(r, &msg);
	msg.type = FETCH_DATA;
	msg.data.header_or_data.buf = data;
	msg.data.header_or_data.len = size;
	if (size > 0)
		file_tell(r, &msg);
	msg.type = FETCH_FINISHED;
	file_tell(r, &msg);
	free(data);
}

static void file_poll(lwc_string *scheme)
{
	bool again;

	(void) scheme;
	do {
		again = false;
		for (reading_t *r = readings; r != NULL; r = r->next) {
			struct fetch *fetch = r->fetch;

			if (r->locked)
				continue;
			if (!r->aborted)
				read_file(r);
			fetch_remove_from_queues(fetch);
			fetch_free(fetch);
			again = true;
			break;
		}
	} while (again);
}

/** Files are read only if the client has allowed them. */
static bool file_acceptable(const nsurl *url)
{
	(void) url;
	return (setup.flags & WEBVIEW_FILES) != 0;
}

/** Register the reader of files, called by NetSurf through its port. */
nserror file_register(void)
{
	static const struct fetcher_operation_table ops = {
		.initialise = http_initialise,
		.acceptable = file_acceptable,
		.setup = file_setup,
		.start = file_start,
		.abort = file_abort,
		.free = file_free,
		.poll = file_poll,
		.finalise = http_finalise
	};

	return fetcher_add(lwc_string_ref(corestring_lwc_file), &ops);
}

/** @}
 */
