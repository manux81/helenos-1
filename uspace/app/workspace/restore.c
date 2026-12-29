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
 * @file Opening of a workspace
 *
 * All programs are started at once. As soon as a program opens its window, the
 * window is put to its place, usually before it is visible. When all of them
 * are open, they are ordered as they were.
 */

#include <deskcfg.h>
#include <fibril_synch.h>
#include <restart.h>
#include <stats.h>
#include <stdio.h>
#include <stdlib.h>
#include <str.h>
#include <str_error.h>
#include <vfs/vfs.h>
#include "workspace.h"

enum {
	/** The longest time between checks, microseconds */
	check_period = 100000,
	/** Programs which did not open their windows until then have failed */
	open_limit = 30,
	/** The user can be asked about files which were not saved, seconds */
	close_limit = 60
};

/** Window which should be opened */
typedef struct {
	/** Window or zero */
	sysarg_t id;
	/** It has the right position and size */
	bool placed;
	/** It is minimized or maximized if it should be */
	bool finished;
} target_t;

static FIBRIL_MUTEX_INITIALIZE(added_lock);
static FIBRIL_CONDVAR_INITIALIZE(added_cv);

/** A window was added, there is a reason to check them now. */
void ws_window_added(void *arg, sysarg_t id)
{
	(void) arg;
	(void) id;
	fibril_mutex_lock(&added_lock);
	fibril_condvar_broadcast(&added_cv);
	fibril_mutex_unlock(&added_lock);
}

static void wait_for_window(void)
{
	fibril_mutex_lock(&added_lock);
	(void) fibril_condvar_wait_timeout(&added_cv, &added_lock,
	    check_period);
	fibril_mutex_unlock(&added_lock);
}

static long uptime(void)
{
	struct timespec now;

	getuptime(&now);
	return now.tv_sec;
}

/** Get path of the program or of the script in Lua. */
static const char *program_path(const restart_t *restart)
{
	if (str_cmp(restart->argv[0], "/app/lua") == 0) {
		for (size_t i = 1; i < restart->argc; i++) {
			if (restart->argv[i][0] == '/' &&
			    str_cmp(restart->argv[i - 1], "-r") != 0)
				return restart->argv[i];
		}
	}
	return restart->argv[0];
}

static bool same_path(const char *a, const char *b)
{
	restart_t *ra = NULL;
	restart_t *rb = NULL;
	bool same = restart_parse(a, &ra) == EOK &&
	    restart_parse(b, &rb) == EOK &&
	    str_cmp(program_path(ra), program_path(rb)) == 0;

	restart_free(ra);
	restart_free(rb);
	return same;
}

/** Find out if the startup manager opens the program. */
static bool starts_itself(const char *text)
{
	startup_entry_t entry;
	restart_t *restart;
	bool res;

	if (restart_parse(text, &restart) != EOK)
		return false;
	res = startup_find(program_path(restart), &entry) == EOK &&
	    entry.enabled;
	restart_free(restart);
	return res;
}

/** Start a program as it was described.
 *
 * @param text Description
 * @param task Place to store ID of the task
 * @return EOK on success or an error code
 */
static errno_t run(const char *text, task_id_t *task)
{
	restart_t *restart;
	errno_t rc = restart_parse(text, &restart);

	if (rc != EOK)
		return rc;
	/* The new program gets the directory from us */
	if (restart->cwd[0] == '\0' || vfs_cwd_set(restart->cwd) != EOK)
		(void) vfs_cwd_set("/");
	rc = task_spawnv(task, NULL, restart->argv[0],
	    (const char *const *) restart->argv);
	if (rc != EOK) {
		printf(NAME ": cannot start %s (%s)\n", restart->argv[0],
		    str_error(rc));
	}
	restart_free(restart);
	return rc;
}

static bool is_running(task_id_t task)
{
	stats_task_t *stats = stats_get_task(task);

	free(stats);
	return stats != NULL;
}

/** Find a window which was opened instead of a saved one.
 *
 * @param now What is open
 * @param ws Saved workspace, programs have their new tasks
 * @param window Saved window
 * @param targets Windows which were found already
 * @return Window or zero
 */
static sysarg_t find_window(const ws_t *now, const ws_t *ws,
    const ws_window_t *window, const target_t *targets)
{
	const ws_program_t *program = &ws->programs[window->program];

	for (size_t i = 0; i < now->nwindows; i++) {
		const ws_window_t *w = &now->windows[i];
		const ws_program_t *p = &now->programs[w->program];
		bool used = false;

		for (size_t j = 0; j < ws->nwindows; j++)
			used |= targets[j].id == w->id;
		if (used)
			continue;
		if (p->task == program->task && w->number == window->number)
			return w->id;
		/*
		 * Some programs only tell the one which is already running
		 * to open the window
		 */
		if (program->task == 0 && same_path(p->restart,
		    program->restart))
			return w->id;
	}
	return 0;
}

/** Work on one window which was found. */
static void place(wndmgt_t *wndmgt, const ws_window_t *window,
    target_t *target)
{
	gfx_rect_t rect = window->rect;
	errno_t rc;

	if (!target->placed) {
		rc = wndmgt_place_window(wndmgt, target->id, &rect);
		target->placed = rc != EAGAIN;
		if (target->placed && window->maximized)
			return;
	}
	if (!target->placed || target->finished)
		return;
	/* The program gets the normal size before it is maximized */
	if (window->maximized)
		(void) wndmgt_maximize_window(wndmgt, target->id);
	if (window->minimized)
		(void) wndmgt_minimize_window(wndmgt, target->id);
	target->finished = true;
}

/** Order windows as they were. */
static void order(wndmgt_t *wndmgt, const ws_t *ws, const target_t *targets)
{
	sysarg_t active = 0;

	for (size_t i = 0; i < ws->nwindows; i++) {
		if (targets[i].id == 0 || ws->windows[i].minimized)
			continue;
		(void) wndmgt_activate_window(wndmgt, 0, targets[i].id);
		if (ws->windows[i].active)
			active = targets[i].id;
	}
	if (active != 0)
		(void) wndmgt_activate_window(wndmgt, 0, active);
}

/** Close windows which are not in the workspace.
 *
 * Programs can ask the user to save files or stay open.
 *
 * @param wndmgt Window management session
 * @param ws Workspace which is going to be opened
 */
static void close_others(wndmgt_t *wndmgt, const ws_t *ws)
{
	long end = uptime() + close_limit;
	bool asked = false;
	ws_t now;

	while (uptime() < end && ws_capture(wndmgt, &now) == EOK) {
		size_t open = 0;

		for (size_t i = 0; i < now.nwindows; i++) {
			const char *text = now.programs[
			    now.windows[i].program].restart;
			bool found = false;

			for (size_t j = 0; j < ws->nprograms; j++)
				found |= str_cmp(ws->programs[j].restart,
				    text) == 0;
			if (found)
				continue;
			open++;
			if (!asked) {
				(void) wndmgt_close_window(wndmgt,
				    now.windows[i].id);
			}
		}
		ws_free(&now);
		if (open == 0)
			return;
		asked = true;
		fibril_usleep(check_period);
	}
}

/** Start programs which are not running.
 *
 * @param wndmgt Window management session
 * @param ws Workspace, tasks are stored there
 * @param boot The startup manager starts some of them
 */
static void start_programs(wndmgt_t *wndmgt, const ws_t *ws, bool boot)
{
	ws_t now;

	if (ws_capture(wndmgt, &now) != EOK)
		return;
	for (size_t i = 0; i < ws->nprograms; i++) {
		ws_program_t *program = &ws->programs[i];
		size_t j;

		program->task = 0;
		for (j = 0; j < now.nprograms; j++) {
			if (str_cmp(now.programs[j].restart,
			    program->restart) == 0) {
				/* Each one is there only once */
				now.programs[j].restart[0] = '\0';
				program->task = now.programs[j].task;
				break;
			}
		}
		if (j < now.nprograms || (boot &&
		    starts_itself(program->restart)))
			continue;
		if (run(program->restart, &program->task) != EOK)
			program->task = 0;
	}
	ws_free(&now);
	(void) vfs_cwd_set("/");
}

/** Open a workspace.
 *
 * @param wndmgt Window management session
 * @param ws Workspace
 * @param boot It is the start of the desktop, otherwise other windows are
 *             closed first
 * @return EOK on success, ETIMEOUT if some windows did not open or an error
 *         code
 */
errno_t ws_restore(wndmgt_t *wndmgt, const ws_t *ws, bool boot)
{
	target_t *targets = calloc(ws->nwindows + 1, sizeof(target_t));
	long end;
	size_t left = ws->nwindows;
	ws_t now;

	if (targets == NULL)
		return ENOMEM;
	if (!boot)
		close_others(wndmgt, ws);
	start_programs(wndmgt, ws, boot);

	end = uptime() + open_limit;
	while (left > 0 && uptime() < end) {
		wait_for_window();
		for (size_t i = 0; i < ws->nprograms; i++) {
			if (ws->programs[i].task != 0 &&
			    !is_running(ws->programs[i].task))
				ws->programs[i].task = 0;
		}
		if (ws_capture(wndmgt, &now) != EOK)
			break;
		left = 0;
		for (size_t i = 0; i < ws->nwindows; i++) {
			const ws_window_t *window = &ws->windows[i];

			if (targets[i].id == 0) {
				targets[i].id = find_window(&now, ws, window,
				    targets);
			}
			if (targets[i].id != 0)
				place(wndmgt, window, &targets[i]);
			left += !targets[i].finished;
		}
		ws_free(&now);
	}
	order(wndmgt, ws, targets);
	free(targets);
	return left > 0 ? ETIMEOUT : EOK;
}

/** @}
 */
