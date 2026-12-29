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
 * @file State of the workspace and files where it is saved
 *
 * The file is a text. For each program there is line "program" and lines which
 * say how to start it, for each window line "window". The last line is "end",
 * so it is possible to find out that the file is complete. Everything is saved
 * twice for the case that the computer is turned off meanwhile.
 */

#include <deskcfg.h>
#include <dirent.h>
#include <qsort.h>
#include <restart.h>
#include <stdio.h>
#include <stdlib.h>
#include <str.h>
#include <time.h>
#include <types/display/wndparams.h>
#include <vfs/vfs.h>
#include "workspace.h"

#define HEADER "workspace 1\n"

/** They are not a part of the work of the user */
static const char *const ignored[] = {
	"/app/shutdown-dlg",
	"/app/startup",
	"/app/sysinst",
	"/app/toarudesk",
	"/app/workspace",
	"/usr/share/lua/print-file.lua",
	"/usr/share/lua/settings-ask.lua",
	"/usr/share/lua/startup-ask.lua",
	"/usr/share/lua/workspaces.lua"
};

/** Find out if a program should not be opened again. */
static bool is_ignored(const char *text)
{
	restart_t *restart;
	bool res = false;

	if (restart_parse(text, &restart) != EOK)
		return true;
	for (size_t i = 0; i < restart->argc; i++) {
		for (size_t j = 0; j < sizeof(ignored) / sizeof(ignored[0]);
		    j++)
			res |= str_cmp(restart->argv[i], ignored[j]) == 0;
		/* Arguments after the script are not programs */
		if (i > 0 && restart->argv[i][0] == '/')
			break;
	}
	restart_free(restart);
	return res;
}

/** Add a window and its program.
 *
 * @param ws Workspace
 * @param info Information about the window
 * @param window Window without the program
 * @param restart How to start the program, it is taken over
 * @return EOK on success or ENOMEM
 */
static errno_t add_window(ws_t *ws, const wndmgt_window_info_t *info,
    ws_window_t *window, char *restart)
{
	ws_program_t *programs;
	ws_window_t *windows;
	size_t i;

	for (i = 0; i < ws->nprograms; i++) {
		if (ws->programs[i].task == info->task_id)
			break;
	}
	if (i == ws->nprograms) {
		programs = realloc(ws->programs, (i + 1) *
		    sizeof(ws_program_t));
		if (programs == NULL) {
			free(restart);
			return ENOMEM;
		}
		ws->programs = programs;
		programs[i].task = info->task_id;
		programs[i].restart = restart;
		ws->nprograms++;
	} else {
		free(restart);
	}
	windows = realloc(ws->windows, (ws->nwindows + 1) *
	    sizeof(ws_window_t));
	if (windows == NULL)
		return ENOMEM;
	ws->windows = windows;
	window->program = i;
	windows[ws->nwindows++] = *window;
	return EOK;
}

/** Find out what is open.
 *
 * @param wndmgt Window management session
 * @param ws Place to store it
 * @return EOK on success or an error code
 */
errno_t ws_capture(wndmgt_t *wndmgt, ws_t *ws)
{
	const unsigned other = wndf_popup | wndf_nofocus | wndf_topmost |
	    wndf_system | wndf_avoid | wndf_bottom;
	wndmgt_window_list_t *list;
	wndmgt_window_info_t *info;
	char *restart;
	errno_t rc;

	*ws = (ws_t) { };
	rc = wndmgt_get_window_list(wndmgt, &list);
	if (rc != EOK)
		return rc;
	/* The first one is on the top */
	for (size_t i = list->nwindows; rc == EOK && i > 0; i--) {
		ws_window_t window = { .id = list->windows[i - 1] };

		if (wndmgt_get_window_info(wndmgt, window.id, &info) != EOK)
			continue;
		if ((info->flags & other) == 0 &&
		    wndmgt_get_window_restart(wndmgt, window.id, &window.rect,
		    &restart) == EOK) {
			window.minimized = (info->flags & wndf_minimized) != 0;
			window.maximized = (info->flags & wndf_maximized) != 0;
			window.active = info->nfocus > 0;
			if (is_ignored(restart))
				free(restart);
			else
				rc = add_window(ws, info, &window, restart);
		}
		wndmgt_free_window_info(info);
	}
	wndmgt_free_window_list(list);

	/* Windows with a lower number were opened before */
	for (size_t i = 0; i < ws->nwindows; i++) {
		for (size_t j = 0; j < ws->nwindows; j++) {
			if (ws->windows[j].program == ws->windows[i].program &&
			    ws->windows[j].id < ws->windows[i].id)
				ws->windows[i].number++;
		}
	}
	if (rc != EOK)
		ws_free(ws);
	return rc;
}

/** Free contents of a workspace. */
void ws_free(ws_t *ws)
{
	for (size_t i = 0; i < ws->nprograms; i++)
		free(ws->programs[i].restart);
	free(ws->programs);
	free(ws->windows);
	*ws = (ws_t) { };
}

/** Write a workspace as text.
 *
 * @param ws Workspace
 * @return New string or @c NULL if out of memory
 */
char *ws_format(const ws_t *ws)
{
	size_t size = 100 + ws->nwindows * 160;
	size_t pos;
	char *text;

	for (size_t i = 0; i < ws->nprograms; i++)
		size += str_size(ws->programs[i].restart) + 40;
	text = malloc(size);
	if (text == NULL)
		return NULL;

	/* str_cpy() would replace ends of lines */
	pos = snprintf(text, size, "%s", HEADER);
	for (size_t i = 0; i < ws->nprograms; i++) {
		const char *restart = ws->programs[i].restart;
		size_t len = str_size(restart);
		size_t lines = 0;

		for (size_t j = 0; j < len; j++)
			lines += restart[j] == '\n';
		pos += snprintf(text + pos, size - pos, "program %zu\n",
		    lines);
		memcpy(text + pos, restart, len);
		pos += len;
	}
	for (size_t i = 0; i < ws->nwindows; i++) {
		const ws_window_t *w = &ws->windows[i];

		pos += snprintf(text + pos, size - pos, "window %zu %zu %d %d "
		    "%d %d %d %d %d\n", w->program, w->number,
		    (int) w->rect.p0.x, (int) w->rect.p0.y,
		    (int) w->rect.p1.x, (int) w->rect.p1.y, w->minimized,
		    w->maximized, w->active);
	}
	(void) snprintf(text + pos, size - pos, "end\n");
	return text;
}

/** Skip a word at the beginning of a line.
 *
 * @return @c true if it was there
 */
static bool skip_word(const char **text, const char *word)
{
	size_t len = str_size(word);

	if (str_lcmp(*text, word, len) != 0)
		return false;
	*text += len;
	return true;
}

static errno_t parse_program(const char **text, ws_t *ws)
{
	ws_program_t *programs;
	char *end;
	unsigned long lines = strtoul(*text, &end, 10);
	const char *start = end + 1;
	const char *cur = start;
	char *restart;

	if (*end != '\n')
		return EINVAL;
	for (; lines > 0; lines--) {
		while (*cur != '\n' && *cur != '\0')
			cur++;
		if (*cur == '\0')
			return EINVAL;
		cur++;
	}
	programs = realloc(ws->programs, (ws->nprograms + 1) *
	    sizeof(ws_program_t));
	if (programs == NULL)
		return ENOMEM;
	ws->programs = programs;
	restart = calloc(1, cur - start + 1);
	if (restart == NULL)
		return ENOMEM;
	memcpy(restart, start, cur - start);
	programs[ws->nprograms++] = (ws_program_t) { .restart = restart };
	*text = cur;
	return EOK;
}

static errno_t parse_window(const char **text, ws_t *ws)
{
	ws_window_t *windows;
	const char *cur = *text;
	long values[9];
	char *end;

	for (size_t i = 0; i < 9; i++) {
		values[i] = strtol(cur, &end, 10);
		if (end == cur)
			return EINVAL;
		cur = end;
	}
	if (*cur != '\n' || values[0] < 0 ||
	    (size_t) values[0] >= ws->nprograms)
		return EINVAL;
	windows = realloc(ws->windows, (ws->nwindows + 1) *
	    sizeof(ws_window_t));
	if (windows == NULL)
		return ENOMEM;
	ws->windows = windows;
	windows[ws->nwindows++] = (ws_window_t) {
		.program = values[0],
		.number = values[1],
		.rect = { { values[2], values[3] }, { values[4], values[5] } },
		.minimized = values[6] != 0,
		.maximized = values[7] != 0,
		.active = values[8] != 0
	};
	*text = cur + 1;
	return EOK;
}

/** Read a workspace from text.
 *
 * @param text Result of ws_format()
 * @param ws Place to store it
 * @return EOK on success, EINVAL if the text is not complete or ENOMEM
 */
errno_t ws_parse(const char *text, ws_t *ws)
{
	errno_t rc = EOK;

	*ws = (ws_t) { };
	if (!skip_word(&text, HEADER))
		return EINVAL;
	while (rc == EOK && !skip_word(&text, "end\n")) {
		if (skip_word(&text, "program "))
			rc = parse_program(&text, ws);
		else if (skip_word(&text, "window "))
			rc = parse_window(&text, ws);
		else
			rc = EINVAL;
	}
	if (rc != EOK)
		ws_free(ws);
	return rc;
}

/** Save text of a workspace.
 *
 * @param dir Directory
 * @param text Result of ws_format()
 * @return EOK on success or an error code
 */
errno_t ws_write(const char *dir, const char *text)
{
	static const char *const suffixes[] = { "bak", "txt" };
	char path[ws_max_file];
	errno_t rc = EOK;

	for (int i = 0; rc == EOK && i < 2; i++) {
		(void) snprintf(path, sizeof(path), "%s/workspace.%s", dir,
		    suffixes[i]);
		rc = session_write_file(path, text, str_size(text));
	}
	return rc;
}

/** Load a workspace.
 *
 * @param dir Directory
 * @param ws Place to store it
 * @return EOK on success, ENOENT if it does not exist or an error code
 */
errno_t ws_read(const char *dir, ws_t *ws)
{
	static const char *const suffixes[] = { "txt", "bak" };
	char path[ws_max_file];
	errno_t rc = ENOENT;
	void *text;
	size_t size;

	for (int i = 0; rc != EOK && i < 2; i++) {
		(void) snprintf(path, sizeof(path), "%s/workspace.%s", dir,
		    suffixes[i]);
		rc = session_read(path, &text, &size);
		if (rc != EOK)
			continue;
		rc = ws_parse(text, ws);
		free(text);
	}
	return rc;
}

/** Find out if it is possible to use a name of a workspace as a file name. */
bool ws_name_valid(const char *name)
{
	size_t len = str_size(name);

	if (len == 0 || len > ws_max_name || name[0] == '.' ||
	    name[0] == ' ' || name[0] == '-' || name[len - 1] == ' ' ||
	    name[len - 1] == '.')
		return false;
	for (size_t i = 0; i < len; i++) {
		unsigned char c = name[i];

		if (c < ' ' || c > '~' || str_chr("/\\:*?\"<>|", c) != NULL)
			return false;
	}
	return true;
}

/** Get directory of a workspace with a name.
 *
 * @param name Name or an empty string to get the directory with all of them
 * @param path Place to store it
 * @param size Size of @a path
 * @return EOK on success or an error code
 */
errno_t ws_named_dir(const char *name, char *path, size_t size)
{
	size_t len;
	errno_t rc = session_dir(NAMED_DIR, path, size);

	if (rc != EOK || name[0] == '\0')
		return rc;
	len = str_size(path);
	if (snprintf(path + len, size - len, "/%s" NAMED_SUFFIX, name) >=
	    (int) (size - len))
		return ELIMIT;
	return EOK;
}

/** Remove files from a directory of a workspace.
 *
 * @param dir Directory
 * @param keep Text with paths of files which should stay or @c NULL
 */
static void clean_dir(const char *dir, const char *keep)
{
	char path[ws_max_file];
	struct dirent *entry;
	bool again = true;
	DIR *d;

	/* The directory should not be changed while it is read */
	while (again) {
		again = false;
		d = opendir(dir);
		if (d == NULL)
			return;
		while (!again && (entry = readdir(d)) != NULL) {
			(void) snprintf(path, sizeof(path), "%s/%s", dir,
			    entry->d_name);
			again = keep == NULL || (str_str(entry->d_name,
			    ".dat") != NULL && str_str(keep, path) == NULL);
		}
		closedir(d);
		if (again && vfs_unlink_path(path) != EOK)
			return;
	}
}

/** Copy files with state of a program, so that nobody changes them.
 *
 * @param program Program, its arguments are changed
 * @param from Directory with state of running programs
 * @param dir Directory of the workspace
 * @param stamp Beginning of names of new files
 * @param count Number of files, it is increased
 * @return EOK on success or an error code
 */
static errno_t copy_state(ws_program_t *program, const char *from,
    const char *dir, unsigned long stamp, unsigned *count)
{
	char path[ws_max_file];
	restart_t *restart;
	char *text;
	void *data;
	size_t size;
	errno_t rc;

	rc = restart_parse(program->restart, &restart);
	if (rc != EOK)
		return rc;
	for (size_t i = 1; rc == EOK && i < restart->argc; i++) {
		if (str_lcmp(restart->argv[i], from, str_length(from)) != 0 ||
		    session_read(restart->argv[i], &data, &size) != EOK)
			continue;
		(void) snprintf(path, sizeof(path), "%s/%lu-%u.dat", dir,
		    stamp, ++*count);
		rc = session_write_file(path, data, size);
		free(data);
		text = str_dup(path);
		if (text == NULL) {
			rc = ENOMEM;
		} else {
			free(restart->argv[i]);
			restart->argv[i] = text;
		}
	}
	text = rc == EOK ? restart_format(restart->cwd,
	    (const char *const *) restart->argv) : NULL;
	if (text != NULL) {
		free(program->restart);
		program->restart = text;
	} else if (rc == EOK) {
		rc = ENOMEM;
	}
	restart_free(restart);
	return rc;
}

/** Save a workspace under a name.
 *
 * @param name Name, a workspace with the same name is replaced
 * @param ws Workspace
 * @return EOK on success or an error code
 */
errno_t ws_save_named(const char *name, const ws_t *ws)
{
	char dir[ws_max_path];
	char from[ws_max_path];
	struct timespec now;
	unsigned count = 0;
	char *text;
	ws_t copy;
	errno_t rc;

	if (!ws_name_valid(name))
		return EINVAL;
	rc = ws_named_dir(name, dir, sizeof(dir));
	if (rc == EOK)
		rc = session_dir(SESSION_DIR, from, sizeof(from));
	if (rc != EOK)
		return rc;
	rc = vfs_link_path(dir, KIND_DIRECTORY, NULL);
	if (rc != EOK && rc != EEXIST)
		return rc;

	text = ws_format(ws);
	if (text == NULL)
		return ENOMEM;
	rc = ws_parse(text, &copy);
	free(text);
	if (rc != EOK)
		return rc;

	getrealtime(&now);
	for (size_t i = 0; rc == EOK && i < copy.nprograms; i++) {
		rc = copy_state(&copy.programs[i], from, dir,
		    (unsigned long) now.tv_sec, &count);
	}
	text = rc == EOK ? ws_format(&copy) : NULL;
	ws_free(&copy);
	if (text == NULL)
		return rc == EOK ? ENOMEM : rc;
	rc = ws_write(dir, text);
	/* Files of the previous version are not needed only now */
	if (rc == EOK)
		clean_dir(dir, text);
	free(text);
	return rc;
}

/** Load a workspace saved under a name. */
errno_t ws_load_named(const char *name, ws_t *ws)
{
	char dir[ws_max_path];
	errno_t rc;

	if (!ws_name_valid(name))
		return EINVAL;
	rc = ws_named_dir(name, dir, sizeof(dir));
	return rc == EOK ? ws_read(dir, ws) : rc;
}

/** Delete a workspace saved under a name. */
errno_t ws_delete_named(const char *name)
{
	char dir[ws_max_path];
	errno_t rc;

	if (!ws_name_valid(name))
		return EINVAL;
	rc = ws_named_dir(name, dir, sizeof(dir));
	if (rc != EOK)
		return rc;
	clean_dir(dir, NULL);
	return vfs_unlink_path(dir);
}

/** @}
 */
