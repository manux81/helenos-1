/*
 * Copyright (c) 2011 Jiri Svoboda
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

/** @addtogroup libclui
 * @{
 */

#include <errno.h>
#include <stdlib.h>
#include "../private/tinput.h"

static int compl_cmp(const void *va, const void *vb)
{
	const char *a = *(const char **) va;
	const char *b = *(const char **) vb;
	return str_cmp(a, b);
}

static size_t common_prefix(const char *a, const char *b, size_t limit)
{
	size_t i = 0, ao = 0, bo = 0;
	while (i < limit) {
		char32_t ca = str_decode(a, &ao, STR_NO_LIMIT);
		if (!ca || ca != str_decode(b, &bo, STR_NO_LIMIT))
			break;
		i++;
	}
	return i;
}

void ti_complete_end(tinput_t *ti, bool cancel)
{
	ti_completions_t *list = &ti->compl;

	if (cancel && list->original.str)
		ti_restore(ti, &list->original);
	free(list->original.str);
	for (size_t i = 0; i < list->count; i++)
		free(list->items[i]);
	free(list->items);
	*list = (ti_completions_t) { 0 };
}

/** Collect a stable list for cycling without rescanning the file system. */
static errno_t collect(tinput_t *ti)
{
	ti_completions_t *list = &ti->compl;
	void *state;
	size_t capacity = 0;
	char *item;

	errno_t rc = ti->compl_ops->init(ti->buffer, ti->pos, &list->start, &state);
	if (rc != EOK)
		return rc;

	while ((rc = ti->compl_ops->get_next(state, &item)) == EOK) {
		if (list->start > ti->pos || str_length(item) >
		    INPUT_MAX_SIZE - ti->nc + ti->pos - list->start)
			continue;

		if (list->count == capacity) {
			capacity = capacity ? capacity * 2 : 16;
			char **items = realloc(list->items, capacity * sizeof(char *));
			if (!items) {
				rc = ENOMEM;
				break;
			}
			list->items = items;
		}

		list->items[list->count] = str_dup(item);
		if (list->items[list->count] == NULL) {
			rc = ENOMEM;
			break;
		}
		list->count++;
	}
	ti->compl_ops->fini(state);
	if (rc != ENOENT || list->count == 0)
		return rc;

	qsort(list->items, list->count, sizeof(char *), compl_cmp);
	size_t n = 1;
	for (size_t i = 1; i < list->count; i++) {
		if (str_cmp(list->items[n - 1], list->items[i]) == 0)
			free(list->items[i]);
		else
			list->items[n++] = list->items[i];
	}
	list->count = n;
	return EOK;
}

/** Replace just the prefix, keeping text to the right of the caret. */
static void apply(tinput_t *ti, const char *item, size_t length)
{
	size_t start = ti->compl.start;
	size_t off = 0;
	size_t tail = ti->nc - ti->pos;

	if (tail && length && ti->buffer[ti->pos] == ' ' &&
	    item[str_lsize(item, length - 1)] == ' ')
		length--;
	memmove(ti->buffer + start + length, ti->buffer + ti->pos,
	    (tail + 1) * sizeof(char32_t));
	for (size_t i = 0; i < length; i++)
		ti->buffer[start + i] = str_decode(item, &off, STR_NO_LIMIT);
	ti->pos = ti->sel_start = start + length;
	ti->nc = ti->pos + tail;
}

/** First Tab expands the common prefix. Further presses cycle the menu. */
void ti_complete(tinput_t *ti, bool backwards)
{
	ti_completions_t *list = &ti->compl;
	if (!ti->compl_ops)
		return;
	if (!list->count) {
		if (collect(ti) != EOK || !ti_snapshot(ti, &list->original)) {
			ti_complete_end(ti, false);
			return;
		}
		ti_checkpoint(ti);
		size_t len = str_length(list->items[0]);
		if (list->count == 1) {
			apply(ti, list->items[0], len);
			ti_complete_end(ti, false);
			return;
		}
		if (!backwards) {
			for (size_t i = 1; i < list->count; i++)
				len = common_prefix(list->items[0], list->items[i], len);
			if (len > ti->pos - list->start)
				apply(ti, list->items[0], len);
			return;
		}
	}

	if (backwards)
		list->index = list->index <= 1 ? list->count : list->index - 1;
	else
		list->index = list->index % list->count + 1;
	const char *item = list->items[list->index - 1];
	apply(ti, item, str_length(item));
}

/** @}
 */
