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

/** @addtogroup workspace
 * @{
 */
/**
 * @file Workspace manager
 *
 * The startup manager starts it with the desktop. It opens windows which were
 * open the last time and then it saves what is open whenever it changes, so
 * nothing is lost even if the computer is turned off without a shutdown.
 *
 * It also works as a command which saves and opens workspaces with names.
 */

#include <deskcfg.h>
#include <dirent.h>
#include <fibril.h>
#include <inttypes.h>
#include <stats.h>
#include <stdio.h>
#include <stdlib.h>
#include <str.h>
#include <str_error.h>
#include <task.h>
#include <vfs/vfs.h>
#include "workspace.h"

/** Task of the manager */
#define RUNNING "/tmp/workspace.run"
/** How many times the last workspace was opened without success */
#define TRIES "workspace.tries"
/** The workspace which could not be opened */
#define FAILED "Last Session"

enum {
	/** Seconds between checks */
	watch_period = 3,
	/** The desktop works, seconds after windows were opened */
	settled = 10,
	/** It is better not to open it after so many times */
	max_tries = 3,
	max_unused = 64
};

/** Files which nobody needed during the last check */
static char *unused[max_unused];

static wndmgt_cb_t wndmgt_cb = {
	.window_added = ws_window_added
};

static void print_syntax(void)
{
	printf("Save open windows with their contents and open them again.\n"
	    "Syntax:\n"
	    "  %s list              show names of saved workspaces\n"
	    "  %s save <name>       save what is open now\n"
	    "  %s open <name>       close other windows and open it\n"
	    "  %s delete <name>     delete it\n"
	    "  %s show [<name>]     show what is in it or what is open\n",
	    NAME, NAME, NAME, NAME, NAME);
}

/** Find out if there is another manager and write that there is this one. */
static bool is_alone(void)
{
	stats_task_t *stats = NULL;
	task_id_t id = 0;
	char line[32];
	FILE *f = fopen(RUNNING, "r");

	if (f != NULL) {
		if (fgets(line, sizeof(line), f) != NULL)
			id = strtoull(line, NULL, 10);
		(void) fclose(f);
	}
	if (id != 0 && id != task_get_id())
		stats = stats_get_task(id);
	free(stats);
	if (stats != NULL)
		return false;
	f = fopen(RUNNING, "w");
	if (f != NULL) {
		(void) fprintf(f, "%" PRIu64 "\n", task_get_id());
		(void) fclose(f);
	}
	return true;
}

/** Find out if a file is needed by an open or saved program. */
static bool is_needed(const char *path, const char *open, const char *saved)
{
	return str_str(open, path) != NULL ||
	    (saved != NULL && str_str(saved, path) != NULL);
}

/** Remove files with state which nobody needs.
 *
 * A program writes a file first and then says that it needs it, therefore the
 * file is removed when it was not needed twice.
 *
 * @param dir Directory with files
 * @param open Text of the open workspace
 * @param saved Text of the saved workspace or @c NULL
 */
static void clean_state(const char *dir, const char *open, const char *saved)
{
	char *found[max_unused] = { NULL };
	char path[ws_max_file];
	struct dirent *entry;
	size_t count = 0;
	DIR *d = opendir(dir);

	if (d == NULL)
		return;
	while (count < max_unused && (entry = readdir(d)) != NULL) {
		if (str_str(entry->d_name, ".dat") == NULL)
			continue;
		(void) snprintf(path, sizeof(path), "%s/%s", dir,
		    entry->d_name);
		if (!is_needed(path, open, saved)) {
			found[count] = str_dup(path);
			if (found[count] != NULL)
				count++;
		}
	}
	closedir(d);

	for (size_t i = 0; i < max_unused; i++) {
		for (size_t j = 0; unused[i] != NULL && j < count; j++) {
			if (found[j] != NULL &&
			    str_cmp(unused[i], found[j]) == 0) {
				(void) vfs_unlink_path(found[j]);
				free(found[j]);
				found[j] = NULL;
			}
		}
	}
	for (size_t i = 0; i < max_unused; i++) {
		free(unused[i]);
		unused[i] = found[i];
	}
}

/** Open what was open the last time. */
static void open_last(wndmgt_t *wndmgt, const char *dir)
{
	unsigned long tries = 0;
	char text[16];
	ws_t ws;

	if (ws_read(dir, &ws) != EOK)
		return;
	if (ws.nwindows == 0) {
		ws_free(&ws);
		return;
	}
	if (deskcfg_load_value(TRIES, text, sizeof(text)) == EOK)
		tries = strtoul(text, NULL, 10);
	if (tries >= max_tries) {
		/* The system did not survive it, but do not lose anything */
		printf(NAME ": the last workspace was not opened, it is saved "
		    "as \"" FAILED "\"\n");
		(void) ws_save_named(FAILED, &ws);
		(void) deskcfg_save_value(TRIES, NULL);
		ws_free(&ws);
		return;
	}
	(void) snprintf(text, sizeof(text), "%lu", tries + 1);
	(void) deskcfg_save_value(TRIES, text);
	if (ws_restore(wndmgt, &ws, true) != EOK)
		printf(NAME ": some windows were not opened\n");
	ws_free(&ws);
	fibril_sleep(settled);
	(void) deskcfg_save_value(TRIES, NULL);
}

/** Save what is open whenever it changes. */
static int watch(wndmgt_t *wndmgt, const char *dir)
{
	char *saved = NULL;
	char *last = NULL;
	char *text;
	ws_t ws;

	while (true) {
		if (!session_enabled()) {
			/* The user does not want it to be on the disk */
			if (saved == NULL || saved[0] != '\0') {
				(void) ws_capture(wndmgt, &ws);
				ws_free(&ws);
				text = ws_format(&ws);
				if (text != NULL)
					(void) ws_write(dir, text);
				free(text);
				free(saved);
				saved = str_dup("");
			}
			clean_state(dir, "", NULL);
			fibril_sleep(watch_period);
			continue;
		}
		if (ws_capture(wndmgt, &ws) != EOK)
			break;
		text = ws_format(&ws);
		ws_free(&ws);
		if (text == NULL)
			break;
		/* Windows can be still moving */
		if (last != NULL && str_cmp(last, text) == 0) {
			if ((saved == NULL || str_cmp(saved, text) != 0) &&
			    ws_write(dir, text) == EOK) {
				free(saved);
				saved = str_dup(text);
			}
			clean_state(dir, text, saved);
		}
		free(last);
		last = text;
		fibril_sleep(watch_period);
	}
	free(saved);
	free(last);
	return 1;
}

static int manager(wndmgt_t *wndmgt)
{
	char dir[ws_max_path];
	errno_t rc;

	if (!is_alone()) {
		printf(NAME ": it is already running\n");
		return 0;
	}
	rc = session_dir(SESSION_DIR, dir, sizeof(dir));
	if (rc != EOK) {
		printf(NAME ": there is no disk with configuration\n");
		return 1;
	}
	if (session_enabled())
		open_last(wndmgt, dir);
	return watch(wndmgt, dir);
}

static errno_t list_names(void)
{
	char dir[ws_max_path];
	struct dirent *entry;
	errno_t rc;
	DIR *d;

	rc = ws_named_dir("", dir, sizeof(dir));
	if (rc != EOK)
		return rc;
	d = opendir(dir);
	if (d == NULL)
		return EIO;
	while ((entry = readdir(d)) != NULL) {
		char *end = str_str(entry->d_name, NAMED_SUFFIX);

		if (end == NULL)
			continue;
		*end = '\0';
		printf("%s\n", entry->d_name);
	}
	closedir(d);
	return EOK;
}

/** Print a workspace as it is written in the file. */
static errno_t show(const ws_t *ws)
{
	char *text = ws_format(ws);

	if (text == NULL)
		return ENOMEM;
	printf("%s", text);
	free(text);
	return EOK;
}

/** Open a workspace and save the current one, so that it is possible to go
 * back.
 */
static errno_t open_named(wndmgt_t *wndmgt, const char *name)
{
	ws_t before;
	ws_t ws;
	errno_t rc;

	rc = ws_load_named(name, &ws);
	if (rc != EOK)
		return rc;
	if (str_cmp(name, PREVIOUS) != 0 &&
	    ws_capture(wndmgt, &before) == EOK) {
		if (before.nwindows > 0)
			(void) ws_save_named(PREVIOUS, &before);
		ws_free(&before);
	}
	rc = ws_restore(wndmgt, &ws, false);
	ws_free(&ws);
	return rc;
}

/** Run a command.
 *
 * @return EOK on success, ENOTSUP if there is no such command or an error code
 */
static errno_t command(wndmgt_t *wndmgt, const char *cmd, const char *name)
{
	errno_t rc;
	ws_t ws;

	if (str_cmp(cmd, "list") == 0 && name == NULL)
		return list_names();
	if (str_cmp(cmd, "show") == 0) {
		rc = name != NULL ? ws_load_named(name, &ws) :
		    ws_capture(wndmgt, &ws);
		if (rc != EOK)
			return rc;
		rc = show(&ws);
		ws_free(&ws);
		return rc;
	}
	if (name == NULL)
		return ENOTSUP;
	if (str_cmp(cmd, "delete") == 0)
		return ws_delete_named(name);
	if (str_cmp(cmd, "open") == 0)
		return open_named(wndmgt, name);
	if (str_cmp(cmd, "save") == 0) {
		rc = ws_capture(wndmgt, &ws);
		if (rc != EOK)
			return rc;
		rc = ws_save_named(name, &ws);
		ws_free(&ws);
		return rc;
	}
	return ENOTSUP;
}

int main(int argc, char *argv[])
{
	wndmgt_t *wndmgt;
	errno_t rc;

	if (argc < 2 || argc > 3) {
		print_syntax();
		return 1;
	}
	rc = wndmgt_open(WNDMGT_DEFAULT, &wndmgt_cb, NULL, &wndmgt);
	if (rc != EOK) {
		printf(NAME ": the desktop is not running\n");
		return 1;
	}
	if (str_cmp(argv[1], "-d") == 0) {
		task_retval(0);
		return manager(wndmgt);
	}
	rc = command(wndmgt, argv[1], argc > 2 ? argv[2] : NULL);
	if (rc == ENOTSUP) {
		print_syntax();
		return 1;
	}
	if (rc == EINVAL && argc > 2 && !ws_name_valid(argv[2]))
		printf(NAME ": this name cannot be used\n");
	else if (rc != EOK)
		printf(NAME ": %s\n", str_error(rc));
	return rc == EOK ? 0 : 1;
}

/** @}
 */
