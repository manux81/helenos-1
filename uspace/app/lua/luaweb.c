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

#include <errno.h>
#include <fibril.h>
#include <lauxlib.h>
#include <macros.h>
#include <math.h>
#include <mem.h>
#include <stdlib.h>
#include <str.h>
#include <str_error.h>
#include <toaru/helenos.h>
#include <webview.h>
#include "core.h"
#include "luaweb.h"

#define SESSION "helenos.web.session"
#define VIEW "helenos.web.view"

/** Session, views have it in their user value so that it lives longer */
typedef struct {
	webview_session_t *session;
	/** Last change that the program knows about */
	unsigned seen;
} session_t;

typedef struct {
	webview_t *view;
} view_t;

static const char *const actions[] = {
	"navigate", "load", "reload", "stop", "back", "forward", "scroll",
	"scroll_to", "zoom", "mouse_down", "mouse_up", "mouse_move",
	"mouse_leave", "wheel", "press", "write", "paste", "find", "choose",
	"choose_file", "click", "fill", "export", "cancel_download", NULL
};

static const char *const texts[] = {
	"state", "session", "text", "tree", "elements", "dom", "source",
	"console", "selection", "clipboard", "context", "value", NULL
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
		{ "dark", WEBVIEW_DARK }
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
	rc = webview_session_open(flags, profile, downloads, changed, NULL,
	    &s->session);
	return rc == EOK ? 1 : push_error(L, rc);
}

/** close() */
static int session_close(lua_State *L)
{
	session_t *s = luaL_checkudata(L, 1, SESSION);

	webview_session_close(s->session);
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

		if (s->session != NULL)
			webview_destroy(v->view);
	}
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

/** draw(): picture of the page, the same one is returned until the size
 * changes
 */
static int view_draw(lua_State *L)
{
	view_t *v = get_view(L);
	const uint32_t *pixels;
	core_image_t *image = NULL;
	webview_rect_t r;
	int width, height;
	errno_t rc = webview_draw(v->view, &r);

	if (rc != EOK)
		return push_error(L, rc);
	pixels = webview_pixels(v->view, &width, &height);
	if (pixels == NULL)
		return push_error(L, ENOENT);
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
		r = (webview_rect_t) { 0, 0, width, height };
	}
	for (int y = max(r.y0, 0); y < min(r.y1, height); y++) {
		size_t start = (size_t) y * width + r.x0;

		memcpy(image->sprite.bitmap + start, pixels + start,
		    (r.x1 - r.x0) * sizeof(uint32_t));
	}
	/* It is another picture for those who compare them */
	if (r.x0 < r.x1 && r.y0 < r.y1)
		image->number = 0;
	return 1;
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
