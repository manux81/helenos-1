/*
 * Copyright (c) 2027 Manuele Conti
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
/** @file Module helenos.gamepad
 */

#include <errno.h>
#include <gamepad.h>
#include <lauxlib.h>
#include <lua.h>
#include <math.h>
#include <stdlib.h>
#include <str_error.h>
#include "luagamepad.h"

#define PAD "helenos.gamepad"

/** Part of the way of a stick which does nothing, old ones never stop exactly
 * in the middle
 */
#define DEAD 0.12

static const char *const names[gamepad_buttons] = {
	[gamepad_a] = "a",
	[gamepad_b] = "b",
	[gamepad_x] = "x",
	[gamepad_y] = "y",
	[gamepad_lb] = "lb",
	[gamepad_rb] = "rb",
	[gamepad_lt] = "lt",
	[gamepad_rt] = "rt",
	[gamepad_back] = "back",
	[gamepad_start] = "start",
	[gamepad_left_stick] = "left_stick",
	[gamepad_right_stick] = "right_stick",
	[gamepad_up] = "up",
	[gamepad_down] = "down",
	[gamepad_left] = "left",
	[gamepad_right] = "right",
	[gamepad_guide] = "guide"
};

static gamepad_t *check_pad(lua_State *L)
{
	gamepad_t **pad = luaL_checkudata(L, 1, PAD);

	if (*pad == NULL)
		luaL_error(L, "the gamepad is closed");
	return *pad;
}

static int push_error(lua_State *L, errno_t rc)
{
	lua_pushnil(L);
	lua_pushstring(L, str_error(rc));
	return 2;
}

/** list(): names of connected gamepads */
static int module_list(lua_State *L)
{
	char **list;
	size_t count;
	errno_t rc = gamepad_list(&list, &count);

	if (rc != EOK)
		return push_error(L, rc);
	lua_createtable(L, count, 0);
	for (size_t i = 0; i < count; i++) {
		lua_pushstring(L, list[i]);
		lua_rawseti(L, -2, i + 1);
		free(list[i]);
	}
	free(list);
	return 1;
}

/** open(name): the gamepad, or nil and an explanation */
static int module_open(lua_State *L)
{
	const char *name = luaL_checkstring(L, 1);
	gamepad_t **pad = lua_newuserdatauv(L, sizeof(gamepad_t *), 0);
	errno_t rc;

	*pad = NULL;
	luaL_setmetatable(L, PAD);
	rc = gamepad_open(name, pad);
	return rc == EOK ? 1 : push_error(L, rc);
}

/** info(): { name, vendor, product, kind, buttons } */
static int pad_info(lua_State *L)
{
	static const char *const kinds[] = {
		[gamepad_hid] = "hid",
		[gamepad_xbox] = "xbox",
		[gamepad_ps3] = "ps3"
	};
	gamepad_info_t info;
	errno_t rc = gamepad_get_info(check_pad(L), &info);

	if (rc != EOK)
		return push_error(L, rc);
	lua_createtable(L, 0, 5);
	lua_pushstring(L, info.name);
	lua_setfield(L, -2, "name");
	lua_pushinteger(L, info.vendor);
	lua_setfield(L, -2, "vendor");
	lua_pushinteger(L, info.product);
	lua_setfield(L, -2, "product");
	lua_pushstring(L, kinds[info.kind]);
	lua_setfield(L, -2, "kind");
	lua_pushinteger(L, info.buttons);
	lua_setfield(L, -2, "buttons");
	return 1;
}

/** Set position of a stick from -1 to 1, its middle is exactly zero. */
static void set_stick(lua_State *L, const char *x, const char *y, int16_t vx,
    int16_t vy)
{
	double dx = vx / 32767.0;
	double dy = vy / 32767.0;
	double size = sqrt(dx * dx + dy * dy);
	double k = size <= DEAD ? 0 : fmin(1, (size - DEAD) / (1 - DEAD)) /
	    size;

	lua_pushnumber(L, dx * k);
	lua_setfield(L, -2, x);
	lua_pushnumber(L, dy * k);
	lua_setfield(L, -2, y);
}

/** state(): what is pressed, or nil if the gamepad was disconnected
 *
 * Buttons are fields which are true, see names. Sticks are left_x, left_y,
 * right_x and right_y from -1 to 1, triggers left_trigger and right_trigger
 * from 0 to 1. Number raw has bits of buttons in the order of the device.
 */
static int pad_state(lua_State *L)
{
	gamepad_state_t state;
	errno_t rc = gamepad_get_state(check_pad(L), &state);

	if (rc != EOK)
		return push_error(L, rc);
	lua_createtable(L, 0, 16);
	for (int i = 0; i < gamepad_buttons; i++) {
		if (state.buttons >> i & 1) {
			lua_pushboolean(L, true);
			lua_setfield(L, -2, names[i]);
		}
	}
	set_stick(L, "left_x", "left_y", state.left_x, state.left_y);
	set_stick(L, "right_x", "right_y", state.right_x, state.right_y);
	lua_pushnumber(L, state.left_trigger / 32767.0);
	lua_setfield(L, -2, "left_trigger");
	lua_pushnumber(L, state.right_trigger / 32767.0);
	lua_setfield(L, -2, "right_trigger");
	lua_pushinteger(L, state.raw);
	lua_setfield(L, -2, "raw");
	lua_pushinteger(L, state.reports);
	lua_setfield(L, -2, "reports");
	return 1;
}

/** rumble(strong, weak), from 0 to 1, until it is called again */
static int pad_rumble(lua_State *L)
{
	gamepad_t *pad = check_pad(L);
	double strong = fmax(0, fmin(1, luaL_checknumber(L, 2)));
	double weak = fmax(0, fmin(1, luaL_optnumber(L, 3, strong)));

	lua_pushboolean(L, gamepad_rumble(pad, strong * 255, weak * 255) ==
	    EOK);
	return 1;
}

static int pad_close(lua_State *L)
{
	gamepad_t **pad = luaL_checkudata(L, 1, PAD);

	gamepad_close(*pad);
	*pad = NULL;
	return 0;
}

static const luaL_Reg methods[] = {
	{ "info", pad_info },
	{ "state", pad_state },
	{ "rumble", pad_rumble },
	{ "close", pad_close },
	{ "__gc", pad_close },
	{ NULL, NULL }
};

static const luaL_Reg functions[] = {
	{ "list", module_list },
	{ "open", module_open },
	{ NULL, NULL }
};

/** Open module helenos.gamepad. */
int gamepad_module_open(lua_State *L)
{
	if (luaL_newmetatable(L, PAD)) {
		luaL_setfuncs(L, methods, 0);
		lua_pushvalue(L, -1);
		lua_setfield(L, -2, "__index");
	}
	lua_pop(L, 1);
	luaL_newlib(L, functions);
	return 1;
}

/** @}
 */
