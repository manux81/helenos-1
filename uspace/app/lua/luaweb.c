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

/** @addtogroup lua
 * @{
 */
/**
 * @file Web pages for programs in Lua
 *
 * The module web.lua adds what is easier in Lua, see web.txt.
 */

#include <adt/list.h>
#include <errno.h>
#include <fibril.h>
#include <fibril_synch.h>
#include <lauxlib.h>
#include <macros.h>
#include <math.h>
#include <mem.h>
#include <stdlib.h>
#include <str.h>
#include <str_error.h>
#include <time.h>
#include <toaru/helenos.h>
#include <webview.h>
#include "core.h"
#include "luaweb.h"

#define SESSION "helenos.web.session"
#define VIEW "helenos.web.view"

/** Session that is closed after the last fibril which uses it */
typedef struct {
	webview_session_t *session;
	unsigned workers;
	bool closed;
} owner_t;

/** Session, views have it in their user value so that it lives longer */
typedef struct {
	webview_session_t *session;
	owner_t *owner;
	/** Last change that the program knows about */
	unsigned seen;
} session_t;

/** Action for the page that waits for its turn */
typedef struct {
	link_t link;
	webview_action_t action;
	int x;
	int y;
	unsigned flags;
	char *text;
} job_t;

/** Copy a text as it is, str_dup() replaces ends of lines and tabulators. */
static char *copy_text(const char *text)
{
	size_t size = str_size(text) + 1;
	char *copy = malloc(size);

	if (copy != NULL)
		memcpy(copy, text, size);
	return copy;
}

/** View whose engine is asked in a fibril, so that the window never waits */
typedef struct {
	owner_t *owner;
	webview_t *view;
	list_t jobs;
	fibril_mutex_t lock;
	fibril_condvar_t cv;
	/** The state and the picture should be read again */
	bool refresh;
	/** They were read and the program does not have them yet */
	bool news;
	char *state;
	int width;
	int height;
	uint32_t *pixels;
	int pixels_width;
	int pixels_height;
	bool new_pixels;
	/** Text which was asked for, one more than webview_what_t, or zero */
	int asked;
	/** Script for it or @c NULL */
	char *asked_text;
	/** The last answer that the program does not have yet and what it is */
	char *answer;
	int answer_what;
	/** The program does not need it, the fibril frees it */
	bool closed;
} worker_t;

typedef struct {
	webview_t *view;
	/** Set for views in windows */
	worker_t *worker;
} view_t;

static const char *const actions[] = {
	"navigate", "load", "reload", "stop", "back", "forward", "scroll",
	"scroll_to", "zoom", "mouse_down", "mouse_up", "mouse_move",
	"mouse_leave", "wheel", "press", "write", "paste", "find", "choose",
	"choose_file", "click", "fill", "export", "cancel_download", NULL
};

static const char *const texts[] = {
	"state", "session", "text", "tree", "elements", "dom", "source",
	"console", "selection", "clipboard", "context", "value",
	"network", "performance", NULL
};

static int push_error(lua_State *L, errno_t rc)
{
	const char *text;

	switch (rc) {
	case EHANGUP:
		text = "the web engine has stopped";
		break;
	case EPERM:
		text = "it is not allowed in this session";
		break;
	case ENOENT:
		text = "it was not found";
		break;
	case EINVAL:
		text = "it is not valid";
		break;
	default:
		text = str_error(rc);
		break;
	}
	luaL_pushfail(L);
	lua_pushstring(L, text);
	return 2;
}

static int push_result(lua_State *L, errno_t rc)
{
	if (rc != EOK)
		return push_error(L, rc);
	lua_pushboolean(L, true);
	return 1;
}

static session_t *get_session(lua_State *L)
{
	session_t *s = luaL_checkudata(L, 1, SESSION);

	luaL_argcheck(L, s->session != NULL, 1, "the session is closed");
	return s;
}

static view_t *get_view(lua_State *L)
{
	view_t *v = luaL_checkudata(L, 1, VIEW);

	luaL_argcheck(L, v->view != NULL, 1, "the view is closed");
	return v;
}

/** Called in a fibril of libwebview. */
static void changed(void *arg)
{
	(void) arg;
	toaru_wake();
}

static void close_owner(owner_t *owner)
{
	if (owner->closed && owner->workers == 0) {
		webview_session_close(owner->session);
		free(owner);
	}
}

static void free_worker(worker_t *w)
{
	while (!list_empty(&w->jobs)) {
		job_t *job = list_get_instance(list_first(&w->jobs), job_t,
		    link);

		list_remove(&job->link);
		free(job->text);
		free(job);
	}
	webview_destroy(w->view);
	free(w->state);
	free(w->asked_text);
	free(w->answer);
	free(w->pixels);
	w->owner->workers--;
	close_owner(w->owner);
	free(w);
}

/** Copy what has been drawn. */
static void take_pixels(worker_t *w)
{
	const uint32_t *pixels;
	webview_rect_t r;
	int width, height;

	if (webview_draw(w->view, &r) != EOK)
		return;
	pixels = webview_pixels(w->view, &width, &height);
	if (pixels == NULL)
		return;
	if (w->pixels == NULL || w->pixels_width != width ||
	    w->pixels_height != height) {
		uint32_t *copy = malloc((size_t) width * height *
		    sizeof(uint32_t));

		if (copy == NULL)
			return;
		free(w->pixels);
		w->pixels = copy;
		w->pixels_width = width;
		w->pixels_height = height;
		r = (webview_rect_t) { 0, 0, width, height };
	}
	if (r.x0 >= r.x1 || r.y0 >= r.y1)
		return;
	for (int y = max(r.y0, 0); y < min(r.y1, height); y++) {
		size_t start = (size_t) y * width + r.x0;

		memcpy(w->pixels + start, pixels + start,
		    (r.x1 - r.x0) * sizeof(uint32_t));
	}
	w->new_pixels = true;
}

/** Do everything with one view, one thing after another. */
static errno_t worker_fibril(void *arg)
{
	worker_t *w = arg;
	struct timespec start, end = { 0 };
	/** Time between pictures, so that many changes at once are one */
	usec_t rest = 0;

	fibril_mutex_lock(&w->lock);
	while (!w->closed) {
		if (!list_empty(&w->jobs)) {
			job_t *job = list_get_instance(list_first(&w->jobs),
			    job_t, link);

			list_remove(&job->link);
			fibril_mutex_unlock(&w->lock);
			(void) webview_do(w->view, job->action, job->x, job->y,
			    job->flags, job->text);
			free(job->text);
			free(job);
			fibril_mutex_lock(&w->lock);
			continue;
		}
		if (w->asked != 0) {
			int what = w->asked - 1;
			char *script = w->asked_text;
			char *text = NULL;

			w->asked = 0;
			w->asked_text = NULL;
			fibril_mutex_unlock(&w->lock);
			(void) webview_get(w->view, what, 0, 0, script, &text);
			free(script);
			fibril_mutex_lock(&w->lock);
			if (text != NULL) {
				free(w->answer);
				w->answer = text;
				w->answer_what = what;
			}
			continue;
		}
		if (w->refresh) {
			char *state = NULL;
			usec_t left;

			getuptime(&start);
			left = rest - NSEC2USEC(ts_sub_diff(&start, &end));
			if (left > 0) {
				(void) fibril_condvar_wait_timeout(&w->cv,
				    &w->lock, left);
				continue;
			}
			w->refresh = false;
			fibril_mutex_unlock(&w->lock);
			if (w->width > 0)
				(void) webview_resize(w->view, w->width,
				    w->height);
			(void) webview_get(w->view, webview_get_state, 0, 0,
			    NULL, &state);
			take_pixels(w);
			getuptime(&end);
			fibril_mutex_lock(&w->lock);
			if (state != NULL) {
				free(w->state);
				w->state = state;
			}
			w->news = true;
			toaru_wake();
			rest = max(NSEC2USEC(ts_sub_diff(&end, &start)),
			    30000);
			continue;
		}
		fibril_condvar_wait(&w->cv, &w->lock);
	}
	fibril_mutex_unlock(&w->lock);
	free_worker(w);
	return EOK;
}

/** open(options): session or nil and a message */
static int web_open(lua_State *L)
{
	static const struct {
		const char *name;
		webview_flags_t flag;
	} names[] = {
		{ "network", WEBVIEW_NETWORK },
		{ "files", WEBVIEW_FILES },
		{ "scripts", WEBVIEW_SCRIPTS },
		{ "evaluate", WEBVIEW_EVALUATE },
		{ "popups", WEBVIEW_POPUPS },
		{ "dark", WEBVIEW_DARK },
		{ "block_trackers", WEBVIEW_BLOCK_TRACKERS }
	};
	const char *profile, *downloads;
	unsigned flags = 0;
	session_t *s;
	errno_t rc;

	luaL_checktype(L, 1, LUA_TTABLE);
	for (size_t i = 0; i < ARRAY_SIZE(names); i++) {
		lua_getfield(L, 1, names[i].name);
		if (lua_toboolean(L, -1))
			flags |= names[i].flag;
		lua_pop(L, 1);
	}
	lua_getfield(L, 1, "profile");
	profile = lua_tostring(L, -1);
	lua_getfield(L, 1, "downloads");
	downloads = lua_tostring(L, -1);
	s = lua_newuserdatauv(L, sizeof(session_t), 0);
	memset(s, 0, sizeof(*s));
	luaL_setmetatable(L, SESSION);
	s->owner = calloc(1, sizeof(owner_t));
	if (s->owner == NULL)
		return push_error(L, ENOMEM);
	rc = webview_session_open(flags, profile, downloads, changed, NULL,
	    &s->session);
	s->owner->session = s->session;
	return rc == EOK ? 1 : push_error(L, rc);
}

/** close() */
static int session_close(lua_State *L)
{
	session_t *s = luaL_checkudata(L, 1, SESSION);

	if (s->owner != NULL) {
		s->owner->closed = true;
		close_owner(s->owner);
	}
	s->owner = NULL;
	s->session = NULL;
	return 0;
}

/** poll(): true if something has changed since the last call */
static int session_poll(lua_State *L)
{
	session_t *s = get_session(L);
	unsigned changes = webview_session_changes(s->session);

	lua_pushboolean(L, changes != s->seen);
	s->seen = changes;
	return 1;
}

/** failed(): the process of the engine has ended */
static int session_failed(lua_State *L)
{
	lua_pushboolean(L, webview_session_failed(get_session(L)->session));
	return 1;
}

/** state(): JSON */
static int session_state(lua_State *L)
{
	char *text;
	errno_t rc = webview_session_state(get_session(L)->session, &text);

	if (rc != EOK)
		return push_error(L, rc);
	lua_pushstring(L, text);
	free(text);
	return 1;
}

static view_t *new_view(lua_State *L)
{
	view_t *v = lua_newuserdatauv(L, sizeof(view_t), 2);

	v->view = NULL;
	v->worker = NULL;
	luaL_setmetatable(L, VIEW);
	lua_pushvalue(L, 1);
	lua_setiuservalue(L, -2, 1);
	return v;
}

/** create(width, height): view */
static int session_create(lua_State *L)
{
	session_t *s = get_session(L);
	int width = luaL_checkinteger(L, 2);
	int height = luaL_checkinteger(L, 3);
	view_t *v = new_view(L);
	errno_t rc = webview_create(s->session, width, height, &v->view);

	return rc == EOK ? 1 : push_error(L, rc);
}

/** adopt(id): view opened by a page */
static int session_adopt(lua_State *L)
{
	session_t *s = get_session(L);
	unsigned id = luaL_checkinteger(L, 2);
	view_t *v = new_view(L);
	errno_t rc = webview_adopt(s->session, id, &v->view);

	return rc == EOK ? 1 : push_error(L, rc);
}

/** close() */
static int view_close(lua_State *L)
{
	view_t *v = luaL_checkudata(L, 1, VIEW);

	/* The garbage collector can take the session first */
	if (v->view != NULL && lua_getiuservalue(L, 1, 1) == LUA_TUSERDATA) {
		session_t *s = lua_touserdata(L, -1);

		if (v->worker != NULL) {
			fibril_mutex_lock(&v->worker->lock);
			v->worker->closed = true;
			fibril_condvar_broadcast(&v->worker->cv);
			fibril_mutex_unlock(&v->worker->lock);
		} else if (s->session != NULL) {
			webview_destroy(v->view);
		}
	}
	v->worker = NULL;
	v->view = NULL;
	return 0;
}

static int view_id(lua_State *L)
{
	lua_pushinteger(L, webview_id(get_view(L)->view));
	return 1;
}

/** resize(width, height) */
static int view_resize(lua_State *L)
{
	view_t *v = get_view(L);

	return push_result(L, webview_resize(v->view, luaL_checkinteger(L, 2),
	    luaL_checkinteger(L, 3)));
}

/** Push picture with pixels, the same one is used until the size changes. */
static int push_picture(lua_State *L, const uint32_t *pixels, int width,
    int height, const webview_rect_t *r)
{
	core_image_t *image = NULL;
	webview_rect_t all = { 0, 0, width, height };

	if (lua_getiuservalue(L, 1, 2) == LUA_TUSERDATA)
		image = lua_touserdata(L, -1);
	if (image == NULL || image->sprite.width != width ||
	    image->sprite.height != height) {
		image = lua_newuserdatauv(L, sizeof(core_image_t), 0);
		memset(image, 0, sizeof(*image));
		luaL_setmetatable(L, CORE_IMAGE);
		image->sprite.bitmap = malloc((size_t) width * height *
		    sizeof(uint32_t));
		if (image->sprite.bitmap == NULL)
			return push_error(L, ENOMEM);
		image->sprite.width = width;
		image->sprite.height = height;
		image->sprite.alpha = ALPHA_OPAQUE;
		lua_pushvalue(L, -1);
		lua_setiuservalue(L, 1, 2);
		r = &all;
	}
	for (int y = max(r->y0, 0); y < min(r->y1, height); y++) {
		size_t start = (size_t) y * width + r->x0;

		memcpy(image->sprite.bitmap + start, pixels + start,
		    (r->x1 - r->x0) * sizeof(uint32_t));
	}
	/* It is another picture for those who compare them */
	if (r->x0 < r->x1 && r->y0 < r->y1)
		image->number = 0;
	return 1;
}

/** draw(): picture of the page, it waits for the engine */
static int view_draw(lua_State *L)
{
	view_t *v = get_view(L);
	const uint32_t *pixels;
	webview_rect_t r;
	int width, height;
	errno_t rc = webview_draw(v->view, &r);

	if (rc != EOK)
		return push_error(L, rc);
	pixels = webview_pixels(v->view, &width, &height);
	if (pixels == NULL)
		return push_error(L, ENOENT);
	return push_picture(L, pixels, width, height, &r);
}

/** start(): use the view without waiting from now on */
static int view_start(lua_State *L)
{
	view_t *v = get_view(L);
	worker_t *w;
	fid_t fibril;

	if (v->worker != NULL)
		return push_result(L, EOK);
	w = calloc(1, sizeof(worker_t));
	if (w == NULL)
		return push_error(L, ENOMEM);
	lua_getiuservalue(L, 1, 1);
	w->owner = ((session_t *) lua_touserdata(L, -1))->owner;
	if (w->owner == NULL) {
		free(w);
		return push_error(L, EHANGUP);
	}
	w->view = v->view;
	list_initialize(&w->jobs);
	fibril_mutex_initialize(&w->lock);
	fibril_condvar_initialize(&w->cv);
	fibril = fibril_create(worker_fibril, w);
	if (fibril == 0) {
		free(w);
		return push_error(L, ENOMEM);
	}
	w->owner->workers++;
	v->worker = w;
	fibril_add_ready(fibril);
	return push_result(L, EOK);
}

/** post(name, x, y, flags, text): action that is done later */
static int view_post(lua_State *L)
{
	view_t *v = get_view(L);
	int action = luaL_checkoption(L, 2, NULL, actions);
	int x = luaL_optinteger(L, 3, 0);
	int y = luaL_optinteger(L, 4, 0);
	unsigned flags = luaL_optinteger(L, 5, 0);
	const char *text = luaL_optstring(L, 6, NULL);
	worker_t *w = v->worker;
	job_t *job = NULL;

	luaL_argcheck(L, w != NULL, 1, "start() was not called");
	fibril_mutex_lock(&w->lock);
	/* Only the last position of the mouse and of a page is interesting */
	if (!list_empty(&w->jobs) && (action == webview_mouse_move ||
	    action == webview_scroll_to)) {
		job = list_get_instance(list_last(&w->jobs), job_t, link);
		if (job->action != (webview_action_t) action)
			job = NULL;
	}
	if (job == NULL) {
		job = calloc(1, sizeof(job_t));
		if (job == NULL) {
			fibril_mutex_unlock(&w->lock);
			return push_error(L, ENOMEM);
		}
		job->action = action;
		list_append(&job->link, &w->jobs);
	}
	job->x = x;
	job->y = y;
	job->flags = flags;
	if (text != NULL)
		job->text = copy_text(text);
	fibril_condvar_broadcast(&w->cv);
	fibril_mutex_unlock(&w->lock);
	return push_result(L, EOK);
}

/** refresh(width, height): read the state and the picture later */
static int view_refresh(lua_State *L)
{
	worker_t *w = get_view(L)->worker;

	luaL_argcheck(L, w != NULL, 1, "start() was not called");
	fibril_mutex_lock(&w->lock);
	w->width = luaL_optinteger(L, 2, w->width);
	w->height = luaL_optinteger(L, 3, w->height);
	w->refresh = true;
	fibril_condvar_broadcast(&w->cv);
	fibril_mutex_unlock(&w->lock);
	return 0;
}

/** ask(name, script): read a text later, answer() returns it */
static int view_ask(lua_State *L)
{
	worker_t *w = get_view(L)->worker;
	int what = luaL_checkoption(L, 2, NULL, texts);
	const char *script = luaL_optstring(L, 3, NULL);

	luaL_argcheck(L, w != NULL, 1, "start() was not called");
	fibril_mutex_lock(&w->lock);
	w->asked = what + 1;
	free(w->asked_text);
	w->asked_text = script != NULL ? copy_text(script) : NULL;
	fibril_condvar_broadcast(&w->cv);
	fibril_mutex_unlock(&w->lock);
	return 0;
}

/** answer(): name and the text which was asked for, or nil */
static int view_answer(lua_State *L)
{
	worker_t *w = get_view(L)->worker;

	if (w == NULL || w->answer == NULL)
		return 0;
	lua_pushstring(L, texts[w->answer_what]);
	lua_pushstring(L, w->answer);
	free(w->answer);
	w->answer = NULL;
	return 2;
}

/** news(): state in JSON if there is a new one, or nil */
static int view_news(lua_State *L)
{
	worker_t *w = get_view(L)->worker;

	if (w == NULL || !w->news || w->state == NULL)
		return 0;
	w->news = false;
	lua_pushstring(L, w->state);
	return 1;
}

/** picture(): the last picture that was read, or nil */
static int view_picture(lua_State *L)
{
	worker_t *w = get_view(L)->worker;
	webview_rect_t r = { 0, 0, 0, 0 };

	if (w == NULL || w->pixels == NULL)
		return 0;
	if (w->new_pixels) {
		r.x1 = w->pixels_width;
		r.y1 = w->pixels_height;
		w->new_pixels = false;
	}
	return push_picture(L, w->pixels, w->pixels_width, w->pixels_height,
	    &r);
}

/** action(name, x, y, flags, text) */
static int view_action(lua_State *L)
{
	view_t *v = get_view(L);
	int action = luaL_checkoption(L, 2, NULL, actions);

	return push_result(L, webview_do(v->view, action,
	    luaL_optinteger(L, 3, 0), luaL_optinteger(L, 4, 0),
	    luaL_optinteger(L, 5, 0), luaL_optstring(L, 6, NULL)));
}

/** get(name, x, y, text) */
static int view_get(lua_State *L)
{
	view_t *v = get_view(L);
	int what = luaL_checkoption(L, 2, NULL, texts);
	char *text;
	errno_t rc = webview_get(v->view, what, luaL_optinteger(L, 3, 0),
	    luaL_optinteger(L, 4, 0), luaL_optstring(L, 5, NULL), &text);

	if (rc != EOK)
		return push_error(L, rc);
	lua_pushstring(L, text);
	free(text);
	return 1;
}

/** sleep(seconds): only for programs without windows */
static int web_sleep(lua_State *L)
{
	double seconds = luaL_checknumber(L, 1);

	fibril_usleep(fmax(fmin(seconds, 10), 0) * 1000000);
	return 0;
}

static const luaL_Reg session_methods[] = {
	{ "close", session_close },
	{ "poll", session_poll },
	{ "failed", session_failed },
	{ "state", session_state },
	{ "create", session_create },
	{ "adopt", session_adopt },
	{ "__gc", session_close },
	{ NULL, NULL }
};

static const luaL_Reg view_methods[] = {
	{ "close", view_close },
	{ "id", view_id },
	{ "resize", view_resize },
	{ "draw", view_draw },
	{ "start", view_start },
	{ "post", view_post },
	{ "refresh", view_refresh },
	{ "ask", view_ask },
	{ "answer", view_answer },
	{ "news", view_news },
	{ "picture", view_picture },
	{ "action", view_action },
	{ "get", view_get },
	{ "__gc", view_close },
	{ NULL, NULL }
};

static const luaL_Reg functions[] = {
	{ "open", web_open },
	{ "sleep", web_sleep },
	{ NULL, NULL }
};

/** Create module helenos.web. */
int web_module_open(lua_State *L)
{
	luaL_newmetatable(L, SESSION);
	luaL_setfuncs(L, session_methods, 0);
	lua_pushvalue(L, -1);
	lua_setfield(L, -2, "__index");
	luaL_newmetatable(L, VIEW);
	luaL_setfuncs(L, view_methods, 0);
	lua_pushvalue(L, -1);
	lua_setfield(L, -2, "__index");
	luaL_newlib(L, functions);
	return 1;
}

/** @}
 */
