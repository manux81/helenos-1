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

/** @addtogroup preview
 * @{
 */
/**
 * @file Recently opened files
 */

#include <dirent.h>
#include <errno.h>
#include <mem.h>
#include <stdio.h>
#include <stdlib.h>
#include <str.h>
#include <vfs/vfs.h>
#include "preview.h"

enum {
	path_size = 1024
};

/** Get name of the file with the list.
 *
 * It is on the first volume, or in the memory if there is not any.
 *
 * @param create Create the directory
 */
static bool list_path(char *path, size_t size, bool create)
{
	DIR *vol = opendir("/vol");
	struct dirent *entry = vol != NULL ? readdir(vol) : NULL;
	char dir[path_size];
	vfs_stat_t stat;

	snprintf(dir, sizeof(dir), "%s%s/Preview", entry != NULL ? "/vol/" :
	    "/tmp", entry != NULL ? entry->d_name : "");
	if (vol != NULL)
		closedir(vol);
	if (vfs_stat_path(dir, &stat) != EOK && (!create ||
	    vfs_link_path(dir, KIND_DIRECTORY, NULL) != EOK))
		return false;
	return snprintf(path, size, "%s/recent.txt", dir) < (int) size;
}

/** Read the list. */
void recent_load(app_t *app)
{
	char path[path_size];
	char line[path_size];
	FILE *f;

	if (!list_path(path, sizeof(path), false))
		return;
	f = fopen(path, "r");
	if (f == NULL)
		return;
	while (app->nrecent < max_recent && fgets(line, sizeof(line), f) !=
	    NULL) {
		size_t len = str_size(line);

		if (len > 0 && line[len - 1] == '\n')
			line[len - 1] = '\0';
		if (line[0] != '/')
			continue;
		app->recent[app->nrecent] = str_dup(line);
		if (app->recent[app->nrecent] != NULL)
			app->nrecent++;
	}
	(void) fclose(f);
}

static errno_t write_list(void *arg)
{
	char *text = (char *) arg;
	char path[path_size];
	FILE *f;

	if (list_path(path, sizeof(path), true)) {
		f = fopen(path, "w");
		if (f != NULL) {
			(void) fputs(text, f);
			(void) fclose(f);
		}
	}
	free(text);
	return EOK;
}

/** Add file to the start of the list and save it. */
void recent_add(app_t *app, const char *path)
{
	char *copy = str_dup(path);
	char *text = NULL;
	size_t i, size = 1;
	fid_t fibril;

	if (copy == NULL)
		return;
	for (i = 0; i < app->nrecent; i++) {
		if (str_cmp(app->recent[i], path) == 0)
			break;
	}
	if (i == 0 && app->nrecent > 0) {
		free(copy);
		return;
	}
	if (i == max_recent)
		i--;
	if (i < app->nrecent)
		free(app->recent[i]);
	else
		app->nrecent++;
	memmove(&app->recent[1], &app->recent[0], i * sizeof(char *));
	app->recent[0] = copy;

	/* The disk can be slow */
	for (i = 0; i < app->nrecent; i++)
		size += str_size(app->recent[i]) + 1;
	text = malloc(size);
	if (text == NULL)
		return;
	text[0] = '\0';
	for (i = 0; i < app->nrecent; i++) {
		str_append(text, size, app->recent[i]);
		str_append(text, size, "\n");
	}
	fibril = fibril_create(write_list, text);
	if (fibril != 0)
		fibril_add_ready(fibril);
	else
		free(text);
}

/** @}
 */
