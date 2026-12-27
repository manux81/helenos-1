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
 * @file Module helenos.desktop: settings of the desktop
 */

#include <deskcfg.h>
#include <errno.h>
#include <lauxlib.h>
#include <stdbool.h>
#include <str_error.h>
#include <toaru/helenos.h>
#include <toaru/theme.h>
#include "core.h"

static int push_result(lua_State *L, errno_t rc)
{
	if (rc == EOK) {
		lua_pushboolean(L, true);
		return 1;
	}
	lua_pushnil(L);
	lua_pushstring(L, str_error(rc));
	return 2;
}

/** set_theme(name, accent): "dark" or "light", color or nil for the usual */
static int desktop_set_theme(lua_State *L)
{
	static const char *const names[] = { "dark", "light", NULL };
	bool light = luaL_checkoption(L, 1, NULL, names) == 1;
	uint32_t accent = lua_isnoneornil(L, 2) ? 0 : core_color(L, 2, 0);
	uint32_t value = THEME_MAKE(light, accent);

	if (!toaru_set_appearance(value |
	    (theme_appearance() & THEME_ARRANGE)))
		return push_result(L, ENOENT);
	return push_result(L, deskcfg_save_appearance(value));
}

/** accent(): get the chosen color, nothing if it is the usual one */
static int desktop_accent(lua_State *L)
{
	uint32_t accent = theme_appearance() >> 8;

	if (accent == 0)
		return 0;
	lua_pushinteger(L, accent);
	return 1;
}

/** arrange(on): let the user move widgets, without an argument say if it is so
 */
static int desktop_arrange(lua_State *L)
{
	uint32_t now = theme_appearance();

	if (lua_isnoneornil(L, 1)) {
		lua_pushboolean(L, (now & THEME_ARRANGE) != 0);
		return 1;
	}
	if (lua_toboolean(L, 1))
		now |= THEME_ARRANGE;
	else
		now &= ~THEME_ARRANGE;
	return push_result(L, toaru_set_appearance(now) ? EOK : ENOENT);
}

static const luaL_Reg desktop_functions[] = {
	{ "arrange", desktop_arrange },
	{ "accent", desktop_accent },
	{ "set_theme", desktop_set_theme },
	{ NULL, NULL }
};

/** Create the module. */
int desktop_module_open(lua_State *L)
{
	luaL_newlib(L, desktop_functions);
	return 1;
}

/** @}
 */
