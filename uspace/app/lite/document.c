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
 * @file Editing, undo history and screen coordinates
 */

#include <errno.h>
#include <macros.h>
#include <mem.h>
#include <stdlib.h>
#include <str.h>
#include "document.h"

enum {
	max_changes = 256
};

/** Keep only the replaced and inserted text, including the old selection. */
typedef struct {
	link_t link;
	size_t caret;
	size_t anchor;
	size_t before;
	size_t after;
	size_t removed;
	size_t inserted;
	char data[];
} change_t;

static void clear_changes(list_t *list)
{
	while (!list_empty(list)) {
		link_t *link = list_first(list);

		list_remove(link);
		free(list_get_instance(link, change_t, link));
	}
}

errno_t document_new(document_t **rdoc)
{
	static size_t last_id;
	document_t *doc = calloc(1, sizeof(document_t));

	if (doc == NULL)
		return ENOMEM;
	list_initialize(&doc->undo);
	list_initialize(&doc->redo);
	doc->text = str_dup("");
	doc->lines = calloc(1, sizeof(line_t));
	if (doc->text == NULL || doc->lines == NULL) {
		document_destroy(doc);
		return ENOMEM;
	}
	doc->count = doc->allocated = doc->capacity = 1;
	doc->tab = 4;
	doc->goal = SIZE_MAX;
	doc->id = ++last_id;
	*rdoc = doc;
	return EOK;
}

void document_destroy(document_t *doc)
{
	clear_changes(&doc->undo);
	clear_changes(&doc->redo);
	free(doc->lines);
	free(doc->text);
	free(doc->path);
	free(doc);
}

const char *document_name(document_t *doc)
{
	const char *base;

	if (doc->path == NULL)
		return "Untitled";
	base = str_rchr(doc->path, '/');
	return base != NULL ? base + 1 : doc->path;
}

bool text_valid(const char *text, size_t size)
{
	size_t pos = 0;
	mbstate_t state = { 0 };

	while (pos < size) {
		/* Reject embedded NUL, incomplete and invalid sequences. */
		if (str_decode_r(text, &pos, size, 0, &state) == 0)
			return false;
	}
	return true;
}

void document_select(document_t *doc, size_t anchor, size_t caret)
{
	doc->anchor = anchor;
	doc->caret = caret;
	doc->goal = SIZE_MAX;
}

size_t document_prev(document_t *doc, size_t pos)
{
	(void) str_decode_reverse(doc->text, &pos, doc->size);
	return pos;
}

size_t document_next(document_t *doc, size_t pos)
{
	(void) str_decode(doc->text, &pos, doc->size);
	return pos;
}

/** Find the last line starting at or before a byte or row. */
static size_t lookup(document_t *doc, size_t pos, bool by_row)
{
	size_t lo = 0;
	size_t hi = doc->count;

	while (lo + 1 < hi) {
		size_t mid = lo + (hi - lo) / 2;
		line_t *line = &doc->lines[mid];

		if ((by_row ? line->row : line->start) <= pos)
			lo = mid;
		else
			hi = mid;
	}
	return lo;
}

size_t document_line(document_t *doc, size_t pos)
{
	return lookup(doc, pos, false);
}

size_t document_end(document_t *doc, size_t line)
{
	return line + 1 < doc->count ? doc->lines[line + 1].start - 1 :
	    doc->size;
}

/** Reserve both arrays before changing any text. */
static errno_t reserve(document_t *doc, size_t size, size_t count)
{
	if (size > document_limit)
		return ELIMIT;
	if (size + 1 > doc->capacity) {
		size_t cap = max(size + 1, doc->capacity * 2);
		char *text = realloc(doc->text, cap);

		if (text == NULL)
			return ENOMEM;
		doc->text = text;
		doc->capacity = cap;
	}
	if (count > doc->allocated) {
		size_t n = max(count, doc->allocated * 2);
		line_t *lines = realloc(doc->lines, n * sizeof(line_t));

		if (lines == NULL)
			return ENOMEM;
		doc->lines = lines;
		doc->allocated = n;
	}
	return EOK;
}

/** Replace a byte range. Re-index just the lines touched by the edit. */
static errno_t splice(document_t *doc, size_t start, size_t end,
    const char *text, size_t len)
{
	size_t first = document_line(doc, start);
	size_t tail = document_line(doc, end) + 1;
	size_t keep = doc->count - tail;
	size_t size = doc->size - (end - start) + len;
	size_t next = first + 1;
	errno_t rc;

	for (size_t i = 0; i < len; i++) {
		if (text[i] == '\n')
			next++;
	}
	rc = reserve(doc, size, next + keep);
	if (rc != EOK)
		return rc;

	memmove(doc->text + start + len, doc->text + end, doc->size - end + 1);
	memcpy(doc->text + start, text, len);
	doc->size = size;

	memmove(doc->lines + next, doc->lines + tail, keep * sizeof(line_t));
	doc->count = next + keep;
	for (size_t i = next; i < doc->count; i++)
		doc->lines[i].start = doc->lines[i].start - end + start + len;

	next = first + 1;
	doc->lines[first].width = SIZE_MAX;
	for (size_t i = 0; i < len; i++) {
		if (text[i] == '\n')
			doc->lines[next++] = (line_t) {
				.start = start + i + 1, .width = SIZE_MAX
			};
	}
	doc->invalid = min(doc->invalid, first);
	document_select(doc, start + len, start + len);
	return EOK;
}

/** Initialize an empty buffer without adding the load to its history. */
errno_t document_init_text(document_t *doc, const char *text, size_t len)
{
	errno_t rc = splice(doc, 0, 0, text, len);

	document_select(doc, 0, 0);
	return rc;
}

errno_t document_replace(document_t *doc, const char *text)
{
	size_t start = min(doc->caret, doc->anchor);
	size_t end = max(doc->caret, doc->anchor);
	size_t len = str_size(text);
	change_t *change;
	errno_t rc;

	if (len > document_limit - (doc->size - (end - start)))
		return ELIMIT;
	if (!text_valid(text, len))
		return EINVAL;
	if (end - start == len && memcmp(doc->text + start, text, len) == 0) {
		document_select(doc, end, end);
		return EOK;
	}
	change = malloc(sizeof(change_t) + end - start + len);
	if (change == NULL)
		return ENOMEM;

	change->caret = doc->caret;
	change->anchor = doc->anchor;
	change->before = doc->revision;
	change->removed = end - start;
	change->inserted = len;
	memcpy(change->data, doc->text + start, end - start);
	memcpy(change->data + change->removed, text, len);
	rc = splice(doc, start, end, change->data + change->removed, len);
	if (rc != EOK) {
		free(change);
		return rc;
	}

	clear_changes(&doc->redo);
	doc->revision = ++doc->serial;
	change->after = doc->revision;
	link_initialize(&change->link);
	list_append(&change->link, &doc->undo);
	if (++doc->changes > max_changes) {
		link_t *old = list_first(&doc->undo);

		list_remove(old);
		free(list_get_instance(old, change_t, link));
		doc->changes--;
	}
	return EOK;
}

/** Move a change between stacks. Undo restores the original selection. */
errno_t document_undo(document_t *doc, bool redo)
{
	list_t *from = redo ? &doc->redo : &doc->undo;
	link_t *link = list_last(from);
	change_t *change;
	size_t start;
	errno_t rc;

	if (link == NULL)
		return EOK;
	change = list_get_instance(link, change_t, link);
	start = min(change->caret, change->anchor);
	if (redo) {
		rc = splice(doc, start, start + change->removed,
		    change->data + change->removed, change->inserted);
	} else {
		rc = splice(doc, start, start + change->inserted,
		    change->data, change->removed);
	}
	if (rc != EOK)
		return rc;
	if (!redo)
		document_select(doc, change->anchor, change->caret);
	doc->revision = redo ? change->after : change->before;
	if (redo)
		doc->changes++;
	else
		doc->changes--;
	list_remove(link);
	list_append(link, redo ? &doc->undo : &doc->redo);
	return EOK;
}

/** Count columns from a line start, expanding tabs at tab stops. */
static size_t columns(document_t *doc, size_t start, size_t end)
{
	size_t col = 0;

	while (start < end) {
		char32_t c = str_decode(doc->text, &start, end);

		col += c == '\t' ? doc->tab - col % doc->tab : 1;
	}
	return col;
}

size_t document_column(document_t *doc, size_t pos)
{
	size_t line = document_line(doc, pos);

	return columns(doc, doc->lines[line].start, pos);
}

/** Position at a visual column, clamped to the end of the line. */
size_t document_position(document_t *doc, size_t line, size_t column)
{
	size_t pos = doc->lines[line].start;
	size_t end = document_end(doc, line);
	size_t col = 0;

	while (col < column && pos < end) {
		size_t prev = pos;
		char32_t c = str_decode(doc->text, &pos, end);

		col += c == '\t' ? doc->tab - col % doc->tab : 1;
		if (col > column)
			return prev;
	}
	return pos;
}

static size_t height(document_t *doc, line_t *line)
{
	return doc->wrap == 0 || line->width == 0 ? 1 :
	    1 + (line->width - 1) / doc->wrap;
}

/** Re-use cached widths and lexical state after an edit. */
void document_layout(document_t *doc, size_t wrap, size_t tab)
{
	syntax_t state = { 0 };
	size_t row = 0;

	bool reset = doc->invalid == 0 || doc->tab != tab;

	if (doc->wrap != wrap || doc->tab != tab) {
		doc->invalid = 0;
		doc->wrap = wrap;
		doc->tab = tab;
	}
	if (doc->invalid == doc->count)
		return;
	if (doc->invalid > 0) {
		line_t *prev = &doc->lines[doc->invalid - 1];

		row = prev->row + height(doc, prev);
		state = doc->lines[doc->invalid].state;
	}

	for (size_t i = doc->invalid; i < doc->count; i++) {
		line_t *line = &doc->lines[i];
		size_t pos = line->start;
		size_t end = document_end(doc, i);

		line->row = row;
		if (!reset && line->width != SIZE_MAX &&
		    line->state.block == state.block &&
		    line->state.level == state.level) {
			if (i + 1 < doc->count)
				state = doc->lines[i + 1].state;
			row += height(doc, line);
			continue;
		}
		line->width = columns(doc, pos, end);
		line->state = state;
		if (doc->language != lang_text) {
			while (pos < end)
				(void) syntax_next(doc->language, &state,
				    doc->text, end, &pos);
		}
		row += height(doc, line);
	}
	doc->invalid = doc->count;
	doc->rows = row;
}

size_t document_row(document_t *doc, size_t pos)
{
	line_t *line = &doc->lines[document_line(doc, pos)];

	if (doc->wrap == 0)
		return line->row;
	return line->row + min(columns(doc, line->start, pos) / doc->wrap,
	    height(doc, line) - 1);
}

size_t document_at_row(document_t *doc, size_t row)
{
	return lookup(doc, row, true);
}

size_t document_at_column(document_t *doc, size_t row, size_t col)
{
	size_t line = document_at_row(doc, row);

	if (row >= doc->rows)
		return doc->size;
	if (doc->wrap != 0) {
		col = min(col, doc->wrap);
		col += (row - doc->lines[line].row) * doc->wrap;
	}
	return document_position(doc, line, col);
}

/** Search from the selection, wrapping at most once around the buffer. */
bool document_find(document_t *doc, const char *needle, bool reverse)
{
	size_t len = str_size(needle);
	size_t start = min(doc->anchor, doc->caret);
	size_t end = max(doc->anchor, doc->caret);
	const char *hit;

	if (len == 0 || len > doc->size)
		return false;
	if (reverse) {
		for (size_t i = 0; i < doc->size; i++) {
			start = start > 0 ? start - 1 : doc->size - 1;
			if (start + len <= doc->size &&
			    memcmp(doc->text + start, needle, len) == 0) {
				document_select(doc, start + len, start);
				return true;
			}
		}
		return false;
	}
	hit = str_str(doc->text + end, needle);
	if (hit == NULL)
		hit = str_str(doc->text, needle);
	if (hit == NULL)
		return false;
	start = hit - doc->text;
	document_select(doc, start, start + len);
	return true;
}

/** Replace all non-overlapping matches in one undoable operation. */
errno_t document_replace_all(document_t *doc, const char *needle,
    const char *replacement)
{
	size_t n = str_size(needle);
	size_t m = str_size(replacement);
	size_t count = 0;
	size_t caret = doc->caret;
	size_t anchor = doc->anchor;
	size_t out = 0;
	char *buf;
	errno_t rc;

	if (n == 0)
		return EINVAL;
	for (size_t i = 0; i + n <= doc->size; ) {
		if (memcmp(doc->text + i, needle, n) == 0) {
			count++;
			i += n;
		} else {
			i++;
		}
	}
	if (count == 0)
		return ENOENT;
	if (m > n && m - n > (document_limit - doc->size) / count)
		return ELIMIT;
	buf = malloc(doc->size - count * n + count * m + 1);
	if (buf == NULL)
		return ENOMEM;
	for (size_t i = 0; i < doc->size; ) {
		if (i + n <= doc->size &&
		    memcmp(doc->text + i, needle, n) == 0) {
			memcpy(buf + out, replacement, m);
			out += m;
			i += n;
		} else {
			buf[out++] = doc->text[i++];
		}
	}
	buf[out] = '\0';
	document_select(doc, 0, doc->size);
	rc = document_replace(doc, buf);
	if (rc != EOK)
		document_select(doc, anchor, caret);
	free(buf);
	return rc;
}

/** @}
 */
