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
#include <stdlib.h>
#include <str.h>
#include <str_error.h>
#include <task.h>
#include <toaru/helenos.h>
#include <toaru/theme.h>
#include <wndmgt.h>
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

/** run(command): start an application of the system, or what the user has
 * instead of it
 */
static int desktop_run(lua_State *L)
{
	char command[512];

	deskcfg_resolve(luaL_checkstring(L, 1), command, sizeof(command));
	lua_pushboolean(L, toaru_run(command) == 0);
	return 1;
}

/** program(command): path of the program which a command starts */
static int desktop_program(lua_State *L)
{
	char program[128];

	(void) deskcfg_get_program(luaL_checkstring(L, 1), program,
	    sizeof(program));
	lua_pushstring(L, program);
	return 1;
}

/** extension(program): path of the application which is used instead of it,
 * nothing if it is the original one
 */
static int desktop_extension(lua_State *L)
{
	char path[256];

	if (deskcfg_load_extension(luaL_checkstring(L, 1), path,
	    sizeof(path)) != EOK)
		return 0;
	lua_pushstring(L, path);
	return 1;
}

/** set_extension(program, path): use an application instead of a program, or
 * the original one if there is no path
 */
static int desktop_set_extension(lua_State *L)
{
	check_system(L);
	return push_result(L, deskcfg_save_extension(luaL_checkstring(L, 1),
	    luaL_optstring(L, 2, NULL)));
}

static errno_t window_action(wndmgt_t *wndmgt, int action, sysarg_t id)
{
	return action == 0 ? wndmgt_minimize_window(wndmgt, id) :
	    action == 1 ? wndmgt_activate_window(wndmgt, 0, id) :
	    wndmgt_close_window(wndmgt, id);
}

/** task(): number of this task */
static int desktop_task(lua_State *L)
{
	lua_pushinteger(L, task_get_id());
	return 1;
}

/** task_windows(task, action): "minimize", "activate" or "close" windows of a
 * task, returns how many there are
 */
static int desktop_task_windows(lua_State *L)
{
	static const char *const actions[] = {
		"minimize", "activate", "close", NULL
	};
	int action = luaL_checkoption(L, 2, NULL, actions);
	task_id_t task = luaL_checkinteger(L, 1);
	wndmgt_window_list_t *list;
	wndmgt_t *wndmgt;
	int count = 0;

	if (wndmgt_open(WNDMGT_DEFAULT, NULL, NULL, &wndmgt) != EOK) {
		lua_pushinteger(L, 0);
		return 1;
	}
	if (wndmgt_get_window_list(wndmgt, &list) == EOK) {
		for (size_t i = 0; i < list->nwindows; i++) {
			wndmgt_window_info_t *info;

			if (wndmgt_get_window_info(wndmgt, list->windows[i],
			    &info) != EOK)
				continue;
			if (info->task_id == task) {
				(void) window_action(wndmgt, action,
				    list->windows[i]);
				count++;
			}
			wndmgt_free_window_info(info);
		}
		wndmgt_free_window_list(list);
	}
	wndmgt_close(wndmgt);
	lua_pushinteger(L, count);
	return 1;
}

/** piece(id): { window, task, title, x, y, w, h, left, top, right, bottom }, the
 * rectangle is in the window, the rest is on the display. Nothing if it was
 * removed.
 */
static int desktop_piece(lua_State *L)
{
	wndmgt_window_info_t *info;
	wndmgt_piece_t piece;
	wndmgt_t *wndmgt;

	if (wndmgt_open(WNDMGT_DEFAULT, NULL, NULL, &wndmgt) != EOK)
		return 0;
	if (wndmgt_get_piece(wndmgt, luaL_checkinteger(L, 1), &piece) != EOK) {
		wndmgt_close(wndmgt);
		return 0;
	}
	lua_newtable(L);
	if (piece.wnd_id != 0 && wndmgt_get_window_info(wndmgt, piece.wnd_id,
	    &info) == EOK) {
		lua_pushinteger(L, piece.wnd_id);
		lua_setfield(L, -2, "window");
		lua_pushstring(L, info->caption);
		lua_setfield(L, -2, "title");
		wndmgt_free_window_info(info);
	}
	wndmgt_close(wndmgt);

	const struct {
		const char *name;
		lua_Integer value;
	} fields[] = {
		{ "task", piece.task_id },
		{ "x", piece.rect.p0.x }, { "y", piece.rect.p0.y },
		{ "w", piece.rect.p1.x - piece.rect.p0.x },
		{ "h", piece.rect.p1.y - piece.rect.p0.y },
		{ "left", piece.place.p0.x }, { "top", piece.place.p0.y },
		{ "right", piece.place.p1.x }, { "bottom", piece.place.p1.y }
	};

	for (size_t i = 0; i < sizeof(fields) / sizeof(fields[0]); i++) {
		lua_pushinteger(L, fields[i].value);
		lua_setfield(L, -2, fields[i].name);
	}
	return 1;
}

/** piece_action(id, action): "calm", "alert" or "remove" */
static int desktop_piece_action(lua_State *L)
{
	static const char *const actions[] = {
		"calm", "alert", "remove", NULL
	};
	int action = luaL_checkoption(L, 2, NULL, actions);
	wndmgt_t *wndmgt;
	errno_t rc = wndmgt_open(WNDMGT_DEFAULT, NULL, NULL, &wndmgt);

	if (rc == EOK) {
		rc = wndmgt_piece_action(wndmgt, luaL_checkinteger(L, 1),
		    action);
		wndmgt_close(wndmgt);
	}
	return push_result(L, rc);
}

static const luaL_Reg desktop_functions[] = {
	{ "piece", desktop_piece },
	{ "piece_action", desktop_piece_action },
	{ "run", desktop_run },
	{ "program", desktop_program },
	{ "extension", desktop_extension },
	{ "set_extension", desktop_set_extension },
	{ "task", desktop_task },
	{ "task_windows", desktop_task_windows },
	{ "ask_agent", desktop_ask_agent },
	{ "startup_list", desktop_startup_list },
	{ "startup_set", desktop_startup_set },
	{ "startup_remove", desktop_startup_remove },
	{ "request_startup", desktop_request_startup },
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
