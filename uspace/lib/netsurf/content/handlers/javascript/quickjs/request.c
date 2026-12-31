/*
 * Copyright 2026 Manuele Conti
 *
 * This file is part of NetSurf, http://www.netsurf-browser.org/
 *
 * NetSurf is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; version 2 of the License.
 *
 * NetSurf is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <http://www.gnu.org/licenses/>.
 */

/**
 * \file
 * Requests of scripts to servers.
 *
 * Checks are here and not in web.js, because scripts of a page could change
 * functions which web.js uses.
 */

#include <ctype.h>
#include <netsurf_port.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "utils/errors.h"
#include "utils/nsurl.h"
#include "content/urldb.h"

#include "javascript/quickjs/request.h"

/** Most times a server can send us somewhere else */
#define MOST_REDIRECTS 20

typedef struct {
	nsurl *page;
	nsurl *url;
	char *method;
	char *headers;
	uint8_t *data;
	size_t size;
	int credentials;
	qjs_answer_cb_t cb;
	void *arg;

	/** Request which runs */
	void *handle;
	/** It asks if the real one is allowed */
	bool asking;
	/** Another site was asked, all others have to agree then */
	bool cross;
	/** It was sent from another site already, so its name is not said */
	bool tainted;
	int redirects;
} request_t;


static void free_request(request_t *r)
{
	if (r->page != NULL) {
		nsurl_unref(r->page);
	}
	if (r->url != NULL) {
		nsurl_unref(r->url);
	}
	free(r->method);
	free(r->headers);
	free(r->data);
	free(r);
}


/** Tell the script that it has failed. */
static void fail(request_t *r, const char *error)
{
	qjs_answer_t answer = { .url = nsurl_access(r->url), .error = error };

	r->cb(r->arg, &answer);
	free_request(r);
}


/** Get a value of a header, the caller frees it. */
static char *get_header(const char *headers, const char *name)
{
	size_t size = strlen(name);

	for (const char *p = headers; p != NULL && *p != '\0';) {
		const char *end = p + strcspn(p, "\r\n");

		if (strncasecmp(p, name, size) == 0 && p[size] == ':') {
			p += size + 1;
			while (*p == ' ' || *p == '\t') {
				p++;
			}
			return strndup(p, end > p ? end - p : 0);
		}
		p = end + strspn(end, "\r\n");
	}

	return NULL;
}


/** Is a name in a list with commas? */
static bool in_list(const char *list, const char *name, size_t size)
{
	while (*list != '\0') {
		size_t length;

		list += strspn(list, ", \t");
		length = strcspn(list, ", \t");
		if (length == size && strncasecmp(list, name, size) == 0) {
			return true;
		}
		list += length;
	}

	return false;
}


static bool is_one_of(const char *name, size_t size, const char *const *list)
{
	for (; *list != NULL; list++) {
		if (strlen(*list) == size &&
				strncasecmp(*list, name, size) == 0) {
			return true;
		}
	}

	return false;
}


/** Can a script set this header? */
static bool is_forbidden(const char *name, size_t size)
{
	static const char *const names[] = {
		"accept-charset", "accept-encoding",
		"access-control-request-headers",
		"access-control-request-method", "connection",
		"content-length", "cookie", "cookie2", "date", "dnt",
		"expect", "host", "keep-alive", "origin", "referer",
		"set-cookie", "te", "trailer", "transfer-encoding", "upgrade",
		"via", "user-agent", NULL
	};

	return is_one_of(name, size, names) ||
		(size > 6 && strncasecmp(name, "proxy-", 6) == 0) ||
		(size > 4 && strncasecmp(name, "sec-", 4) == 0);
}


/** Can other sites get this header without being asked? */
static bool is_simple_header(const char *line, size_t size, const char *value,
		size_t value_size)
{
	static const char *const names[] = {
		"accept", "accept-language", "content-language", NULL
	};
	static const char *const types[] = {
		"application/x-www-form-urlencoded", "multipart/form-data",
		"text/plain", NULL
	};
	size_t length = 0;

	if (value_size > 128) {
		return false;
	}
	if (is_one_of(line, size, names)) {
		return true;
	}
	if (size != 12 || strncasecmp(line, "content-type", 12) != 0) {
		return false;
	}
	while (length < value_size && value[length] != ';') {
		length++;
	}
	while (length > 0 && value[length - 1] == ' ') {
		length--;
	}

	return is_one_of(value, length, types);
}


/** Copy headers which scripts can set, or only names of special ones. */
static char *filter_headers(const char *headers, bool names)
{
	char *out = malloc(strlen(headers) + 3);
	size_t length = 0;

	if (out == NULL) {
		return NULL;
	}
	for (const char *p = headers; *p != '\0';) {
		const char *end = p + strcspn(p, "\r\n");
		size_t size = strcspn(p, ":\r\n");
		const char *value = p + size;

		while (value < end && (*value == ':' || *value == ' ')) {
			value++;
		}
		if (size > 0 && p[size] == ':' && !is_forbidden(p, size)) {
			if (!names) {
				memcpy(out + length, p, end - p);
				length += end - p;
				memcpy(out + length, "\r\n", 2);
				length += 2;
			} else if (!is_simple_header(p, size, value,
					end - value)) {
				if (length > 0) {
					out[length++] = ',';
				}
				for (size_t i = 0; i < size; i++) {
					out[length++] = tolower(
						(unsigned char) p[i]);
				}
			}
		}
		p = end + strspn(end, "\r\n");
	}
	out[length] = '\0';

	return out;
}


static bool same_origin(nsurl *a, nsurl *b)
{
	return nsurl_compare(a, b, NSURL_SCHEME | NSURL_HOST | NSURL_PORT);
}


static bool is_http(nsurl *url)
{
	const char *text = nsurl_access(url);

	return strncmp(text, "http://", 7) == 0 ||
		strncmp(text, "https://", 8) == 0;
}


/** Get scheme, host and port of the page, the caller frees it. */
static char *get_origin(request_t *r)
{
	const char *text = nsurl_access(r->page);
	const char *host;

	if (r->tainted || !is_http(r->page)) {
		return strdup("null");
	}
	host = strstr(text, "://") + 3;

	return strndup(text, host - text + strcspn(host, "/?#"));
}


/** Has the server allowed this page to read the answer? */
static bool is_allowed(request_t *r, const char *headers)
{
	char *allowed = get_header(headers, "Access-Control-Allow-Origin");
	char *with = get_header(headers, "Access-Control-Allow-Credentials");
	char *origin = get_origin(r);
	bool result = false;

	if (allowed != NULL && origin != NULL) {
		if (r->credentials == 2) {
			result = strcmp(allowed, origin) == 0 &&
				with != NULL && strcmp(with, "true") == 0;
		} else {
			result = strcmp(allowed, "*") == 0 ||
				strcmp(allowed, origin) == 0;
		}
	}
	free(allowed);
	free(with);
	free(origin);

	return result;
}


/** Has the server allowed the method and headers? */
static bool is_agreed(request_t *r, const port_answer_t *answer)
{
	static const char *const simple[] = { "GET", "HEAD", "POST", NULL };
	char *methods, *names, *special;
	bool any = r->credentials != 2;
	bool result;

	if (answer->status < 200 || answer->status > 299 ||
			!is_allowed(r, answer->headers)) {
		return false;
	}
	methods = get_header(answer->headers, "Access-Control-Allow-Methods");
	names = get_header(answer->headers, "Access-Control-Allow-Headers");
	special = filter_headers(r->headers, true);
	result = special != NULL && (is_one_of(r->method, strlen(r->method),
			simple) || (methods != NULL && (in_list(methods,
			r->method, strlen(r->method)) || (any &&
			strcmp(methods, "*") == 0))));
	for (const char *p = special; result && *p != '\0';) {
		size_t size = strcspn(p, ",");

		result = names != NULL && (in_list(names, p, size) || (any &&
				strcmp(names, "*") == 0 && !(size == 13 &&
				strncmp(p, "authorization", 13) == 0)));
		p += size;
		p += *p == ',' ? 1 : 0;
	}
	free(methods);
	free(names);
	free(special);

	return result;
}


/** Copy headers which the script can see. */
static char *visible_headers(request_t *r, const char *headers)
{
	static const char *const simple[] = {
		"cache-control", "content-language", "content-length",
		"content-type", "expires", "last-modified", "pragma", NULL
	};
	char *shown = get_header(headers, "Access-Control-Expose-Headers");
	char *out = malloc(strlen(headers) + 3);
	size_t length = 0;

	for (const char *p = headers; out != NULL && *p != '\0';) {
		const char *end = p + strcspn(p, "\r\n");
		size_t size = strcspn(p, ":\r\n");

		if (!(size == 10 && strncasecmp(p, "set-cookie", 10) == 0) &&
				(!r->cross || is_one_of(p, size, simple) ||
				(shown != NULL && (in_list(shown, p, size) ||
				(r->credentials != 2 &&
				strcmp(shown, "*") == 0))))) {
			memcpy(out + length, p, end - p);
			length += end - p;
			memcpy(out + length, "\r\n", 2);
			length += 2;
		}
		p = end + strspn(end, "\r\n");
	}
	if (out != NULL) {
		out[length] = '\0';
	}
	free(shown);

	return out;
}


static bool send_request(request_t *);


/** Remember cookies which came with an answer. */
static void keep_cookies(request_t *r, const char *headers)
{
	for (const char *p = headers; *p != '\0';) {
		const char *end = p + strcspn(p, "\r\n");

		if (strncasecmp(p, "Set-Cookie:", 11) == 0) {
			char *value;

			p += 11;
			while (*p == ' ') {
				p++;
			}
			value = strndup(p, end - p);
			if (value != NULL) {
				(void) urldb_set_cookie(value, r->url, NULL);
			}
			free(value);
		}
		p = end + strspn(end, "\r\n");
	}
}


/** The server sends us somewhere else. */
static void redirect(request_t *r, const port_answer_t *answer)
{
	char *location = get_header(answer->headers, "Location");
	nsurl *url = NULL;
	bool other;

	if (location == NULL || ++r->redirects > MOST_REDIRECTS ||
			nsurl_join(r->url, location, &url) != NSERROR_OK) {
		free(location);
		fail(r, "Too many redirects");
		return;
	}
	free(location);
	other = !same_origin(r->url, url);
	if (r->cross && other) {
		r->tainted = true;
	}
	if ((answer->status == 303 && strcmp(r->method, "HEAD") != 0) ||
	    ((answer->status == 301 || answer->status == 302) &&
	    strcmp(r->method, "POST") == 0)) {
		char *method = strdup("GET");

		if (method != NULL) {
			free(r->method);
			r->method = method;
		}
		free(r->data);
		r->data = NULL;
		r->size = 0;
	}
	if (other) {
		/* It was meant for the first server */
		char *p = r->headers;

		while (p != NULL && *p != '\0') {
			char *end = p + strcspn(p, "\r\n");

			end += strspn(end, "\r\n");
			if (strncasecmp(p, "Authorization:", 14) == 0) {
				memmove(p, end, strlen(end) + 1);
			} else {
				p = end;
			}
		}
	}
	nsurl_unref(r->url);
	r->url = url;
	if (!send_request(r)) {
		fail(r, "The request is not allowed");
	}
}


static void got_answer(void *arg, const port_answer_t *answer)
{
	request_t *r = arg;
	qjs_answer_t result;
	char *headers;

	r->handle = NULL;
	if (answer->error != NULL) {
		fail(r, answer->error);
		return;
	}
	if (r->asking) {
		if (!is_agreed(r, answer)) {
			fail(r, "The other site does not allow it");
			return;
		}
		r->asking = false;
		r->handle = port_request_start(r->url, r->method, r->headers,
				r->data, r->size, r->credentials == 2,
				got_answer, r);
		if (r->handle == NULL) {
			fail(r, "The request is not possible");
		}
		return;
	}
	if (r->credentials == 2 || (r->credentials == 1 && !r->cross)) {
		keep_cookies(r, answer->headers);
	}
	if (r->cross && !is_allowed(r, answer->headers)) {
		fail(r, "The other site does not allow it");
		return;
	}
	if (answer->status == 301 || answer->status == 302 ||
	    answer->status == 303 || answer->status == 307 ||
	    answer->status == 308) {
		redirect(r, answer);
		return;
	}

	headers = visible_headers(r, answer->headers);
	result = (qjs_answer_t) {
		.status = answer->status,
		.url = nsurl_access(r->url),
		.headers = headers,
		.data = answer->data,
		.size = answer->size
	};
	r->cb(r->arg, &result);
	free(headers);
	free_request(r);
}


/** Add headers which scripts can not set themselves. */
static char *add_origin(request_t *r, const char *headers, bool always)
{
	char *origin, *out;

	if (!r->cross && !always) {
		return strdup(headers);
	}
	origin = get_origin(r);
	if (origin == NULL || asprintf(&out, "Origin: %s\r\n%s", origin,
			headers) < 0) {
		out = NULL;
	}
	free(origin);

	return out;
}


/** Send it, or ask first if another site allows it. */
static bool send_request(request_t *r)
{
	static const char *const simple[] = { "GET", "HEAD", "POST", NULL };
	char *headers, *special, *names;

	if (!is_http(r->url) || port_request_start == NULL) {
		return false;
	}
	/* Nothing on a safe page should come over a line which others read */
	if (strncmp(nsurl_access(r->page), "https:", 6) == 0 &&
			strncmp(nsurl_access(r->url), "https:", 6) != 0) {
		return false;
	}
	if (!same_origin(r->page, r->url)) {
		r->cross = true;
	}
	special = filter_headers(r->headers, true);
	if (special == NULL) {
		return false;
	}

	if (r->cross && (special[0] != '\0' || !is_one_of(r->method,
			strlen(r->method), simple))) {
		r->asking = true;
		if (asprintf(&names, "Access-Control-Request-Method: %s\r\n"
				"%s%s%s", r->method, special[0] != '\0' ?
				"Access-Control-Request-Headers: " : "",
				special, special[0] != '\0' ? "\r\n" : "") <
				0) {
			free(special);
			return false;
		}
		headers = add_origin(r, names, true);
		free(names);
		if (headers != NULL) {
			r->handle = port_request_start(r->url, "OPTIONS",
					headers, NULL, 0, false, got_answer,
					r);
			free(headers);
		}
		/* The real one says it too */
		headers = add_origin(r, r->headers, true);
		if (headers != NULL && r->redirects == 0) {
			free(r->headers);
			r->headers = headers;
		} else {
			free(headers);
		}
	} else {
		headers = add_origin(r, r->headers, r->redirects == 0 &&
				strcmp(r->method, "GET") != 0 &&
				strcmp(r->method, "HEAD") != 0);
		if (headers != NULL) {
			r->handle = port_request_start(r->url, r->method,
					headers, r->data, r->size,
					r->credentials == 2 ||
					(r->credentials == 1 && !r->cross),
					got_answer, r);
			free(headers);
		}
	}
	free(special);

	return r->handle != NULL;
}


/* exported function documented in request.h */
void *js_request_start(struct nsurl *page, const char *method,
		const char *url, const char *headers, const uint8_t *data,
		size_t size, int credentials, qjs_answer_cb_t cb, void *arg)
{
	request_t *r = calloc(1, sizeof(request_t));

	if (r == NULL) {
		return NULL;
	}
	r->page = nsurl_ref(page);
	r->method = strdup(method);
	r->headers = filter_headers(headers, false);
	r->credentials = credentials;
	r->cb = cb;
	r->arg = arg;
	if (data != NULL) {
		r->data = malloc(size + 1);
		if (r->data != NULL) {
			memcpy(r->data, data, size);
			r->size = size;
		}
	}
	if (nsurl_create(url, &r->url) != NSERROR_OK || r->method == NULL ||
			r->headers == NULL || (data != NULL &&
			r->data == NULL) || !send_request(r)) {
		free_request(r);
		return NULL;
	}

	return r;
}


/* exported function documented in request.h */
void js_request_cancel(void *request)
{
	request_t *r = request;

	if (r->handle != NULL) {
		port_request_cancel(r->handle);
	}
	free_request(r);
}


/* exported function documented in request.h */
void *js_socket_start(struct nsurl *page, const char *url,
		const char *protocols, qjs_socket_cb_t cb, void *arg)
{
	request_t r = { .page = page };
	nsurl *to = NULL;
	char *origin;
	void *socket = NULL;

	/* A safe page can not use a line which others read */
	if (port_socket_start == NULL ||
			(strncmp(nsurl_access(page), "https:", 6) == 0 &&
			strncmp(url, "https:", 6) != 0) ||
			nsurl_create(url, &to) != NSERROR_OK) {
		return NULL;
	}
	origin = get_origin(&r);
	if (is_http(to) && origin != NULL) {
		socket = port_socket_start(to, protocols, origin,
				(port_socket_cb_t) cb, arg);
	}
	free(origin);
	nsurl_unref(to);

	return socket;
}
