/*
 * Copyright (c) 2026 HelenOS contributors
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
 * @file Keyboard editing and selection
 */

#include <ctype.h>
#include <macros.h>
#include <mem.h>
#include <stdlib.h>
#include <str.h>
#include "lite.h"

static bool word_at(document_t *doc, size_t pos)
{
	unsigned char c = doc->text[pos];

	return c >= 128 || isalnum(c) || c == '_';
}

static size_t word_left(document_t *doc, size_t pos)
{
	while (pos > 0 && !word_at(doc, document_prev(doc, pos)))
		pos = document_prev(doc, pos);
	while (pos > 0 && word_at(doc, document_prev(doc, pos)))
		pos = document_prev(doc, pos);
	return pos;
}

static size_t word_right(document_t *doc, size_t pos)
{
	while (pos < doc->size && word_at(doc, pos))
		pos = document_next(doc, pos);
	while (pos < doc->size && !word_at(doc, pos))
		pos = document_next(doc, pos);
	return pos;
}

void editor_word(document_t *doc, size_t pos)
{
	size_t start = pos;

	if (!word_at(doc, pos)) {
		document_select(doc, pos, document_next(doc, pos));
		return;
	}
	while (pos < doc->size && word_at(doc, pos))
		pos = document_next(doc, pos);
	document_select(doc, word_left(doc, start + 1), pos);
}

/** Keep the preferred column across short and wrapped lines. */
static void vertical(view_t *v, bool down, size_t distance, bool select)
{
	document_t *doc = v->doc;
	size_t row = document_row(doc, doc->caret);
	size_t goal = doc->goal;
	size_t pos;

	if (goal == SIZE_MAX)
		goal = view_column(v);
	if (down)
		row = min(row + distance, doc->rows - 1);
	else
		row -= min(row, distance);
	pos = document_at_column(doc, row, goal);
	document_select(doc, select ? doc->anchor : pos, pos);
	doc->goal = goal;
}

static bool move(view_t *v, keycode_t key, bool ctrl, bool shift)
{
	document_t *doc = v->doc;
	size_t pos = doc->caret;
	size_t line = document_line(doc, pos);
	size_t start = doc->lines[line].start;
	size_t end = document_end(doc, line);
	bool collapse = doc->anchor != pos && !shift && !ctrl;

	switch (key) {
	case KC_LEFT:
		pos = collapse ? min(pos, doc->anchor) : ctrl ?
		    word_left(doc, pos) : document_prev(doc, pos);
		break;
	case KC_RIGHT:
		pos = collapse ? max(pos, doc->anchor) : ctrl ?
		    word_right(doc, pos) : document_next(doc, pos);
		break;
	case KC_UP:
	case KC_DOWN:
		vertical(v, key == KC_DOWN, 1, shift);
		return true;
	case KC_PAGE_UP:
	case KC_PAGE_DOWN:
		vertical(v, key == KC_PAGE_DOWN, v->rows, shift);
		return true;
	case KC_HOME:
		pos = ctrl ? 0 : start;
		break;
	case KC_END:
		pos = ctrl ? doc->size : end;
		break;
	default:
		return false;
	}
	document_select(doc, shift ? doc->anchor : pos, pos);
	return true;
}

static errno_t newline(view_t *v)
{
	document_t *doc = v->doc;
	size_t pos = min(doc->caret, doc->anchor);
	size_t start = doc->lines[document_line(doc, pos)].start;
	size_t n = 0;
	char *text;
	errno_t rc;

	if (!v->settings.indent)
		return document_replace(doc, "\n");
	while (start + n < pos && (doc->text[start + n] == ' ' ||
	    doc->text[start + n] == '\t'))
		n++;
	text = malloc(n + 2);
	if (text == NULL)
		return ENOMEM;
	text[0] = '\n';
	memcpy(text + 1, doc->text + start, n);
	text[n + 1] = '\0';
	rc = document_replace(doc, text);
	free(text);
	return rc;
}

static errno_t erase(document_t *doc, bool back, bool ctrl)
{
	size_t pos = doc->caret;

	if (doc->anchor == pos) {
		if (back)
			doc->anchor = ctrl ? word_left(doc, pos) :
			    document_prev(doc, pos);
		else
			doc->anchor = ctrl ? word_right(doc, pos) :
			    document_next(doc, pos);
	}
	return document_replace(doc, "");
}

bool editor_key(editor_t *ed, kbd_event_t *event)
{
	view_t *v = &ed->view;
	document_t *doc = v->doc;
	bool shift = (event->mods & KM_SHIFT) != 0;
	bool ctrl = (event->mods & KM_CTRL) != 0;
	char buf[STR_BOUNDS(1) + 1];
	size_t off = 0;
	errno_t rc;

	if (editor_panel_key(ed, event))
		return true;
	if (event->type != KEY_PRESS)
		return false;
	if (editor_shortcut(ed, event))
		return true;
	if ((event->mods & KM_ALT) != 0)
		return false;
	v->message = NULL;
	if (move(v, event->key, ctrl, shift))
		return true;
	switch (event->key) {
	case KC_BACKSPACE:
	case KC_DELETE:
		rc = erase(doc, event->key == KC_BACKSPACE, ctrl);
		break;
	case KC_ENTER:
	case KC_NENTER:
		rc = newline(v);
		break;
	case KC_TAB:
		rc = document_replace(doc, "\t");
		break;
	case KC_ESCAPE:
		document_select(doc, doc->caret, doc->caret);
		return true;
	default:
		if (ctrl || event->c < ' ')
			return false;
		rc = chr_encode(event->c, buf, &off, sizeof(buf) - 1);
		if (rc == EOK) {
			buf[off] = '\0';
			rc = document_replace(doc, buf);
		}
		break;
	}
	editor_error(ed, rc);
	return true;
}

/** @}
 */
