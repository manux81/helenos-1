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
 * @file Port of programs in Lua and commands for other programs
 *
 * Commands come in other fibrils, but only one can run Lua. They wait in
 * a queue until the main loop of ui.lua takes them.
 */

#include <errno.h>
#include <fibril.h>
#include <fibril_synch.h>
#include <lauxlib.h>
#include <lua.h>
#include <mem.h>
#include <port.h>
#include <stdbool.h>
#include <stdlib.h>
#include <str.h>
#include <str_error.h>
#include <toaru/helenos.h>
#include "luaport.h"

/** How long a command waits until the program takes it, in microseconds */
#define TAKE_TIME (20 * 1000 * 1000)

/** Command which waits for the program */
typedef struct {
	link_t link;
	const port_request_t *request;
	/** The program is doing it */
	bool taken;
	bool done;
	errno_t rc;
	char *answer;
	lua_Integer number;
} waiting_t;

static FIBRIL_MUTEX_INITIALIZE(lock);
static FIBRIL_CONDVAR_INITIALIZE(done_cv);
static LIST_INITIALIZE(queue);
static lua_Integer last_number;

/** Do a command from another program, called in its fibril. */
static errno_t handle(void *arg, const port_request_t *request, char **answer)
{
	waiting_t item = { .request = request };
	errno_t rc = EOK;

	fibril_mutex_lock(&lock);
	item.number = ++last_number;
	list_append(&item.link, &queue);
	fibril_mutex_unlock(&lock);
	toaru_wake();

	fibril_mutex_lock(&lock);
	while (!item.done) {
		if (item.taken) {
			fibril_condvar_wait(&done_cv, &lock);
			continue;
		}
		rc = fibril_condvar_wait_timeout(&done_cv, &lock, TAKE_TIME);
		if (rc == ETIMEOUT && !item.taken && !item.done) {
			item.rc = ETIMEOUT;
			item.answer = str_dup("The application is busy.");
			break;
		}
	}
	list_remove(&item.link);
	fibril_mutex_unlock(&lock);
	*answer = item.answer;
	return item.rc;
}

/** start(), let others send commands to this program */
static int lua_port_start(lua_State *L)
{
	lua_pushboolean(L, port_start(handle, NULL) == EOK);
	return 1;
}

/** refuse(), do not let others control this program */
static int lua_port_refuse(lua_State *L)
{
	lua_pushboolean(L, port_refuse() == EOK);
	return 1;
}

/** next(): number, command, arguments or nothing */
static int lua_port_next(lua_State *L)
{
	waiting_t *next = NULL;

	fibril_mutex_lock(&lock);
	list_foreach(queue, link, waiting_t, item) {
		if (!item->taken) {
			next = item;
			break;
		}
	}
	/* From now on it exists until it is answered */
	if (next != NULL)
		next->taken = true;
	fibril_mutex_unlock(&lock);
	if (next == NULL)
		return 0;

	lua_pushinteger(L, next->number);
	lua_pushstring(L, next->request->command);
	lua_newtable(L);
	for (size_t i = 0; i < next->request->nargs; i++) {
		lua_pushstring(L, next->request->args[i].value);
		lua_setfield(L, -2, next->request->args[i].name);
	}
	return 3;
}

/** answer(number, ok, text) */
static int lua_port_answer(lua_State *L)
{
	lua_Integer number = luaL_checkinteger(L, 1);
	bool ok = lua_toboolean(L, 2);
	size_t size;
	const char *text = luaL_checklstring(L, 3, &size);

	fibril_mutex_lock(&lock);
	list_foreach(queue, link, waiting_t, item) {
		if (item->number != number || item->done)
			continue;
		item->answer = malloc(size + 1);
		if (item->answer != NULL) {
			memcpy(item->answer, text, size);
			item->answer[size] = '\0';
		}
		item->rc = !ok ? EINVAL : item->answer != NULL ? EOK : ENOMEM;
		item->done = true;
		fibril_condvar_broadcast(&done_cv);
		break;
	}
	fibril_mutex_unlock(&lock);
	/* Send it even if the program is going to end */
	fibril_yield();
	return 0;
}

/** Return an answer of another program, or nil and an explanation. */
static int push_answer(lua_State *L, errno_t rc, char *answer)
{
	if (rc != EOK)
		lua_pushnil(L);
	lua_pushstring(L, answer != NULL ? answer : rc != EOK ?
	    str_error(rc) : "");
	free(answer);
	return rc == EOK ? 1 : 2;
}

/** list(), running applications { number, name, ready }, ready ones do
 * commands
 */
static int lua_port_list(lua_State *L)
{
	port_app_t *apps;
	size_t count;
	errno_t rc = port_list(&apps, &count);

	if (rc != EOK)
		return push_answer(L, rc, NULL);
	lua_newtable(L);
	for (size_t i = 0; i < count; i++) {
		lua_newtable(L);
		lua_pushinteger(L, apps[i].task);
		lua_setfield(L, -2, "number");
		lua_pushstring(L, apps[i].name);
		lua_setfield(L, -2, "name");
		lua_pushboolean(L, apps[i].port);
		lua_setfield(L, -2, "ready");
		lua_rawseti(L, -2, i + 1);
	}
	free(apps);
	return 1;
}

/** describe(application) */
static int lua_port_describe(lua_State *L)
{
	port_app_t app;
	char *answer;
	errno_t rc = port_find(luaL_checkstring(L, 1), &app, &answer);

	if (rc == EOK)
		rc = port_describe(&app, &answer);
	return push_answer(L, rc, answer);
}

/** call(application, command, arguments) */
static int lua_port_call(lua_State *L)
{
	const char *name = luaL_checkstring(L, 1);
	port_arg_t args[port_max_args];
	port_request_t request = {
		.command = luaL_checkstring(L, 2),
		.args = args
	};
	port_app_t app;
	char *answer;
	errno_t rc;

	if (!lua_isnoneornil(L, 3)) {
		luaL_checktype(L, 3, LUA_TTABLE);
		luaL_checkstack(L, 3 * port_max_args, NULL);
		lua_pushnil(L);
		while (lua_next(L, 3) != 0) {
			/* Names and values stay in the stack */
			if (request.nargs == port_max_args ||
			    lua_type(L, -2) != LUA_TSTRING)
				return luaL_error(L, "wrong arguments");
			args[request.nargs].name = lua_tostring(L, -2);
			args[request.nargs++].value = luaL_tolstring(L, -1,
			    NULL);
			lua_pushvalue(L, -3);
		}
	}
	rc = port_find(name, &app, &answer);
	if (rc == EOK)
		rc = port_run(&app, &request, &answer);
	return push_answer(L, rc, answer);
}

static const luaL_Reg functions[] = {
	{ "start", lua_port_start },
	{ "refuse", lua_port_refuse },
	{ "next", lua_port_next },
	{ "answer", lua_port_answer },
	{ "list", lua_port_list },
	{ "describe", lua_port_describe },
	{ "call", lua_port_call },
	{ NULL, NULL }
};

/** Open module helenos.port. */
int port_module_open(lua_State *L)
{
	luaL_newlib(L, functions);
	return 1;
}

/** @}
 */
