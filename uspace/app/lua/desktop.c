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
#include <dirent.h>
#include <errno.h>
#include <lauxlib.h>
#include <stdbool.h>
#include <stdlib.h>
#include <str.h>
#include <str_error.h>
#include <task.h>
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

/** Refuse programs which are not parts of the system. */
static void check_system(lua_State *L)
{
	if (!core_is_system) {
		luaL_error(L, "only System Settings can do it, use "
		    "desktop.request_startup()");
	}
}

static void get_text(lua_State *L, const char *name, char *buf, size_t size)
{
	lua_getfield(L, 1, name);
	str_cpy(buf, size, luaL_optstring(L, -1, ""));
	lua_pop(L, 1);
}

static bool get_flag(lua_State *L, const char *name)
{
	bool value;

	lua_getfield(L, 1, name);
	value = lua_toboolean(L, -1);
	lua_pop(L, 1);
	return value;
}

/** Get an application from the table in the first argument. */
static void get_entry(lua_State *L, startup_entry_t *entry)
{
	char mode[16];
	lua_Number delay;

	luaL_checktype(L, 1, LUA_TTABLE);
	memset(entry, 0, sizeof(*entry));
	get_text(L, "path", entry->path, sizeof(entry->path));
	get_text(L, "name", entry->name, sizeof(entry->name));
	get_text(L, "reason", entry->reason, sizeof(entry->reason));
	get_text(L, "mode", mode, sizeof(mode));
	if (mode[0] != '\0' && !startup_mode_parse(mode, &entry->mode)) {
		luaL_error(L, "mode \"normal\", \"minimized\" or \"widget\" "
		    "expected");
	}
	lua_getfield(L, 1, "delay");
	delay = luaL_optnumber(L, -1, 0);
	lua_pop(L, 1);
	entry->delay = delay > 0 ? delay < 3600 ? delay : 3600 : 0;
	entry->enabled = get_flag(L, "enabled");
	entry->requested = get_flag(L, "requested");
	entry->restore = get_flag(L, "restore");
}

static void set_text(lua_State *L, const char *name, const char *value)
{
	lua_pushstring(L, value);
	lua_setfield(L, -2, name);
}

static void set_flag(lua_State *L, const char *name, bool value)
{
	lua_pushboolean(L, value);
	lua_setfield(L, -2, name);
}

/** startup_list(): applications which can start with the desktop */
static int desktop_startup_list(lua_State *L)
{
	startup_entry_t *entries;
	size_t count;
	errno_t rc;

	rc = startup_load(&entries, &count);
	if (rc != EOK)
		return push_result(L, rc);
	lua_createtable(L, count, 0);
	for (size_t i = 0; i < count; i++) {
		startup_entry_t *entry = &entries[i];

		lua_createtable(L, 0, 9);
		set_text(L, "path", entry->path);
		set_text(L, "name", entry->name);
		set_text(L, "reason", entry->reason);
		set_text(L, "mode", startup_mode_name(entry->mode));
		set_flag(L, "enabled", entry->enabled);
		set_flag(L, "requested", entry->requested);
		set_flag(L, "restore", entry->restore);
		set_flag(L, "failing", entry->failures >= STARTUP_FAILURES);
		lua_pushinteger(L, entry->delay);
		lua_setfield(L, -2, "delay");
		lua_rawseti(L, -2, i + 1);
	}
	free(entries);
	return 1;
}

/** startup_set(entry): add an application or change it */
static int desktop_startup_set(lua_State *L)
{
	startup_entry_t entry;

	check_system(L);
	get_entry(L, &entry);
	return push_result(L, startup_put(&entry));
}

/** startup_remove(path): without the path it is this program */
static int desktop_startup_remove(lua_State *L)
{
	const char *path = luaL_optstring(L, 1, core_script);
	errno_t rc;

	if (str_cmp(path, core_script) != 0)
		check_system(L);
	rc = startup_remove(path);
	return push_result(L, rc == ENOENT ? EOK : rc);
}

/** request_startup(entry): ask the user to allow that this program starts with
 * the desktop
 *
 * It returns "enabled", "denied" if the user did not want it, or "asked" if
 * the question is on the screen or in Settings.
 */
static int desktop_request_startup(lua_State *L)
{
	startup_entry_t entry;
	startup_entry_t old;
	errno_t rc;

	get_entry(L, &entry);
	str_cpy(entry.path, sizeof(entry.path), core_script);
	if (entry.path[0] != '/') {
		lua_pushnil(L);
		lua_pushliteral(L, "only installed applications can start with "
		    "the desktop");
		return 2;
	}
	rc = startup_find(entry.path, &old);
	if (rc == EOK && !old.requested) {
		lua_pushstring(L, old.enabled ? "enabled" : "denied");
		return 1;
	}
	if (rc != EOK) {
		entry.enabled = false;
		entry.requested = true;
		rc = startup_put(&entry);
		if (rc != EOK)
			return push_result(L, rc);
	}
	/* The question is not in this program, it could answer itself */
	(void) task_spawnl(NULL, NULL, "/app/lua", "/app/lua", "-g",
	    "/usr/share/lua/startup-ask.lua", entry.path, NULL);
	lua_pushliteral(L, "asked");
	return 1;
}

/** ask_agent(text): start a conversation in the window of agents */
static int desktop_ask_agent(lua_State *L)
{
	const char *text = luaL_checkstring(L, 1);

	check_system(L);
	return push_result(L, task_spawnl(NULL, NULL, "/app/agents",
	    "/app/agents", "-p", text, NULL));
}

/** workspaces(): get a table with directories of saved workspaces */
static int desktop_workspaces(lua_State *L)
{
	struct dirent *entry;
	char path[400];
	int count = 0;
	DIR *dir;

	lua_newtable(L);
	if (session_dir("Workspaces", path, sizeof(path)) != EOK)
		return 1;
	dir = opendir(path);
	if (dir == NULL)
		return 1;
	while ((entry = readdir(dir)) != NULL) {
		lua_pushstring(L, entry->d_name);
		lua_rawseti(L, -2, ++count);
	}
	closedir(dir);
	return 1;
}

static const luaL_Reg desktop_functions[] = {
	{ "ask_agent", desktop_ask_agent },
	{ "startup_list", desktop_startup_list },
	{ "startup_set", desktop_startup_set },
	{ "startup_remove", desktop_startup_remove },
	{ "request_startup", desktop_request_startup },
	{ "arrange", desktop_arrange },
	{ "accent", desktop_accent },
	{ "set_theme", desktop_set_theme },
	{ "workspaces", desktop_workspaces },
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
