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
 * @file Files and statistics of the system for Lua
 */

#include <deskcfg.h>
#include <dirent.h>
#include <errno.h>
#include <fibril.h>
#include <lauxlib.h>
#include <lua.h>
#include <stats.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <str_error.h>
#include <task.h>
#include <time.h>
#include <toaru/helenos.h>
#include <vfs/vfs.h>
#include "core.h"
#include "system.h"

#define WORK "helenos.work"

/** list_dir(path): returns a table of { name, dir, size } or nil and a message */
static int system_list_dir(lua_State *L)
{
	const char *path = luaL_checkstring(L, 1);
	struct dirent *entry;
	vfs_stat_t stat;
	DIR *dir = opendir(path);
	int count = 0;

	if (dir == NULL) {
		luaL_pushfail(L);
		lua_pushfstring(L, "cannot open %s: %s", path,
		    str_error(errno));
		return 2;
	}

	lua_newtable(L);
	while ((entry = readdir(dir)) != NULL) {
		lua_newtable(L);
		lua_pushstring(L, entry->d_name);
		lua_setfield(L, -2, "name");
		lua_pushfstring(L, "%s/%s", path, entry->d_name);
		if (vfs_stat_path(lua_tostring(L, -1), &stat) == EOK) {
			lua_pushboolean(L, stat.is_directory);
			lua_setfield(L, -3, "dir");
			lua_pushinteger(L, stat.size);
			lua_setfield(L, -3, "size");
		}
		lua_pop(L, 1);
		lua_rawseti(L, -2, ++count);
	}
	closedir(dir);
	return 1;
}

/** make_dir(path): returns true if the directory exists then */
static int system_make_dir(lua_State *L)
{
	const char *path = luaL_checkstring(L, 1);
	vfs_stat_t stat;

	if (vfs_stat_path(path, &stat) != EOK) {
		(void) vfs_link_path(path, KIND_DIRECTORY, NULL);
		if (vfs_stat_path(path, &stat) != EOK) {
			lua_pushboolean(L, false);
			return 1;
		}
	}
	lua_pushboolean(L, stat.is_directory);
	return 1;
}

/** sync(path): make sure that a file is on the disk */
static int system_sync(lua_State *L)
{
	int fd;

	if (vfs_lookup_open(luaL_checkstring(L, 1), WALK_REGULAR, MODE_WRITE,
	    &fd) == EOK) {
		(void) vfs_sync(fd);
		vfs_put(fd);
	}
	return 0;
}

static void set_number(lua_State *L, const char *name, double value)
{
	lua_pushnumber(L, value);
	lua_setfield(L, -2, name);
}

/** sleep(seconds) */
static int system_sleep(lua_State *L)
{
	lua_Number seconds = luaL_checknumber(L, 1);

	luaL_argcheck(L, seconds >= 0 && seconds <= 3600, 1,
	    "must be 0 to 3600");
	(void) fflush(stdout);
	fibril_usleep((usec_t) (seconds * 1000000));
	return 0;
}

/** statistics(): what tasks do and how long they wait for each other
 *
 * All values only grow, the difference of two calls says what has happened
 * meanwhile. Returns { time, cpus, busy, idle, memory,
 * memory_used, tasks, links }, where tasks are
 * { id, name, cycles, memory } and links { from, to, calls, wait }. Time is in
 * seconds.
 */
static int system_statistics(lua_State *L)
{
	struct timespec now;
	size_t count;
	stats_cpu_t *cpus;
	stats_task_t *tasks;
	stats_ipcc_t *links;
	stats_physmem_t *memory;
	double busy = 0;
	double idle = 0;

	lua_newtable(L);
	getuptime(&now);
	set_number(L, "time", now.tv_sec + now.tv_nsec / 1e9);

	cpus = stats_get_cpus(&count);
	for (size_t i = 0; cpus != NULL && i < count; i++) {
		busy += cpus[i].busy_cycles;
		idle += cpus[i].idle_cycles;
	}
	set_number(L, "cpus", cpus != NULL ? count : 0);
	free(cpus);
	set_number(L, "busy", busy);
	set_number(L, "idle", idle);

	memory = stats_get_physmem();
	if (memory != NULL) {
		/* The total has also addresses without any memory */
		set_number(L, "memory", (double) memory->used + memory->free);
		set_number(L, "memory_used", memory->used);
	}
	free(memory);

	lua_newtable(L);
	tasks = stats_get_tasks(&count);
	for (size_t i = 0; tasks != NULL && i < count; i++) {
		lua_newtable(L);
		lua_pushinteger(L, tasks[i].task_id);
		lua_setfield(L, -2, "id");
		lua_pushstring(L, tasks[i].name);
		lua_setfield(L, -2, "name");
		set_number(L, "cycles", (double) tasks[i].ucycles +
		    tasks[i].kcycles);
		set_number(L, "memory", tasks[i].resmem);
		lua_rawseti(L, -2, i + 1);
	}
	free(tasks);
	lua_setfield(L, -2, "tasks");

	lua_newtable(L);
	links = stats_get_ipccs(&count);
	for (size_t i = 0; links != NULL && i < count; i++) {
		const stats_ipc_latency_t *l = &links[i].latency;

		lua_newtable(L);
		lua_pushinteger(L, links[i].caller);
		lua_setfield(L, -2, "from");
		lua_pushinteger(L, links[i].callee);
		lua_setfield(L, -2, "to");
		set_number(L, "calls", (double) l->tsc_ns.count +
		    l->ticks.count);
		/* Some are measured precisely, others only in clock ticks */
		set_number(L, "wait", l->tsc_ns.sum / 1e9 +
		    (double) l->ticks.sum * l->tick_us / 1e6);
		lua_rawseti(L, -2, i + 1);
	}
	free(links);
	lua_setfield(L, -2, "links");
	return 1;
}

/** Program which works in the background */
typedef struct {
	task_id_t id;
	task_wait_t wait;
	bool done;
	bool ok;
	/** Nobody is interested in the result any more */
	bool abandoned;
} work_t;

static errno_t work_fibril(void *arg)
{
	work_t *work = arg;
	task_exit_t texit;
	int retval;

	work->ok = task_wait(&work->wait, &texit, &retval) == EOK &&
	    texit == TASK_EXIT_NORMAL && retval == 0;
	work->done = true;
	if (work->abandoned)
		free(work);
	return EOK;
}

/** start(program, arguments...): start a program in the background, returns
 * an object for finished() and stop(), or nil and a message
 */
static int system_start(lua_State *L)
{
	const char *args[16];
	work_t **place;
	work_t *work;
	errno_t rc;
	fid_t fid;
	int count = lua_gettop(L);

	luaL_argcheck(L, count >= 1 && count < 16, 1, "bad arguments");
	for (int i = 0; i < count; i++)
		args[i] = luaL_checkstring(L, i + 1);
	args[count] = NULL;

	place = lua_newuserdatauv(L, sizeof(work_t *), 0);
	*place = NULL;
	luaL_setmetatable(L, WORK);
	work = calloc(1, sizeof(work_t));
	if (work == NULL)
		return luaL_error(L, "not enough memory");
	rc = task_spawnv(&work->id, &work->wait, args[0], args);
	fid = rc == EOK ? fibril_create(work_fibril, work) : 0;
	if (fid == 0) {
		if (rc == EOK)
			(void) task_kill(work->id);
		free(work);
		lua_pushnil(L);
		lua_pushstring(L, str_error(rc == EOK ? ENOMEM : rc));
		return 2;
	}
	fibril_add_ready(fid);
	*place = work;
	return 1;
}

static work_t **get_work(lua_State *L)
{
	return luaL_checkudata(L, 1, WORK);
}

/** finished(): nil while it is running, then whether it has succeeded */
static int work_finished(lua_State *L)
{
	work_t *work = *get_work(L);

	if (work != NULL && !work->done)
		return 0;
	lua_pushboolean(L, work != NULL && work->ok);
	return 1;
}

/** stop(): end the program if it is running */
static int work_stop(lua_State *L)
{
	work_t **place = get_work(L);
	work_t *work = *place;

	*place = NULL;
	if (work == NULL)
		return 0;
	if (work->done) {
		free(work);
	} else {
		work->abandoned = true;
		(void) task_kill(work->id);
	}
	return 0;
}

static const luaL_Reg work_methods[] = {
	{ "finished", work_finished },
	{ "stop", work_stop },
	{ NULL, NULL }
};

/** is_running(task): is there a task with this number? */
static int system_is_running(lua_State *L)
{
	stats_task_t *stats = stats_get_task(luaL_checkinteger(L, 1));

	lua_pushboolean(L, stats != NULL);
	free(stats);
	return 1;
}

/** task_id(): number of this program */
static int system_task_id(lua_State *L)
{
	lua_pushinteger(L, task_get_id());
	return 1;
}

/** remember(text): save the state of this program and start it with it when the
 * workspace is restored, returns whether it was possible
 */
static int system_remember(lua_State *L)
{
	const char *args[24] = { "/app/lua", "-g", "-r" };
	size_t size;
	const char *text = luaL_checklstring(L, 1, &size);
	char *path = NULL;
	char cwd[256];
	int count = 4;

	if (core_args == NULL || !session_enabled() ||
	    session_write("lua", text, size, &path) != EOK) {
		lua_pushboolean(L, false);
		return 1;
	}
	args[3] = path;
	for (int i = 0; core_args[i] != NULL && count < 23; i++)
		args[count++] = core_args[i];
	args[count] = NULL;
	toaru_set_restart(vfs_cwd_get(cwd, sizeof(cwd)) == EOK ? cwd : NULL,
	    args);
	free(path);
	lua_pushboolean(L, true);
	return 1;
}

static const luaL_Reg functions[] = {
	{ "start", system_start },
	{ "is_running", system_is_running },
	{ "remember", system_remember },
	{ "list_dir", system_list_dir },
	{ "make_dir", system_make_dir },
	{ "sync", system_sync },
	{ "sleep", system_sleep },
	{ "statistics", system_statistics },
	{ "task_id", system_task_id },
	{ NULL, NULL }
};

/** Add functions to the table on the top of the stack. */
void system_add(lua_State *L)
{
	luaL_newmetatable(L, WORK);
	lua_newtable(L);
	luaL_setfuncs(L, work_methods, 0);
	lua_setfield(L, -2, "__index");
	lua_pushcfunction(L, work_stop);
	lua_setfield(L, -2, "__gc");
	lua_pop(L, 1);

	luaL_setfuncs(L, functions, 0);
}

/** @}
 */
