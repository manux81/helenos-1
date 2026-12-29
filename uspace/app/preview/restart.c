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
 * @file Opening of the same documents when the workspace is restored
 *
 * Changes which were not saved are not remembered.
 */

#include <fibril.h>
#include <mem.h>
#include <stdio.h>
#include <stdlib.h>
#include <str.h>
#include "preview.h"

enum {
	/** Seconds between checks */
	period = 2,
	/** Path and how it is shown */
	args_per_document = 2,
	how_size = 48
};

/** Describe how a document is shown.
 *
 * @param document Document
 * @return New string or @c NULL if out of memory
 */
static char *describe(const document_t *document)
{
	bool loading = document->state != doc_ready;
	size_t page = document->page;
	char *text = malloc(how_size);

	if (text == NULL)
		return NULL;
	if (loading && document->first_page != SIZE_MAX)
		page = document->first_page;
	(void) snprintf(text, how_size, "%zu,%d,%d,%d", page,
	    (int) (loading && document->reopened ? document->first_mode :
	    document->mode), (int) (loading && document->reopened ?
	    document->first_zoom : document->zoom),
	    document == document->app->current);
	return text;
}

/** Tell which documents are open if it has changed.
 *
 * @param app Application
 * @param last What was told the last time, it is replaced
 */
static void check(app_t *app, char **last)
{
	size_t count = 0, size = 1, pos = 0;
	const char **args;
	char *text;

	list_foreach(app->documents, link, document_t, document) {
		count++;
		size += str_size(document->path) + how_size + 2;
	}
	args = calloc(count * args_per_document + 3, sizeof(char *));
	text = malloc(size);
	if (args == NULL || text == NULL) {
		free(args);
		free(text);
		return;
	}
	text[0] = '\0';
	args[0] = "/app/preview";
	args[1] = "-R";
	count = count > 0 ? 2 : 1;
	list_foreach(app->documents, link, document_t, document) {
		char *how = describe(document);

		if (how == NULL)
			break;
		args[count++] = document->path;
		args[count++] = how;
		pos += snprintf(text + pos, size - pos, "%s|%s|",
		    document->path, how);
	}
	args[count] = NULL;
	if (*last == NULL || str_cmp(*last, text) != 0) {
		(void) ui_set_restart(app->ui, NULL, args);
		free(*last);
		*last = text;
	} else {
		free(text);
	}
	for (size_t i = 3; i < count; i += args_per_document)
		free((char *) args[i]);
	free(args);
}

static errno_t restart_fibril(void *arg)
{
	app_t *app = arg;
	char *last = NULL;

	while (true) {
		ui_lock(app->ui);
		check(app, &last);
		ui_unlock(app->ui);
		fibril_sleep(period);
	}
	return EOK;
}

/** Start to tell which documents are open. */
void restart_start(app_t *app)
{
	fid_t fibril = fibril_create(restart_fibril, app);

	if (fibril != 0)
		fibril_add_ready(fibril);
}

/** Open documents from the last time.
 *
 * @param app Application
 * @param args Arguments made by check()
 * @param count Number of them
 */
void restart_open(app_t *app, const char *const *args, size_t count)
{
	document_t *shown = NULL;

	for (size_t i = 0; i + 1 < count; i += args_per_document) {
		unsigned long values[4] = { 0, zoom_width, 100, 0 };
		const char *how = args[i + 1];
		char *end;

		for (int j = 0; j < 4; j++) {
			values[j] = strtoul(how, &end, 10);
			if (*end != ',')
				break;
			how = end + 1;
		}
		command_open(app, args[i], values[0]);
		if (app->current == NULL)
			continue;
		app->current->reopened = true;
		app->current->first_mode = values[1] <= zoom_width ?
		    values[1] : zoom_width;
		app->current->first_zoom = values[2];
		if (values[3] != 0)
			shown = app->current;
	}
	if (shown != NULL) {
		app->current = shown;
		window_caption(app);
		document_wake(shown);
	}
}

/** @}
 */
