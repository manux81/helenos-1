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
 * @file Connection with the application
 */

/*
 * The process is started by libwebview for every session, serves one
 * connection and ends with it.
 */

#include <as.h>
#include <async.h>
#include <errno.h>
#include <fibril.h>
#include <ipc/webview.h>
#include <loc.h>
#include <mem.h>
#include <stdio.h>
#include <stack.h>
#include <stdlib.h>
#include <str.h>
#include <str_error.h>
#include <strbuf.h>
#include <task.h>
#include "server.h"

#define NAME "websrv"

enum {
	/** Time for which the server waits for its client in seconds */
	connect_time = 60,
	/** Stack of fibrils in bytes */
	fibril_stack = 16 * 1024 * 1024
};

/** State of the only connection */
static struct {
	bool connected;
	bool ready;
	/** Input of the next request, it ends by zero */
	char *input;
	size_t input_size;
	/** Result of the last one */
	strbuf_t result;
	/** Request which waits for a change */
	bool waiting;
	ipc_call_t wait;
	unsigned seen;
} server;

static void answer_waiting(void)
{
	if (server.waiting && server.seen != engine_changes) {
		server.waiting = false;
		async_answer_1(&server.wait, EOK, engine_changes);
	}
}

void engine_changed(void)
{
	engine_changes++;
	answer_waiting();
}

static errno_t receive_input(ipc_call_t *icall)
{
	size_t pos = ipc_get_arg1(icall);
	size_t total = ipc_get_arg2(icall);
	ipc_call_t call;
	size_t size;
	errno_t rc = EOK;

	if (!async_data_write_receive(&call, &size)) {
		async_answer_0(&call, EINVAL);
		return EINVAL;
	}
	if (pos == 0) {
		free(server.input);
		server.input_size = 0;
		server.input = total <= webview_max_input ? malloc(total + 1) :
		    NULL;
		if (server.input == NULL)
			rc = ENOMEM;
	}
	if (rc == EOK && (server.input == NULL || pos != server.input_size ||
	    pos > total || size > total - pos))
		rc = EINVAL;
	if (rc != EOK) {
		async_answer_0(&call, rc);
		return rc;
	}
	rc = async_data_write_finalize(&call, server.input + pos, size);
	if (rc == EOK) {
		server.input_size += size;
		server.input[server.input_size] = '\0';
	}
	return rc;
}

static errno_t send_result(ipc_call_t *icall)
{
	size_t pos = ipc_get_arg1(icall);
	ipc_call_t call;
	size_t size;

	if (!async_data_read_receive(&call, &size)) {
		async_answer_0(&call, EINVAL);
		return EINVAL;
	}
	if (pos > server.result.len || size > server.result.len - pos) {
		async_answer_0(&call, EINVAL);
		return EINVAL;
	}
	return async_data_read_finalize(&call, server.result.str + pos, size);
}

/** Start the engine with what the client allows. */
static errno_t start(ipc_call_t *icall)
{
	const char *downloads;
	errno_t rc;

	if (server.ready)
		return EBUSY;
	/* There are two strings */
	if (server.input == NULL || str_size(server.input) + 1 >=
	    server.input_size)
		return EINVAL;
	downloads = server.input + str_size(server.input) + 1;
	setup.flags = ipc_get_arg1(icall);
	if (server.input[0] != '\0')
		setup.profile = str_dup(server.input);
	if (downloads[0] != '\0')
		setup.downloads = str_dup(downloads);
	rc = engine_start();
	server.ready = rc == EOK;
	return rc;
}

static errno_t share(ipc_call_t *icall)
{
	int width = ipc_get_arg2(icall);
	int height = ipc_get_arg3(icall);
	struct gui_window *view;
	ipc_call_t call;
	unsigned flags;
	size_t size;
	void *area;
	errno_t rc;

	if (!async_share_out_receive(&call, &size, &flags)) {
		async_answer_0(&call, EINVAL);
		return EINVAL;
	}
	view = view_find(ipc_get_arg1(icall));
	if (view == NULL || width < 1 || height < 1 ||
	    width > webview_max_side || height > webview_max_side ||
	    size < (size_t) width * height * sizeof(uint32_t)) {
		async_answer_0(&call, EINVAL);
		return EINVAL;
	}
	rc = async_share_out_finalize(&call, &area);
	if (rc != EOK || area == AS_MAP_FAILED)
		return ENOMEM;
	return view_share(view, area, width, height);
}

/** Get text for the client. */
static errno_t get(struct gui_window *view, webview_what_t what, int x, int y,
    const char *text)
{
	strbuf_t *out = &server.result;
	const uint8_t *data;
	size_t size;
	char *str;

	if (what == webview_get_session) {
		strbuf_add(out, "{\"views\":[");
		for (view = views; view != NULL; view = view->next) {
			strbuf_printf(out, "{\"id\":%u,\"opener\":%u,"
			    "\"foreground\":%s}%s", view->id, view->opener,
			    view->foreground ? "true" : "false",
			    view->next != NULL ? "," : "");
		}
		strbuf_add(out, "],\"downloads\":");
		download_list(out);
		strbuf_add(out, "}");
		return EOK;
	}
	if (view == NULL)
		return ENOENT;
	switch (what) {
	case webview_get_state:
		view_state(view, out);
		return EOK;
	case webview_get_text:
		return inspect_text(view, out);
	case webview_get_tree:
		return inspect_elements(view, true, out);
	case webview_get_elements:
		return inspect_elements(view, false, out);
	case webview_get_dom:
		return inspect_dom(view, out);
	case webview_get_source:
		if (browser_window_get_content(view->bw) == NULL)
			return ENOENT;
		data = content_get_source_data(
		    browser_window_get_content(view->bw), &size);
		if (data != NULL)
			strbuf_add_bytes(out, (const char *) data, size);
		return EOK;
	case webview_get_console:
		strbuf_add(out, "[");
		for (size_t i = 0; i < view->nconsole; i++) {
			strbuf_printf(out, "%s{\"number\":%u,\"level\":\"%c\","
			    "\"text\":", i > 0 ? "," : "",
			    view->console[i].number, view->console[i].level);
			strbuf_json(out, view->console[i].text);
			strbuf_add(out, "}");
		}
		strbuf_add(out, "]");
		return EOK;
	case webview_get_selection:
		str = browser_window_get_selection(view->bw);
		if (str != NULL)
			strbuf_add(out, str);
		free(str);
		return EOK;
	case webview_get_clipboard:
		if (engine_clipboard != NULL)
			strbuf_add(out, engine_clipboard);
		return EOK;
	case webview_get_context:
		return inspect_context(view, x, y, out);
	case webview_get_value:
		if ((setup.flags & WEBVIEW_EVALUATE) == 0)
			return EPERM;
		if (text == NULL)
			return EINVAL;
		return inspect_value(view, text, out);
	case webview_get_network:
		trace_list_requests(&view->load, out);
		return EOK;
	case webview_get_performance:
		trace_list_work(&view->load, out);
		return EOK;
	default:
		return ENOTSUP;
	}
}

static void process(ipc_call_t *call)
{
	struct gui_window *view = NULL;
	struct rect r;
	unsigned id;
	errno_t rc;

	if (ipc_get_imethod(call) == WEBVIEW_SETUP) {
		async_answer_0(call, start(call));
		return;
	}
	if (!server.ready) {
		async_answer_0(call, EINVAL);
		return;
	}
	if (ipc_get_imethod(call) != WEBVIEW_CREATE)
		view = view_find(ipc_get_arg1(call));

	switch (ipc_get_imethod(call)) {
	case WEBVIEW_CREATE:
		rc = view_create(ipc_get_arg1(call), ipc_get_arg2(call), &id);
		async_answer_1(call, rc, id);
		return;
	case WEBVIEW_CLOSE:
		/* Zero ends the session */
		if (view != NULL)
			view_close(view);
		async_answer_0(call, EOK);
		if (ipc_get_arg1(call) == 0)
			engine_changed();
		return;
	case WEBVIEW_DRAW:
		rc = view != NULL ? view_draw(view, &r) : ENOENT;
		async_answer_4(call, rc, r.x0, r.y0, r.x1, r.y1);
		return;
	case WEBVIEW_ACTION:
		if (ipc_get_arg2(call) == webview_cancel_download)
			rc = download_cancel(ipc_get_arg3(call));
		else if (view == NULL)
			rc = ENOENT;
		else
			rc = view_action(view, ipc_get_arg2(call),
			    (int) ipc_get_arg3(call), (int) ipc_get_arg4(call),
			    ipc_get_arg5(call), server.input);
		async_answer_0(call, rc);
		return;
	case WEBVIEW_GET:
		strbuf_clear(&server.result);
		rc = get(view, ipc_get_arg2(call), (int) ipc_get_arg3(call),
		    (int) ipc_get_arg4(call), server.input);
		if (rc == EOK && server.result.failed)
			rc = ENOMEM;
		async_answer_1(call, rc, server.result.len);
		return;
	default:
		async_answer_0(call, ENOTSUP);
		return;
	}
}

static void client_connection(ipc_call_t *icall, void *arg)
{
	(void) arg;
	if (server.connected) {
		async_answer_0(icall, EBUSY);
		return;
	}
	server.connected = true;
	async_accept_0(icall);

	while (true) {
		ipc_call_t call;

		async_get_call(&call);
		if (!ipc_get_imethod(&call)) {
			async_answer_0(&call, EOK);
			break;
		}
		switch (ipc_get_imethod(&call)) {
		case WEBVIEW_INPUT:
			async_answer_0(&call, receive_input(&call));
			continue;
		case WEBVIEW_RESULT:
			async_answer_0(&call, send_result(&call));
			continue;
		case WEBVIEW_WAIT:
			if (server.waiting) {
				async_answer_0(&call, EBUSY);
				continue;
			}
			server.waiting = true;
			server.wait = call;
			server.seen = ipc_get_arg1(&call);
			answer_waiting();
			continue;
		}

		engine_lock();
		if (ipc_get_imethod(&call) == WEBVIEW_SHARE)
			async_answer_0(&call, share(&call));
		else
			process(&call);
		engine_unlock();
		free(server.input);
		server.input = NULL;
		server.input_size = 0;
	}
	if (server.ready)
		engine_stop();
	exit(0);
}

/** End if nobody has connected. */
static errno_t wait_fibril(void *arg)
{
	(void) arg;
	fibril_sleep(connect_time);
	if (!server.connected)
		exit(1);
	return EOK;
}

int main(int argc, char *argv[])
{
	char name[64];
	loc_srv_t *srv;
	service_id_t sid;
	fid_t fibril;
	errno_t rc;

	if (argc != 2) {
		printf("%s: This program is started by other ones to show web "
		    "pages.\n", NAME);
		return 1;
	}
	/* Pages can be deep and their scripts can ask for a layout */
	stack_size_set(fibril_stack);
	async_set_fallback_port_handler(client_connection, NULL);
	snprintf(name, sizeof(name), "%s%s", SERVICE_NAME_WEBVIEW, argv[1]);
	rc = loc_server_register(NAME, &srv);
	if (rc == EOK)
		rc = loc_service_register(srv, name, fallback_port_id, &sid);
	if (rc != EOK) {
		printf("%s: Failed registering service: %s\n", NAME,
		    str_error(rc));
		return 1;
	}
	fibril = fibril_create(wait_fibril, NULL);
	if (fibril != 0)
		fibril_add_ready(fibril);

	task_retval(0);
	async_manager();
	return 0;
}

/** @}
 */
