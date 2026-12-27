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
 * @file Side panel with miniatures of pages, chapters and properties
 */

#include <macros.h>
#include <math.h>
#include <mem.h>
#include <stdio.h>
#include <stdlib.h>
#include <str.h>
#include <toaru/theme.h>
#include "preview.h"

enum {
	head_h = 32,
	row_h = 26,
	info_h = 40,
	side_bar_w = 10
};

static int list_top(app_t *app)
{
	return tabs_height(app) + tools_h + head_h;
}

static int list_height(app_t *app)
{
	return app->canvas.height - status_h - list_top(app);
}

/** Get height of the whole list. */
static int total_height(app_t *app, const document_t *document)
{
	switch (app->side_mode) {
	case side_pages:
		return view_count(document) * thumb_row + 8;
	case side_outline:
		return document->noutline * row_h + 8;
	default:
		return (document->ninfo + 2) * info_h + 8;
	}
}

static void scroll_side(app_t *app, document_t *document, int pos)
{
	pos = min(pos, total_height(app, document) - list_height(app));
	document->side_scroll = max(pos, 0);
}

/** Make the current page visible in the list. */
void side_show_page(app_t *app)
{
	document_t *document = app->current;
	int y, h;

	if (!app->side || app->full || document == NULL ||
	    app->side_mode != side_pages || app->canvas.pixels == NULL)
		return;
	y = document->page * thumb_row;
	h = list_height(app);
	if (y < document->side_scroll)
		scroll_side(app, document, y);
	else if (y + thumb_row > document->side_scroll + h)
		scroll_side(app, document, y + thumb_row - h + 8);
	side_paint(app);
	tools_paint(app);
	document_wake(document);
}

static double thumb_scale(const document_t *document, size_t index,
    int *width, int *height)
{
	double w, h, k;

	document_page_size(document, index, &w, &h);
	k = fmin(thumb_w / w, thumb_h / h);
	*width = max((int) (w * k + 0.5), 1);
	*height = max((int) (h * k + 0.5), 1);
	return k * document_unit(document);
}

/** Find miniature that should be drawn. */
bool side_next_tile(document_t *document, tile_t *tile)
{
	app_t *app = document->app;
	size_t first, last, count = view_count(document);

	if (!app->side || app->full || app->side_mode != side_pages ||
	    count == 0 || app->canvas.pixels == NULL)
		return false;
	first = document->side_scroll / thumb_row;
	last = min((document->side_scroll + max(list_height(app), 0)) /
	    thumb_row, (int) count - 1);
	for (size_t i = first; i <= last; i++) {
		const page_t *page = &document->model->pages[i];
		const tile_t *old;
		double scale;
		int w, h;

		scale = thumb_scale(document, i, &w, &h);
		old = tile_find(document, true, page->source, page->rotate,
		    scale, 0, 0);
		if (old != NULL && old->version ==
		    document->versions[page->source])
			continue;
		tile->thumb = true;
		tile->source = page->source;
		tile->rotate = page->rotate;
		tile->scale = scale;
		tile->x = 0;
		tile->y = 0;
		tile->width = w;
		tile->height = h;
		return true;
	}
	return false;
}

static void paint_pages(app_t *app, document_t *document, int top)
{
	canvas_t *canvas = &app->canvas;
	size_t count = view_count(document);

	for (size_t i = document->side_scroll / thumb_row; i < count; i++) {
		int y = top + (int) i * thumb_row - document->side_scroll;
		const page_t *page = &document->model->pages[i];
		bool current = i == document->page;
		const tile_t *tile;
		char text[24];
		double scale;
		int w, h, x;

		if (y >= canvas->y1)
			break;
		scale = thumb_scale(document, i, &w, &h);
		x = (side_w - side_bar_w - w) / 2;
		if (current)
			canvas_round(canvas, 8, y + 4, side_w - side_bar_w - 12,
			    thumb_row - 6, 7, THEME_SELECT, THEME_SELECT);
		canvas_fill(canvas, x - 1, y + 9, x + w + 1, y + 11 + h,
		    THEME_BORDER_DIM);
		canvas_fill(canvas, x, y + 10, x + w, y + 10 + h, 0xffffff);
		tile = tile_find(document, true, page->source, page->rotate,
		    scale, 0, 0);
		if (tile != NULL)
			canvas_blit(canvas, x, y + 10, w, h, tile->pixels,
			    tile->width, tile->height);
		snprintf(text, sizeof(text), "%zu", i + 1);
		(void) canvas_text(canvas, (side_w - side_bar_w -
		    text_width(12, current, text)) / 2, y + thumb_row - 12, 0,
		    12, current, current ? THEME_SELECT_TEXT : THEME_TEXT_DIM,
		    text);
		if (app->drag == drag_page && app->moved && app->drop_index ==
		    i)
			canvas_fill(canvas, 12, y, side_w - side_bar_w - 8,
			    y + 3, THEME_ACCENT);
	}
	if (app->drag == drag_page && app->moved && app->drop_index == count) {
		int y = top + (int) count * thumb_row - document->side_scroll;

		canvas_fill(canvas, 12, y, side_w - side_bar_w - 8, y + 3,
		    THEME_ACCENT);
	}
}

static void paint_outline(app_t *app, document_t *document, int top)
{
	canvas_t *canvas = &app->canvas;
	size_t current = SIZE_MAX;

	if (document->noutline == 0) {
		(void) canvas_text(canvas, 14, top + 18, side_w - 28, 12, false,
		    THEME_TEXT_DIM, "There are no chapters");
		return;
	}
	for (size_t i = 0; i < document->noutline; i++) {
		if (document->outline[i].page <=
		    document->model->pages[document->page].source)
			current = i;
	}
	for (size_t i = 0; i < document->noutline; i++) {
		const preview_item_t *item = &document->outline[i];
		int y = top + 4 + (int) i * row_h - document->side_scroll;
		int x = 14 + min(item->level, 5U) * 12;

		if (y + row_h < top || y >= canvas->y1)
			continue;
		if (i == current)
			canvas_round(canvas, 6, y, side_w - side_bar_w - 8,
			    row_h - 1, 5, THEME_SELECT, THEME_SELECT);
		(void) canvas_text(canvas, x, y + row_h / 2, side_w -
		    side_bar_w - 10 - x, 12, item->level == 0, i == current ?
		    THEME_SELECT_TEXT : THEME_TEXT, item->title);
	}
}

static void paint_info(app_t *app, document_t *document, int top)
{
	canvas_t *canvas = &app->canvas;
	const preview_page_t *size = preview_doc_page(document->doc,
	    document->model->pages[document->page].source);

	for (size_t i = 0; i < document->ninfo + 2; i++) {
		int y = top + 4 + (int) i * info_h - document->side_scroll;
		const char *title, *value;
		char text[64];

		if (i == 0) {
			title = "Pages";
			snprintf(text, sizeof(text), "%zu",
			    view_count(document));
			value = text;
		} else if (i == 1) {
			title = "Size of this page";
			if (document->kind == preview_kind_pdf)
				snprintf(text, sizeof(text), "%d x %d mm",
				    (int) (size->width * 25.4 / 72 + 0.5),
				    (int) (size->height * 25.4 / 72 + 0.5));
			else
				snprintf(text, sizeof(text), "%d x %d pixels",
				    (int) size->width, (int) size->height);
			value = text;
		} else {
			title = document->info[i - 2].title;
			value = document->info[i - 2].value;
		}
		if (y + info_h < top || y >= canvas->y1)
			continue;
		(void) canvas_text(canvas, 14, y + 10, side_w - 28, 11, false,
		    THEME_TEXT_DIM, title);
		(void) canvas_text(canvas, 14, y + 26, side_w - 28, 13, false,
		    THEME_TEXT, value != NULL ? value : "");
	}
}

static void bar_place(app_t *app, document_t *document, int *start, int *size)
{
	int h = list_height(app);
	int total = total_height(app, document);

	*size = 0;
	*start = 0;
	if (total <= h || h <= 0)
		return;
	*size = max((int) ((int64_t) h * h / total), 24);
	*start = (int64_t) (h - *size) * document->side_scroll / (total - h);
}

/** Draw the panel. */
void side_paint(app_t *app)
{
	static const char *names[] = { "Pages", "Chapters", "Info" };
	document_t *document = app->current;
	canvas_t *canvas = &app->canvas;
	int top = list_top(app);
	int bottom = canvas->height - status_h;
	int start, size, x = 6;

	if (!app->side || app->full || document == NULL ||
	    document->state != doc_ready || canvas->pixels == NULL)
		return;
	scroll_side(app, document, document->side_scroll);
	canvas_clip(canvas, 0, top - head_h, side_w, bottom);
	canvas_fill(canvas, 0, top - head_h, side_w, bottom, THEME_FACE);
	canvas_fill(canvas, side_w - 1, top - head_h, side_w, bottom,
	    THEME_LINE);
	for (int i = 0; i < 3; i++) {
		int w = i == 1 ? 64 : 48;
		bool on = (int) app->side_mode == i;

		if (on)
			canvas_round(canvas, x, top - head_h + 5, w, 22, 5,
			    THEME_RAISED, THEME_BORDER_DIM);
		(void) canvas_text(canvas, x + (w - text_width(12, false,
		    names[i])) / 2, top - head_h + 16, 0, 12, false, on ?
		    THEME_TEXT : THEME_TEXT_DIM, names[i]);
		x += w;
	}
	canvas_clip(canvas, 0, top, side_w - 1, bottom);
	if (app->side_mode == side_pages)
		paint_pages(app, document, top);
	else if (app->side_mode == side_outline)
		paint_outline(app, document, top);
	else
		paint_info(app, document, top);
	bar_place(app, document, &start, &size);
	if (size > 0)
		canvas_round(canvas, side_w - side_bar_w + 1, top + start + 2,
		    side_bar_w - 4, size - 4, 3, app->drag == drag_side_bar ?
		    THEME_THUMB_HELD : THEME_THUMB, app->drag ==
		    drag_side_bar ? THEME_THUMB_HELD : THEME_THUMB);
	canvas_clip(canvas, 0, 0, canvas->width, canvas->height);
	window_paint_part(app, 0, top - head_h, side_w, bottom);
}

/** Move page to another place. */
static void move_page(document_t *document, size_t from, size_t to)
{
	model_t *model;
	page_t page;

	/* The place is before the page, it does not move */
	if (to == from || to == from + 1)
		return;
	model = edit_begin(document);
	if (model == NULL)
		return;
	page = model->pages[from];
	if (to > from) {
		to--;
		memmove(&model->pages[from], &model->pages[from + 1],
		    (to - from) * sizeof(page_t));
	} else {
		memmove(&model->pages[to + 1], &model->pages[to],
		    (from - to) * sizeof(page_t));
	}
	model->pages[to] = page;
	edit_done(document);
	view_go(document->app, to);
}

/** Process event of the pointer.
 *
 * @return @c true if it belongs to the panel
 */
bool side_pos_event(app_t *app, pos_event_t *event)
{
	document_t *document = app->current;
	int x = event->hpos, y = event->vpos;
	int top = list_top(app);
	int item, start, size;

	if (!app->side || app->full || document == NULL ||
	    document->state != doc_ready)
		return false;

	if (app->drag == drag_side_bar) {
		int h = list_height(app);

		bar_place(app, document, &start, &size);
		if (event->type == POS_RELEASE)
			app->drag = drag_none;
		else if (h > size)
			scroll_side(app, document, document->side_scroll +
			    (int64_t) (y - app->last_pos.y) *
			    (total_height(app, document) - h) / (h - size));
		app->last_pos.y = y;
		document_wake(document);
		side_paint(app);
		return true;
	}
	if (app->drag == drag_page) {
		size_t count = view_count(document);

		item = (y - top + document->side_scroll + thumb_row / 2) /
		    thumb_row;
		if (abs(y - app->press_pos.y) > 6)
			app->moved = true;
		app->drop_index = min((size_t) max(item, 0), count);
		if (event->type == POS_RELEASE) {
			app->drag = drag_none;
			if (app->moved)
				move_page(document, app->drag_index,
				    app->drop_index);
			side_paint(app);
			return true;
		}
		if (y < top + 10)
			scroll_side(app, document, document->side_scroll - 16);
		else if (y > app->canvas.height - status_h - 10)
			scroll_side(app, document, document->side_scroll + 16);
		if (app->moved)
			side_paint(app);
		return true;
	}

	if (app->drag != drag_none || x >= side_w || y < top - head_h ||
	    y >= app->canvas.height - status_h)
		return false;
	if (event->type != POS_PRESS)
		return true;
	if (y < top) {
		app->side_mode = x < 54 ? side_pages : x < 118 ?
		    side_outline : side_info;
		document->side_scroll = 0;
		side_show_page(app);
		side_paint(app);
		return true;
	}
	app->press_pos.x = x;
	app->press_pos.y = y;
	app->last_pos = app->press_pos;
	app->moved = false;
	if (x >= side_w - side_bar_w) {
		app->drag = drag_side_bar;
		return true;
	}
	item = y - top + document->side_scroll;
	if (app->side_mode == side_pages) {
		size_t index = item / thumb_row;

		if (index >= view_count(document))
			return true;
		if (view_count(document) > 1)
			app->drag = drag_page;
		app->drag_index = index;
		app->drop_index = index;
		view_go(app, index);
	} else if (app->side_mode == side_outline) {
		size_t index = item > 4 ? (item - 4) / row_h : 0;
		size_t source;

		if (index >= document->noutline)
			return true;
		source = document->outline[index].page;
		for (size_t i = 0; i < view_count(document); i++) {
			if (document->model->pages[i].source == source) {
				view_go(app, i);
				break;
			}
		}
	}
	return true;
}

/** @}
 */
