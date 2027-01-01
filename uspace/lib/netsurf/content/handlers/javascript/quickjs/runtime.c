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
 * Scripts of a page: running them, timers, requests and modules.
 */

#include <netsurf_port.h>
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "javascript/quickjs/binding.h"

/** Longest time a script can take without a break, in milliseconds */
#define LONGEST_RUN 20000

/** Most microtasks after one script, there can be an endless chain */
#define MOST_JOBS 1000000

/** Most bytes which one site can store */
#define MOST_STORAGE (5 * 1024 * 1024)

/** Memory for one page */
#define MEMORY_LIMIT (192 * 1024 * 1024)

/** Timer of a script */
struct qjs_timer {
	struct qjs_timer *next;
	struct jsthread *t;
	unsigned id;
	JSValue function;
};

/** Request of a script */
struct qjs_request {
	struct qjs_request *next;
	struct jsthread *t;
	unsigned id;
	void *handle;
	JSValue function;
};

/** Source of a module which was loaded */
struct qjs_module {
	struct qjs_module *next;
	char *url;
	char *text;
	size_t size;
};

/** Stack for scripts, there have to be some left of the 1 MB of a fibril */
#define STACK_SIZE (600 * 1024)

/** What a site has stored, until this program ends */
struct qjs_item {
	struct qjs_item *next;
	int kind;
	char *origin;
	char *key;
	char *value;
};

static struct qjs_item *items;

/** Page with the script which runs, others are below it */
static struct jsthread *running;

/** Compiled web.js, it is the same for all pages */
static uint8_t *prelude;
static size_t prelude_size;


static struct jsthread *thread_of(JSContext *ctx)
{
	return JS_GetContextOpaque(ctx);
}


static uint64_t get_ms(const qjs_host_t *host)
{
	return host->clock(false) / 1000000;
}


/* exported function documented in js.h */
bool qjs_is_running(void)
{
	return running != NULL;
}


/** Show an exception which nobody has caught. */
static void report(struct jsthread *t)
{
	JSContext *ctx = t->ctx;
	JSValue error = JS_GetException(ctx);
	JSValue f = JS_GetPropertyStr(ctx, t->ns, "report");
	JSValue result = JS_UNDEFINED;

	if (JS_IsFunction(ctx, f)) {
		result = JS_Call(ctx, f, JS_UNDEFINED, 1,
				(JSValueConst *) &error);
	}
	if (!JS_IsFunction(ctx, f) || JS_IsException(result)) {
		const char *text;
		size_t size;

		JS_FreeValue(ctx, JS_GetException(ctx));
		text = JS_ToCStringLen(ctx, &size, error);
		if (text != NULL) {
			t->host->log(t->page, 'e', text, size);
			JS_FreeCString(ctx, text);
		} else {
			JS_FreeValue(ctx, JS_GetException(ctx));
		}
	}
	JS_FreeValue(ctx, result);
	JS_FreeValue(ctx, f);
	JS_FreeValue(ctx, error);
}


/** Forget the result of a function, show it if it has failed. */
static bool finish(struct jsthread *t, JSValue v)
{
	if (JS_IsException(v)) {
		report(t);
		return false;
	}
	JS_FreeValue(t->ctx, v);

	return true;
}


/** Call a function which web.js has put in the shared object. */
static JSValue call(struct jsthread *t, const char *name, int argc,
		JSValue *argv)
{
	JSValue f = JS_GetPropertyStr(t->ctx, t->ns, name);
	JSValue v = JS_Call(t->ctx, f, JS_UNDEFINED, argc,
			(JSValueConst *) argv);

	JS_FreeValue(t->ctx, f);
	for (int i = 0; i < argc; i++) {
		JS_FreeValue(t->ctx, argv[i]);
	}

	return v;
}


static int check_time(JSContext *ctx, void *arg)
{
	const qjs_host_t *host = arg;

	return running != NULL && get_ms(host) > running->started +
			LONGEST_RUN;
}


/* exported function documented in binding.h */
void qjs_enter(struct jsthread *t)
{
	t->version++;
	if (t->in_use++ == 0) {
		t->below = running;
		t->started = get_ms(t->host);
		running = t;
		JS_UpdateStackTop(t->rt);
	}
}


/* exported function documented in binding.h */
void qjs_leave(struct jsthread *t)
{
	assert(t->in_use > 0);

	if (t->in_use == 1) {
		JSContext *other;
		int result, count = 0;

		t->started = get_ms(t->host);
		while (!t->closed && count++ < MOST_JOBS &&
				(result = JS_ExecutePendingJob(t->rt,
				&other)) != 0) {
			if (result < 0) {
				report(t);
			}
			if (get_ms(t->host) > t->started + LONGEST_RUN) {
				t->host->log(t->page, 'e',
					"Scripts take too long", 21);
				break;
			}
		}
	}
	if (--t->in_use == 0) {
		running = t->below;
		t->below = NULL;
		if (t->pending_destroy) {
			t->host->destroyed(t);
		}
	}
}


/* Functions for web.js ------------------------------------------------------*/

static JSValue ns_now(JSContext *ctx, JSValueConst this, int argc,
		JSValueConst *argv)
{
	return JS_NewFloat64(ctx, thread_of(ctx)->host->clock(false) / 1e6);
}


static JSValue ns_log(JSContext *ctx, JSValueConst this, int argc,
		JSValueConst *argv)
{
	struct jsthread *t = thread_of(ctx);
	const char *level = JS_ToCString(ctx, argv[0]);
	size_t size;
	const char *text = JS_ToCStringLen(ctx, &size, argv[1]);

	if (level != NULL && text != NULL && !t->closed) {
		t->host->log(t->page, level[0], text, size);
	}
	JS_FreeCString(ctx, level);
	JS_FreeCString(ctx, text);

	return JS_UNDEFINED;
}


static JSValue ns_url(JSContext *ctx, JSValueConst this, int argc,
		JSValueConst *argv)
{
	struct jsthread *t = thread_of(ctx);
	const char *url = t->host->url(t->page, JS_ToBool(ctx, argv[0]));

	return JS_NewString(ctx, url != NULL ? url : "about:blank");
}


static JSValue ns_navigate(JSContext *ctx, JSValueConst this, int argc,
		JSValueConst *argv)
{
	struct jsthread *t = thread_of(ctx);
	const char *url = JS_ToCString(ctx, argv[0]);

	if (url != NULL && !t->closed) {
		t->host->navigate(t->page, url, JS_ToBool(ctx, argv[1]));
	}
	JS_FreeCString(ctx, url);

	return JS_UNDEFINED;
}


static JSValue ns_history(JSContext *ctx, JSValueConst this, int argc,
		JSValueConst *argv)
{
	struct jsthread *t = thread_of(ctx);
	int32_t count = 0;

	(void) JS_ToInt32(ctx, &count, argv[0]);
	if (!t->closed) {
		t->host->history(t->page, count);
	}

	return JS_UNDEFINED;
}


static JSValue ns_get_cookie(JSContext *ctx, JSValueConst this, int argc,
		JSValueConst *argv)
{
	struct jsthread *t = thread_of(ctx);
	char *text = t->host->get_cookie(t->page);
	JSValue v = JS_NewString(ctx, text != NULL ? text : "");

	free(text);

	return v;
}


static JSValue ns_set_cookie(JSContext *ctx, JSValueConst this, int argc,
		JSValueConst *argv)
{
	struct jsthread *t = thread_of(ctx);
	const char *text = JS_ToCString(ctx, argv[0]);

	if (text != NULL) {
		t->host->set_cookie(t->page, text);
	}
	JS_FreeCString(ctx, text);

	return JS_UNDEFINED;
}


static void run_timer(void *arg)
{
	struct qjs_timer *timer = arg;
	struct jsthread *t = timer->t;
	struct qjs_timer **link = &t->timers;

	while (*link != timer) {
		link = &(*link)->next;
	}
	*link = timer->next;

	port_trace_begin(port_work_script, "timer");
	qjs_enter(t);
	(void) finish(t, JS_Call(t->ctx, timer->function, JS_UNDEFINED, 0,
			NULL));
	JS_FreeValue(t->ctx, timer->function);
	free(timer);
	qjs_leave(t);
	port_trace_end();
}


static JSValue ns_timer(JSContext *ctx, JSValueConst this, int argc,
		JSValueConst *argv)
{
	struct jsthread *t = thread_of(ctx);
	struct qjs_timer *timer;
	int32_t time = 0;

	if (t->closed) {
		return JS_NewInt32(ctx, 0);
	}
	timer = calloc(1, sizeof(*timer));
	if (timer == NULL) {
		return JS_ThrowOutOfMemory(ctx);
	}
	(void) JS_ToInt32(ctx, &time, argv[1]);
	timer->t = t;
	timer->id = ++t->next_id;
	timer->function = JS_DupValue(ctx, argv[0]);
	timer->next = t->timers;
	t->timers = timer;
	t->host->schedule(time < 0 ? 0 : time, run_timer, timer);

	return JS_NewInt32(ctx, timer->id);
}


static JSValue ns_clear_timer(JSContext *ctx, JSValueConst this, int argc,
		JSValueConst *argv)
{
	struct jsthread *t = thread_of(ctx);
	int32_t id = 0;

	(void) JS_ToInt32(ctx, &id, argv[0]);
	for (struct qjs_timer **link = &t->timers; *link != NULL;
			link = &(*link)->next) {
		struct qjs_timer *timer = *link;

		if (timer->id == (unsigned) id) {
			*link = timer->next;
			t->host->schedule(-1, run_timer, timer);
			JS_FreeValue(ctx, timer->function);
			free(timer);
			break;
		}
	}

	return JS_UNDEFINED;
}


/** Take a request or a socket from its list. */
static void remove_from(struct qjs_request **link, struct qjs_request *r)
{

	while (*link != r) {
		link = &(*link)->next;
	}
	*link = r->next;
}


static void remove_request(struct qjs_request *r)
{
	remove_from(&r->t->requests, r);
}


static void got_answer(void *arg, const qjs_answer_t *answer)
{
	struct qjs_request *r = arg;
	struct jsthread *t = r->t;
	JSContext *ctx = t->ctx;
	JSValue args[5];

	remove_request(r);
	port_trace_begin(port_work_script, answer->url);
	qjs_enter(t);
	args[0] = JS_NewInt32(ctx, answer->status);
	args[1] = JS_NewString(ctx, answer->url != NULL ? answer->url : "");
	args[2] = JS_NewString(ctx, answer->headers != NULL ?
			answer->headers : "");
	args[3] = JS_NewArrayBufferCopy(ctx, answer->data != NULL ?
			answer->data : (const uint8_t *) "", answer->size);
	args[4] = answer->error != NULL ? JS_NewString(ctx, answer->error) :
			JS_NULL;
	(void) finish(t, JS_Call(ctx, r->function, JS_UNDEFINED, 5,
			(JSValueConst *) args));
	for (int i = 0; i < 5; i++) {
		JS_FreeValue(ctx, args[i]);
	}
	JS_FreeValue(ctx, r->function);
	free(r);
	qjs_leave(t);
	port_trace_end();
}


/**
 * Arguments: method, address, headers, body as a buffer or null, function,
 * when cookies are sent
 */
static JSValue ns_request(JSContext *ctx, JSValueConst this, int argc,
		JSValueConst *argv)
{
	struct jsthread *t = thread_of(ctx);
	struct qjs_request *r = calloc(1, sizeof(*r));
	const char *method = JS_ToCString(ctx, argv[0]);
	const char *url = JS_ToCString(ctx, argv[1]);
	const char *headers = JS_ToCString(ctx, argv[2]);
	uint8_t *data = NULL;
	size_t size = 0;
	int32_t credentials = 0;
	JSValue v = JS_NewInt32(ctx, 0);

	(void) JS_ToInt32(ctx, &credentials, argv[5]);
	if (JS_IsObject(argv[3])) {
		data = JS_GetArrayBuffer(ctx, &size, argv[3]);
	}
	if (r != NULL && method != NULL && url != NULL && headers != NULL &&
			!t->closed) {
		r->t = t;
		r->id = ++t->next_id;
		r->function = JS_DupValue(ctx, argv[4]);
		r->next = t->requests;
		t->requests = r;
		r->handle = t->host->request(t->page, method, url, headers,
				data, size, credentials, got_answer, r);
		if (r->handle != NULL) {
			v = JS_NewInt32(ctx, r->id);
			r = NULL;
		} else {
			remove_request(r);
			JS_FreeValue(ctx, r->function);
		}
	}
	free(r);
	JS_FreeCString(ctx, method);
	JS_FreeCString(ctx, url);
	JS_FreeCString(ctx, headers);

	return v;
}


static JSValue ns_abort(JSContext *ctx, JSValueConst this, int argc,
		JSValueConst *argv)
{
	struct jsthread *t = thread_of(ctx);
	int32_t id = 0;

	(void) JS_ToInt32(ctx, &id, argv[0]);
	for (struct qjs_request *r = t->requests; r != NULL; r = r->next) {
		if (r->id == (unsigned) id) {
			remove_request(r);
			t->host->cancel(r->handle);
			JS_FreeValue(ctx, r->function);
			free(r);
			break;
		}
	}

	return JS_UNDEFINED;
}


/** Something has happened to a socket. */
static void got_event(void *arg, int type, int code, const uint8_t *data,
		size_t size)
{
	struct qjs_request *r = arg;
	struct jsthread *t = r->t;
	JSContext *ctx = t->ctx;
	JSValue function = JS_DupValue(ctx, r->function);
	JSValue args[3];

	if (data == NULL) {
		data = (const uint8_t *) "";
	}
	if (type == port_socket_closed) {
		remove_from(&t->sockets, r);
		JS_FreeValue(ctx, r->function);
		free(r);
	}
	port_trace_begin(port_work_script, "WebSocket");
	qjs_enter(t);
	args[0] = JS_NewInt32(ctx, type);
	args[1] = JS_NewInt32(ctx, code);
	args[2] = type == port_socket_binary ? JS_NewArrayBufferCopy(ctx,
			data, size) : JS_NewStringLen(ctx, (const char *) data,
			size);
	(void) finish(t, JS_Call(ctx, function, JS_UNDEFINED, 3,
			(JSValueConst *) args));
	for (int i = 0; i < 3; i++) {
		JS_FreeValue(ctx, args[i]);
	}
	JS_FreeValue(ctx, function);
	qjs_leave(t);
	port_trace_end();
}


/** Arguments: address, protocols, function */
static JSValue ns_socket(JSContext *ctx, JSValueConst this, int argc,
		JSValueConst *argv)
{
	struct jsthread *t = thread_of(ctx);
	struct qjs_request *r = calloc(1, sizeof(*r));
	const char *url = JS_ToCString(ctx, argv[0]);
	const char *protocols = JS_ToCString(ctx, argv[1]);
	JSValue v = JS_NewInt32(ctx, 0);

	if (r != NULL && url != NULL && protocols != NULL && !t->closed &&
			t->host->socket != NULL) {
		r->t = t;
		r->id = ++t->next_id;
		r->handle = t->host->socket(t->page, url, protocols, got_event,
				r);
		if (r->handle != NULL) {
			r->function = JS_DupValue(ctx, argv[2]);
			r->next = t->sockets;
			t->sockets = r;
			v = JS_NewInt32(ctx, r->id);
			r = NULL;
		}
	}
	free(r);
	JS_FreeCString(ctx, url);
	JS_FreeCString(ctx, protocols);

	return v;
}


static struct qjs_request *find_socket(JSContext *ctx, JSValueConst id)
{
	struct qjs_request *r = thread_of(ctx)->sockets;
	int32_t n = 0;

	(void) JS_ToInt32(ctx, &n, id);
	while (r != NULL && r->id != (unsigned) n) {
		r = r->next;
	}

	return r;
}


/** Arguments: number of the socket, a text or a buffer */
static JSValue ns_socket_send(JSContext *ctx, JSValueConst this, int argc,
		JSValueConst *argv)
{
	struct qjs_request *r = find_socket(ctx, argv[0]);
	const jsthread *t = thread_of(ctx);
	bool result = false;
	size_t size = 0;

	if (r != NULL && JS_IsString(argv[1])) {
		const char *text = JS_ToCStringLen(ctx, &size, argv[1]);

		result = text != NULL && t->host->socket_send(r->handle, true,
				(const uint8_t *) text, size);
		JS_FreeCString(ctx, text);
	} else if (r != NULL) {
		uint8_t *data = JS_GetArrayBuffer(ctx, &size, argv[1]);

		if (data == NULL && size != 0) {
			return JS_EXCEPTION;
		}
		result = t->host->socket_send(r->handle, false, data, size);
	}

	return JS_NewBool(ctx, result);
}


/** Arguments: number of the socket, code, reason */
static JSValue ns_socket_close(JSContext *ctx, JSValueConst this, int argc,
		JSValueConst *argv)
{
	struct qjs_request *r = find_socket(ctx, argv[0]);
	const char *reason = JS_ToCString(ctx, argv[2]);
	int32_t code = 0;

	(void) JS_ToInt32(ctx, &code, argv[1]);
	if (r != NULL && reason != NULL) {
		thread_of(ctx)->host->socket_close(r->handle, code, reason);
	}
	JS_FreeCString(ctx, reason);

	return JS_UNDEFINED;
}


static JSValue make_list(JSContext *ctx, const int *numbers, int count)
{
	JSValue list = JS_NewArray(ctx);

	for (int i = 0; i < count; i++) {
		JS_SetPropertyUint32(ctx, list, i,
				JS_NewInt32(ctx, numbers[i]));
	}

	return list;
}


static JSValue ns_at(JSContext *ctx, JSValueConst this, int argc,
		JSValueConst *argv)
{
	struct jsthread *t = thread_of(ctx);
	struct dom_node *node;
	int32_t x, y;

	if (JS_ToInt32(ctx, &x, argv[0]) < 0 ||
			JS_ToInt32(ctx, &y, argv[1]) < 0) {
		return JS_EXCEPTION;
	}
	node = t->closed ? NULL : t->host->at(t->page, x, y);

	return node == NULL ? JS_NULL : qjs_wrap(ctx, node);
}


static JSValue ns_rect(JSContext *ctx, JSValueConst this, int argc,
		JSValueConst *argv)
{
	struct jsthread *t = thread_of(ctx);
	struct dom_node *node = qjs_node(ctx, argv[0]);
	qjs_rect_t r;
	int numbers[8];

	if (node == NULL) {
		return JS_EXCEPTION;
	}
	memset(&r, 0, sizeof(r));
	if (t->closed || !t->host->rect(t->page, node, &r)) {
		return JS_NULL;
	}
	numbers[0] = r.x;
	numbers[1] = r.y;
	numbers[2] = r.width;
	numbers[3] = r.height;
	numbers[4] = r.client_width;
	numbers[5] = r.client_height;
	numbers[6] = r.scroll_width;
	numbers[7] = r.scroll_height;

	return make_list(ctx, numbers, 8);
}


static JSValue ns_style(JSContext *ctx, JSValueConst this, int argc,
		JSValueConst *argv)
{
	struct jsthread *t = thread_of(ctx);
	struct dom_node *node = qjs_node(ctx, argv[0]);
	const char *name = JS_ToCString(ctx, argv[1]);
	char *text = NULL;
	JSValue v = JS_NULL;

	if (node != NULL && name != NULL && !t->closed) {
		text = t->host->style(t->page, node, name);
	}
	if (text != NULL) {
		v = JS_NewString(ctx, text);
		free(text);
	}
	JS_FreeCString(ctx, name);

	return node == NULL ? JS_EXCEPTION : v;
}


static JSValue ns_view(JSContext *ctx, JSValueConst this, int argc,
		JSValueConst *argv)
{
	struct jsthread *t = thread_of(ctx);
	int numbers[4] = { 0, 0, 0, 0 };

	if (!t->closed) {
		t->host->view(t->page, numbers);
	}

	return make_list(ctx, numbers, 4);
}


static JSValue ns_scroll(JSContext *ctx, JSValueConst this, int argc,
		JSValueConst *argv)
{
	struct jsthread *t = thread_of(ctx);
	int32_t x = 0, y = 0;

	(void) JS_ToInt32(ctx, &x, argv[0]);
	(void) JS_ToInt32(ctx, &y, argv[1]);
	if (!t->closed) {
		t->host->scroll(t->page, x, y);
	}

	return JS_UNDEFINED;
}


enum { act_focus, act_submit };

static JSValue ns_act(JSContext *ctx, JSValueConst this, int argc,
		JSValueConst *argv, int what)
{
	struct jsthread *t = thread_of(ctx);
	struct dom_node *node = JS_GetOpaque(argv[0], qjs_node_class);

	if (t->closed) {
		return JS_UNDEFINED;
	}
	switch (what) {
	case act_focus:
		/* No node takes the focus away */
		t->host->focus(t->page, node);
		break;
	case act_submit:
		if (node != NULL) {
			t->host->submit(t->page, node);
		}
		break;
	}

	return JS_UNDEFINED;
}


static JSValue ns_random(JSContext *ctx, JSValueConst this, int argc,
		JSValueConst *argv)
{
	uint32_t size = 0;
	uint8_t *data;
	JSValue v;

	(void) JS_ToUint32(ctx, &size, argv[0]);
	if (size > 65536) {
		return JS_ThrowRangeError(ctx, "Too many random bytes");
	}
	data = malloc(size + 1);
	if (data == NULL || !thread_of(ctx)->host->random(data, size)) {
		free(data);
		return JS_ThrowInternalError(ctx, "No random numbers");
	}
	v = JS_NewArrayBufferCopy(ctx, data, size);
	free(data);

	return v;
}


static JSValue ns_encode(JSContext *ctx, JSValueConst this, int argc,
		JSValueConst *argv)
{
	size_t size;
	const char *text = JS_ToCStringLen(ctx, &size, argv[0]);
	JSValue v;

	if (text == NULL) {
		return JS_EXCEPTION;
	}
	v = JS_NewArrayBufferCopy(ctx, (const uint8_t *) text, size);
	JS_FreeCString(ctx, text);

	return v;
}


/** Arguments: buffer, first byte, number of bytes */
static JSValue ns_decode(JSContext *ctx, JSValueConst this, int argc,
		JSValueConst *argv)
{
	size_t size;
	uint8_t *data = JS_GetArrayBuffer(ctx, &size, argv[0]);
	uint32_t start = 0, count = 0;

	if (data == NULL) {
		return JS_IsObject(argv[0]) && !JS_HasException(ctx) ?
				JS_NewString(ctx, "") : JS_EXCEPTION;
	}
	(void) JS_ToUint32(ctx, &start, argv[1]);
	(void) JS_ToUint32(ctx, &count, argv[2]);
	if (start > size || count > size - start) {
		return JS_ThrowRangeError(ctx, "Out of the buffer");
	}

	return JS_NewStringLen(ctx, (const char *) data + start, count);
}


/* exported function documented in binding.h */
void qjs_listen(struct jsthread *t, const char *type)
{
	char **types;

	if (qjs_listens(t, type)) {
		return;
	}
	types = realloc(t->types, (t->types_count + 1) * sizeof(char *));
	if (types != NULL) {
		t->types = types;
		types[t->types_count] = strdup(type);
		if (types[t->types_count] != NULL) {
			t->types_count++;
		}
	}
}


static JSValue ns_listen(JSContext *ctx, JSValueConst this, int argc,
		JSValueConst *argv)
{
	const char *type = JS_ToCString(ctx, argv[0]);

	if (type == NULL) {
		return JS_EXCEPTION;
	}
	qjs_listen(thread_of(ctx), type);
	JS_FreeCString(ctx, type);

	return JS_UNDEFINED;
}


static JSValue ns_watch(JSContext *ctx, JSValueConst this, int argc,
		JSValueConst *argv)
{
	thread_of(ctx)->watching = JS_ToBool(ctx, argv[0]);

	return JS_UNDEFINED;
}


enum { text_url, text_title, text_write };

/** Give a text to the browser. */
static JSValue ns_text(JSContext *ctx, JSValueConst this, int argc,
		JSValueConst *argv, int what)
{
	struct jsthread *t = thread_of(ctx);
	size_t size;
	const char *text = JS_ToCStringLen(ctx, &size, argv[0]);
	bool result = true;

	if (text == NULL) {
		return JS_EXCEPTION;
	}
	if (!t->closed) {
		switch (what) {
		case text_url:
			t->host->show_url(t->page, text);
			break;
		case text_title:
			t->host->set_title(t->page, text);
			break;
		default:
			result = t->host->write(t->page, text, size);
			break;
		}
	}
	JS_FreeCString(ctx, text);

	return JS_NewBool(ctx, result);
}


static JSValue ns_script(JSContext *ctx, JSValueConst this, int argc,
		JSValueConst *argv)
{
	const char *name = thread_of(ctx)->script;

	return name != NULL ? JS_NewString(ctx, name) : JS_NULL;
}


static JSValue ns_agent(JSContext *ctx, JSValueConst this, int argc,
		JSValueConst *argv)
{
	return JS_NewString(ctx, thread_of(ctx)->host->agent());
}


/* Storage -------------------------------------------------------------------*/

/** Get the length of scheme, host and port in an address. */
static size_t origin_length(const char *url)
{
	const char *p = strstr(url, "://");

	return p != NULL ? strcspn(p + 3, "/?#") + (p + 3 - url) : strlen(url);
}


static struct qjs_item **find_item(const char *url, int kind, const char *key)
{
	size_t length = origin_length(url);
	struct qjs_item **link = &items;

	while (*link != NULL && !((*link)->kind == kind &&
			strcmp((*link)->key, key) == 0 &&
			strlen((*link)->origin) == length &&
			memcmp((*link)->origin, url, length) == 0)) {
		link = &(*link)->next;
	}

	return link;
}


static void remove_item(struct qjs_item **link)
{
	struct qjs_item *item = *link;

	*link = item->next;
	free(item->origin);
	free(item->key);
	free(item->value);
	free(item);
}


static bool is_from(const struct qjs_item *item, const char *url, int kind)
{
	size_t length = origin_length(url);

	return item->kind == kind && strlen(item->origin) == length &&
		memcmp(item->origin, url, length) == 0;
}


static bool set_item(const char *url, int kind, const char *key,
		const char *value)
{
	struct qjs_item **link, *item;
	size_t used = strlen(key) + strlen(value);

	for (item = items; item != NULL; item = item->next) {
		if (is_from(item, url, kind) && strcmp(item->key, key) != 0) {
			used += strlen(item->key) + strlen(item->value);
		}
	}
	if (used > MOST_STORAGE) {
		return false;
	}
	link = find_item(url, kind, key);
	if (*link != NULL) {
		char *copy = strdup(value);

		if (copy == NULL) {
			return false;
		}
		free((*link)->value);
		(*link)->value = copy;
		return true;
	}
	item = calloc(1, sizeof(*item));
	if (item == NULL) {
		return false;
	}
	item->kind = kind;
	item->origin = strndup(url, origin_length(url));
	item->key = strdup(key);
	item->value = strdup(value);
	*link = item;
	if (item->origin == NULL || item->key == NULL || item->value == NULL) {
		remove_item(link);
		return false;
	}

	return true;
}


/** Arguments: kind, what to do, name, value */
static JSValue ns_storage(JSContext *ctx, JSValueConst this, int argc,
		JSValueConst *argv)
{
	struct jsthread *t = thread_of(ctx);
	const char *url = t->host->url(t->page, false);
	const char *what = JS_ToCString(ctx, argv[1]);
	const char *key = JS_ToCString(ctx, argv[2]);
	const char *value = JS_ToCString(ctx, argv[3]);
	struct qjs_item **link;
	uint32_t count = 0;
	int32_t kind = 0;
	JSValue v = JS_TRUE;

	(void) JS_ToInt32(ctx, &kind, argv[0]);
	if (what == NULL || key == NULL || value == NULL || url == NULL) {
		v = JS_EXCEPTION;
	} else if (strcmp(what, "get") == 0) {
		link = find_item(url, kind, key);
		v = *link != NULL ? JS_NewString(ctx, (*link)->value) :
				JS_NULL;
	} else if (strcmp(what, "set") == 0) {
		v = JS_NewBool(ctx, set_item(url, kind, key, value));
	} else if (strcmp(what, "remove") == 0) {
		link = find_item(url, kind, key);
		if (*link != NULL) {
			remove_item(link);
		}
	} else if (strcmp(what, "clear") == 0) {
		link = &items;
		while (*link != NULL) {
			if (is_from(*link, url, kind)) {
				remove_item(link);
			} else {
				link = &(*link)->next;
			}
		}
	} else {
		v = JS_NewArray(ctx);
		for (link = &items; *link != NULL; link = &(*link)->next) {
			if (is_from(*link, url, kind)) {
				JS_SetPropertyUint32(ctx, v, count++,
					JS_NewString(ctx, (*link)->key));
			}
		}
	}
	JS_FreeCString(ctx, what);
	JS_FreeCString(ctx, key);
	JS_FreeCString(ctx, value);

	return v;
}


/* Modules -------------------------------------------------------------------*/

static struct qjs_module *find_module(struct jsthread *t, const char *url)
{
	for (struct qjs_module *m = t->modules; m != NULL; m = m->next) {
		if (strcmp(m->url, url) == 0) {
			return m;
		}
	}

	return NULL;
}


static bool is_word(char c)
{
	return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
			(c >= '0' && c <= '9') || c == '_' || c == '$';
}


/** Determine if a word which comes before the name of a module ends here. */
static bool ends_with(const char *text, size_t end, const char *word)
{
	size_t length = strlen(word);

	return end >= length &&
			memcmp(text + end - length, word, length) == 0 &&
			(end == length || !is_word(text[end - length - 1]));
}


/** Find names of modules which a module imports.
 *
 * A text which only looks like an import is found too.
 */
static JSValue find_imports(JSContext *ctx, const char *text, size_t size)
{
	JSValue names = JS_NewArray(ctx);
	uint32_t count = 0;

	for (size_t i = 0; i < size; i++) {
		size_t before = i, end = i + 1;

		if (text[i] != '"' && text[i] != '\'') {
			continue;
		}
		while (before > 0 && (text[before - 1] == ' ' ||
				text[before - 1] == '\t' ||
				text[before - 1] == '\r' ||
				text[before - 1] == '\n')) {
			before--;
		}
		if (!ends_with(text, before, "from") &&
				!ends_with(text, before, "import")) {
			continue;
		}
		while (end < size && text[end] != text[i] &&
				text[end] != '\n') {
			end++;
		}
		if (end == size || text[end] != text[i] || end == i + 1) {
			continue;
		}
		JS_SetPropertyUint32(ctx, names, count++, JS_NewStringLen(ctx,
				text + i + 1, end - i - 1));
		i = end;
	}

	return names;
}


/** Remember the source of a module: address, text or a buffer with it.
 *
 * Gives names of modules which it imports.
 */
static JSValue ns_add_module(JSContext *ctx, JSValueConst this, int argc,
		JSValueConst *argv)
{
	struct jsthread *t = thread_of(ctx);
	const char *url = JS_ToCString(ctx, argv[0]);
	const char *text = NULL, *decoded = NULL;
	struct qjs_module *m = calloc(1, sizeof(*m));
	JSValue names = JS_UNDEFINED;
	size_t size = 0;

	if (JS_IsString(argv[1])) {
		text = decoded = JS_ToCStringLen(ctx, &size, argv[1]);
	} else {
		text = (const char *) JS_GetArrayBuffer(ctx, &size, argv[1]);
		if (size >= 3 && memcmp(text, "\xef\xbb\xbf", 3) == 0) {
			text += 3;
			size -= 3;
		}
	}
	if (url != NULL && text != NULL) {
		names = find_imports(ctx, text, size);
	}
	if (url != NULL && text != NULL && m != NULL &&
			find_module(t, url) == NULL) {
		m->url = strdup(url);
		m->text = malloc(size + 1);
		if (m->url != NULL && m->text != NULL) {
			memcpy(m->text, text, size);
			/* The parser needs the end */
			m->text[size] = '\0';
			m->size = size;
			m->next = t->modules;
			t->modules = m;
			m = NULL;
		} else {
			free(m->url);
			free(m->text);
		}
	}
	free(m);
	JS_FreeCString(ctx, url);
	if (decoded != NULL) {
		JS_FreeCString(ctx, decoded);
	}

	return names;
}


/** Read a module, or take the result from the last time. */
static JSValue compile_module(JSContext *ctx, const char *url,
		const char *text, size_t size)
{
	uint8_t *code = NULL;
	size_t code_size = 0;
	JSValue v;

	if (port_code_find != NULL && port_code_find(url, text, size, &code,
			&code_size)) {
		v = JS_ReadObject(ctx, code, code_size, JS_READ_OBJ_BYTECODE);
		free(code);
		if (!JS_IsException(v)) {
			if (JS_ResolveModule(ctx, v) < 0) {
				JS_FreeValue(ctx, v);
				return JS_EXCEPTION;
			}
			return v;
		}
		JS_FreeValue(ctx, JS_GetException(ctx));
	}
	v = JS_Eval(ctx, text, size, url,
			JS_EVAL_TYPE_MODULE | JS_EVAL_FLAG_COMPILE_ONLY);
	if (port_code_store != NULL && !JS_IsException(v)) {
		code = JS_WriteObject(ctx, &code_size, v,
				JS_WRITE_OBJ_BYTECODE);
		if (code != NULL) {
			port_code_store(url, text, size, code, code_size);
			js_free(ctx, code);
		} else {
			JS_FreeValue(ctx, JS_GetException(ctx));
		}
	}

	return v;
}


/** Compile a module, or find one which is there. */
static JSModuleDef *load_module(JSContext *ctx, const char *url, void *arg)
{
	struct jsthread *t = thread_of(ctx);
	struct qjs_module *source = find_module(t, url);
	JSModuleDef *m;
	JSValue v, meta;

	if (source == NULL || source->text == NULL) {
		JS_ThrowReferenceError(ctx, "Module %s was not loaded", url);
		return NULL;
	}
	port_trace_begin(port_work_compile, url);
	v = compile_module(ctx, url, source->text, source->size);
	port_trace_end();
	if (JS_IsException(v)) {
		return NULL;
	}
	m = JS_VALUE_GET_PTR(v);
	JS_FreeValue(ctx, v);
	meta = JS_GetImportMeta(ctx, m);
	if (!JS_IsException(meta)) {
		JS_DefinePropertyValueStr(ctx, meta, "url",
				JS_NewString(ctx, url), JS_PROP_C_W_E);
		JS_FreeValue(ctx, meta);
	}
	/* It is compiled only once, others get it by its name */
	free(source->text);
	source->text = NULL;

	return m;
}


/** Get the address of a module from what is written in import. */
static char *find_name(JSContext *ctx, const char *base, const char *name,
		void *arg)
{
	JSValue args[2], v;
	const char *text;
	char *url = NULL;

	args[0] = JS_NewString(ctx, name);
	args[1] = JS_NewString(ctx, base);
	v = call(thread_of(ctx), "resolve", 2, args);
	if (JS_IsException(v)) {
		return NULL;
	}
	text = JS_ToCString(ctx, v);
	if (text != NULL) {
		url = js_strdup(ctx, text);
		JS_FreeCString(ctx, text);
	}
	JS_FreeValue(ctx, v);

	return url;
}


/** Run a module of which all parts were loaded, the result is a promise. */
static JSValue ns_run_module(JSContext *ctx, JSValueConst this, int argc,
		JSValueConst *argv)
{
	const char *url = JS_ToCString(ctx, argv[0]);
	JSValue v;

	if (url == NULL) {
		return JS_EXCEPTION;
	}
	v = JS_LoadModule(ctx, url, url, JS_UNDEFINED);
	JS_FreeCString(ctx, url);

	return v;
}


/** The parts for import() are there: address or error. */
static JSValue finish_import(JSContext *ctx, JSValueConst this, int argc,
		JSValueConst *argv, int magic, JSValueConst *data)
{
	JSValue promise = JS_EXCEPTION, error = JS_UNDEFINED;
	const char *url;

	if (JS_IsString(argv[0])) {
		url = JS_ToCString(ctx, argv[0]);
		if (url != NULL) {
			promise = JS_LoadModule(ctx, url, url, JS_UNDEFINED);
			JS_FreeCString(ctx, url);
		}
		if (JS_IsException(promise)) {
			error = JS_GetException(ctx);
		}
	} else {
		error = JS_DupValue(ctx, argv[0]);
	}
	(void) JS_FinishDynamicImport(ctx, JS_DupValue(ctx, data[0]), promise,
			error);

	return JS_UNDEFINED;
}


static void import(JSContext *ctx, const char *base, const char *name,
		JSValue token, JSValueConst attributes, void *arg)
{
	JSValue args[3];

	args[0] = JS_NewString(ctx, name);
	args[1] = JS_NewString(ctx, base);
	args[2] = JS_NewCFunctionData(ctx, finish_import, 1, 0, 1,
			(JSValueConst *) &token);
	JS_FreeValue(ctx, token);
	(void) finish(thread_of(ctx), call(thread_of(ctx), "importModule", 3,
			args));
}


static void rejected(JSContext *ctx, JSValueConst promise, JSValueConst reason,
		bool handled, void *arg)
{
	JSValue args[3];

	if (running == NULL || thread_of(ctx)->closed) {
		return;
	}
	args[0] = JS_DupValue(ctx, promise);
	args[1] = JS_DupValue(ctx, reason);
	args[2] = JS_NewBool(ctx, handled);
	(void) finish(thread_of(ctx), call(thread_of(ctx), "rejected", 3,
			args));
}


/* Interface -----------------------------------------------------------------*/

static int get_random(void *arg, uint8_t *data, size_t size)
{
	const qjs_host_t *host = arg;

	return host->random(data, size) ? 0 : -1;
}


static int64_t get_clock(void *arg)
{
	const qjs_host_t *host = arg;

	return host->clock(true);
}


static int64_t get_monotonic(void *arg)
{
	const qjs_host_t *host = arg;

	return host->clock(false);
}


static int get_timezone(void *arg, int64_t time)
{
	const qjs_host_t *host = arg;

	return host->timezone(time);
}


/** Make a runtime, each page has its own, so nothing is left of it. */
static JSRuntime *new_runtime(const qjs_host_t *host)
{
	JSRuntimeOptions options = {
		.version = JS_RUNTIME_OPTIONS_VERSION,
		.random_bytes = get_random,
		.random_opaque = (void *) host,
		.realtime_clock = get_clock,
		.monotonic_clock = get_monotonic,
		.timezone_offset = get_timezone,
		.clock_opaque = (void *) host
	};
	JSRuntime *rt = JS_NewRuntime3(&options);

	if (rt == NULL) {
		return NULL;
	}
	JS_SetMemoryLimit(rt, MEMORY_LIMIT);
	JS_SetMaxStackSize(rt, STACK_SIZE);
	JS_SetGCThreshold(rt, 8 * 1024 * 1024);
	JS_SetInterruptHandler(rt, check_time, (void *) host);
	JS_SetModuleLoaderFunc(rt, find_name, load_module, NULL);
	JS_SetDynamicImportFunc(rt, import, NULL);
	JS_SetHostPromiseRejectionTracker(rt, rejected, NULL);

	return rt;
}


/** Get the function in web.js, it is parsed only once. */
static JSValue get_prelude(JSContext *ctx, const char *text, size_t size)
{
	JSValue code;

	if (prelude != NULL) {
		code = JS_ReadObject(ctx, prelude, prelude_size,
				JS_READ_OBJ_BYTECODE);
	} else {
		uint8_t *data;

		code = JS_Eval(ctx, text, size, "web.js",
			JS_EVAL_TYPE_GLOBAL | JS_EVAL_FLAG_COMPILE_ONLY);
		if (JS_IsException(code)) {
			return code;
		}
		data = JS_WriteObject(ctx, &prelude_size, code,
			JS_WRITE_OBJ_BYTECODE | JS_WRITE_OBJ_STRIP_SOURCE);
		if (data != NULL) {
			prelude = malloc(prelude_size);
			if (prelude != NULL) {
				memcpy(prelude, data, prelude_size);
			}
			js_free(ctx, data);
		}
	}
	if (JS_IsException(code)) {
		return code;
	}

	return JS_EvalFunction(ctx, code);
}


/** Look for a global variable among names of elements. */
static int named_get(JSContext *ctx, JSPropertyDescriptor *desc,
		JSValueConst object, JSAtom name)
{
	struct jsthread *t = JS_GetContextOpaque(ctx);
	JSValue f, arg, v;

	if (t == NULL || t->closed) {
		return 0;
	}
	arg = JS_AtomToValue(ctx, name);
	if (!JS_IsString(arg)) {
		JS_FreeValue(ctx, arg);
		return 0;
	}
	f = JS_GetPropertyStr(ctx, t->ns, "named");
	v = JS_Call(ctx, f, JS_UNDEFINED, 1, (JSValueConst *) &arg);
	JS_FreeValue(ctx, f);
	JS_FreeValue(ctx, arg);
	if (JS_IsException(v)) {
		JS_FreeValue(ctx, JS_GetException(ctx));
		return 0;
	}
	if (!JS_IsObject(v)) {
		JS_FreeValue(ctx, v);
		return 0;
	}
	if (desc != NULL) {
		desc->flags = JS_PROP_CONFIGURABLE | JS_PROP_WRITABLE;
		desc->value = v;
		desc->getter = JS_UNDEFINED;
		desc->setter = JS_UNDEFINED;
	} else {
		JS_FreeValue(ctx, v);
	}

	return 1;
}

static JSClassExoticMethods named_methods = {
	.get_own_property = named_get
};

static JSClassDef named_class = {
	"WindowProperties",
	.exotic = &named_methods
};

static JSClassID named_class_id;

/** Make the object behind the window which knows names of elements. */
static JSValue ns_named_object(JSContext *ctx, JSValueConst this, int argc,
		JSValueConst *argv)
{
	JSRuntime *rt = JS_GetRuntime(ctx);

	JS_NewClassID(rt, &named_class_id);
	if (!JS_IsRegisteredClass(rt, named_class_id) &&
			JS_NewClass(rt, named_class_id, &named_class) != 0) {
		return JS_EXCEPTION;
	}

	return JS_NewObjectProtoClass(ctx, argv[0], named_class_id);
}


static const JSCFunctionListEntry functions[] = {
	JS_CFUNC_DEF("now", 0, ns_now),
	JS_CFUNC_DEF("namedObject", 1, ns_named_object),
	JS_CFUNC_DEF("log", 2, ns_log),
	JS_CFUNC_DEF("url", 1, ns_url),
	JS_CFUNC_DEF("navigate", 2, ns_navigate),
	JS_CFUNC_DEF("history", 1, ns_history),
	JS_CFUNC_DEF("getCookie", 0, ns_get_cookie),
	JS_CFUNC_DEF("setCookie", 1, ns_set_cookie),
	JS_CFUNC_DEF("timer", 2, ns_timer),
	JS_CFUNC_DEF("clearTimer", 1, ns_clear_timer),
	JS_CFUNC_DEF("request", 6, ns_request),
	JS_CFUNC_DEF("abort", 1, ns_abort),
	JS_CFUNC_DEF("socket", 3, ns_socket),
	JS_CFUNC_DEF("socketSend", 2, ns_socket_send),
	JS_CFUNC_DEF("socketClose", 3, ns_socket_close),
	JS_CFUNC_DEF("rect", 1, ns_rect),
	JS_CFUNC_DEF("at", 2, ns_at),
	JS_CFUNC_DEF("style", 2, ns_style),
	JS_CFUNC_DEF("view", 0, ns_view),
	JS_CFUNC_DEF("scroll", 2, ns_scroll),
	JS_CFUNC_MAGIC_DEF("focus", 1, ns_act, act_focus),
	JS_CFUNC_MAGIC_DEF("submit", 1, ns_act, act_submit),
	JS_CFUNC_DEF("random", 1, ns_random),
	JS_CFUNC_DEF("encode", 1, ns_encode),
	JS_CFUNC_DEF("decode", 3, ns_decode),
	JS_CFUNC_DEF("listen", 1, ns_listen),
	JS_CFUNC_DEF("watch", 1, ns_watch),
	JS_CFUNC_MAGIC_DEF("showURL", 1, ns_text, text_url),
	JS_CFUNC_MAGIC_DEF("setTitle", 1, ns_text, text_title),
	JS_CFUNC_MAGIC_DEF("write", 1, ns_text, text_write),
	JS_CFUNC_DEF("script", 0, ns_script),
	JS_CFUNC_DEF("agent", 0, ns_agent),
	JS_CFUNC_DEF("storage", 4, ns_storage),
	JS_CFUNC_DEF("addModule", 2, ns_add_module),
	JS_CFUNC_DEF("runModule", 1, ns_run_module)
};


/* exported function documented in binding.h */
bool qjs_open(struct jsthread *t, const qjs_host_t *host, void *page,
		 struct dom_document *doc, const char *text,
		size_t size)
{
	JSValue f, args[2], global;
	bool result = false;

	t->host = host;
	t->page = page;
	t->rt = new_runtime(host);
	if (t->rt == NULL) {
		return false;
	}
	t->ctx = JS_NewContext(t->rt);
	if (t->ctx == NULL) {
		JS_FreeRuntime(t->rt);
		return false;
	}
	JS_SetContextOpaque(t->ctx, t);
	t->doc = (struct dom_document *) dom_node_ref((struct dom_node *) doc);
	t->ns = JS_NewObject(t->ctx);
	t->protos = JS_NewArray(t->ctx);
	t->tags = JS_NewObjectProto(t->ctx, JS_NULL);
	JS_SetPropertyFunctionList(t->ctx, t->ns, functions,
			sizeof(functions) / sizeof(functions[0]));
	JS_SetPropertyStr(t->ctx, t->ns, "protos",
			JS_DupValue(t->ctx, t->protos));
	JS_SetPropertyStr(t->ctx, t->ns, "tags", JS_DupValue(t->ctx, t->tags));

	qjs_enter(t);
	if (qjs_dom_init(t)) {
		f = get_prelude(t->ctx, text, size);
		if (JS_IsFunction(t->ctx, f)) {
			global = JS_GetGlobalObject(t->ctx);
			args[0] = t->ns;
			args[1] = global;
			result = finish(t, JS_Call(t->ctx, f, JS_UNDEFINED, 2,
					(JSValueConst *) args));
			JS_FreeValue(t->ctx, global);
		} else if (JS_IsException(f)) {
			report(t);
		}
		JS_FreeValue(t->ctx, f);
	}
	/* The document has its object now, web.js could not make it itself */
	if (result) {
		args[0] = qjs_wrap(t->ctx, (struct dom_node *) doc);
		result = finish(t, call(t, "start", 1, args));
	}
	qjs_leave(t);

	return result;
}


/* exported function documented in binding.h */
void qjs_stop(struct jsthread *t)
{
	if (t->closed) {
		return;
	}
	t->closed = true;
	while (t->timers != NULL) {
		struct qjs_timer *timer = t->timers;

		t->timers = timer->next;
		t->host->schedule(-1, run_timer, timer);
		JS_FreeValue(t->ctx, timer->function);
		free(timer);
	}
	while (t->requests != NULL) {
		struct qjs_request *r = t->requests;

		t->requests = r->next;
		t->host->cancel(r->handle);
		JS_FreeValue(t->ctx, r->function);
		free(r);
	}
	while (t->sockets != NULL) {
		struct qjs_request *r = t->sockets;

		t->sockets = r->next;
		t->host->socket_drop(r->handle);
		JS_FreeValue(t->ctx, r->function);
		free(r);
	}
}


/* exported function documented in binding.h */
void qjs_close(struct jsthread *t)
{
	assert(t->in_use == 0);

	if (t->ctx == NULL) {
		return;
	}
	qjs_stop(t);
	qjs_dom_fini(t);
	JS_FreeValue(t->ctx, t->ns);
	JS_FreeValue(t->ctx, t->protos);
	JS_FreeValue(t->ctx, t->tags);
	JS_FreeContext(t->ctx);
	JS_FreeRuntime(t->rt);
	while (t->modules != NULL) {
		struct qjs_module *m = t->modules;

		t->modules = m->next;
		free(m->url);
		free(m->text);
		free(m);
	}
	for (size_t i = 0; i < t->types_count; i++) {
		free(t->types[i]);
	}
	free(t->types);
	dom_node_unref((struct dom_node *) t->doc);
}


/* exported function documented in binding.h */
bool qjs_run(struct jsthread *t, const char *text, size_t size,
		const char *name)
{
	const char *before = t->script;
	bool result;
	/* The parser needs a zero at the end */
	char *copy;

	if (t->closed) {
		return false;
	}
	copy = malloc(size + 1);
	if (copy == NULL) {
		return false;
	}
	memcpy(copy, text, size);
	copy[size] = '\0';
	qjs_enter(t);
	t->script = name;
	result = finish(t, JS_Eval(t->ctx, copy, size, name,
			JS_EVAL_TYPE_GLOBAL));
	t->script = before;
	free(copy);
	qjs_leave(t);

	return result;
}


/* exported function documented in binding.h */
void qjs_run_module(struct jsthread *t, const char *text, size_t size,
		const char *url, struct dom_node *node)
{
	JSValue args[3];

	if (t->closed) {
		return;
	}
	qjs_enter(t);
	args[0] = JS_NewString(t->ctx, url != NULL ? url : "");
	args[1] = JS_NewStringLen(t->ctx, text != NULL ? text : "", size);
	args[2] = qjs_wrap(t->ctx, node);
	(void) finish(t, call(t, "startModule", 3, args));
	qjs_leave(t);
}


/* exported function documented in binding.h */
bool qjs_listens(struct jsthread *t, const char *type)
{
	for (size_t i = 0; i < t->types_count; i++) {
		if (strcmp(t->types[i], type) == 0) {
			return true;
		}
	}

	return false;
}


/* exported function documented in binding.h */
bool qjs_fire(struct jsthread *t, struct dom_node *node, const char *type,
		const js_event *event)
{
	JSContext *ctx = t->ctx;
	JSValue args[3], v;
	bool result = true;

	if (t->closed || !qjs_listens(t, type)) {
		return true;
	}
	qjs_enter(t);
	args[0] = qjs_wrap(ctx, node);
	args[1] = JS_NewString(ctx, type);
	args[2] = JS_NewObject(ctx);
	if (event != NULL) {
		JSValue o = args[2];

		JS_SetPropertyStr(ctx, o, "clientX", JS_NewInt32(ctx,
				event->x));
		JS_SetPropertyStr(ctx, o, "clientY", JS_NewInt32(ctx,
				event->y));
		JS_SetPropertyStr(ctx, o, "button", JS_NewInt32(ctx,
				event->button));
		JS_SetPropertyStr(ctx, o, "buttons", JS_NewInt32(ctx,
				event->buttons));
		JS_SetPropertyStr(ctx, o, "detail", JS_NewInt32(ctx,
				event->count));
		JS_SetPropertyStr(ctx, o, "ctrlKey", JS_NewBool(ctx,
				event->ctrl));
		JS_SetPropertyStr(ctx, o, "shiftKey", JS_NewBool(ctx,
				event->shift));
		JS_SetPropertyStr(ctx, o, "altKey", JS_NewBool(ctx,
				event->alt));
		if (event->key != NULL) {
			JS_SetPropertyStr(ctx, o, "key", JS_NewString(ctx,
					event->key));
		}
	}
	v = call(t, "fire", 3, args);
	if (JS_IsBool(v)) {
		result = JS_ToBool(ctx, v);
	}
	(void) finish(t, v);
	qjs_leave(t);

	return result;
}


/* exported function documented in binding.h */
void qjs_notify(struct jsthread *t, const char *what, struct dom_node *node)
{
	JSValue arg;

	if (t->closed) {
		return;
	}
	qjs_enter(t);
	arg = qjs_wrap(t->ctx, node);
	(void) finish(t, call(t, what, 1, &arg));
	qjs_leave(t);
}


/** Ask a function of web.js, this takes the argument. */
static bool ask(struct jsthread *t, const char *what, JSValue arg)
{
	JSValue v;
	bool result;

	qjs_enter(t);
	v = call(t, what, 1, &arg);
	result = JS_IsBool(v) && JS_ToBool(t->ctx, v);
	(void) finish(t, v);
	qjs_leave(t);

	return result;
}


/* exported function documented in binding.h */
bool qjs_ask(struct jsthread *t, const char *what, int number)
{
	return !t->closed && ask(t, what, JS_NewInt32(t->ctx, number));
}


/* exported function documented in binding.h */
bool qjs_follow(struct jsthread *t, const char *url)
{
	return !t->closed && ask(t, "follow", JS_NewString(t->ctx, url));
}


/* exported function documented in binding.h */
struct dom_node *qjs_find(struct jsthread *t, const char *what)
{
	struct dom_node *node;
	JSValue v;

	if (t->closed) {
		return NULL;
	}
	qjs_enter(t);
	v = call(t, what, 0, NULL);
	node = JS_GetOpaque(v, qjs_node_class);
	if (node != NULL) {
		dom_node_ref(node);
	}
	(void) finish(t, v);
	qjs_leave(t);

	return node;
}


/* exported function documented in binding.h */
void qjs_runtime_fini(void)
{
	free(prelude);
	prelude = NULL;
	while (items != NULL) {
		remove_item(&items);
	}
	qjs_select_fini();
}
