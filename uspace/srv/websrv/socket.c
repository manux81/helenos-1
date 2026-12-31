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
 * @file WebSocket, RFC 6455
 *
 * One fibril connects and receives, another one sends, because a server can be
 * silent for a long time. Scripts get events from the main loop only.
 */

#include <errno.h>
#include <fibril.h>
#include <fibril_synch.h>
#include <https/https.h>
#include <macros.h>
#include <mem.h>
#include <nsutils/base64.h>
#include <stdio.h>
#include <stdlib.h>
#include <str.h>
#include <strbuf.h>
#include "server.h"

#include "netsurf_port.h"
#include "utils/nsurl.h"

enum {
	/** Greatest message which is received */
	message_max = 32 * 1024 * 1024,
	/** Data which wait to be sent */
	waiting_max = 32 * 1024 * 1024,
	key_size = 16,
	header_max = 14,
	/** The connection is lost if nothing comes for so long, in seconds */
	silence_max = 24 * 3600,
	/** Greatest size of data in frames which control the connection */
	control_max = 125,

	code_protocol = 1002,
	code_nothing = 1005,
	code_lost = 1006,
	code_big = 1009
};

typedef enum {
	frame_more = 0,
	frame_text = 1,
	frame_binary = 2,
	frame_close = 8,
	frame_ping = 9,
	frame_pong = 10
} frame_t;

/** Frame for the server or an event for the page */
typedef struct message {
	struct message *next;
	int type;
	int code;
	size_t size;
	uint8_t data[];
} message_t;

typedef struct {
	http_target_t to;
	char *protocols;
	char *origin;
	port_socket_cb_t cb;
	void *arg;
	https_t *https;
	/** Fibrils and calls which still use it */
	int users;

	fibril_mutex_t lock;
	fibril_condvar_t cv;
	message_t *send_first;
	message_t *send_last;
	size_t waiting;

	/** Events for the page */
	message_t *event_first;
	message_t *event_last;

	/** Headers of the answer */
	char *accept;
	char *protocol;
	char error[256];

	bool open;
	/** We have sent the last frame */
	bool closing;
	/** Nothing should be sent or received any more */
	volatile bool cancel;
	unsigned trace;
} wsocket_t;

static void put(message_t **first, message_t **last, message_t *m)
{
	if (*first == NULL)
		*first = m;
	else
		(*last)->next = m;
	*last = m;
}

static message_t *take(message_t **first)
{
	message_t *m = *first;

	if (m != NULL)
		*first = m->next;
	return m;
}

static message_t *message_create(int type, int code, const void *data,
    size_t size)
{
	message_t *m = malloc(sizeof(message_t) + size + 1);

	if (m == NULL)
		return NULL;
	m->next = NULL;
	m->type = type;
	m->code = code;
	m->size = size;
	if (size > 0)
		memcpy(m->data, data, size);
	m->data[size] = '\0';
	return m;
}

static void release(wsocket_t *s)
{
	message_t *m;

	if (--s->users > 0)
		return;
	while ((m = take(&s->send_first)) != NULL)
		free(m);
	while ((m = take(&s->event_first)) != NULL)
		free(m);
	if (s->https != NULL)
		https_close(s->https);
	http_target_fini(&s->to);
	free(s->protocols);
	free(s->origin);
	free(s->accept);
	free(s->protocol);
	free(s);
}

/** Give events to the page, called from the main loop. */
static void tell_events(void *arg)
{
	wsocket_t *s = arg;
	message_t *m;

	while ((m = take(&s->event_first)) != NULL) {
		port_socket_cb_t cb = s->cb;

		if (m->type == port_socket_closed)
			s->cb = NULL;
		if (cb != NULL)
			cb(s->arg, m->type, m->code, m->data, m->size);
		free(m);
	}
	release(s);
}

static void add_event(wsocket_t *s, port_socket_event_t type, int code,
    const void *data, size_t size)
{
	message_t *m = message_create(type, code, data, size);
	bool first = s->event_first == NULL;

	if (m == NULL)
		return;
	put(&s->event_first, &s->event_last, m);
	/* One call takes all events which wait */
	if (first) {
		s->users++;
		if (engine_schedule(0, tell_events, s) != NSERROR_OK)
			s->users--;
	}
	engine_wake();
}

/** Put a frame to the queue. */
static bool send_frame(wsocket_t *s, frame_t type, const void *data,
    size_t size)
{
	message_t *m;

	if (s->closing || s->cancel || s->waiting + size > waiting_max)
		return false;
	m = message_create(type, 0, data, size);
	if (m == NULL)
		return false;
	fibril_mutex_lock(&s->lock);
	put(&s->send_first, &s->send_last, m);
	s->waiting += size;
	if (type == frame_close)
		s->closing = true;
	fibril_condvar_broadcast(&s->cv);
	fibril_mutex_unlock(&s->lock);
	return true;
}

static bool send_close(wsocket_t *s, int code, const char *reason)
{
	uint8_t data[control_max];
	size_t size = 0;

	if (code != code_nothing) {
		size = min(str_size(reason), sizeof(data) - 2);
		data[0] = code >> 8;
		data[1] = code;
		memcpy(data + 2, reason, size);
		size += 2;
	}
	return send_frame(s, frame_close, data, size);
}

/** Send a frame, data from clients have to be masked. */
static errno_t write_frame(wsocket_t *s, const message_t *m)
{
	uint8_t *out = malloc(header_max + m->size);
	uint8_t *mask;
	size_t n = 0;
	errno_t rc;

	if (out == NULL)
		return ENOMEM;
	out[n++] = 0x80 | m->type;
	if (m->size < 126) {
		out[n++] = 0x80 | m->size;
	} else if (m->size < 65536) {
		out[n++] = 0x80 | 126;
		out[n++] = m->size >> 8;
		out[n++] = m->size;
	} else {
		out[n++] = 0x80 | 127;
		for (int i = 7; i >= 0; i--)
			out[n++] = (uint64_t) m->size >> (8 * i);
	}
	mask = out + n;
	rc = https_random(mask, 4);
	n += 4;
	for (size_t i = 0; i < m->size; i++)
		out[n + i] = m->data[i] ^ mask[i % 4];
	if (rc == EOK)
		rc = https_send(s->https, out, n + m->size);
	free(out);
	return rc;
}

static errno_t send_fibril(void *arg)
{
	wsocket_t *s = arg;
	bool last = false;

	while (!s->cancel && !last) {
		message_t *m;

		fibril_mutex_lock(&s->lock);
		while (s->send_first == NULL && !s->cancel)
			fibril_condvar_wait(&s->cv, &s->lock);
		m = take(&s->send_first);
		if (m != NULL)
			s->waiting -= m->size;
		fibril_mutex_unlock(&s->lock);
		if (m == NULL)
			break;
		last = m->type == frame_close;
		if (write_frame(s, m) != EOK)
			s->cancel = true;
		free(m);
	}
	/* The server should answer now, but it may never do that */
	for (int i = 0; last && !s->cancel && i < 50; i++)
		fibril_usleep(100000);
	s->cancel = true;
	release(s);
	return EOK;
}

static void on_header(void *arg, const char *name, const char *value)
{
	wsocket_t *s = arg;
	char **place = str_casecmp(name, "Sec-WebSocket-Accept") == 0 ?
	    &s->accept : str_casecmp(name, "Sec-WebSocket-Protocol") == 0 ?
	    &s->protocol : NULL;

	if (place != NULL && *place == NULL)
		*place = str_dup(value);
}

static char *encode(const uint8_t *data, size_t size)
{
	uint8_t *text = NULL;
	char *result = NULL;
	size_t length = 0;

	if (nsu_base64_encode_alloc(data, size, &text, &length) ==
	    NSUERROR_OK)
		result = str_ndup((char *) text, length);
	free(text);
	return result;
}

/** Has the server chosen a protocol which the page wants? */
static bool is_wanted(const wsocket_t *s)
{
	size_t size = str_size(s->protocol);

	for (const char *p = s->protocols; *p != '\0';) {
		size_t length = 0;

		while (p[length] != '\0' && p[length] != ',')
			length++;
		if (length == size && memcmp(p, s->protocol, size) == 0)
			return true;
		p += length;
		while (*p == ',' || *p == ' ')
			p++;
	}
	return false;
}

/** Connect and ask the server for the protocol.
 *
 * @return @c NULL or what went wrong
 */
static const char *open_socket(wsocket_t *s)
{
	uint8_t random[key_size];
	uint8_t hash[https_sha1_size];
	char joined[80];
	https_params_t params;
	strbuf_t headers = { 0 };
	char *key, *expected;
	int status = 0;
	errno_t rc;

	https_params_init(&params);
	params.host = s->to.host;
	params.port = s->to.port;
	params.plain = s->to.plain;
	params.plain_public = true;
	params.timeout = silence_max;
	params.cancel = &s->cancel;
	if (https_random(random, sizeof(random)) != EOK)
		return "There are no random numbers";
	if (https_connect(&params, &s->https, s->error, sizeof(s->error)) !=
	    EOK)
		return s->error;

	key = encode(random, sizeof(random));
	if (key == NULL)
		return "There is not enough memory";
	strbuf_printf(&headers, "%sOrigin: %s\r\nUpgrade: websocket\r\n"
	    "Connection: Upgrade\r\nSec-WebSocket-Key: %s\r\n"
	    "Sec-WebSocket-Version: 13\r\n", s->to.headers, s->origin, key);
	if (s->protocols[0] != '\0')
		strbuf_printf(&headers, "Sec-WebSocket-Protocol: %s\r\n",
		    s->protocols);
	https_set_headers(s->https, on_header, s);
	rc = headers.failed ? ENOMEM : https_request(s->https, "GET",
	    s->to.target, strbuf_get(&headers), NULL, 0, &status);
	strbuf_free(&headers);
	snprintf(joined, sizeof(joined), "%s%s", key,
	    "258EAFA5-E914-47DA-95CA-C5AB0DC85B11");
	free(key);
	trace_request(s->trace)->status = status;
	trace_request(s->trace)->headers = trace_now();
	if (rc != EOK)
		return https_error(s->https);
	if (status != 101)
		return "The server does not support WebSocket here";

	(void) https_sha1(joined, str_size(joined), hash);
	expected = encode(hash, sizeof(hash));
	rc = expected != NULL && s->accept != NULL &&
	    str_cmp(expected, s->accept) == 0 ? EOK : EINVAL;
	free(expected);
	if (rc != EOK || (s->protocol != NULL && !is_wanted(s)))
		return "The answer of the server is not valid";
	return NULL;
}

/** Read exactly so many bytes. */
static bool read_all(wsocket_t *s, uint8_t *data, size_t size)
{
	while (size > 0) {
		size_t n = 0;

		if (s->cancel || https_read(s->https, data, size, &n) != EOK ||
		    n == 0)
			return false;
		data += n;
		size -= n;
	}
	return true;
}

/** Add data of a frame to the message. */
static bool read_data(wsocket_t *s, strbuf_t *message, uint64_t size)
{
	uint8_t part[4096];

	while (size > 0) {
		size_t n = min(size, sizeof(part));

		if (!read_all(s, part, n))
			return false;
		strbuf_add_bytes(message, (char *) part, n);
		size -= n;
	}
	return !message->failed;
}

/** Process a frame which controls the connection.
 *
 * @return @c false if it was the last one
 */
static bool control(wsocket_t *s, frame_t frame, size_t size, int *code,
    strbuf_t *reason)
{
	uint8_t data[control_max];

	if (!read_all(s, data, size))
		return false;
	if (frame == frame_ping)
		(void) send_frame(s, frame_pong, data, size);
	if (frame != frame_close)
		return true;

	*code = size >= 2 ? data[0] << 8 | data[1] : code_nothing;
	if (size > 2)
		strbuf_add_bytes(reason, (char *) data + 2, size - 2);
	(void) send_close(s, *code, "");
	return false;
}

/** Receive frames until the end.
 *
 * @param code   Why it has ended
 * @param reason Text from the server
 */
static void receive_frames(wsocket_t *s, int *code, strbuf_t *reason)
{
	strbuf_t message = { 0 };
	int type = 0;
	uint8_t head[8];

	*code = code_lost;
	while (read_all(s, head, 2)) {
		bool end = (head[0] & 0x80) != 0;
		int frame = head[0] & 15;
		uint64_t size = head[1] & 0x7f;

		/* Servers do not mask data, other bits are for extensions */
		if ((head[0] & 0x70) != 0 || (head[1] & 0x80) != 0 ||
		    (frame >= frame_close ? !end || size > control_max :
		    frame > frame_binary || (frame == frame_more) !=
		    (type != 0))) {
			(void) send_close(s, code_protocol, "");
			break;
		}
		if (frame >= frame_close) {
			if (!control(s, frame, size, code, reason))
				break;
			continue;
		}
		if (size >= 126) {
			int bytes = size == 126 ? 2 : 8;

			if (!read_all(s, head, bytes))
				break;
			size = 0;
			for (int i = 0; i < bytes; i++)
				size = size << 8 | head[i];
		}
		if (size > message_max || message.len + size > message_max) {
			(void) send_close(s, code_big, "");
			break;
		}
		if (frame != frame_more)
			type = frame;
		if (!read_data(s, &message, size))
			break;
		if (end) {
			trace_request(s->trace)->received += message.len;
			trace_request(s->trace)->size += message.len;
			add_event(s, type == frame_text ? port_socket_text :
			    port_socket_binary, 0, message.str, message.len);
			strbuf_free(&message);
			message = (strbuf_t) { 0 };
			type = 0;
		}
	}
	strbuf_free(&message);
}

static errno_t receive_fibril(void *arg)
{
	wsocket_t *s = arg;
	strbuf_t reason = { 0 };
	const char *error = open_socket(s);
	int code = code_lost;

	if (error == NULL && !s->cancel) {
		fid_t fibril = fibril_create(send_fibril, s);

		if (fibril != 0) {
			s->users++;
			s->open = true;
			fibril_add_ready(fibril);
			add_event(s, port_socket_open, 0, s->protocol,
			    s->protocol != NULL ? str_size(s->protocol) : 0);
			receive_frames(s, &code, &reason);
			/* The answer to the last frame has to be sent */
			while (s->closing && s->send_first != NULL &&
			    !s->cancel)
				fibril_usleep(10000);
		}
	} else if (error != NULL) {
		strbuf_add(&reason, error);
	}
	trace_request_end(s->trace, error);
	fibril_mutex_lock(&s->lock);
	s->cancel = true;
	fibril_condvar_broadcast(&s->cv);
	fibril_mutex_unlock(&s->lock);
	add_event(s, port_socket_closed, code, strbuf_get(&reason),
	    reason.len);
	strbuf_free(&reason);
	release(s);
	return EOK;
}

static void *start(nsurl *url, const char *protocols, const char *origin,
    port_socket_cb_t cb, void *arg)
{
	wsocket_t *s = calloc(1, sizeof(wsocket_t));
	fid_t fibril;

	if (s == NULL)
		return NULL;
	if (!http_prepare(url, &s->to)) {
		free(s);
		return NULL;
	}
	fibril_mutex_initialize(&s->lock);
	fibril_condvar_initialize(&s->cv);
	s->users = 1;
	s->cb = cb;
	s->arg = arg;
	s->protocols = str_dup(protocols);
	s->origin = str_dup(origin);
	fibril = s->protocols != NULL && s->origin != NULL ?
	    fibril_create(receive_fibril, s) : 0;
	if (fibril == 0) {
		release(s);
		return NULL;
	}
	s->trace = trace_request_add(nsurl_access(url), false);
	fibril_add_ready(fibril);
	return s;
}

static bool send_message(void *arg, bool text, const uint8_t *data,
    size_t size)
{
	wsocket_t *s = arg;

	return s->open && send_frame(s, text ? frame_text : frame_binary, data,
	    size);
}

static void close_socket(void *arg, int code, const char *reason)
{
	wsocket_t *s = arg;

	if (!s->open || (!s->closing && !send_close(s, code, reason)))
		s->cancel = true;
}

static void drop_socket(void *arg)
{
	wsocket_t *s = arg;

	s->cb = NULL;
	/* The user has left the page */
	close_socket(s, 1001, "");
}

/** Let pages use WebSocket. */
void socket_register(void)
{
	port_socket_start = start;
	port_socket_send = send_message;
	port_socket_close = close_socket;
	port_socket_drop = drop_socket;
}

/** @}
 */
