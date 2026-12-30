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
 * @file Pixels of the screen for programs in Lua
 *
 * The display server gives them only to tasks which were allowed to read them.
 * This program allows itself only what the user has decided, the question is
 * in screen-ask.lua and decisions can be changed in Settings.
 */

#include <deskcfg.h>
#include <errno.h>
#include <lauxlib.h>
#include <mem.h>
#include <stdlib.h>
#include <str.h>
#include <str_error.h>
#include <task.h>
#include <time.h>
#include "capture.h"
#include "core.h"
#include "luascreen.h"
#include "system.h"

enum {
	max_side = 8192
};

static int push_error(lua_State *L, errno_t rc)
{
	luaL_pushfail(L);
	lua_pushstring(L, rc == EPERM ? "the user has not allowed it, see "
	    "ui.screen_access()" : str_error(rc));
	return 2;
}

/** capture(x, y, w, h): picture or nil and a message */
static int screen_capture(lua_State *L)
{
	lua_Integer x = luaL_checkinteger(L, 1);
	lua_Integer y = luaL_checkinteger(L, 2);
	lua_Integer w = luaL_checkinteger(L, 3);
	lua_Integer h = luaL_checkinteger(L, 4);
	core_image_t *image;
	errno_t rc;

	luaL_argcheck(L, x > -max_side && x < max_side, 1, "wrong position");
	luaL_argcheck(L, y > -max_side && y < max_side, 2, "wrong position");
	luaL_argcheck(L, w > 0 && w <= max_side, 3, "wrong width");
	luaL_argcheck(L, h > 0 && h <= max_side, 4, "wrong height");
	image = lua_newuserdatauv(L, sizeof(core_image_t), 0);
	memset(image, 0, sizeof(*image));
	luaL_setmetatable(L, CORE_IMAGE);
	image->sprite.bitmap = malloc((size_t) w * h * sizeof(uint32_t));
	if (image->sprite.bitmap == NULL)
		return push_error(L, ENOMEM);
	image->sprite.width = w;
	image->sprite.height = h;
	/* Pixels which are not on the screen are transparent */
	image->sprite.alpha = ALPHA_EMBEDDED;
	rc = capture_pixels(core_script, x, y, w, h, image->sprite.bitmap);
	return rc == EOK ? 1 : push_error(L, rc);
}

/** pointer(): its position on the screen */
static int screen_pointer(lua_State *L)
{
	int x, y;
	errno_t rc = capture_pointer(&x, &y);

	if (rc != EOK)
		return push_error(L, rc);
	lua_pushinteger(L, x);
	lua_pushinteger(L, y);
	return 2;
}

/** request(reason): "allowed", "denied" or "asked" */
static int screen_request(lua_State *L)
{
	const char *reason = luaL_optstring(L, 1, "");
	static bool asked;
	static bool allowed;
	static time_t checked;
	struct timespec now;
	errno_t rc;

	if (core_script[0] != '/') {
		luaL_pushfail(L);
		lua_pushstring(L, "only programs in files can read the "
		    "screen");
		return 2;
	}
	/* It can be called many times in a second */
	getuptime(&now);
	if (checked != 0 && now.tv_sec == checked) {
		rc = EOK;
	} else {
		rc = screen_access_find(core_script, &allowed);
		checked = rc == EOK ? now.tv_sec : 0;
	}
	if (rc == EOK) {
		asked = false;
		lua_pushstring(L, allowed ? "allowed" : "denied");
		return 1;
	}
	if (rc != ENOENT)
		return push_error(L, rc);
	/* The question is not in this program, it could answer itself */
	if (!asked) {
		rc = task_spawnl(NULL, NULL, "/app/lua", "/app/lua", "-g",
		    "/usr/share/lua/screen-ask.lua", core_script, reason,
		    NULL);
		if (rc != EOK)
			return push_error(L, rc);
		asked = true;
	}
	lua_pushstring(L, "asked");
	return 1;
}

static void check_system(lua_State *L)
{
	if (!core_is_system)
		luaL_error(L, "only System Settings can do it");
}

/** list(): decisions of the user { path, allowed } */
static int screen_list(lua_State *L)
{
	screen_access_t *list;
	size_t count;
	errno_t rc = screen_access_load(&list, &count);

	if (rc != EOK)
		return push_error(L, rc);
	lua_newtable(L);
	for (size_t i = 0; i < count; i++) {
		lua_newtable(L);
		lua_pushstring(L, list[i].path);
		lua_setfield(L, -2, "path");
		lua_pushboolean(L, list[i].allowed);
		lua_setfield(L, -2, "allowed");
		lua_rawseti(L, -2, i + 1);
	}
	free(list);
	return 1;
}

/** set(path, allowed): save a decision, nil forgets it */
static int screen_set(lua_State *L)
{
	const char *path = luaL_checkstring(L, 1);
	bool allowed = lua_toboolean(L, 2);
	errno_t rc;

	check_system(L);
	rc = lua_isnoneornil(L, 2) ? screen_access_remove(path) :
	    screen_access_put(path, allowed);
	/* Programs which are still allowed will allow themselves again */
	if (rc == EOK && !allowed)
		rc = capture_forbid();
	if (rc != EOK)
		return push_error(L, rc);
	lua_pushboolean(L, true);
	return 1;
}

static const luaL_Reg functions[] = {
	{ "capture", screen_capture },
	{ "pointer", screen_pointer },
	{ "request", screen_request },
	{ "list", screen_list },
	{ "set", screen_set },
	{ NULL, NULL }
};

/** Create module helenos.screen. */
int screen_module_open(lua_State *L)
{
	luaL_newlib(L, functions);
	return 1;
}

/** @}
 */
