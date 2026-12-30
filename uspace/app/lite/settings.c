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
 * @file Settings, a text file which is edited in the editor itself
 */

#include <deskcfg.h>
#include <errno.h>
#include <macros.h>
#include <stdio.h>
#include <stdlib.h>
#include <str.h>
#include <vfs/vfs.h>
#include "lite.h"

enum {
	max_path = 400
};

static const char header[] =
    "# Settings of the text editor. They are used as soon as this file is "
    "saved.\n";

/** Get path of the file. */
static errno_t settings_path(char *path, size_t size)
{
	errno_t rc = deskcfg_open_dir();

	if (rc != EOK)
		return rc;
	return snprintf(path, size, "%s/editor.txt", deskcfg_get_dir()) <
	    (int) size ? EOK : ELIMIT;
}

static void set_number(unsigned *value, const char *text, unsigned low,
    unsigned high)
{
	unsigned long number = strtoul(text, NULL, 10);

	*value = min(max(number, low), high);
}

/** Use one line "name = value". Unknown ones are ignored. */
static void read_line(settings_t *s, char *line)
{
	const struct {
		const char *name;
		bool *value;
	} flags[] = {
		{ "wrap", &s->wrap },
		{ "numbers", &s->numbers },
		{ "status", &s->status },
		{ "indent", &s->indent },
		{ "highlight", &s->highlight },
		{ "crlf", &s->crlf },
		{ "bom", &s->bom },
		{ "extension", &s->extension }
	};
	char *value = str_chr(line, '=');
	char *end;

	if (line[0] == '#' || value == NULL)
		return;
	end = value;
	while (end > line && end[-1] == ' ')
		end--;
	*end = '\0';
	value++;
	while (*value == ' ')
		value++;
	if (str_cmp(line, "width") == 0)
		set_number(&s->width, value, 400, 4000);
	else if (str_cmp(line, "height") == 0)
		set_number(&s->height, value, 260, 3000);
	else if (str_cmp(line, "font") == 0)
		set_number(&s->font, value, 9, 32);
	else if (str_cmp(line, "tab") == 0)
		set_number(&s->tab, value, 1, 16);
	for (size_t i = 0; i < sizeof(flags) / sizeof(flags[0]); i++) {
		if (str_cmp(line, flags[i].name) == 0)
			*flags[i].value = str_lcmp(value, "true", 4) == 0;
	}
}

/** Load settings, those which are not in the file have usual values. */
void settings_load(settings_t *settings)
{
	char path[max_path];
	char *line;
	char *next;
	document_t *doc;
	char *data;

	*settings = (settings_t) {
		.width = 900,
		.height = 620,
		.font = 14,
		.tab = 4,
		.numbers = true,
		.status = true,
		.indent = true,
		.highlight = true
	};
	if (settings_path(path, sizeof(path)) != EOK ||
	    document_load(path, &doc) != EOK)
		return;
	data = str_ndup(doc->text, doc->size);
	document_destroy(doc);
	for (line = data; line != NULL; line = next) {
		next = str_chr(line, '\n');
		if (next != NULL)
			*next++ = '\0';
		read_line(settings, line);
	}
	free(data);
}

/** Use settings again if it was their file that was saved. */
void settings_saved(editor_t *ed, const char *path)
{
	view_t *v = &ed->view;
	char own[max_path];

	if (settings_path(own, sizeof(own)) != EOK || str_cmp(own, path) != 0)
		return;
	settings_load(&v->settings);
	v->numbers = v->settings.numbers;
	v->status = v->settings.status;
	v->wrap = v->settings.wrap;
}

static const char *flag(bool value)
{
	return value ? "true" : "false";
}

static errno_t write_settings(const char *path, const char *text)
{
	document_t *doc;
	errno_t rc = document_new(&doc);

	if (rc != EOK)
		return rc;
	rc = document_init_text(doc, text, str_size(text));
	if (rc == EOK)
		rc = document_save(doc, path, false);
	document_destroy(doc);
	return rc;
}

/** Open the file with settings, it is created if it does not exist. */
errno_t settings_open(editor_t *ed)
{
	const settings_t *s = &ed->view.settings;
	char path[max_path];
	vfs_stat_t stat;
	char *text;
	errno_t rc = settings_path(path, sizeof(path));

	if (rc != EOK)
		return rc;
	if (vfs_stat_path(path, &stat) != EOK) {
		if (asprintf(&text, "%s\n# Size of a new window\nwidth = %u\n"
		    "height = %u\n\nfont = %u\ntab = %u\nwrap = %s\n"
		    "numbers = %s\nstatus = %s\nindent = %s\nhighlight = %s\n"
		    "\n# New documents\ncrlf = %s\nbom = %s\n"
		    "# Add .txt to names without an extension\n"
		    "extension = %s\n", header, s->width, s->height, s->font,
		    s->tab, flag(s->wrap), flag(s->numbers), flag(s->status),
		    flag(s->indent), flag(s->highlight), flag(s->crlf),
		    flag(s->bom), flag(s->extension)) < 0)
			return ENOMEM;
		rc = write_settings(path, text);
		free(text);
		if (rc != EOK)
			return rc;
	}
	editor_open(ed, path);
	return EOK;
}

/** @}
 */
