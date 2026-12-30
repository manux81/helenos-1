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

/** @addtogroup libwebview
 * @{
 */
/**
 * @file Client of the web engine
 */

#include <as.h>
#include <async.h>
#include <errno.h>
#include <fibril.h>
#include <fibril_synch.h>
#include <inttypes.h>
#include <ipc/webview.h>
#include <loc.h>
#include <macros.h>
#include <mem.h>
#include <stdio.h>
#include <stdlib.h>
#include <str.h>
#include <task.h>
#include <webview.h>

#define SERVER "/srv/websrv"

struct webview_session {
	async_sess_t *sess;
	/** Only one request at a time */
	fibril_mutex_t lock;
	webview_changed_t changed;
	void *arg;
	unsigned changes;
	/** The process has ended */
	bool failed;
	/** The session is closed and also the fibril */
	bool closed;
	bool waiting;
};

struct webview {
	webview_session_t *session;
	unsigned id;
	uint32_t *pixels;
	int width;
	int height;
};

/** Send input of the next request. */
static errno_t put_input(async_exch_t *exch, const void *data, size_t size)
{
	size_t pos = 0;

	do {
		size_t part = min(size - pos, (size_t) DATA_XFER_LIMIT);
		ipc_call_t answer;
		aid_t req;
		errno_t rc, rc2;

		req = async_send_2(exch, WEBVIEW_INPUT, pos, size, &answer);
		rc = async_data_write_start(exch, (const char *) data + pos,
		    part);
		async_wait_for(req, &rc2);
		if (rc != EOK || rc2 != EOK)
			return rc2 != EOK ? rc2 : rc;
		pos += part;
	} while (pos < size);
	return EOK;
}

/** Read result of the last request.
 *
 * @return Text or @c NULL
 */
static char *get_result(async_exch_t *exch, size_t size)
{
	char *data = malloc(size + 1);
	size_t pos = 0;

	if (data == NULL)
		return NULL;
	data[size] = '\0';
	while (pos < size) {
		size_t part = min(size - pos, (size_t) DATA_XFER_LIMIT);
		ipc_call_t answer;
		aid_t req;
		errno_t rc, rc2;

		req = async_send_1(exch, WEBVIEW_RESULT, pos, &answer);
		rc = async_data_read_start(exch, data + pos, part);
		async_wait_for(req, &rc2);
		if (rc != EOK || rc2 != EOK) {
			free(data);
			return NULL;
		}
		pos += part;
	}
	return data;
}

/** Make a request.
 *
 * @param args Five arguments
 * @param input Input or @c NULL
 * @param values Place for four values from the answer or @c NULL
 * @param result Place to store the text of the answer or @c NULL, its size
 *               is the first value
 */
static errno_t request(webview_session_t *session, webview_request_t method,
    const sysarg_t *args, const void *input, size_t size, sysarg_t *values,
    char **result)
{
	sysarg_t v[4] = { 0 };
	async_exch_t *exch;
	errno_t rc = EOK;

	if (session->failed)
		return EHANGUP;
	fibril_mutex_lock(&session->lock);
	exch = async_exchange_begin(session->sess);
	if (exch == NULL) {
		fibril_mutex_unlock(&session->lock);
		return ENOMEM;
	}
	if (input != NULL && size > 0)
		rc = put_input(exch, input, size);
	if (rc == EOK) {
		ipc_call_t answer;
		aid_t req = async_send_5(exch, method, args[0], args[1],
		    args[2], args[3], args[4], &answer);

		async_wait_for(req, &rc);
		v[0] = ipc_get_arg1(&answer);
		v[1] = ipc_get_arg2(&answer);
		v[2] = ipc_get_arg3(&answer);
		v[3] = ipc_get_arg4(&answer);
	}
	if (rc == EOK && result != NULL) {
		*result = get_result(exch, v[0]);
		if (*result == NULL)
			rc = ENOMEM;
	}
	async_exchange_end(exch);
	fibril_mutex_unlock(&session->lock);
	if (rc == EHANGUP)
		session->failed = true;
	if (values != NULL)
		memcpy(values, v, sizeof(v));
	return rc;
}

/** Start process of the engine and connect to it. */
static errno_t start_server(webview_session_t *session)
{
	static unsigned count = 0;
	char name[64];
	const char *id = name + str_size(SERVICE_NAME_WEBVIEW);
	service_id_t sid;
	task_id_t task;
	task_wait_t wait;
	task_exit_t texit;
	int retval;
	errno_t rc;

	snprintf(name, sizeof(name), "%s%" PRIu64 "-%u", SERVICE_NAME_WEBVIEW,
	    task_get_id(), ++count);
	rc = task_spawnl(&task, &wait, SERVER, SERVER, id, NULL);
	if (rc != EOK)
		return rc;
	/* It ends or tells that it is ready */
	rc = task_wait(&wait, &texit, &retval);
	if (rc != EOK)
		return rc;
	if (texit != TASK_EXIT_NORMAL || retval != 0)
		return EIO;
	rc = loc_service_get_id(name, &sid, 0);
	if (rc != EOK)
		return rc;
	session->sess = loc_service_connect(sid, INTERFACE_WEBVIEW, 0);
	return session->sess != NULL ? EOK : EIO;
}

/** Wait for changes until the session ends. */
static errno_t wait_fibril(void *arg)
{
	webview_session_t *session = arg;

	while (!session->closed) {
		async_exch_t *exch = async_exchange_begin(session->sess);
		ipc_call_t answer;
		aid_t req;
		errno_t rc;

		if (exch == NULL)
			break;
		req = async_send_1(exch, WEBVIEW_WAIT, session->changes,
		    &answer);
		async_exchange_end(exch);
		async_wait_for(req, &rc);
		if (session->closed)
			break;
		if (rc != EOK) {
			session->failed = true;
			session->changes++;
			session->changed(session->arg);
			break;
		}
		session->changes = ipc_get_arg1(&answer);
		session->changed(session->arg);
	}
	session->waiting = false;
	if (session->closed) {
		/* The last request is still using the session */
		fibril_mutex_lock(&session->lock);
		fibril_mutex_unlock(&session->lock);
		async_hangup(session->sess);
		free(session);
	}
	return EOK;
}

/** Start the engine.
 *
 * @param flags What pages can do, see webview_flags_t
 * @param profile Directory for cookies or @c NULL to forget them at the end
 * @param downloads Directory for downloads or @c NULL to refuse them
 * @param changed Called from another fibril after changes or @c NULL
 * @param arg Argument for it
 * @param rsession Place to store the session
 */
errno_t webview_session_open(unsigned flags, const char *profile,
    const char *downloads, webview_changed_t changed, void *arg,
    webview_session_t **rsession)
{
	sysarg_t args[5] = { flags };
	webview_session_t *session;
	size_t psize, dsize;
	char *input;
	errno_t rc;

	if (profile == NULL)
		profile = "";
	if (downloads == NULL)
		downloads = "";
	psize = str_size(profile) + 1;
	dsize = str_size(downloads) + 1;
	session = calloc(1, sizeof(webview_session_t));
	input = malloc(psize + dsize);
	if (session == NULL || input == NULL) {
		free(session);
		free(input);
		return ENOMEM;
	}
	memcpy(input, profile, psize);
	memcpy(input + psize, downloads, dsize);
	fibril_mutex_initialize(&session->lock);
	session->changed = changed;
	session->arg = arg;

	rc = start_server(session);
	if (rc == EOK)
		rc = request(session, WEBVIEW_SETUP, args, input,
		    psize + dsize, NULL, NULL);
	free(input);
	if (rc == EOK && changed != NULL) {
		fid_t fibril = fibril_create(wait_fibril, session);

		if (fibril != 0) {
			session->waiting = true;
			fibril_add_ready(fibril);
		} else {
			rc = ENOMEM;
		}
	}
	if (rc != EOK) {
		webview_session_close(session);
		return rc;
	}
	*rsession = session;
	return EOK;
}

/** End the engine. All views have to be destroyed before.
 *
 * @param session Session or @c NULL
 */
void webview_session_close(webview_session_t *session)
{
	if (session == NULL)
		return;
	session->closed = true;
	if (session->sess != NULL && session->waiting && !session->failed) {
		sysarg_t args[5] = { 0 };

		/* The engine answers what waits and then the fibril frees
		 * the session
		 */
		(void) request(session, WEBVIEW_CLOSE, args, NULL, 0, NULL,
		    NULL);
		return;
	}
	if (session->waiting)
		return;
	if (session->sess != NULL)
		async_hangup(session->sess);
	free(session);
}

/** Determine whether the process of the engine has ended. */
bool webview_session_failed(const webview_session_t *session)
{
	return session->failed;
}

/** Get number that is different after each change. */
unsigned webview_session_changes(const webview_session_t *session)
{
	return session->changes;
}

/** Get views and downloads in JSON, the caller frees the text. */
errno_t webview_session_state(webview_session_t *session, char **text)
{
	const sysarg_t args[5] = { 0, webview_get_session };

	return request(session, WEBVIEW_GET, args, NULL, 0, NULL, text);
}

/** Create view.
 *
 * @param width Width in pixels
 * @param height Height in pixels
 */
errno_t webview_create(webview_session_t *session, int width, int height,
    webview_t **rview)
{
	const sysarg_t args[5] = { width, height };
	sysarg_t values[4];
	webview_t *view;
	errno_t rc;

	rc = request(session, WEBVIEW_CREATE, args, NULL, 0, values, NULL);
	if (rc != EOK)
		return rc;
	rc = webview_adopt(session, values[0], &view);
	if (rc != EOK)
		return rc;
	rc = webview_resize(view, width, height);
	if (rc != EOK) {
		webview_destroy(view);
		return rc;
	}
	*rview = view;
	return EOK;
}

/** Take a view that was opened by a page. It has no pixels until
 * webview_resize().
 *
 * @param id Number from webview_session_state()
 */
errno_t webview_adopt(webview_session_t *session, unsigned id,
    webview_t **rview)
{
	webview_t *view = calloc(1, sizeof(webview_t));

	if (view == NULL)
		return ENOMEM;
	view->session = session;
	view->id = id;
	*rview = view;
	return EOK;
}

/** Close view.
 *
 * @param view View or @c NULL
 */
void webview_destroy(webview_t *view)
{
	if (view == NULL)
		return;
	if (!view->session->failed) {
		const sysarg_t args[5] = { view->id };

		(void) request(view->session, WEBVIEW_CLOSE, args, NULL, 0,
		    NULL, NULL);
	}
	if (view->pixels != NULL)
		as_area_destroy(view->pixels);
	free(view);
}

unsigned webview_id(const webview_t *view)
{
	return view->id;
}

/** Change size of a view, its pixels are at another address then. */
errno_t webview_resize(webview_t *view, int width, int height)
{
	webview_session_t *session = view->session;
	async_exch_t *exch;
	ipc_call_t answer;
	void *area;
	aid_t req;
	errno_t rc, rc2;

	if (width < 1 || height < 1 || width > webview_max_side ||
	    height > webview_max_side)
		return EINVAL;
	if (view->pixels != NULL && view->width == width &&
	    view->height == height)
		return EOK;
	if (session->failed)
		return EHANGUP;
	area = as_area_create(AS_AREA_ANY, (size_t) width * height *
	    sizeof(uint32_t), AS_AREA_READ | AS_AREA_WRITE | AS_AREA_CACHEABLE,
	    AS_AREA_UNPAGED);
	if (area == AS_MAP_FAILED)
		return ENOMEM;
	fibril_mutex_lock(&session->lock);
	exch = async_exchange_begin(session->sess);
	req = async_send_3(exch, WEBVIEW_SHARE, view->id, width, height,
	    &answer);
	rc = async_share_out_start(exch, area, AS_AREA_READ | AS_AREA_WRITE);
	async_wait_for(req, &rc2);
	async_exchange_end(exch);
	fibril_mutex_unlock(&session->lock);
	if (rc != EOK || rc2 != EOK) {
		as_area_destroy(area);
		return rc2 != EOK ? rc2 : rc;
	}
	if (view->pixels != NULL)
		as_area_destroy(view->pixels);
	view->pixels = area;
	view->width = width;
	view->height = height;
	return EOK;
}

/** Get pixels 0xffRRGGBB, rows follow each other.
 *
 * The engine writes there only during webview_draw().
 */
const uint32_t *webview_pixels(const webview_t *view, int *width, int *height)
{
	*width = view->width;
	*height = view->height;
	return view->pixels;
}

/** Draw what has changed.
 *
 * @param rect Place to store what was drawn, it can be empty
 */
errno_t webview_draw(webview_t *view, webview_rect_t *rect)
{
	const sysarg_t args[5] = { view->id };
	sysarg_t values[4];
	errno_t rc;

	rc = request(view->session, WEBVIEW_DRAW, args, NULL, 0, values, NULL);
	if (rc != EOK)
		return rc;
	*rect = (webview_rect_t) {
		values[0], values[1], values[2], values[3]
	};
	return EOK;
}

/** Do something with the page, see webview_action_t.
 *
 * @param flags Flags of the action
 * @param text Text or @c NULL
 */
errno_t webview_do(webview_t *view, webview_action_t action, int x, int y,
    unsigned flags, const char *text)
{
	const sysarg_t args[5] = {
		view->id, action, (sysarg_t) x, (sysarg_t) y, flags
	};

	return request(view->session, WEBVIEW_ACTION, args, text, text != NULL ?
	    str_size(text) : 0, NULL, NULL);
}

/** Read something from the page, see webview_what_t.
 *
 * @param text Text or @c NULL
 * @param result Place to store the answer, the caller frees it
 */
errno_t webview_get(webview_t *view, webview_what_t what, int x, int y,
    const char *text, char **result)
{
	const sysarg_t args[5] = {
		view->id, what, (sysarg_t) x, (sysarg_t) y
	};

	return request(view->session, WEBVIEW_GET, args, text, text != NULL ?
	    str_size(text) : 0, NULL, result);
}

/** @}
 */
