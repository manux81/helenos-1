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
 * @file Lua interpreter
 */

#include <errno.h>
#include <lauxlib.h>
#include <lua.h>
#include <lualib.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <tinput.h>
#include "core.h"
#include "settings.h"
#include "luaaudio.h"
#include "luagamepad.h"
#include "luaimage.h"
#include "luaport.h"
#include "luascreen.h"
#include "luaweb.h"
#include "tcp.h"

#define NAME "lua"

/** Where modules are */
#define MODULES "/usr/share/lua/?.lua;./?.lua"

const char *core_script = "";
bool core_is_system;

/** Remember which script is running, some functions are only for the system. */
static void set_script(const char *path)
{
	static const char dir[] = "/usr/share/lua/";
	size_t len = sizeof(dir) - 1;

	if (path[0] != '/')
		return;
	core_script = path;
	core_is_system = strncmp(path, dir, len) == 0 &&
	    strchr(path + len, '/') == NULL;
}

static void print_usage(void)
{
	printf("Usage: " NAME " [options] [script [arguments]]\n"
	    "Without a script it reads commands from the keyboard.\n\n"
	    "Options:\n"
	    "\t-e <code>  Run the code\n"
	    "\t-g         Show errors in a window too\n"
	    "\t-w         Open the first window as a widget on the desktop\n"
	    "\t-t         Describe windows and problems of their layout\n"
	    "\t-o <file>  Write output to the file\n"
	    "\t-h         Print this text\n");
}

static int add_traceback(lua_State *L)
{
	const char *message = lua_tostring(L, 1);

	if (message == NULL) {
		if (luaL_callmeta(L, 1, "__tostring"))
			return 1;
		message = lua_pushfstring(L, "(error object is a %s value)",
		    luaL_typename(L, 1));
	}
	luaL_traceback(L, L, message, 1);
	return 1;
}

/** Call a function which is on the stack below its arguments. */
static int call(lua_State *L, int nargs, int nresults)
{
	int base = lua_gettop(L) - nargs;
	int rc;

	lua_pushcfunction(L, add_traceback);
	lua_insert(L, base);
	rc = lua_pcall(L, nargs, nresults, base);
	lua_remove(L, base);
	return rc;
}

static lua_State *create_state(void)
{
	lua_State *L = luaL_newstate();

	if (L == NULL)
		return NULL;
	luaL_openlibs(L);
	lua_getglobal(L, "package");
	lua_pushstring(L, MODULES);
	lua_setfield(L, -2, "path");
	lua_pushstring(L, "");
	lua_setfield(L, -2, "cpath");
	lua_getfield(L, -1, "preload");
	lua_pushcfunction(L, core_open);
	lua_setfield(L, -2, "helenos.core");
	lua_pushcfunction(L, print_module_open);
	lua_setfield(L, -2, "helenos.print.core");
	lua_pushcfunction(L, desktop_module_open);
	lua_setfield(L, -2, "helenos.desktop");
	lua_pushcfunction(L, preview_module_open);
	lua_setfield(L, -2, "helenos.preview");
	lua_pushcfunction(L, settings_module_open);
	lua_setfield(L, -2, "helenos.settings");
	lua_pushcfunction(L, image_module_open);
	lua_setfield(L, -2, "helenos.imagefx");
	lua_pushcfunction(L, screen_module_open);
	lua_setfield(L, -2, "helenos.screen");
	lua_pushcfunction(L, port_module_open);
	lua_setfield(L, -2, "helenos.port");
	lua_pushcfunction(L, tcp_module_open);
	lua_setfield(L, -2, "helenos.tcp");
	lua_pushcfunction(L, web_module_open);
	lua_setfield(L, -2, "helenos.web");
	lua_pushcfunction(L, audio_module_open);
	lua_setfield(L, -2, "helenos.audio");
	lua_pushcfunction(L, gamepad_module_open);
	lua_setfield(L, -2, "helenos.gamepad");
	lua_settop(L, 0);
	return L;
}

/** Show an error in a window. */
static void show_error(const char *name, const char *message)
{
	/* The other state may be broken */
	lua_State *L = create_state();

	if (L == NULL)
		return;
	if (luaL_loadstring(L, "local ui = require 'ui'\n"
	    "ui.message('Error in ' .. (...), select(2, ...), 'monospace')") ==
	    LUA_OK) {
		lua_pushstring(L, name);
		lua_pushstring(L, message);
		if (lua_pcall(L, 2, 0, 0) != LUA_OK)
			printf(NAME ": %s\n", lua_tostring(L, -1));
	}
	lua_close(L);
}

/** Print an error from the top of the stack and remove it. */
static void report(lua_State *L)
{
	const char *message = lua_tostring(L, -1);

	printf("%s\n", message != NULL ? message : "Unknown error");
	(void) fflush(stdout);
	lua_pop(L, 1);
}

static int load_line(lua_State *L, const char *line)
{
	/* An expression has a value to print */
	lua_pushfstring(L, "return %s", line);
	if (luaL_loadbuffer(L, lua_tostring(L, -1), lua_rawlen(L, -1),
	    "=input") == LUA_OK) {
		lua_remove(L, -2);
		return LUA_OK;
	}
	lua_pop(L, 2);
	return luaL_loadbuffer(L, line, strlen(line), "=input");
}

static bool is_incomplete(lua_State *L, int rc)
{
	size_t len;
	const char *message;

	if (rc != LUA_ERRSYNTAX)
		return false;
	message = lua_tolstring(L, -1, &len);
	return len >= 5 && strcmp(message + len - 5, "<eof>") == 0;
}

/** Read commands from the keyboard. */
static int interactive(lua_State *L)
{
	tinput_t *input = tinput_new();
	char *line;

	if (input == NULL) {
		printf(NAME ": cannot use the console\n");
		return 1;
	}
	printf(LUA_COPYRIGHT "\nCtrl+Q or os.exit() ends it.\n");

	while (true) {
		int rc;

		(void) tinput_set_prompt(input, "> ");
		if (tinput_read(input, &line) != EOK)
			break;
		lua_settop(L, 0);
		lua_pushstring(L, line);
		free(line);

		/* Read other lines until it makes sense */
		rc = load_line(L, lua_tostring(L, 1));
		while (is_incomplete(L, rc)) {
			(void) tinput_set_prompt(input, ">> ");
			if (tinput_read(input, &line) != EOK)
				break;
			lua_pushfstring(L, "%s\n%s", lua_tostring(L, 1), line);
			free(line);
			lua_replace(L, 1);
			lua_settop(L, 1);
			rc = load_line(L, lua_tostring(L, 1));
		}

		if (rc == LUA_OK)
			rc = call(L, 0, LUA_MULTRET);
		if (rc == LUA_OK && lua_gettop(L) > 1) {
			lua_getglobal(L, "print");
			lua_replace(L, 1);
			rc = lua_pcall(L, lua_gettop(L) - 1, 0, 0);
		}
		if (rc != LUA_OK)
			report(L);
		(void) fflush(stdout);
	}
	tinput_destroy(input);
	return 0;
}

int main(int argc, char *argv[])
{
	const char *code = NULL;
	const char *output = NULL;
	const char *name = "=(command)";
	bool window = false;
	bool layout = false;
	bool widget = false;
	lua_State *L;
	char *message = NULL;
	int arg;
	int rc;

	for (arg = 1; arg < argc && argv[arg][0] == '-'; arg++) {
		if (strcmp(argv[arg], "-g") == 0) {
			window = true;
		} else if (strcmp(argv[arg], "-w") == 0) {
			widget = true;
		} else if (strcmp(argv[arg], "-t") == 0) {
			layout = true;
		} else if (strcmp(argv[arg], "-e") == 0 && arg + 1 < argc) {
			code = argv[++arg];
		} else if (strcmp(argv[arg], "-o") == 0 && arg + 1 < argc) {
			output = argv[++arg];
		} else {
			print_usage();
			return strcmp(argv[arg], "-h") == 0 ? 0 : 1;
		}
	}

	if (output != NULL && freopen(output, "w", stdout) == NULL)
		return 1;
	L = create_state();
	if (L == NULL) {
		printf(NAME ": not enough memory\n");
		return 1;
	}

	/* Module ui looks at it */
	lua_getglobal(L, "package");
	lua_pushboolean(L, layout);
	lua_setfield(L, -2, "check_layout");
	lua_pushboolean(L, widget);
	lua_setfield(L, -2, "open_widget");
	lua_pop(L, 1);

	/* Arguments of the script */
	lua_createtable(L, argc - arg, 1);
	for (int i = arg; i < argc; i++) {
		lua_pushstring(L, argv[i]);
		lua_rawseti(L, -2, i - arg);
	}
	lua_setglobal(L, "arg");

	if (code == NULL && arg == argc) {
		rc = interactive(L);
		lua_close(L);
		return rc;
	}

	if (code != NULL) {
		rc = luaL_loadbuffer(L, code, strlen(code), name);
	} else {
		name = argv[arg];
		set_script(name);
		rc = luaL_loadfile(L, name);
	}
	if (rc == LUA_OK) {
		int count = code != NULL ? 0 : argc - arg - 1;

		luaL_checkstack(L, count + 1, "too many arguments");
		for (int i = 0; i < count; i++)
			lua_pushstring(L, argv[arg + 1 + i]);
		rc = call(L, count, 0);
	}
	if (rc != LUA_OK) {
		if (lua_tostring(L, -1) != NULL)
			message = strdup(lua_tostring(L, -1));
		report(L);
	}

	/* This closes windows and connections */
	lua_close(L);
	tcp_module_finish();
	if (output != NULL)
		printf(rc == LUA_OK ? "[Finished]\n" : "[Error]\n");
	(void) fflush(stdout);
	if (window && message != NULL)
		show_error(strrchr(name, '/') != NULL ? strrchr(name, '/') + 1 :
		    name, message);
	free(message);
	return rc == LUA_OK ? 0 : 1;
}

/** @}
 */
