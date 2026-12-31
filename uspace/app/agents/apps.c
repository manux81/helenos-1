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

/** @addtogroup agents
 * @{
 */
/**
 * @file Applications made by agents
 *
 * They are programs in Lua. Each one has its directory in the directory uspace
 * of the disk with accounts, see /usr/share/lua/history.lua. App.ai finds them
 * there.
 */

#include <deskcfg.h>
#include <errno.h>
#include <fibril.h>
#include <lauxlib.h>
#include <lua.h>
#include <stdio.h>
#include <stdlib.h>
#include <str.h>
#include <str_error.h>
#include <task.h>
#include <vfs/vfs.h>
#include "accounts.h"
#include "agent.h"
#include "apps.h"
#include "tools.h"

#define LUA "/app/lua"
#define HISTORY "/usr/share/lua/history.lua"

enum {
	max_name = 40,
	max_command = 24,
	max_running = 8,
	max_output = 6000,
	/** How long to wait for problems, in steps of 100 ms */
	test_steps = 120,
	/** Errors may come a moment after the window */
	settle_steps = 12
};

/** Application which was started to try it */
typedef struct {
	/** NULL if the slot is free */
	char *path;
	task_id_t id;
	task_wait_t wait;
	bool done;
} running_t;

static running_t running[max_running];

static errno_t wait_fibril(void *arg)
{
	running_t *app = arg;
	task_exit_t texit;
	int retval;

	(void) task_wait(&app->wait, &texit, &retval);
	app->done = true;
	return EOK;
}

/** Stop the previous version of an application. */
static void stop_app(const char *path)
{
	for (int i = 0; i < max_running; i++) {
		running_t *app = &running[i];

		if (app->path == NULL)
			continue;
		if (str_cmp(app->path, path) == 0 && !app->done) {
			(void) task_kill(app->id);
			for (int j = 0; j < 30 && !app->done; j++)
				fibril_usleep(100000);
		}
		if (app->done) {
			free(app->path);
			app->path = NULL;
		}
	}
}

/** Path of a program whose last version from the agent does not work */
static char *broken;

/** Run the program which looks after versions and wait for it. */
static bool history_run(const char *action, const char *path, const char *by,
    const char *change)
{
	const char *argv[] = { LUA, HISTORY, action, path, by, change, NULL };
	task_exit_t texit;
	task_wait_t wait;
	task_id_t id;
	int retval;

	return task_spawnv(&id, &wait, LUA, argv) == EOK &&
	    task_wait(&wait, &texit, &retval) == EOK &&
	    texit == TASK_EXIT_NORMAL && retval == 0;
}

/** Remember the program before it is replaced.
 *
 * Attempts of the agent which did not work are not worth it.
 */
static bool version_keep(const char *path, strbuf_t *out)
{
	vfs_stat_t stat;

	if (vfs_stat_path(path, &stat) != EOK ||
	    (broken != NULL && str_cmp(broken, path) == 0) ||
	    history_run("keep", path, NULL, NULL))
		return true;
	strbuf_add(out, "The current version could not be saved to the history, "
	    "so it was not replaced. The disk may be full.");
	return false;
}

/** Remember what the agent has installed as a new version.
 *
 * @param path Path of the program
 * @param change What is new
 * @param works @c false if the program has failed
 * @param out Message for the agent
 */
void version_add(const char *path, const char *change, bool works,
    strbuf_t *out)
{
	free(broken);
	broken = works ? NULL : str_dup(path);
	if (!works) {
		strbuf_add(out, "\nIt is not in the history of versions, because "
		    "it does not work. If you cannot fix it, go back by "
		    "manage_installed.");
	} else if (!history_run("add", path, "agent", change[0] != '\0' ?
	    change : "Made by an agent")) {
		strbuf_add(out, "\nThis version could not be added to the "
		    "history.");
	}
}

/** Get the disk where programs are installed.
 *
 * @param out Message for the agent if there is none
 * @return New string or @c NULL
 */
char *installed_disk(strbuf_t *out)
{
	const char *end = str_rchr(accounts_path(), '/');

	if (!accounts_persistent() || end == NULL) {
		strbuf_add(out, "There is no disk with installed programs.");
		return NULL;
	}
	return str_ndup(accounts_path(), end - accounts_path());
}

/** Get path of a program on the disk with accounts.
 *
 * Its directory is created when the program is stored.
 *
 * @param dir_name Directory with programs
 * @param name Name of the program
 * @param out Message for the agent if it is not possible
 * @return New string or @c NULL
 */
static char *disk_path(const char *dir_name, const char *name, strbuf_t *out)
{
	const char *end = str_rchr(accounts_path(), '/');
	char *path;

	if (!accounts_persistent() || end == NULL) {
		strbuf_add(out, "There is no disk where it could be "
		    "installed.");
		return NULL;
	}
	if (asprintf(&path, "%.*s/%s/%s/%s.lua", (int) (end -
	    accounts_path()), accounts_path(), dir_name, name, name) < 0)
		return NULL;
	return path;
}

/** Get path of a command for the terminal.
 *
 * @param name Name given by the agent
 * @param out Message for the agent if it is not possible
 * @return New string or @c NULL
 */
char *command_path(const char *name, strbuf_t *out)
{
	size_t len = str_size(name);
	vfs_stat_t stat;
	char *path;
	bool exists;

	for (const char *c = name; *c != '\0'; c++) {
		if ((*c < 'a' || *c > 'z') && (*c < '0' || *c > '9') &&
		    *c != '-' && *c != '_')
			len = 0;
	}
	if (len == 0 || len > max_command || name[0] == '-') {
		strbuf_printf(out, "The name must have 1 to %d characters, only "
		    "small letters, digits, - and _.", max_command);
		return NULL;
	}

	/* The shell would find that one first */
	if (asprintf(&path, "/app/%s", name) < 0)
		return NULL;
	exists = vfs_stat_path(path, &stat) == EOK;
	free(path);
	if (exists) {
		strbuf_printf(out, "There is already a program %s in the "
		    "system, choose another name.", name);
		return NULL;
	}
	return disk_path("uspace/commands", name, out);
}

/** Install a command for the terminal.
 *
 * @param name Name of the command
 * @param code Program in Lua
 * @param out Message for the agent
 */
bool command_store(const char *name, const char *code, strbuf_t *out)
{
	char *path;
	errno_t rc;

	if (!app_check(code, out))
		return false;
	path = command_path(name, out);
	if (path == NULL)
		return false;
	if (!version_keep(path, out)) {
		free(path);
		return false;
	}
	rc = file_store(path, code, str_size(code));
	if (rc != EOK)
		strbuf_printf(out, "Cannot write %s: %s", path, str_error(rc));
	free(path);
	return rc == EOK;
}

/** Get path of an application.
 *
 * @param name Name given by the agent
 * @param out Message for the agent if it is not possible
 * @return New string or @c NULL
 */
char *app_path(const char *name, strbuf_t *out)
{
	size_t len = str_size(name);

	if (len == 0 || str_length(name) > max_name || name[0] == ' ' ||
	    name[0] == '.' || name[len - 1] == ' ') {
		strbuf_printf(out, "The name must have 1 to %d characters.",
		    max_name);
		return NULL;
	}
	if (str_casecmp(name, "commands") == 0 || name[len - 1] == '.') {
		strbuf_add(out, "This name cannot be used, choose another "
		    "one.");
		return NULL;
	}
	for (const char *c = name; *c != '\0'; c++) {
		if ((unsigned char) *c < ' ' ||
		    str_chr(",[]\"/\\:*?<>|", *c) != NULL) {
			strbuf_printf(out, "The name cannot have the character "
			    "%c.", *c);
			return NULL;
		}
	}

	return disk_path("uspace", name, out);
}

/** Check syntax of a program.
 *
 * @param code Program in Lua
 * @param out Message for the agent if there is an error
 */
bool app_check(const char *code, strbuf_t *out)
{
	lua_State *L = luaL_newstate();
	bool ok;

	if (L == NULL)
		return true;
	ok = luaL_loadbufferx(L, code, str_size(code), "=app", "t") == LUA_OK;
	if (!ok) {
		strbuf_printf(out, "The program has an error, nothing was "
		    "saved: %s", lua_tostring(L, -1));
	}
	lua_close(L);
	return ok;
}

static void read_output(const char *path, strbuf_t *sb)
{
	char buf[1024];
	size_t n;
	FILE *f = fopen(path, "r");

	if (f == NULL)
		return;
	while (sb->len < max_output && (n = fread(buf, 1, sizeof(buf), f)) > 0)
		strbuf_add_bytes(sb, buf, n);
	fclose(f);
}

/** Start an application and look for its problems.
 *
 * @return @c false if it has failed
 */
static bool try_app(const char *path, const bool *cancel, strbuf_t *out)
{
	static unsigned counter;
	strbuf_t output = { 0 };
	running_t *app = NULL;
	char *log;
	bool error = false;
	bool window = false;
	bool finished = false;
	int settle = 0;
	errno_t rc;
	fid_t fid;

	for (int i = 0; i < max_running && app == NULL; i++) {
		if (running[i].path == NULL)
			app = &running[i];
	}
	if (app == NULL) {
		strbuf_add(out, "It was saved, but not started: too many "
		    "applications are running.");
		return true;
	}
	if (asprintf(&log, "/tmp/app-%llu-%u.txt",
	    (unsigned long long) task_get_id(), counter++) < 0)
		return false;

	const char *argv[] = { LUA, "-g", "-t", "-o", log, path, NULL };

	rc = task_spawnv(&app->id, &app->wait, LUA, argv);
	if (rc != EOK) {
		strbuf_printf(out, "Cannot start it: %s", str_error(rc));
		free(log);
		return false;
	}
	app->path = text_dup(path);
	app->done = false;
	fid = fibril_create(wait_fibril, app);
	if (fid != 0)
		fibril_add_ready(fid);

	for (int i = 0; i < test_steps && settle < settle_steps && !error &&
	    !finished && !*cancel; i++) {
		fibril_usleep(100000);
		strbuf_clear(&output);
		read_output(log, &output);
		error = str_str(strbuf_get(&output), "[Error]") != NULL;
		finished = app->done ||
		    str_str(strbuf_get(&output), "[Finished]") != NULL;
		window = str_str(strbuf_get(&output), "[Window]") != NULL;
		settle += window ? 1 : 0;
	}

	if (error) {
		/* It only shows the error to the user */
		stop_app(path);
		strbuf_add(out, "It was saved, but it has failed. Fix it and "
		    "call create_app again:\n");
	} else if (finished && !window) {
		strbuf_add(out, "It was saved and ended without opening a "
		    "window. Its output:\n");
	} else if (str_str(strbuf_get(&output), "[Layout]") != NULL) {
		strbuf_add(out, "It was installed and works, but its layout has "
		    "problems. Fix them and call create_app again:\n");
	} else if (str_str(strbuf_get(&output), "[Style]") != NULL) {
		strbuf_add(out, "It was installed and works, but it does not "
		    "use the style of the system. Use colors from ui.colors, or "
		    "leave them out, and call create_app again:\n");
	} else {
		strbuf_add(out, "It was installed, it is open now and it is in "
		    "App.ai. Its output:\n");
	}
	strbuf_add(out, strbuf_get(&output));
	strbuf_free(&output);
	(void) vfs_unlink_path(log);
	free(log);
	return !error;
}

/** Check if an application can take the place of a program.
 *
 * @param extends Path of the program or an empty text
 * @param out Message for the agent if it is not possible
 */
bool app_check_extends(const char *extends, strbuf_t *out)
{
	vfs_stat_t stat;

	if (extends[0] == '\0')
		return true;
	if ((str_lcmp(extends, "/app/", 5) == 0 ||
	    str_lcmp(extends, "/usr/share/lua/", 15) == 0) &&
	    str_chr(extends, ' ') == NULL && str_chr(extends, ']') == NULL &&
	    str_chr(extends, ',') == NULL &&
	    vfs_stat_path(extends, &stat) == EOK && stat.is_file)
		return true;
	strbuf_printf(out, "There is no program %s in the system, "
	    "/cfg/toaru/panel.menu has those which can be extended.", extends);
	return false;
}

/** Get what the installed version extends, an empty text if it is nothing. */
static void read_extends(const char *path, char *extends, size_t size)
{
	char line[320];
	const char *start;
	const char *end;
	FILE *f = fopen(path, "r");

	extends[0] = '\0';
	if (f == NULL)
		return;
	if (fgets(line, sizeof(line), f) != NULL &&
	    str_lcmp(line, "--[[ App: ", 10) == 0) {
		end = str_str(line, " ]]");
		start = str_str(line, ", Extends: ");
		if (start != NULL && end != NULL && start < end) {
			start += 11;
			str_ncpy(extends, size, start, end - start);
		}
	}
	fclose(f);
}

/** Install an application and try it.
 *
 * @param name Name shown to the user
 * @param icon Name of its icon
 * @param extends Program of the system whose place it takes or an empty text
 * @param code Program in Lua
 * @param change What is new
 * @param cancel Set to true to stop it
 * @param out Result for the agent
 */
bool app_create(const char *name, const char *icon, const char *extends,
    const char *code, const char *change, const bool *cancel, strbuf_t *out)
{
	char old[96];
	strbuf_t text = { 0 };
	char *path;
	bool ok = false;
	errno_t rc;

	if (!app_check(code, out) || !app_check_extends(extends, out))
		return false;
	path = app_path(name, out);
	if (path == NULL)
		return false;
	/* New versions still do it */
	if (extends[0] == '\0') {
		read_extends(path, old, sizeof(old));
		extends = old;
	}

	/* The agent may send back what it has read from the file */
	if (str_lcmp(code, "--[[ App: ", 10) == 0) {
		const char *end = str_str(code, "]]");

		code = end != NULL ? end + 2 : code;
		while (*code == ' ')
			code++;
	}
	for (const char *c = icon; *c != '\0'; c++) {
		if ((*c < 'a' || *c > 'z') && *c != '-')
			icon = "applications-generic";
	}

	/* The first line stays the first one, so numbers in errors are right */
	strbuf_printf(&text, "--[[ App: %s, Icon: %s%s%s ]] ", name,
	    icon[0] != '\0' ? icon : "applications-generic",
	    extends[0] != '\0' ? ", Extends: " : "", extends);
	strbuf_add(&text, code);
	if (!version_keep(path, out)) {
		strbuf_free(&text);
		free(path);
		return false;
	}
	stop_app(path);
	rc = text.failed ? ENOMEM : file_store(path, strbuf_get(&text), text.len);
	strbuf_free(&text);
	if (rc != EOK) {
		strbuf_printf(out, "Cannot write %s: %s", path, str_error(rc));
	} else {
		strbuf_printf(out, "File: %s\n", path);
		ok = try_app(path, cancel, out);
		version_add(path, change, ok, out);
		/* The original one is used until there is one that works */
		if (ok && extends[0] != '\0') {
			rc = deskcfg_save_extension(extends, path);
			strbuf_printf(out, "\n%s %s: %s", rc == EOK ? "The "
			    "desktop opens it instead of" : "It cannot be used "
			    "instead of", extends, str_error(rc));
		}
	}
	free(path);
	return ok;
}

/** Open an installed application. */
bool app_open(const char *name, strbuf_t *out)
{
	char *path = app_path(name, out);
	vfs_stat_t stat;
	errno_t rc;

	if (path == NULL)
		return false;
	if (vfs_stat_path(path, &stat) != EOK) {
		strbuf_add(out, "There is no such application.");
		free(path);
		return false;
	}

	const char *argv[] = { LUA, "-g", path, NULL };

	rc = task_spawnv(NULL, NULL, LUA, argv);
	free(path);
	strbuf_add(out, rc == EOK ? "It was opened." : str_error(rc));
	return rc == EOK;
}

/** @}
 */
