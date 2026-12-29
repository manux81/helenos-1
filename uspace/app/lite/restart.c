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

/** @addtogroup lite
 * @{
 */
/**
 * @file Opening of the same documents when the workspace is restored
 */

#include <deskcfg.h>
#include <fibril.h>
#include <macros.h>
#include <stdio.h>
#include <stdlib.h>
#include <str.h>
#include "lite.h"

enum {
	/** Seconds between checks */
	period = 2,
	/** Path, file with text which was not saved and position */
	args_per_document = 3,
	max_documents = 32,
	position_size = 64
};

/** What was sent the last time */
typedef struct {
	/** Document */
	size_t id;
	char *draft;
	/** Revision in the file */
	size_t draft_revision;
} known_t;

static known_t known[max_documents];

/** Get file with text which was not saved, write it if it has changed. */
static const char *get_draft(document_t *doc, known_t *k)
{
	if (k->id != doc->id) {
		free(k->draft);
		*k = (known_t) { .id = doc->id };
	}
	if (doc->revision == doc->saved) {
		free(k->draft);
		k->draft = NULL;
		return "";
	}
	if (k->draft == NULL || k->draft_revision != doc->revision) {
		free(k->draft);
		k->draft = NULL;
		if (session_write("lite", doc->text, doc->size,
		    &k->draft) != EOK)
			k->draft = NULL;
		k->draft_revision = doc->revision;
	}
	return k->draft != NULL ? k->draft : "";
}

/** Tell what is open.
 *
 * @param ed Editor
 */
static void send(editor_t *ed)
{
	const char *args[4 + max_documents * args_per_document];
	static char positions[max_documents][position_size];
	view_t *v = &ed->view;
	size_t count = 0;
	size_t pos = 0;

	args[pos++] = "/app/lite";
	args[pos++] = "-R";
	args[pos++] = v->sidebar && v->project.root != NULL ?
	    v->project.root : "";
	list_foreach(v->documents, link, document_t, doc) {
		if (count == max_documents)
			break;
		(void) snprintf(positions[count], position_size,
		    "%zu,%zu,%zu,%d", doc->anchor, doc->caret, doc->top,
		    doc == v->doc);
		args[pos++] = doc->path != NULL ? doc->path : "";
		args[pos++] = get_draft(doc, &known[count]);
		args[pos++] = positions[count];
		count++;
	}
	args[pos] = NULL;
	(void) ui_set_restart(ed->ui, NULL, args);
}

/** Get a number which changes with everything that is sent. */
static size_t state_number(view_t *v)
{
	size_t sum = v->sidebar;

	list_foreach(v->documents, link, document_t, doc) {
		sum = sum * 31 + doc->id;
		sum = sum * 31 + doc->revision;
		sum = sum * 31 + doc->saved;
		sum = sum * 31 + doc->caret;
		sum = sum * 31 + doc->anchor;
		sum = sum * 31 + doc->top;
		sum = sum * 31 + (doc == v->doc);
	}
	return sum;
}

static errno_t restart_fibril(void *arg)
{
	editor_t *ed = arg;
	size_t last = 0, sent = 0, now;

	while (true) {
		fibril_sleep(period);
		ui_lock(ed->ui);
		now = state_number(&ed->view);
		/* Wait until the user stops writing */
		if (now == last && now != sent) {
			send(ed);
			sent = now;
		}
		last = now;
		ui_unlock(ed->ui);
	}
	return EOK;
}

/** Start to tell what is open. */
void restart_start(editor_t *ed)
{
	fid_t fid = fibril_create(restart_fibril, ed);

	if (fid != 0)
		fibril_add_ready(fid);
}

/** Set position in a document, the file could change meanwhile. */
static void set_position(document_t *doc, const size_t *values)
{
	size_t anchor = min(values[0], doc->size);
	size_t caret = min(values[1], doc->size);

	/* Positions have to be at the start of a character */
	while (anchor > 0 && (doc->text[anchor] & 0xc0) == 0x80)
		anchor--;
	while (caret > 0 && (doc->text[caret] & 0xc0) == 0x80)
		caret--;
	document_select(doc, anchor, caret);
	doc->top = values[2];
}

/** Open documents from the last time.
 *
 * @param ed Editor
 * @param argc Number of arguments
 * @param argv Arguments made by send() without the first two
 */
void restart_open(editor_t *ed, int argc, char **argv)
{
	view_t *v = &ed->view;
	document_t *shown = NULL;

	if (argc > 0 && argv[0][0] != '\0')
		editor_open(ed, argv[0]);
	for (int i = 1; i + args_per_document <= argc;
	    i += args_per_document) {
		const char *path = argv[i];
		const char *draft = argv[i + 1];
		char *text = argv[i + 2];
		size_t values[4] = { 0 };
		document_t *doc = NULL;

		for (int j = 0; j < 4; j++) {
			values[j] = strtoul(text, &text, 10);
			if (*text != ',')
				break;
			text++;
		}
		if (draft[0] != '\0' && document_load(draft, &doc) == EOK) {
			free(doc->path);
			doc->path = path[0] != '\0' ? str_dup(path) : NULL;
			doc->language = doc->path != NULL ?
			    syntax_language(path) : lang_text;
			/* It differs from the file */
			doc->saved = SIZE_MAX;
			link_initialize(&doc->link);
			list_append(&doc->link, &v->documents);
			v->doc = doc;
		} else if (path[0] != '\0') {
			document_t *before = v->doc;

			editor_open(ed, path);
			doc = v->doc != before ? v->doc : NULL;
		}
		if (doc == NULL)
			continue;
		set_position(doc, values);
		if (values[3] != 0)
			shown = doc;
	}
	if (shown != NULL)
		v->doc = shown;
}

/** @}
 */
