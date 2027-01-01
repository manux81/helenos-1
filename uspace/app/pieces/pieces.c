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

/** @addtogroup pieces
 * @{
 */
/**
 * @file Parts of windows which can be taken out of them
 *
 * The display server makes live copies of any part of a window. This program
 * asks applications what their windows consist of, so that the user can take a
 * graph or a value at once. When a piece was put somewhere, it starts a program
 * which asks what to do with it.
 */

#include <errno.h>
#include <fibril.h>
#include <port.h>
#include <stdio.h>
#include <stdlib.h>
#include <str.h>
#include <task.h>
#include <wndmgt.h>

#define NAME    "pieces"
#define LUA     "/app/lua"
#define SCRIPT  "/usr/share/lua/piece.lua"

/** Windows of a task */
typedef struct {
	task_id_t task;
	size_t count;
	struct {
		sysarg_t id;
		char *caption;
	} windows[16];
} job_t;

static wndmgt_t *wndmgt;

/** Get the number at the start of a text and move behind the tab after it. */
static int next_number(const char **text)
{
	int value = strtol(*text, NULL, 10);
	const char *tab = str_chr(*text, '\t');

	*text = tab != NULL ? tab + 1 : *text + str_size(*text);
	return value;
}

/** Tell the display server about parts of a window.
 *
 * @param job Windows of the application
 * @param caption Title of the window
 * @param rects Parts
 * @param count Number of them
 */
static void use_parts(job_t *job, const char *caption, const gfx_rect_t *rects,
    size_t count)
{
	for (size_t i = 0; i < job->count && count > 0; i++) {
		if (job->count == 1 ||
		    str_cmp(job->windows[i].caption, caption) == 0) {
			(void) wndmgt_set_parts(wndmgt, job->windows[i].id,
			    rects, count);
			break;
		}
	}
}

/** Read an answer of an application: lines with fields separated by tabs. */
static void parse(job_t *job, char *text)
{
	gfx_rect_t rects[WNDMGT_MAX_PARTS];
	const char *caption = "";
	size_t count = 0;
	char *line = text;

	while (line != NULL && *line != '\0') {
		char *end = str_chr(line, '\n');
		const char *pos = line;

		if (end != NULL)
			*end++ = '\0';
		if (str_lcmp(line, "Window\t", 7) == 0) {
			use_parts(job, caption, rects, count);
			caption = line + 7;
			count = 0;
		} else if (count < WNDMGT_MAX_PARTS) {
			gfx_rect_t *rect = &rects[count++];

			rect->p0.x = next_number(&pos);
			rect->p0.y = next_number(&pos);
			rect->p1.x = rect->p0.x + next_number(&pos);
			rect->p1.y = rect->p0.y + next_number(&pos);
		}
		line = end;
	}
	use_parts(job, caption, rects, count);
}

/** Ask an application. A slow one does not stop others. */
static errno_t job_fibril(void *arg)
{
	const port_request_t request = { .command = "parts" };
	job_t *job = arg;
	char *answer;

	if (port_call(job->task, &request, &answer) == EOK && answer != NULL)
		parse(job, answer);
	free(answer);
	for (size_t i = 0; i < job->count; i++)
		free(job->windows[i].caption);
	free(job);
	return EOK;
}

/** Ask all applications what their windows consist of. */
static errno_t lift_fibril(void *arg)
{
	enum { max_jobs = 64 };
	job_t *jobs[max_jobs];
	size_t njobs = 0;
	wndmgt_window_list_t *list;

	(void) arg;
	if (wndmgt_get_window_list(wndmgt, &list) != EOK)
		return EOK;
	for (size_t i = 0; i < list->nwindows; i++) {
		wndmgt_window_info_t *info;
		size_t j = 0;

		if (wndmgt_get_window_info(wndmgt, list->windows[i], &info) !=
		    EOK)
			continue;
		while (j < njobs && jobs[j]->task != info->task_id)
			j++;
		if (j == njobs && njobs < max_jobs) {
			jobs[j] = calloc(1, sizeof(job_t));
			if (jobs[j] != NULL)
				jobs[njobs++]->task = info->task_id;
		}
		if (j < njobs && jobs[j]->count < 16) {
			size_t n = jobs[j]->count;

			jobs[j]->windows[n].caption = str_dup(info->caption);
			jobs[j]->windows[n].id = list->windows[i];
			if (jobs[j]->windows[n].caption != NULL)
				jobs[j]->count++;
		}
		wndmgt_free_window_info(info);
	}
	wndmgt_free_window_list(list);

	for (size_t i = 0; i < njobs; i++) {
		fid_t fid = fibril_create(job_fibril, jobs[i]);

		if (fid != 0)
			fibril_add_ready(fid);
		else
			free(jobs[i]);
	}
	return EOK;
}

/** The user wants to take something. */
static void on_lift(void *arg)
{
	fid_t fid = fibril_create(lift_fibril, NULL);

	(void) arg;
	if (fid != 0)
		fibril_add_ready(fid);
}

/** Ask what to do with a piece. */
static void on_piece(void *arg, sysarg_t id)
{
	char number[24];

	(void) arg;
	(void) snprintf(number, sizeof(number), "%zu", (size_t) id);
	if (task_spawnl(NULL, NULL, LUA, LUA, "-g", SCRIPT, number, NULL) !=
	    EOK)
		printf(NAME ": cannot start " LUA "\n");
}

static wndmgt_cb_t callbacks = {
	.lift = on_lift,
	.piece = on_piece
};

int main(int argc, char *argv[])
{
	(void) argc;
	(void) argv;
	if (wndmgt_open(WNDMGT_DEFAULT, &callbacks, NULL, &wndmgt) != EOK) {
		printf(NAME ": there is no display server\n");
		return 1;
	}
	task_retval(0);
	async_manager();
	return 0;
}

/** @}
 */
