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
	row_h = 26,
	info_h = 44,
	side_bar_w = 10,
	/** Space on both sides */
	pad = 10,
	search_y = 11,
	search_h = 30,
	find_h = 30,
	title_h = 26,
	document_h = 30,
	max_documents = 5,
	modes_h = 28
};

/** Vertical places of parts of the panel */
typedef struct {
	/** Result of searching or -1 */
	int find;
	int documents;
	int count;
	/** The first document which is shown */
	int first;
	/** Buttons above the list */
	int modes;
	int list;
} places_t;

static bool is_ready(const app_t *app)
{
	return app->current != NULL && app->current->state == doc_ready;
}

static void side_places(app_t *app, places_t *places)
{
	int y = search_y + search_h + 6;
	int current = 0, i = 0;

	places->find = -1;
	if (is_ready(app) && app->current->find != NULL) {
		places->find = y;
		y += find_h;
	}
	places->documents = y;
	places->count = list_count(&app->documents);
	list_foreach(app->documents, link, document_t, document) {
		if (document == app->current)
			current = i;
		i++;
	}
	places->first = max(current - max_documents + 1, 0);
	places->count = min(places->count - places->first, max_documents);
	y += title_h + max(places->count, 1) * document_h + 10;
	places->modes = y;
	places->list = y + modes_h + 8;
}

/** Get place of the field for searching in the canvas. */
void side_search_rect(app_t *app, gfx_rect_t *rect)
{
	(void) app;
	rect->p0.x = pad;
	rect->p0.y = search_y;
	rect->p1.x = side_w - pad;
	rect->p1.y = search_y + search_h;
}

static int list_top(app_t *app)
{
	places_t places;

	side_places(app, &places);
	return places.list;
}

static int list_height(app_t *app)
{
	return app->canvas.height - list_top(app);
}

/** Get height of miniatures, it follows the first page. */
static int thumb_height(const document_t *document)
{
	double w, h;

	document_page_size(document, 0, &w, &h);
	return min(max((int) (thumb_w * h / w), thumb_w / 2), thumb_h);
}

/** Get height of a miniature with its number. */
static int thumb_row(const document_t *document)
{
	return thumb_height(document) + 34;
}

/** Get height of the whole list. */
static int total_height(app_t *app, const document_t *document)
{
	switch (app->side_mode) {
	case side_pages:
		return view_count(document) * thumb_row(document) + 8;
	case side_outline:
		return document->noutline * row_h + 8;
	default:
		return (document->ninfo + 2) * info_h + 14;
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
	int y, h, row;

	if (!app->side || app->full || document == NULL ||
	    app->side_mode != side_pages || app->canvas.pixels == NULL)
		return;
	row = thumb_row(document);
	y = document->page * row;
	h = list_height(app);
	if (y < document->side_scroll)
		scroll_side(app, document, y);
	else if (y + row > document->side_scroll + h)
		scroll_side(app, document, y + row - h + 8);
	tools_paint(app);
	document_wake(document);
}

static double thumb_scale(const document_t *document, size_t index,
    int *width, int *height)
{
	double w, h, k;

	document_page_size(document, index, &w, &h);
	k = fmin(thumb_w / w, thumb_height(document) / h);
	*width = max((int) (w * k + 0.5), 1);
	*height = max((int) (h * k + 0.5), 1);
	return k * document_unit(document);
}

/** Find miniature that should be drawn. */
bool side_next_tile(document_t *document, tile_t *tile)
{
	app_t *app = document->app;
	size_t first, last, count = view_count(document);
	int row;

	if (!app->side || app->full || app->side_mode != side_pages ||
	    count == 0 || app->canvas.pixels == NULL)
		return false;
	row = thumb_row(document);
	first = document->side_scroll / row;
	last = min((document->side_scroll + max(list_height(app), 0)) /
	    row, (int) count - 1);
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
	int row = thumb_row(document);

	for (size_t i = document->side_scroll / row; i < count; i++) {
		int y = top + (int) i * row - document->side_scroll;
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
			canvas_round(canvas, pad, y + 4, side_w - side_bar_w - 14,
			    row - 6, 7, THEME_SELECT, THEME_SELECT);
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
		    text_width(12, current, text)) / 2, y + row - 12, 0,
		    12, current, current ? THEME_SELECT_TEXT : THEME_TEXT_DIM,
		    text);
		if (app->drag == drag_page && app->moved && app->drop_index ==
		    i)
			canvas_fill(canvas, 12, y, side_w - side_bar_w - 8,
			    y + 3, THEME_ACCENT);
	}
	if (app->drag == drag_page && app->moved && app->drop_index == count) {
		int y = top + (int) count * row - document->side_scroll;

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

	canvas_round(canvas, pad, top + 2 - document->side_scroll, side_w -
	    2 * pad - 4, (document->ninfo + 2) * info_h + 4, 7, THEME_RAISED,
	    THEME_BORDER_DIM);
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
		if (i > 0)
			canvas_fill(canvas, pad + 12, y, side_w - pad - 16,
			    y + 1, THEME_LINE);
		(void) canvas_text(canvas, pad + 12, y + 14, side_w - 50, 11,
		    false, THEME_TEXT_DIM, title);
		(void) canvas_text(canvas, pad + 12, y + 30, side_w - 50, 13,
		    false, THEME_TEXT, value != NULL ? value : "");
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

/** Draw the field for searching and what was found. */
static void paint_search(app_t *app, const places_t *places)
{
	canvas_t *canvas = &app->canvas;
	char text[64];

	canvas_round(canvas, pad, search_y, side_w - 2 * pad, search_h, 6,
	    THEME_PAPER, app->search_active ? THEME_ACCENT : THEME_BORDER);
	canvas_line(canvas, pad + 18.5, search_y + 18, pad + 22.5, search_y +
	    22, 1.5, THEME_TEXT_DIM);
	canvas_round(canvas, pad + 9, search_y + 8, 12, 12, 6, THEME_PAPER,
	    THEME_TEXT_DIM);
	if (places->find < 0)
		return;
	search_status(app->current, text, sizeof(text));
	(void) canvas_text(canvas, pad + 4, places->find + find_h / 2,
	    side_w - 2 * pad - 60, 12, false, THEME_TEXT_DIM, text);
	for (int i = 0; i < 2; i++) {
		int x = side_w - pad - 52 + i * 26;

		if (app->hover == hover_find_prev + i)
			canvas_round(canvas, x, places->find + 2, 26, 26, 5,
			    THEME_RAISED, THEME_BORDER_DIM);
		canvas_icon(canvas, i == 0 ? "up" : "down", x + 5,
		    places->find + 7, 16, THEME_TEXT);
	}
}

/** Draw the list of open documents. */
static void paint_documents(app_t *app, const places_t *places)
{
	canvas_t *canvas = &app->canvas;
	int y = places->documents;
	int i = 0;

	(void) canvas_text(canvas, pad + 4, y + title_h / 2, 0, 12, false,
	    THEME_TEXT_DIM, "Documents");
	y += title_h;
	if (places->count == 0) {
		(void) canvas_text(canvas, pad + 12, y + document_h / 2, 0, 13,
		    false, THEME_TEXT_OFF, "Nothing is open");
		return;
	}
	list_foreach(app->documents, link, document_t, document) {
		int index = i++;
		bool on = document == app->current;
		bool close = app->hover == hover_document_close + index;
		bool hover = close || app->hover == hover_document + index;
		uint32_t color = on ? THEME_SELECT_TEXT : THEME_TEXT;
		char text[200];

		if (index < places->first ||
		    index >= places->first + places->count)
			continue;
		if (on || hover)
			canvas_round(canvas, pad, y, side_w - 2 * pad,
			    document_h - 2, 6, on ? THEME_SELECT : THEME_RAISED,
			    on ? THEME_SELECT : THEME_RAISED);
		canvas_icon(canvas, preview_format_by_name(document->path) ==
		    preview_format_pdf ? "file" : "image", pad + 9, y + 5, 18,
		    color);
		snprintf(text, sizeof(text), "%s%s",
		    document_modified(document) ? "* " : "",
		    document_name(document));
		(void) canvas_text(canvas, pad + 36, y + 14, side_w - 2 * pad -
		    36 - (hover ? 30 : 8), 13, false, color, text);
		if (hover) {
			if (close)
				canvas_round(canvas, side_w - pad - 24, y + 5,
				    18, 18, 4, THEME_BUTTON_TOP,
				    THEME_BUTTON_TOP);
			canvas_icon(canvas, "close", side_w - pad - 21, y + 8,
			    12, close ? THEME_TEXT : color);
		}
		y += document_h;
	}
}

/** Draw buttons which change the list. */
static void paint_modes(app_t *app, const places_t *places)
{
	static const char *const names[] = { "Pages", "Chapters", "Info" };
	canvas_t *canvas = &app->canvas;
	int w = (side_w - 2 * pad) / 3;

	canvas_round(canvas, pad, places->modes, side_w - 2 * pad, modes_h, 7,
	    THEME_RAISED, THEME_BORDER_DIM);
	for (int i = 0; i < 3; i++) {
		bool on = (int) app->side_mode == i;
		int x = pad + i * w;

		if (on)
			canvas_round(canvas, x + 2, places->modes + 2, w - 2,
			    modes_h - 4, 5, THEME_SELECT, THEME_SELECT);
		(void) canvas_text(canvas, x + 1 + (w - text_width(12, false,
		    names[i])) / 2, places->modes + modes_h / 2, 0, 12, false,
		    on ? THEME_SELECT_TEXT : THEME_TEXT_DIM, names[i]);
	}
}

/** Draw the panel. */
void side_paint(app_t *app)
{
	document_t *document = app->current;
	canvas_t *canvas = &app->canvas;
	int bottom = canvas->height;
	places_t places;
	int start, size;

	if (!app->side || app->full || canvas->pixels == NULL)
		return;
	side_places(app, &places);
	canvas_clip(canvas, 0, 0, side_w, bottom);
	canvas_fill(canvas, 0, 0, side_w, bottom, THEME_PAPER);
	canvas_fill(canvas, side_w - 1, 0, side_w, bottom, THEME_LINE);
	paint_search(app, &places);
	paint_documents(app, &places);
	if (is_ready(app)) {
		paint_modes(app, &places);
		scroll_side(app, document, document->side_scroll);
		canvas_clip(canvas, 0, places.list, side_w - 1, bottom);
		if (app->side_mode == side_pages)
			paint_pages(app, document, places.list);
		else if (app->side_mode == side_outline)
			paint_outline(app, document, places.list);
		else
			paint_info(app, document, places.list);
		bar_place(app, document, &start, &size);
		if (size > 0)
			canvas_round(canvas, side_w - side_bar_w + 1,
			    places.list + start + 2, side_bar_w - 4, size - 4,
			    3, app->drag == drag_side_bar ? THEME_THUMB_HELD :
			    THEME_THUMB, app->drag == drag_side_bar ?
			    THEME_THUMB_HELD : THEME_THUMB);
	}
	canvas_clip(canvas, 0, 0, canvas->width, canvas->height);
	window_paint_part(app, 0, 0, side_w, bottom);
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

/** Find what is above the list. */
static int find_place(app_t *app, const places_t *places, int x, int y)
{
	int row;

	if (x < pad || x >= side_w - pad)
		return hover_none;
	if (places->find >= 0 && y >= places->find && y < places->find +
	    find_h && x >= side_w - pad - 52)
		return hover_find_prev + (x - (side_w - pad - 52)) / 26;
	y -= places->documents + title_h;
	row = y / document_h;
	if (y < 0 || row >= places->count)
		return hover_none;
	return (x >= side_w - pad - 28 ? hover_document_close :
	    hover_document) + places->first + row;
}

/** Process a press above the list. */
static void press_place(app_t *app, const places_t *places, int x, int y)
{
	int place = find_place(app, places, x, y);

	if (place >= hover_document_close) {
		window_select(app, place - hover_document_close, true);
	} else if (place >= hover_document) {
		window_select(app, place - hover_document, false);
	} else if (place >= hover_find_prev) {
		window_search(app, place == hover_find_prev ? -1 : 1);
	} else if (is_ready(app) && y >= places->modes && y < places->modes +
	    modes_h && x >= pad && x < side_w - pad) {
		app->side_mode = min((x - pad) / ((side_w - 2 * pad) / 3), 2);
		app->current->side_scroll = 0;
		side_show_page(app);
		side_paint(app);
	}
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
	places_t places;

	if (!app->side || app->full)
		return false;
	side_places(app, &places);
	if (app->drag == drag_none && x < side_w && (y < top ||
	    !is_ready(app))) {
		item = find_place(app, &places, x, y);
		if (event->type == POS_PRESS) {
			press_place(app, &places, x, y);
		} else if (event->type == POS_UPDATE && item != app->hover) {
			app->hover = item;
			side_paint(app);
		}
		return true;
	}
	if (!is_ready(app))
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
		int row = thumb_row(document);

		item = (y - top + document->side_scroll + row / 2) / row;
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
		else if (y > app->canvas.height - 10)
			scroll_side(app, document, document->side_scroll + 16);
		if (app->moved)
			side_paint(app);
		return true;
	}

	if (app->drag != drag_none || x >= side_w)
		return false;
	if (event->type == POS_UPDATE && app->hover != hover_none) {
		app->hover = hover_none;
		side_paint(app);
	}
	if (event->type != POS_PRESS)
		return true;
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
		size_t index = item / thumb_row(document);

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
