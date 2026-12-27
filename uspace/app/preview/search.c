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
 * @file Searching for text
 *
 * Pages are searched one after another by the worker of the document.
 */

#include <mem.h>
#include <stdio.h>
#include <stdlib.h>
#include <str.h>
#include "preview.h"

enum {
	/** The number of occurrences is shown after this number of pages */
	find_step = 25
};

void search_clear(document_t *document)
{
	free(document->find);
	document->find = NULL;
	document->find_shown = false;
	document->find_dir = 0;
}

/** Start searching from the current page.
 *
 * @param dir Positive to go forward, negative to go back
 */
void search_start(document_t *document, const char *text, int dir)
{
	if (document->state != doc_ready)
		return;
	if (document->find != NULL && str_cmp(document->find, text) == 0) {
		search_next(document, dir);
		return;
	}
	search_clear(document);
	if (text[0] == '\0')
		return;
	document->find = str_dup(text);
	if (document->find == NULL)
		return;
	memset(document->found, 255, preview_doc_page_count(document->doc) *
	    sizeof(int));
	document->find_page = document->page;
	document->find_dir = dir;
	document_wake(document);
}

/** Show the next occurrence as soon as it is known. */
void search_next(document_t *document, int dir)
{
	if (document->state != doc_ready || document->find == NULL)
		return;
	if (document->find_shown && document->find_page != document->page) {
		/* Continue from what is visible */
		document->find_page = document->page;
		document->find_shown = false;
	}
	document->find_dir = dir;
	document_wake(document);
	search_step(document);
}

static size_t next_page(const document_t *document, size_t page, int dir)
{
	size_t count = document->model->npages;

	return dir > 0 ? (page + 1) % count : (page + count - 1) % count;
}

/** Find occurrence before a position. */
static bool find_back(const pdf_text_t *text, const char *str, size_t limit,
    size_t *start, size_t *end)
{
	size_t pos = 0, s, e;
	bool found = false;

	while (pdf_text_find(text, str, pos, &s, &e) && s < limit) {
		*start = s;
		*end = e;
		found = true;
		pos = s + 1;
	}
	return found;
}

/** Try to find what is requested, it continues when more pages are known. */
void search_step(document_t *document)
{
	const model_t *model = document->model;
	int dir = document->find_dir;
	size_t start, end;

	if (dir == 0 || document->find == NULL)
		return;
	if (document->find_page >= model->npages)
		document->find_page = 0;
	/* The same page is visited again after all other ones */
	for (size_t i = 0; i <= model->npages; i++) {
		size_t source = model->pages[document->find_page].source;
		const pdf_text_t *text;
		bool found;

		if (document->found[source] < 0)
			return;
		if (document->found[source] > 0) {
			text = document_text(document, source);
			if (text == NULL) {
				/* It was forgotten and has to be loaded */
				document->found[source] = -1;
				document_wake(document);
				return;
			}
			if (dir > 0)
				found = pdf_text_find(text, document->find,
				    document->find_shown ?
				    document->find_start + 1 : 0, &start,
				    &end);
			else
				found = find_back(text, document->find,
				    document->find_shown ?
				    document->find_start : text->count, &start,
				    &end);
			if (found) {
				document->find_start = start;
				document->find_end = end;
				document->find_shown = true;
				document->find_dir = 0;
				if (document == document->app->current)
					view_show_char(document->app,
					    document->find_page, start);
				return;
			}
		}
		document->find_page = next_page(document, document->find_page,
		    dir);
		document->find_shown = false;
	}
	document->find_dir = 0;
}

/** Get page that should be searched.
 *
 * @return Number of the page in the file or @c SIZE_MAX
 */
size_t search_job(document_t *document)
{
	const model_t *model = document->model;
	int dir = document->find_dir < 0 ? -1 : 1;
	size_t page = document->find_page;

	if (document->find == NULL)
		return SIZE_MAX;
	if (page >= model->npages)
		page = 0;
	for (size_t i = 0; i < model->npages; i++) {
		size_t source = model->pages[page].source;

		if (document->found[source] < 0)
			return source;
		page = next_page(document, page, dir);
	}
	return SIZE_MAX;
}

/** Count occurrences on a page. */
void search_found(document_t *document, size_t source, const pdf_text_t *text)
{
	size_t pos = 0, start, end;
	int count = 0;

	if (document->find == NULL)
		return;
	while (pdf_text_find(text, document->find, pos, &start, &end)) {
		count++;
		pos = end > start ? end : start + 1;
	}
	document->found[source] = count;
	search_step(document);
	/* Painting would take longer than searching */
	if (document == document->app->current && (++document->find_count %
	    find_step == 0 || search_job(document) == SIZE_MAX))
		tools_paint(document->app);
}

/** Get text that describes the result. */
void search_status(document_t *document, char *text, size_t size)
{
	const model_t *model = document->model;
	size_t total = 0, before = 0;
	bool complete = true;

	text[0] = '\0';
	if (document->find == NULL)
		return;
	for (size_t i = 0; i < model->npages; i++) {
		int found = document->found[model->pages[i].source];

		if (found < 0) {
			complete = false;
			continue;
		}
		total += found;
		if (i < document->find_page)
			before += found;
	}
	if (total == 0) {
		str_cpy(text, size, complete ? "Not found" : "Searching...");
		return;
	}
	if (document->find_shown) {
		const pdf_text_t *data = document_text(document,
		    model->pages[document->find_page].source);
		size_t pos = 0, start, end;

		while (data != NULL && pdf_text_find(data, document->find, pos,
		    &start, &end) && start <= document->find_start) {
			before++;
			pos = end > start ? end : start + 1;
		}
		snprintf(text, size, "%zu of %zu%s", before, total, complete ?
		    "" : "+");
	} else {
		snprintf(text, size, "%zu%s found", total, complete ? "" :
		    "+");
	}
}

/** @}
 */
