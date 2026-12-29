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
 * @file Commands for agents and other programs
 */

#include <errno.h>
#include <macros.h>
#include <mem.h>
#include <port.h>
#include <stdio.h>
#include <stdlib.h>
#include <str.h>
#include <str_error.h>
#include <ui/command.h>
#include "lite.h"

/** Get an argument which is needed. */
static errno_t get(const port_request_t *request, const char *name,
    const char **value, char **answer)
{
	*value = port_get(request, name);
	if (*value != NULL)
		return EOK;
	if (asprintf(answer, "Argument %s is missing.", name) < 0)
		*answer = NULL;
	return EINVAL;
}

/** Explain what has happened. */
static errno_t finish(editor_t *ed, errno_t rc, char **answer)
{
	document_t *doc = ed->view.doc;

	window_update(ed, true);
	if (rc != EOK) {
		*answer = str_dup(str_error(rc));
	} else if (asprintf(answer, "%s, %zu lines, %s", doc->path != NULL ?
	    doc->path : "New document", doc->count, doc->revision ==
	    doc->saved ? "saved" : "not saved") < 0) {
		*answer = NULL;
	}
	return rc;
}

static errno_t run_status(void *arg, const port_request_t *request,
    char **answer)
{
	return finish(arg, EOK, answer);
}

static errno_t run_text(void *arg, const port_request_t *request,
    char **answer)
{
	editor_t *ed = arg;

	*answer = malloc(ed->view.doc->size + 1);
	if (*answer == NULL)
		return ENOMEM;
	memcpy(*answer, ed->view.doc->text, ed->view.doc->size);
	(*answer)[ed->view.doc->size] = '\0';
	return EOK;
}

static errno_t run_open(void *arg, const port_request_t *request,
    char **answer)
{
	editor_t *ed = arg;
	const char *path;
	errno_t rc = get(request, "path", &path, answer);

	if (rc != EOK)
		return rc;
	editor_open(ed, path);
	/* It can be also a directory, see editor_open() */
	if ((ed->view.doc->path == NULL ||
	    str_cmp(ed->view.doc->path, path) != 0) &&
	    (ed->view.project.root == NULL ||
	    str_cmp(ed->view.project.root, path) != 0))
		rc = ENOENT;
	return finish(ed, rc, answer);
}

static errno_t run_insert(void *arg, const port_request_t *request,
    char **answer)
{
	editor_t *ed = arg;
	const char *text;
	errno_t rc = get(request, "text", &text, answer);

	if (rc != EOK)
		return rc;
	return finish(ed, document_replace(ed->view.doc, text), answer);
}

static errno_t run_set_text(void *arg, const port_request_t *request,
    char **answer)
{
	editor_t *ed = arg;
	const char *text;
	errno_t rc = get(request, "text", &text, answer);

	if (rc != EOK)
		return rc;
	document_select(ed->view.doc, 0, ed->view.doc->size);
	return finish(ed, document_replace(ed->view.doc, text), answer);
}

static errno_t run_replace_all(void *arg, const port_request_t *request,
    char **answer)
{
	editor_t *ed = arg;
	const char *old;
	const char *new;
	errno_t rc = get(request, "old", &old, answer);

	if (rc == EOK)
		rc = get(request, "new", &new, answer);
	if (rc != EOK)
		return rc;
	return finish(ed, document_replace_all(ed->view.doc, old, new),
	    answer);
}

static errno_t run_save(void *arg, const port_request_t *request,
    char **answer)
{
	editor_t *ed = arg;
	document_t *doc = ed->view.doc;

	if (doc->path == NULL) {
		*answer = str_dup("The document does not have a file yet, the "
		    "user has to choose it by Save As.");
		return EINVAL;
	}
	return finish(ed, document_save(doc, doc->path, true), answer);
}

static const ui_command_t commands[] = {
	{
		.name = "status",
		.args = "",
		.text = "Get the path of the current document and whether it "
		    "is saved",
		.read = true,
		.run = run_status
	},
	{
		.name = "get_text",
		.args = "",
		.text = "Get the whole text of the current document",
		.read = true,
		.run = run_text
	},
	{
		.name = "open",
		.args = "path",
		.text = "Open a file in a tab or go to its tab",
		.run = run_open
	},
	{
		.name = "insert",
		.args = "text",
		.text = "Write a text instead of the selection or at the "
		    "cursor",
		.run = run_insert
	},
	{
		.name = "set_text",
		.args = "text",
		.text = "Replace the whole text of the current document",
		.run = run_set_text
	},
	{
		.name = "replace_all",
		.args = "old,new",
		.text = "Replace all occurrences of a text",
		.run = run_replace_all
	},
	{
		.name = "save",
		.args = "",
		.text = "Save the current document",
		.run = run_save
	}
};

/** Offer commands of the editor. */
void port_commands(editor_t *ed)
{
	ui_set_commands(ed->ui, commands, ARRAY_SIZE(commands), ed);
}

/** @}
 */
