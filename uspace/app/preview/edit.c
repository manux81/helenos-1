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
 * @file Changes of documents
 *
 * A change is made to a copy of the model. The file is not changed until the
 * document is saved.
 */

#include <errno.h>
#include <macros.h>
#include <math.h>
#include <mem.h>
#include <stdlib.h>
#include <str.h>
#include <vgfx/fix.h>
#include "preview.h"

model_t *model_create(size_t npages)
{
	model_t *model = calloc(1, sizeof(model_t));

	if (model == NULL)
		return NULL;
	model->pages = calloc(npages, sizeof(page_t));
	if (model->pages == NULL) {
		free(model);
		return NULL;
	}
	model->npages = npages;
	for (size_t i = 0; i < npages; i++)
		model->pages[i].source = i;
	return model;
}

/** Destroy model.
 *
 * @param model Model or @c NULL
 */
void model_destroy(model_t *model)
{
	if (model == NULL)
		return;
	for (size_t i = 0; i < model->nnotes; i++) {
		free(model->notes[i].note.points);
		free(model->notes[i].note.text);
	}
	free(model->notes);
	free(model->pages);
	free(model);
}

static bool add_note(model_t *model, size_t source, const pdf_note_t *note)
{
	note_t *notes = realloc(model->notes, (model->nnotes + 1) *
	    sizeof(note_t));
	note_t *copy;

	if (notes == NULL)
		return false;
	model->notes = notes;
	copy = &notes[model->nnotes];
	copy->source = source;
	copy->note = *note;
	copy->note.points = malloc(note->npoints * sizeof(vgfx_point_t));
	copy->note.text = note->text != NULL ? str_dup(note->text) : NULL;
	if (copy->note.points == NULL || (note->text != NULL &&
	    copy->note.text == NULL)) {
		free(copy->note.points);
		free(copy->note.text);
		return false;
	}
	memcpy(copy->note.points, note->points, note->npoints *
	    sizeof(vgfx_point_t));
	model->nnotes++;
	return true;
}

static model_t *model_copy(const model_t *model)
{
	model_t *copy = model_create(model->npages);

	if (copy == NULL)
		return NULL;
	memcpy(copy->pages, model->pages, model->npages * sizeof(page_t));
	memcpy(copy->crop, model->crop, sizeof(model->crop));
	for (size_t i = 0; i < model->nnotes; i++) {
		if (!add_note(copy, model->notes[i].source,
		    &model->notes[i].note)) {
			model_destroy(copy);
			return NULL;
		}
	}
	return copy;
}

static void pages_changed(document_t *document, const model_t *model)
{
	for (size_t i = 0; i < model->nnotes; i++)
		document->versions[model->notes[i].source]++;
}

/** Update everything that depends on the model.
 *
 * @param old Previous model
 */
static void model_changed(document_t *document, const model_t *old)
{
	pages_changed(document, old);
	pages_changed(document, document->model);
	if (memcmp(old->crop, document->model->crop, sizeof(old->crop)) != 0)
		document->versions[0]++;
	document->notes_changed = true;
	document->layout_valid = false;
	document->selected = false;
	document->area_selected = false;
	document->sel_note = SIZE_MAX;
	if (document->page >= document->model->npages)
		document->page = document->model->npages - 1;
	command_update(document->app);
	window_caption(document->app);
	document_wake(document);
	window_paint(document->app);
}

/** Start a change. The current state is remembered.
 *
 * @return Model that can be changed or @c NULL if out of memory
 */
model_t *edit_begin(document_t *document)
{
	model_t *copy = model_copy(document->model);

	if (copy == NULL)
		return NULL;
	if (document->nundo == max_undo) {
		model_destroy(document->undo[0]);
		memmove(document->undo, document->undo + 1, (max_undo - 1) *
		    sizeof(model_t *));
		document->nundo--;
	}
	document->undo[document->nundo++] = document->model;
	document->model = copy;
	for (size_t i = 0; i < document->nredo; i++)
		model_destroy(document->redo[i]);
	document->nredo = 0;
	return copy;
}

/** End a change. */
void edit_done(document_t *document)
{
	document->model->change = ++document->last_change;
	model_changed(document, document->undo[document->nundo - 1]);
}

/** Go back or forward in the history.
 *
 * @return @c false if there is nothing
 */
bool edit_undo(document_t *document, bool redo)
{
	const model_t *old;

	if (redo ? document->nredo == 0 : document->nundo == 0)
		return false;
	old = document->model;
	if (redo) {
		document->undo[document->nundo++] = document->model;
		document->model = document->redo[--document->nredo];
	} else {
		document->redo[document->nredo++] = document->model;
		document->model = document->undo[--document->nundo];
	}
	model_changed(document, old);
	return true;
}

/** Add annotation.
 *
 * @param source Number of the page in the file
 * @param points Points in the original page
 * @param size Size of text or width of lines in points
 */
errno_t edit_add_note(document_t *document, size_t source,
    pdf_note_kind_t kind, uint32_t color, const vgfx_point_t *points,
    size_t npoints, const char *text, double size)
{
	const pdf_note_t note = {
		.kind = kind,
		.color = color,
		.points = (vgfx_point_t *) points,
		.npoints = npoints,
		.text = (char *) text,
		.size = size * vgfx_fix_one
	};
	model_t *model;

	if (document->kind != preview_kind_pdf)
		return ENOTSUP;
	model = edit_begin(document);
	if (model == NULL)
		return ENOMEM;
	if (!add_note(model, source, &note)) {
		(void) edit_undo(document, false);
		return ENOMEM;
	}
	edit_done(document);
	return EOK;
}

/** Get areas of a text, one for every line.
 *
 * @param rpoints Place to store corners, two for every area. The caller
 *                frees them.
 * @return Number of points
 */
size_t text_lines(const pdf_text_t *text, size_t start, size_t end,
    vgfx_point_t **rpoints)
{
	vgfx_point_t *points;
	size_t count = 0;

	*rpoints = NULL;
	end = min(end, text->count);
	if (start >= end)
		return 0;
	points = calloc(2 * (end - start), sizeof(vgfx_point_t));
	if (points == NULL)
		return 0;
	for (size_t i = start; i < end; i++) {
		const vgfx_point_t *q = text->chars[i].quad;
		vgfx_point_t a = q[0], b = q[0];

		for (int j = 1; j < 4; j++) {
			a.x = min(a.x, q[j].x);
			a.y = min(a.y, q[j].y);
			b.x = max(b.x, q[j].x);
			b.y = max(b.y, q[j].y);
		}
		if (a.x >= b.x || a.y >= b.y)
			continue;
		if (count > 0) {
			vgfx_point_t *last = &points[count - 2];
			vgfx_fix_t middle = a.y + (b.y - a.y) / 2;

			if (middle > last[0].y && middle < last[1].y &&
			    a.x >= last[0].x) {
				last[0].y = min(last[0].y, a.y);
				last[1].x = max(last[1].x, b.x);
				last[1].y = max(last[1].y, b.y);
				continue;
			}
		}
		points[count++] = a;
		points[count++] = b;
	}
	*rpoints = points;
	return count;
}

/** Add annotation to the selected text. */
void edit_text_note(document_t *document, pdf_note_kind_t kind)
{
	const page_t *page = &document->model->pages[document->sel_page];
	const pdf_text_t *text = document_text(document, page->source);
	vgfx_point_t *points;
	size_t count;

	if (!document->selected || text == NULL)
		return;
	count = text_lines(text, document->sel_start, document->sel_end,
	    &points);
	if (count > 0)
		(void) edit_add_note(document, page->source, kind, kind ==
		    pdf_note_highlight ? 0xffe14d : 0xd03030, points, count,
		    NULL, 1);
	free(points);
}

/** Find annotation at a point of the original page.
 *
 * @return Index of the annotation or @c SIZE_MAX
 */
size_t edit_note_at(document_t *document, size_t source, double x, double y)
{
	const model_t *model = document->model;
	const vgfx_fix_t fx = x * vgfx_fix_one;
	const vgfx_fix_t fy = y * vgfx_fix_one;
	const vgfx_fix_t space = VGFX_FIX(4);

	for (size_t i = model->nnotes; i > 0; i--) {
		const pdf_note_t *note = &model->notes[i - 1].note;
		const vgfx_point_t *p = note->points;

		if (model->notes[i - 1].source != source)
			continue;
		for (size_t j = 0; j + 1 < note->npoints; j++) {
			if (note->kind != pdf_note_ink && j % 2 != 0)
				continue;
			if (fx >= min(p[j].x, p[j + 1].x) - space &&
			    fx <= max(p[j].x, p[j + 1].x) + space &&
			    fy >= min(p[j].y, p[j + 1].y) - space &&
			    fy <= max(p[j].y, p[j + 1].y) + space)
				return i - 1;
		}
	}
	return SIZE_MAX;
}

/** Find out if pages can be removed and moved. */
bool edit_can_pages(const document_t *document)
{
	return document->state == doc_ready && document->model->npages > 1;
}

/** Cut picture to a part of what is visible.
 *
 * @param area Part in pixels of the visible picture that is not turned or
 *             @c NULL to show everything
 */
errno_t edit_crop(document_t *document, const double *area)
{
	model_t *model;
	double *crop;

	if (document->kind != preview_kind_picture ||
	    preview_doc_page_count(document->doc) != 1)
		return ENOTSUP;
	model = edit_begin(document);
	if (model == NULL)
		return ENOMEM;
	crop = model->crop;
	if (area == NULL) {
		memset(crop, 0, sizeof(model->crop));
	} else {
		double x = crop[0];
		double y = crop[1];

		crop[0] = x + floor(area[0]);
		crop[1] = y + floor(area[1]);
		crop[2] = x + ceil(area[2]);
		crop[3] = y + ceil(area[3]);
	}
	edit_done(document);
	return EOK;
}

/** @}
 */
