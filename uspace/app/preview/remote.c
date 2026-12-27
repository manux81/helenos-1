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

/** @addtogroup preview
 * @{
 */
/**
 * @file Control by other programs
 *
 * There is only one application. It registers a service that is used by the
 * command line, the file manager, scripts and agents.
 */

#include <async.h>
#include <errno.h>
#include <fibril.h>
#include <ipc/preview.h>
#include <loc.h>
#include <macros.h>
#include <mem.h>
#include <stdio.h>
#include <stdlib.h>
#include <str.h>
#include <wndmgt.h>
#include "preview.h"

enum {
	/** Time for searching or opening in tenths of a second */
	max_wait = 600
};

static app_t *remote_app;

/** Wait until the current document is open.
 *
 * It is called with the lock held.
 *
 * @return Document or @c NULL if there is not any
 */
static document_t *wait_document(app_t *app)
{
	for (int i = 0; i < max_wait; i++) {
		if (app->current == NULL || app->current->state !=
		    doc_loading)
			break;
		ui_unlock(app->ui);
		fibril_usleep(100000);
		ui_lock(app->ui);
	}
	return app->current;
}

/** Bring the window to the front.
 *
 * It is found by its caption as other programs do it. The lock is not held.
 */
static void raise_window(void)
{
	const char *end = " - " NAME;
	wndmgt_window_info_t *info;
	wndmgt_window_list_t *list;
	wndmgt_t *wndmgt;
	bool found = false;

	if (wndmgt_open(NULL, NULL, NULL, &wndmgt) != EOK)
		return;
	if (wndmgt_get_window_list(wndmgt, &list) != EOK) {
		wndmgt_close(wndmgt);
		return;
	}
	for (size_t i = 0; i < list->nwindows && !found; i++) {
		const char *dash;

		if (wndmgt_get_window_info(wndmgt, list->windows[i], &info) !=
		    EOK)
			continue;
		dash = str_rchr(info->caption, '-');
		found = str_cmp(info->caption, NAME) == 0 || (dash != NULL &&
		    dash > info->caption && str_cmp(dash - 1, end) == 0);
		if (found && info->nfocus == 0)
			(void) wndmgt_activate_window(wndmgt, 0,
			    list->windows[i]);
		wndmgt_free_window_info(info);
	}
	wndmgt_free_window_list(list);
	wndmgt_close(wndmgt);
}

static errno_t remote_open(app_t *app, const char *data, size_t size,
    size_t page)
{
	size_t pos = 0;
	document_t *first = NULL;

	while (pos < size && data[pos] != '\0') {
		command_open(app, data + pos, pos == 0 ? page : SIZE_MAX);
		if (first == NULL)
			first = app->current;
		pos += str_size(data + pos) + 1;
	}
	if (first == NULL)
		return EOK;
	if (app->current != first) {
		app->current = first;
		window_caption(app);
		window_paint(app);
		document_wake(first);
	}
	first = wait_document(app);
	return first == NULL ? ENOENT : first->state == doc_failed ?
	    first->error : EOK;
}

static errno_t remote_find(app_t *app, const char *text, bool next,
    size_t *page)
{
	document_t *document = wait_document(app);

	if (document == NULL || document->state != doc_ready)
		return EINVAL;
	if (app->search != NULL)
		(void) ui_entry_set_text(app->search, text);
	if (!next)
		search_clear(document);
	search_start(document, text, 1);
	for (int i = 0; i < max_wait && document == app->current &&
	    document->find_dir != 0; i++) {
		ui_unlock(app->ui);
		fibril_usleep(100000);
		ui_lock(app->ui);
	}
	if (document != app->current || !document->find_shown)
		return ENOENT;
	*page = document->find_page;
	return EOK;
}

/** Describe open documents. */
static size_t get_state(app_t *app, char *text, size_t size)
{
	size_t pos = 0;

	text[0] = '\0';
	list_foreach(app->documents, link, document_t, document) {
		bool ready = document->state == doc_ready;
		int n = snprintf(text + pos, size - pos,
		    "%s\t%s\t%zu\t%zu\t%s\n", document == app->current ? "*" :
		    "", document->path, ready ? document->page + 1 : 0,
		    ready ? document->model->npages : 0, !ready ?
		    document->state == doc_failed ? "failed" : "loading" :
		    document->kind == preview_kind_pdf ? "pdf" : "picture");

		if (n < 0 || (size_t) n >= size - pos)
			break;
		pos += n;
	}
	return pos;
}

/** Process request with data. */
static errno_t request_data(ipc_call_t *call, size_t *result)
{
	app_t *app = remote_app;
	size_t size;
	char *data;
	errno_t rc;

	rc = async_data_write_accept((void **) &data, false, 1,
	    DATA_XFER_LIMIT, 0, &size);
	if (rc != EOK)
		return rc;
	/* All strings have to end */
	if (data[size - 1] != '\0') {
		free(data);
		return EINVAL;
	}
	if (ipc_get_imethod(call) == PREVIEW_OPEN)
		raise_window();
	ui_lock(app->ui);
	if (ipc_get_imethod(call) == PREVIEW_OPEN)
		rc = remote_open(app, data, size, ipc_get_arg1(call));
	else
		rc = remote_find(app, data, ipc_get_arg1(call) != 0, result);
	ui_unlock(app->ui);
	free(data);
	return rc;
}

static errno_t send_state(void)
{
	app_t *app = remote_app;
	char *text = malloc(DATA_XFER_LIMIT);
	ipc_call_t call;
	size_t size, length;
	errno_t rc;

	if (!async_data_read_receive(&call, &size)) {
		async_answer_0(&call, EINVAL);
		free(text);
		return EINVAL;
	}
	if (text == NULL) {
		async_answer_0(&call, ENOMEM);
		return ENOMEM;
	}
	ui_lock(app->ui);
	length = get_state(app, text, DATA_XFER_LIMIT);
	ui_unlock(app->ui);
	rc = async_data_read_finalize(&call, text, min(size, length + 1));
	free(text);
	return rc;
}

static errno_t remote_go(size_t page)
{
	app_t *app = remote_app;
	document_t *document;
	errno_t rc = EOK;

	ui_lock(app->ui);
	document = wait_document(app);
	if (document == NULL || document->state != doc_ready)
		rc = EINVAL;
	else if (page >= document->model->npages)
		rc = ENOENT;
	else
		view_go(app, page);
	ui_unlock(app->ui);
	return rc;
}

static errno_t remote_print(void)
{
	app_t *app = remote_app;
	document_t *document;
	errno_t rc = EOK;

	ui_lock(app->ui);
	document = wait_document(app);
	if (document == NULL || document->state != doc_ready)
		rc = EINVAL;
	else if (app->ask != ask_none || app->print != NULL)
		rc = EBUSY;
	else
		command(app, cmd_print);
	ui_unlock(app->ui);
	return rc;
}

static void client_connection(ipc_call_t *icall, void *arg)
{
	async_accept_0(icall);
	while (true) {
		size_t result = 0;
		ipc_call_t call;
		errno_t rc;

		async_get_call(&call);
		if (!ipc_get_imethod(&call)) {
			async_answer_0(&call, EOK);
			return;
		}
		switch (ipc_get_imethod(&call)) {
		case PREVIEW_OPEN:
		case PREVIEW_FIND:
			rc = request_data(&call, &result);
			async_answer_1(&call, rc, result);
			break;
		case PREVIEW_GO:
			async_answer_0(&call, remote_go(ipc_get_arg1(&call)));
			break;
		case PREVIEW_PRINT:
			async_answer_0(&call, remote_print());
			break;
		case PREVIEW_STATE:
			async_answer_0(&call, send_state());
			break;
		default:
			async_answer_0(&call, ENOTSUP);
		}
	}
}

/** Register the service.
 *
 * @return EOK on success, EEXIST if the application is already running
 */
errno_t remote_start(app_t *app)
{
	loc_srv_t *srv;
	service_id_t sid;
	port_id_t port;
	errno_t rc;

	remote_app = app;
	rc = async_create_port(INTERFACE_PREVIEW, client_connection, NULL,
	    &port);
	if (rc == EOK)
		rc = loc_server_register("preview-window", &srv);
	if (rc == EOK)
		rc = loc_service_register(srv, SERVICE_NAME_PREVIEW, port,
		    &sid);
	return rc;
}

/** @}
 */
