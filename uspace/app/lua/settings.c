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
 * @file Module helenos.settings
 *
 * Anybody can read settings, but only programs of the system can change them.
 * Others can ask the user by request(), see settings-ask.lua.
 */

#include <dirent.h>
#include <display.h>
#include <errno.h>
#include <inet/addr.h>
#include <inet/eth_addr.h>
#include <inet/inetcfg.h>
#include <lauxlib.h>
#include <settings.h>
#include <ssh/access.h>
#include <stats.h>
#include <stdio.h>
#include <stdlib.h>
#include <str.h>
#include <str_error.h>
#include <task.h>
#include <time.h>
#include <vfs/vfs.h>
#include <types/display/wndparams.h>
#include <wndmgt.h>
#include "settings.h"

#define STR(x) #x
#define STRING(x) STR(x)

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

/** Refuse programs which are not parts of the system. */
static void check_system(lua_State *L)
{
	if (!core_is_system) {
		luaL_error(L, "only System Settings can do it, use "
		    "settings.request(key, value)");
	}
}

static void set_text(lua_State *L, const char *name, const char *value)
{
	lua_pushstring(L, value);
	lua_setfield(L, -2, name);
}

static void set_int(lua_State *L, const char *name, lua_Integer value)
{
	lua_pushinteger(L, value);
	lua_setfield(L, -2, name);
}

static void set_flag(lua_State *L, const char *name, bool value)
{
	lua_pushboolean(L, value);
	lua_setfield(L, -2, name);
}

/*
 * Settings with keys
 */

static const setting_t *get_setting(lua_State *L)
{
	const char *key = luaL_checkstring(L, 1);
	const setting_t *setting = settings_find(key);

	if (setting == NULL)
		luaL_error(L, "there is no setting %s", key);
	return setting;
}

/** Take the value from the second argument, its type must be right. */
static void get_value(lua_State *L, const setting_t *setting,
    setting_value_t *value)
{
	const char *text;

	value->number = 0;
	value->text[0] = '\0';
	switch (setting->type) {
	case setting_bool:
		luaL_checktype(L, 2, LUA_TBOOLEAN);
		value->number = lua_toboolean(L, 2);
		break;
	case setting_int:
		value->number = luaL_checkinteger(L, 2);
		break;
	default:
		text = luaL_checkstring(L, 2);
		luaL_argcheck(L, str_size(text) < sizeof(value->text), 2,
		    "too long");
		str_cpy(value->text, sizeof(value->text), text);
		break;
	}
}

/** Push possible values of a setting. */
static void push_choices(lua_State *L, const setting_t *setting)
{
	setting_choice_t *list;
	size_t count;

	if (settings_choices(setting, &list, &count) != EOK)
		count = 0;
	lua_createtable(L, count, 0);
	for (size_t i = 0; i < count; i++) {
		lua_createtable(L, 0, 2);
		set_text(L, "value", list[i].value);
		set_text(L, "name", list[i].name);
		lua_rawseti(L, -2, i + 1);
	}
	if (count > 0)
		free(list);
}

static void push_setting(lua_State *L, const setting_t *setting)
{
	lua_createtable(L, 0, 8);
	set_text(L, "key", setting->key);
	set_text(L, "name", setting->name);
	set_text(L, "text", setting->text);
	set_text(L, "type", settings_type_name(setting->type));
	set_flag(L, "sensitive", setting->sensitive);
	if (setting->type == setting_int) {
		set_int(L, "min", setting->min);
		set_int(L, "max", setting->max);
		set_text(L, "unit", setting->unit != NULL ? setting->unit : "");
	}
	if (setting->type == setting_choice) {
		push_choices(L, setting);
		lua_setfield(L, -2, "choices");
	}
}

/** list(): descriptions of all settings */
static int module_list(lua_State *L)
{
	const setting_t *setting;

	lua_newtable(L);
	for (size_t i = 0; (setting = settings_at(i)) != NULL; i++) {
		push_setting(L, setting);
		lua_rawseti(L, -2, i + 1);
	}
	return 1;
}

/** describe(key): description of one setting */
static int module_describe(lua_State *L)
{
	push_setting(L, get_setting(L));
	return 1;
}

/** get(key): boolean, integer or string, or nil and a message */
static int module_get(lua_State *L)
{
	const setting_t *setting = get_setting(L);
	setting_value_t value;
	errno_t rc = settings_get(setting, &value);

	if (rc != EOK)
		return push_result(L, rc);
	switch (setting->type) {
	case setting_bool:
		lua_pushboolean(L, value.number != 0);
		break;
	case setting_int:
		lua_pushinteger(L, value.number);
		break;
	default:
		lua_pushstring(L, value.text);
		break;
	}
	return 1;
}

/** set(key, value): use it immediately and save it */
static int module_set(lua_State *L)
{
	const setting_t *setting = get_setting(L);
	setting_value_t value;

	check_system(L);
	get_value(L, setting, &value);
	return push_result(L, settings_set(setting, &value));
}

/** request(key, value): ask the user to change it */
static int module_request(lua_State *L)
{
	const setting_t *setting = get_setting(L);
	setting_value_t value;
	char text[setting_text_size];

	get_value(L, setting, &value);
	settings_format(setting, &value, text, sizeof(text));
	/* The question is not in this program, it could answer itself */
	return push_result(L, task_spawnl(NULL, NULL, "/app/lua", "/app/lua",
	    "-g", "/usr/share/lua/settings-ask.lua", setting->key, text, NULL));
}

/** parse(key, text): change a text to a value of the right type */
static int module_parse(lua_State *L)
{
	const setting_t *setting = get_setting(L);
	setting_value_t value;
	errno_t rc = settings_parse(setting, luaL_checkstring(L, 2), &value);

	if (rc != EOK)
		return push_result(L, rc);
	if (setting->type == setting_bool)
		lua_pushboolean(L, value.number != 0);
	else if (setting->type == setting_int)
		lua_pushinteger(L, value.number);
	else
		lua_pushstring(L, value.text);
	return 1;
}

/*
 * Network
 */

static errno_t network_connect(void)
{
	static bool connected;
	errno_t rc = EOK;

	if (!connected) {
		rc = inetcfg_init();
		connected = rc == EOK;
	}
	return rc;
}

static void push_links(lua_State *L)
{
	inet_link_info_t info;
	sysarg_t *ids;
	size_t count;
	size_t n = 0;

	lua_newtable(L);
	if (inetcfg_get_link_list(&ids, &count) != EOK)
		return;
	for (size_t i = 0; i < count; i++) {
		eth_addr_str_t mac;

		if (inetcfg_link_get(ids[i], &info) != EOK)
			continue;
		eth_addr_format(&info.mac_addr, &mac);
		lua_createtable(L, 0, 4);
		set_int(L, "id", ids[i]);
		set_text(L, "name", info.name);
		set_int(L, "mtu", info.def_mtu);
		set_text(L, "mac", mac.str);
		lua_rawseti(L, -2, ++n);
		free(info.name);
	}
	free(ids);
}

static void push_addresses(lua_State *L)
{
	inet_addr_info_t info;
	sysarg_t *ids;
	size_t count;
	size_t n = 0;
	char *text;

	lua_newtable(L);
	if (inetcfg_get_addr_list(&ids, &count) != EOK)
		return;
	for (size_t i = 0; i < count; i++) {
		if (inetcfg_addr_get(ids[i], &info) != EOK)
			continue;
		if (inet_naddr_format(&info.naddr, &text) == EOK) {
			lua_createtable(L, 0, 4);
			set_int(L, "id", ids[i]);
			set_int(L, "link", info.ilink);
			set_text(L, "name", info.name);
			set_text(L, "address", text);
			lua_rawseti(L, -2, ++n);
			free(text);
		}
		free(info.name);
	}
	free(ids);
}

static void push_routes(lua_State *L)
{
	inet_sroute_info_t info;
	sysarg_t *ids;
	size_t count;
	size_t n = 0;
	char *dest;
	char *router;

	lua_newtable(L);
	if (inetcfg_get_sroute_list(&ids, &count) != EOK)
		return;
	for (size_t i = 0; i < count; i++) {
		if (inetcfg_sroute_get(ids[i], &info) != EOK)
			continue;
		dest = NULL;
		router = NULL;
		if (inet_naddr_format(&info.dest, &dest) == EOK &&
		    inet_addr_format(&info.router, &router) == EOK) {
			lua_createtable(L, 0, 4);
			set_int(L, "id", ids[i]);
			set_text(L, "name", info.name);
			set_text(L, "dest", dest);
			set_text(L, "router", router);
			lua_rawseti(L, -2, ++n);
		}
		free(dest);
		free(router);
		free(info.name);
	}
	free(ids);
}

/** network(): { links, addresses, routes } or nil and a message */
static int module_network(lua_State *L)
{
	errno_t rc = network_connect();

	if (rc != EOK)
		return push_result(L, rc);
	lua_createtable(L, 0, 3);
	push_links(L);
	lua_setfield(L, -2, "links");
	push_addresses(L);
	lua_setfield(L, -2, "addresses");
	push_routes(L);
	lua_setfield(L, -2, "routes");
	return 1;
}

/** add_address(link, address, name): for example "192.168.1.20/24" */
static int module_add_address(lua_State *L)
{
	inet_naddr_t naddr;
	sysarg_t id;
	errno_t rc;

	check_system(L);
	rc = inet_naddr_parse(luaL_checkstring(L, 2), &naddr, NULL);
	if (rc == EOK)
		rc = network_connect();
	if (rc == EOK) {
		rc = inetcfg_addr_create_static(luaL_checkstring(L, 3), &naddr,
		    luaL_checkinteger(L, 1), &id);
	}
	return push_result(L, rc);
}

/** remove_address(id) */
static int module_remove_address(lua_State *L)
{
	errno_t rc;

	check_system(L);
	rc = network_connect();
	return push_result(L, rc == EOK ?
	    inetcfg_addr_delete(luaL_checkinteger(L, 1)) : rc);
}

/** add_route(dest, router, name): dest is for example "0.0.0.0/0" */
static int module_add_route(lua_State *L)
{
	inet_naddr_t dest;
	inet_addr_t router;
	sysarg_t id;
	errno_t rc;

	check_system(L);
	rc = inet_naddr_parse(luaL_checkstring(L, 1), &dest, NULL);
	if (rc == EOK)
		rc = inet_addr_parse(luaL_checkstring(L, 2), &router, NULL);
	if (rc == EOK)
		rc = network_connect();
	if (rc == EOK) {
		rc = inetcfg_sroute_create(luaL_checkstring(L, 3), &dest,
		    &router, &id);
	}
	return push_result(L, rc);
}

/** remove_route(id) */
static int module_remove_route(lua_State *L)
{
	errno_t rc;

	check_system(L);
	rc = network_connect();
	return push_result(L, rc == EOK ?
	    inetcfg_sroute_delete(luaL_checkinteger(L, 1)) : rc);
}

/*
 * Sound
 */

/** sound(): { devices, levels, programs }, levels are { device, item, name,
 * level, max }, programs which play are { name, volume, mute, peak }
 */
static int module_sound(lua_State *L)
{
	sound_level_t *levels;
	char **names;
	size_t count;
	errno_t rc = sound_devices(&names, &count);

	if (rc != EOK)
		return push_result(L, rc);
	lua_createtable(L, 0, 2);
	lua_createtable(L, count, 0);
	for (size_t i = 0; i < count; i++) {
		lua_pushstring(L, names[i]);
		lua_rawseti(L, -2, i + 1);
		free(names[i]);
	}
	free(names);
	lua_setfield(L, -2, "devices");

	lua_newtable(L);
	if (sound_levels(&levels, &count) == EOK) {
		for (size_t i = 0; i < count; i++) {
			lua_createtable(L, 0, 5);
			set_text(L, "device", levels[i].device);
			set_text(L, "name", levels[i].name);
			set_int(L, "item", levels[i].item);
			set_int(L, "level", levels[i].level);
			set_int(L, "max", levels[i].max);
			lua_rawseti(L, -2, i + 1);
		}
		free(levels);
	}
	lua_setfield(L, -2, "levels");

	lua_newtable(L);
	if (sound_programs(&names, &count) == EOK) {
		for (size_t i = 0; i < count; i++) {
			sound_volume_t volume;

			if (sound_get_volume(names[i], &volume) == EOK) {
				lua_createtable(L, 0, 4);
				set_text(L, "name", names[i]);
				set_int(L, "volume", volume.percent);
				set_flag(L, "mute", volume.mute);
				set_int(L, "peak", volume.peak);
				lua_rawseti(L, -2, lua_rawlen(L, -2) + 1);
			}
			free(names[i]);
		}
		free(names);
	}
	lua_setfield(L, -2, "programs");
	return 1;
}

/** set_program_volume(name, volume, mute), name is from sound().programs */
static int module_set_program_volume(lua_State *L)
{
	check_system(L);
	return push_result(L, sound_set_volume(luaL_checkstring(L, 1),
	    luaL_checkinteger(L, 2), lua_toboolean(L, 3)));
}

/** set_level(device, item, level) */
static int module_set_level(lua_State *L)
{
	check_system(L);
	return push_result(L, sound_set_level(luaL_checkstring(L, 1),
	    luaL_checkinteger(L, 2), luaL_checkinteger(L, 3)));
}

/*
 * Accounts of agents
 */

/** accounts(): services with AI, never with their keys */
static int module_accounts(lua_State *L)
{
	agents_account_t *list;
	size_t count;
	errno_t rc = agents_accounts(&list, &count);

	if (rc != EOK)
		return push_result(L, rc);
	lua_createtable(L, count, 0);
	for (size_t i = 0; i < count; i++) {
		lua_createtable(L, 0, 6);
		set_int(L, "id", list[i].id);
		set_text(L, "name", list[i].name);
		set_text(L, "model", list[i].model);
		set_text(L, "user", list[i].user);
		set_flag(L, "ready", list[i].ready);
		set_flag(L, "current", list[i].current);
		lua_rawseti(L, -2, i + 1);
	}
	free(list);
	return 1;
}

/** sign_out(id) */
static int module_sign_out(lua_State *L)
{
	check_system(L);
	return push_result(L, agents_forget(luaL_checkinteger(L, 1)));
}

/** show_accounts(): open the window where the user can sign in */
static int module_show_accounts(lua_State *L)
{
	return push_result(L, agents_show_accounts());
}

/*
 * Access from outside
 */

/** ssh(): { password, keys = { { type, comment, fingerprint } } } */
static int module_ssh(lua_State *L)
{
	access_key_t *keys;
	size_t count;
	errno_t rc = access_keys(&keys, &count);

	if (rc != EOK)
		return push_result(L, rc);
	lua_createtable(L, 0, 2);
	set_flag(L, "password", access_has_password());
	lua_createtable(L, count, 0);
	for (size_t i = 0; i < count; i++) {
		lua_createtable(L, 0, 3);
		set_text(L, "type", keys[i].type);
		set_text(L, "comment", keys[i].comment);
		set_text(L, "fingerprint", keys[i].fingerprint);
		lua_rawseti(L, -2, i + 1);
	}
	free(keys);
	lua_setfield(L, -2, "keys");
	return 1;
}

/** ssh_password(text): choose the password, without it only keys work */
static int module_ssh_password(lua_State *L)
{
	check_system(L);
	return push_result(L, access_set_password(luaL_optstring(L, 1, NULL)));
}

/** ssh_add_key(text): accept a public key */
static int module_ssh_add_key(lua_State *L)
{
	check_system(L);
	return push_result(L, access_add_key(luaL_checkstring(L, 1)));
}

/** ssh_remove_key(fingerprint) */
static int module_ssh_remove_key(lua_State *L)
{
	check_system(L);
	return push_result(L, access_remove_key(luaL_checkstring(L, 1)));
}

/*
 * Windows
 */

static wndmgt_t *window_manager(void)
{
	static wndmgt_t *wndmgt;

	if (wndmgt == NULL && wndmgt_open(WNDMGT_DEFAULT, NULL, NULL,
	    &wndmgt) != EOK)
		wndmgt = NULL;
	return wndmgt;
}

/** windows(): open windows { id, title, minimized } */
static int module_windows(lua_State *L)
{
	wndmgt_t *wndmgt = window_manager();
	wndmgt_window_list_t *list;
	wndmgt_window_info_t *info;
	size_t n = 0;

	lua_newtable(L);
	if (wndmgt == NULL || wndmgt_get_window_list(wndmgt, &list) != EOK)
		return 1;
	for (size_t i = 0; i < list->nwindows; i++) {
		if (wndmgt_get_window_info(wndmgt, list->windows[i], &info) !=
		    EOK)
			continue;
		if ((info->flags & (wndf_popup | wndf_system)) == 0) {
			lua_createtable(L, 0, 3);
			set_int(L, "id", list->windows[i]);
			set_text(L, "title", info->caption);
			set_flag(L, "minimized",
			    (info->flags & wndf_minimized) != 0);
			lua_rawseti(L, -2, ++n);
		}
		wndmgt_free_window_info(info);
	}
	wndmgt_free_window_list(list);
	return 1;
}

/** window(id, action): "activate", "minimize" or "close" */
static int module_window(lua_State *L)
{
	static const char *const actions[] = {
		"activate", "minimize", "close", NULL
	};
	sysarg_t id = luaL_checkinteger(L, 1);
	int action = luaL_checkoption(L, 2, NULL, actions);
	wndmgt_t *wndmgt = window_manager();
	errno_t rc = ENOENT;

	check_system(L);
	if (wndmgt != NULL) {
		rc = action == 0 ? wndmgt_activate_window(wndmgt, 0, id) :
		    action == 1 ? wndmgt_minimize_window(wndmgt, id) :
		    wndmgt_close_window(wndmgt, id);
	}
	return push_result(L, rc);
}

/*
 * System
 */

/** Push volumes with their sizes in bytes. */
static void push_volumes(lua_State *L)
{
	struct dirent *entry;
	DIR *dir = opendir("/vol");
	char path[280];
	size_t n = 0;

	lua_newtable(L);
	while (dir != NULL && (entry = readdir(dir)) != NULL) {
		vfs_statfs_t stat;

		(void) snprintf(path, sizeof(path), "/vol/%s", entry->d_name);
		if (vfs_statfs_path(path, &stat) != EOK)
			continue;
		lua_createtable(L, 0, 4);
		set_text(L, "name", entry->d_name);
		set_text(L, "type", stat.fs_name);
		set_int(L, "size", stat.f_blocks * stat.f_bsize);
		set_int(L, "free", stat.f_bfree * stat.f_bsize);
		lua_rawseti(L, -2, ++n);
	}
	if (dir != NULL)
		closedir(dir);
}

/** about(): what this computer and system is */
static int module_about(lua_State *L)
{
	stats_physmem_t *memory = stats_get_physmem();
	stats_cpu_t *cpus;
	display_info_t info;
	display_t *display;
	struct timespec uptime;
	size_t count;

	lua_newtable(L);
	set_text(L, "release", STRING(HELENOS_RELEASE));
	set_text(L, "codename", STRING(HELENOS_CODENAME));
	set_text(L, "copyright", STRING(HELENOS_COPYRIGHT));
	set_text(L, "arch", STRING(UARCH));

	cpus = stats_get_cpus(&count);
	if (cpus != NULL) {
		set_int(L, "cpus", count);
		if (count > 0)
			set_int(L, "mhz", cpus[0].frequency_mhz);
	}
	free(cpus);
	if (memory != NULL) {
		set_int(L, "memory", memory->used + memory->free);
		set_int(L, "memory_used", memory->used);
	}
	free(memory);
	getuptime(&uptime);
	set_int(L, "uptime", uptime.tv_sec);

	if (display_open(DISPLAY_DEFAULT, &display) == EOK) {
		if (display_get_info(display, &info) == EOK) {
			set_int(L, "width", info.rect.p1.x - info.rect.p0.x);
			set_int(L, "height", info.rect.p1.y - info.rect.p0.y);
		}
		display_close(display);
	}
	push_volumes(L);
	lua_setfield(L, -2, "volumes");
	return 1;
}

static const luaL_Reg settings_functions[] = {
	{ "list", module_list },
	{ "describe", module_describe },
	{ "get", module_get },
	{ "set", module_set },
	{ "request", module_request },
	{ "parse", module_parse },
	{ "network", module_network },
	{ "add_address", module_add_address },
	{ "remove_address", module_remove_address },
	{ "add_route", module_add_route },
	{ "remove_route", module_remove_route },
	{ "sound", module_sound },
	{ "set_program_volume", module_set_program_volume },
	{ "set_level", module_set_level },
	{ "accounts", module_accounts },
	{ "sign_out", module_sign_out },
	{ "show_accounts", module_show_accounts },
	{ "ssh", module_ssh },
	{ "ssh_password", module_ssh_password },
	{ "ssh_add_key", module_ssh_add_key },
	{ "ssh_remove_key", module_ssh_remove_key },
	{ "windows", module_windows },
	{ "window", module_window },
	{ "about", module_about },
	{ NULL, NULL }
};

/** Create the module. */
int settings_module_open(lua_State *L)
{
	luaL_newlib(L, settings_functions);
	return 1;
}

/** @}
 */
