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
 * @file Pages of the current document
 */

#include <errno.h>
#include <macros.h>
#include <math.h>
#include <mem.h>
#include <stdlib.h>
#include <str.h>
#include <toaru/theme.h>
#include <vgfx/fix.h>
#include "preview.h"

enum {
	/** Space around the pages */
	margin = 16,
	/** Pages that are not larger are drawn at once */
	max_whole = 1500,
	tile_size = 1024,
	min_thumb = 32,
	/** Size of the largest page in pixels */
	max_page = 16000
};

#define VIEW_COLOR THEME_VIEW

/** Page on the screen */
typedef struct {
	size_t index;
	const page_t *page;
	/** Position in the canvas */
	int x;
	int y;
	int width;
	int height;
	/** Pixels per unit */
	double scale;
} place_t;

/** Get area for pages in the canvas, without scroll bars. */
void view_rect(app_t *app, gfx_rect_t *rect)
{
	const document_t *document = app->current;

	rect->p0.x = 0;
	rect->p0.y = 0;
	rect->p1.x = app->canvas.width;
	rect->p1.y = app->canvas.height;
	if (app->full)
		return;
	rect->p0.y = head_h;
	if (app->side)
		rect->p0.x = side_w;
	if (document == NULL || document->state != doc_ready)
		return;
	rect->p1.x -= bar_w;
	if (document->mode == zoom_fixed)
		rect->p1.y -= bar_w;
}

static double page_scale(const document_t *document)
{
	return document->zoom / 100 * document_unit(document);
}

/** Compute positions of pages. */
void view_layout(app_t *app, document_t *document)
{
	const model_t *model = document->model;
	double widest = 1, w, h;
	int *tops;
	int y = margin;
	gfx_rect_t rect;
	int view_w, view_h;
	int page_y = 0;

	if (document->state != doc_ready || document->layout_valid)
		return;
	view_rect(app, &rect);
	view_w = max(rect.p1.x - rect.p0.x, 1);
	view_h = max(rect.p1.y - rect.p0.y, 1);

	if (document->tops != NULL && document->page < model->npages &&
	    document->tops[document->page + 1] > document->tops[document->page])
		page_y = (int64_t) (document->scroll_y -
		    document->tops[document->page]) * 10000 /
		    (document->tops[document->page + 1] -
		    document->tops[document->page]);

	for (size_t i = 0; i < model->npages; i++) {
		document_page_size(document, i, &w, &h);
		widest = fmax(widest, w);
	}
	document_page_size(document, document->page, &w, &h);
	if (app->full)
		document->zoom = 100 * fmin(view_w / w, view_h / h);
	else if (document->mode == zoom_page)
		document->zoom = 100 * fmin((view_w - 2 * margin) / w,
		    (view_h - 2 * margin) / h);
	else if (document->mode == zoom_width)
		document->zoom = 100 * (view_w - 2 * margin) / widest;
	document->zoom = fmin(document->zoom, 100.0 * max_page / fmax(widest,
	    h));
	document->zoom = fmin(fmax(document->zoom, 5), 3200);

	tops = realloc(document->tops, (model->npages + 1) * sizeof(int));
	if (tops == NULL)
		return;
	for (size_t i = 0; i < model->npages; i++) {
		tops[i] = y;
		document_page_size(document, i, &w, &h);
		y += max((int) (h * document->zoom / 100 + 0.5), 1) +
		    page_gap;
	}
	tops[model->npages] = y;
	document->tops = tops;
	document->width = widest * document->zoom / 100 + 0.5;
	document->layout_valid = true;
	/* The same place stays visible */
	document->scroll_y = tops[document->page] + (int64_t) page_y *
	    (tops[document->page + 1] - tops[document->page]) / 10000;
	view_scroll(app, 0, 0);
}

static void get_place(app_t *app, document_t *document, size_t index,
    place_t *place)
{
	gfx_rect_t rect;
	double w, h;
	int space;

	view_rect(app, &rect);
	document_page_size(document, index, &w, &h);
	place->index = index;
	place->page = &document->model->pages[index];
	place->scale = page_scale(document);
	place->width = max((int) (w * document->zoom / 100 + 0.5), 1);
	place->height = max((int) (h * document->zoom / 100 + 0.5), 1);
	if (app->full) {
		place->x = (rect.p1.x - place->width) / 2;
		place->y = (rect.p1.y - place->height) / 2;
		return;
	}
	space = max(rect.p1.x - rect.p0.x, document->width + 2 * margin);
	place->x = rect.p0.x + (space - place->width) / 2 -
	    document->scroll_x;
	place->y = rect.p0.y + document->tops[index] - document->scroll_y;
}

/** Find the first page whose end is below a position. */
static size_t page_at(const document_t *document, int y)
{
	size_t first = 0, last = document->model->npages - 1;

	while (first < last) {
		size_t middle = (first + last) / 2;

		if (document->tops[middle + 1] <= y)
			first = middle + 1;
		else
			last = middle;
	}
	return first;
}

/** Get visible pages. */
static bool visible_pages(app_t *app, document_t *document, size_t *first,
    size_t *last)
{
	gfx_rect_t rect;

	if (document->state != doc_ready || app->canvas.pixels == NULL)
		return false;
	view_layout(app, document);
	if (!document->layout_valid)
		return false;
	if (app->full) {
		*first = document->page;
		*last = document->page;
		return true;
	}
	view_rect(app, &rect);
	*first = page_at(document, document->scroll_y);
	*last = page_at(document, document->scroll_y + rect.p1.y -
	    rect.p0.y - 1);
	return true;
}

/** Get number of pages. */
size_t view_count(const document_t *document)
{
	return document->state == doc_ready ? document->model->npages : 0;
}

/*
 * Parts of pages
 */

/** Get size of parts to which a page is divided. */
static void tile_dims(const place_t *place, int *w, int *h)
{
	bool whole = place->width <= max_whole && place->height <= max_whole;

	*w = whole ? place->width : tile_size;
	*h = whole ? place->height : tile_size;
}

typedef struct {
	place_t place;
	int width;
	int height;
	/** Columns and rows that are visible */
	int x0;
	int y0;
	int x1;
	int y1;
} grid_t;

/** Get visible parts of a page. */
static void get_grid(app_t *app, document_t *document, size_t index,
    grid_t *grid)
{
	const place_t *place = &grid->place;
	gfx_rect_t rect;

	view_rect(app, &rect);
	get_place(app, document, index, &grid->place);
	tile_dims(place, &grid->width, &grid->height);
	grid->x0 = max(rect.p0.x - place->x, 0) / grid->width;
	grid->y0 = max(rect.p0.y - place->y, 0) / grid->height;
	grid->x1 = min(rect.p1.x - place->x, place->width);
	grid->y1 = min(rect.p1.y - place->y, place->height);
	grid->x1 = grid->x1 > 0 ? (grid->x1 - 1) / grid->width : -1;
	grid->y1 = grid->y1 > 0 ? (grid->y1 - 1) / grid->height : -1;
}

/** Fill in what is drawn unless it is already there. */
static bool want_tile(document_t *document, const grid_t *grid, int ix, int iy,
    tile_t *tile)
{
	const place_t *place = &grid->place;
	int x = ix * grid->width;
	int y = iy * grid->height;
	const tile_t *old = tile_find(document, false, place->page->source,
	    place->page->rotate, place->scale, x, y);

	if (old != NULL && old->version ==
	    document->versions[place->page->source])
		return false;
	tile->thumb = false;
	tile->source = place->page->source;
	tile->rotate = place->page->rotate;
	tile->scale = place->scale;
	tile->x = x;
	tile->y = y;
	tile->width = min(grid->width, place->width - x);
	tile->height = min(grid->height, place->height - y);
	return tile->width > 0 && tile->height > 0;
}

static bool missing_tile(document_t *document, tile_t *tile)
{
	app_t *app = document->app;
	size_t first, last;

	if (!visible_pages(app, document, &first, &last))
		return false;
	for (size_t i = first; i <= last; i++) {
		grid_t grid;

		get_grid(app, document, i, &grid);
		for (int iy = grid.y0; iy <= grid.y1; iy++) {
			for (int ix = grid.x0; ix <= grid.x1; ix++) {
				if (want_tile(document, &grid, ix, iy, tile))
					return true;
			}
		}
	}
	return false;
}

/** Find what should be drawn next.
 *
 * @param tile Place to store description of the part
 * @return @c false if everything is drawn
 */
bool view_next_tile(document_t *document, tile_t *tile)
{
	app_t *app = document->app;
	size_t first, last;
	grid_t grid;

	if (missing_tile(document, tile))
		return true;
	if (!visible_pages(app, document, &first, &last))
		return false;
	/* Prepare the next page */
	if (last + 1 < document->model->npages) {
		get_grid(app, document, last + 1, &grid);
		if (want_tile(document, &grid, grid.x0, 0, tile))
			return true;
	}
	if (first > 0) {
		get_grid(app, document, first - 1, &grid);
		if (want_tile(document, &grid, grid.x0, (grid.place.height -
		    1) / grid.height, tile))
			return true;
	}
	return false;
}

/** Find out if a part that is being drawn is still the most important. */
bool view_needs(document_t *document, const tile_t *tile)
{
	app_t *app = document->app;
	size_t first, last;
	tile_t other;

	if (!visible_pages(app, document, &first, &last))
		return false;
	for (size_t i = first; !tile->thumb && i <= last; i++) {
		const page_t *page = &document->model->pages[i];
		grid_t grid;

		if (page->source != tile->source || page->rotate !=
		    tile->rotate || fabs(tile->scale -
		    page_scale(document)) > 1e-6)
			continue;
		get_grid(app, document, i, &grid);
		if (tile->x / grid.width >= grid.x0 && tile->x / grid.width <=
		    grid.x1 && tile->y / grid.height >= grid.y0 &&
		    tile->y / grid.height <= grid.y1)
			return tile->version ==
			    document->versions[tile->source];
	}
	return !missing_tile(document, &other);
}

/** Get visible page without a text.
 *
 * @return Number of the page in the file or @c SIZE_MAX
 */
size_t view_text_page(document_t *document, bool pdf_only)
{
	size_t first, last;

	if ((pdf_only && document->kind != preview_kind_pdf) ||
	    document != document->app->current ||
	    !visible_pages(document->app, document, &first, &last))
		return SIZE_MAX;
	for (size_t i = first; i <= last && i < first + 8; i++) {
		size_t source = document->model->pages[i].source;

		if (!document->texts[source].loaded)
			return source;
	}
	return SIZE_MAX;
}

/*
 * Drawing
 */

/** Transform point of the original page to the canvas. */
static void to_canvas(document_t *document, const place_t *place, double x,
    double y, double *cx, double *cy)
{
	const preview_page_t *size = preview_doc_page(document->doc,
	    place->page->source);
	double rx, ry;

	preview_rotate_point(size, place->page->rotate, x, y, &rx, &ry);
	*cx = place->x + rx * place->scale;
	*cy = place->y + ry * place->scale;
}

/** Transform rectangle of the original page to the canvas. */
static void rect_to_canvas(document_t *document, const place_t *place,
    double x0, double y0, double x1, double y1, int *r)
{
	double ax, ay, bx, by;

	to_canvas(document, place, x0, y0, &ax, &ay);
	to_canvas(document, place, x1, y1, &bx, &by);
	r[0] = floor(fmin(ax, bx));
	r[1] = floor(fmin(ay, by));
	r[2] = ceil(fmax(ax, bx));
	r[3] = ceil(fmax(ay, by));
}

/** Highlight text. */
static void paint_text(app_t *app, document_t *document, const place_t *place,
    const pdf_text_t *text, size_t start, size_t end, uint32_t color)
{
	vgfx_point_t *points;
	size_t count = text_lines(text, start, end, &points);

	for (size_t i = 0; i < count; i += 2) {
		int r[4];

		rect_to_canvas(document, place,
		    (double) points[i].x / vgfx_fix_one,
		    (double) points[i].y / vgfx_fix_one,
		    (double) points[i + 1].x / vgfx_fix_one,
		    (double) points[i + 1].y / vgfx_fix_one, r);
		canvas_mix(&app->canvas, r[0], r[1], r[2], r[3], color);
	}
	free(points);
}

static void paint_marks(app_t *app, document_t *document, const place_t *place)
{
	const pdf_text_t *text = document_text(document, place->page->source);
	const model_t *model = document->model;

	if (text != NULL && document->find != NULL) {
		size_t pos = 0, start, end;

		while (pdf_text_find(text, document->find, pos, &start,
		    &end)) {
			bool current = document->find_shown &&
			    document->find_page == place->index &&
			    document->find_start == start;

			paint_text(app, document, place, text, start, end,
			    current ? 0x90ff8c1a : 0x60ffd93b);
			pos = end > start ? end : start + 1;
		}
	}
	if (text != NULL && document->selected &&
	    document->sel_page == place->index)
		paint_text(app, document, place, text, document->sel_start,
		    document->sel_end, 0x603d85e6);
	if (document->area_selected && document->sel_page == place->index) {
		const double *a = document->area;
		int r[4];

		rect_to_canvas(document, place, a[0], a[1], a[2], a[3], r);
		canvas_dashed(&app->canvas, r[0], r[1], r[2], r[3]);
	}
	if (document->sel_note < model->nnotes &&
	    model->notes[document->sel_note].source == place->page->source) {
		const pdf_note_t *note = &model->notes[document->sel_note].note;
		vgfx_point_t a = note->points[0], b = a;
		int r[4];

		for (size_t i = 1; i < note->npoints; i++) {
			a.x = min(a.x, note->points[i].x);
			a.y = min(a.y, note->points[i].y);
			b.x = max(b.x, note->points[i].x);
			b.y = max(b.y, note->points[i].y);
		}
		rect_to_canvas(document, place, (double) a.x / vgfx_fix_one,
		    (double) a.y / vgfx_fix_one, (double) b.x / vgfx_fix_one,
		    (double) b.y / vgfx_fix_one, r);
		canvas_dashed(&app->canvas, r[0] - 3, r[1] - 3, r[2] + 3,
		    r[3] + 3);
	}
	if (app->drag == drag_ink && document->sel_page == place->index) {
		for (size_t i = 0; i + 1 < app->nink; i++) {
			double x0, y0, x1, y1;

			to_canvas(document, place,
			    (double) app->ink[i].x / vgfx_fix_one,
			    (double) app->ink[i].y / vgfx_fix_one, &x0, &y0);
			to_canvas(document, place,
			    (double) app->ink[i + 1].x / vgfx_fix_one,
			    (double) app->ink[i + 1].y / vgfx_fix_one, &x1,
			    &y1);
			canvas_line(&app->canvas, x0, y0, x1, y1, fmax(2 *
			    place->scale, 1), app->note_color);
		}
	}
}

static void paint_page(app_t *app, document_t *document, size_t index,
    const gfx_rect_t *view)
{
	canvas_t *canvas = &app->canvas;
	const place_t *place;
	const tile_t *thumb = NULL;
	grid_t grid;

	get_grid(app, document, index, &grid);
	place = &grid.place;
	if (!app->full)
		canvas_mix(canvas, place->x + 3, place->y + 4, place->x +
		    place->width + 3, place->y + place->height + 4,
		    0x60000000);
	canvas_fill(canvas, place->x, place->y, place->x + place->width,
	    place->y + place->height, 0xffffff);

	/* Miniature is better than nothing */
	list_foreach(app->tiles, link, tile_t, tile) {
		if (tile->document == document && tile->thumb &&
		    tile->source == place->page->source &&
		    tile->rotate == place->page->rotate &&
		    tile->height > min_thumb) {
			thumb = tile;
			break;
		}
	}

	for (int iy = grid.y0; iy <= grid.y1; iy++) {
		for (int ix = grid.x0; ix <= grid.x1; ix++) {
			int x = ix * grid.width;
			int y = iy * grid.height;
			const tile_t *tile = tile_find(document, false,
			    place->page->source, place->page->rotate,
			    place->scale, x, y);

			if (tile != NULL) {
				canvas_blit(canvas, place->x + x, place->y + y,
				    tile->width, tile->height, tile->pixels,
				    tile->width, tile->height);
				continue;
			}
			if (thumb == NULL)
				continue;
			canvas_clip(canvas, max(place->x + x, view->p0.x),
			    max(place->y + y, view->p0.y), min(place->x + x +
			    grid.width, view->p1.x), min(place->y + y +
			    grid.height, view->p1.y));
			canvas_blit(canvas, place->x, place->y, place->width,
			    place->height, thumb->pixels, thumb->width,
			    thumb->height);
			canvas_clip(canvas, view->p0.x, view->p0.y, view->p1.x,
			    view->p1.y);
		}
	}
	paint_marks(app, document, place);
}

/** Get position and size of a thumb of a scroll bar. */
static void bar_thumb(int length, int total, int view, int pos, int *start,
    int *size)
{
	*size = max((int) ((int64_t) length * view / max(total, 1)), 28);
	if (*size > length)
		*size = length;
	*start = total > view ? (int64_t) (length - *size) * pos /
	    (total - view) : 0;
}

static void paint_bars(app_t *app, document_t *document,
    const gfx_rect_t *view)
{
	canvas_t *canvas = &app->canvas;
	int h = view->p1.y - view->p0.y;
	int w = view->p1.x - view->p0.x;
	int total = document->tops[document->model->npages];
	int start, size;

	canvas_fill(canvas, view->p1.x, view->p0.y, view->p1.x + bar_w,
	    canvas->height, VIEW_COLOR);
	if (total > h) {
		bar_thumb(h, total, h, document->scroll_y, &start, &size);
		canvas_round(canvas, view->p1.x + 3, view->p0.y + start + 2,
		    bar_w - 6, size - 4, (bar_w - 6) / 2, app->drag ==
		    drag_bar_v ? THEME_THUMB_HELD : THEME_THUMB, app->drag ==
		    drag_bar_v ? THEME_THUMB_HELD : THEME_THUMB);
	}
	if (document->mode != zoom_fixed)
		return;
	canvas_fill(canvas, view->p0.x, view->p1.y, view->p1.x, view->p1.y +
	    bar_w, VIEW_COLOR);
	total = document->width + 2 * margin;
	if (total > w) {
		bar_thumb(w, total, w, document->scroll_x, &start, &size);
		canvas_round(canvas, view->p0.x + start + 2, view->p1.y + 3,
		    size - 4, bar_w - 6, (bar_w - 6) / 2, app->drag ==
		    drag_bar_h ? THEME_THUMB_HELD : THEME_THUMB, app->drag ==
		    drag_bar_h ? THEME_THUMB_HELD : THEME_THUMB);
	}
}

/** Places of parts shown when nothing is open */
typedef struct {
	int middle;
	int top;
	gfx_rect_t button;
	/** Recent files */
	gfx_rect_t list;
	int count;
} start_t;

enum {
	start_w = 460,
	start_row = 38
};

static void start_places(app_t *app, const gfx_rect_t *view, start_t *start)
{
	int height = view->p1.y - view->p0.y;
	int width = min(start_w, view->p1.x - view->p0.x - 40);
	int space = height - 270;

	start->middle = (view->p0.x + view->p1.x) / 2;
	start->count = space > 0 ? min((int) app->nrecent, space / start_row) :
	    0;
	height -= 190 + (start->count > 0 ? 50 + start->count * start_row : 0);
	start->top = view->p0.y + max(height / 2, 12);
	start->button.p0.x = start->middle - 60;
	start->button.p0.y = start->top + 146;
	start->button.p1.x = start->middle + 60;
	start->button.p1.y = start->button.p0.y + 32;
	start->list.p0.x = start->middle - width / 2;
	start->list.p0.y = start->button.p1.y + 50;
	start->list.p1.x = start->list.p0.x + width;
	start->list.p1.y = start->list.p0.y + start->count * start_row;
}

static void paint_middle(canvas_t *canvas, int middle, int y, int size,
    bool bold, uint32_t color, const char *text)
{
	(void) canvas_text(canvas, middle - text_width(size, bold, text) / 2,
	    y, 0, size, bold, color, text);
}

/** Show what can be done if there is not any document. */
static void paint_start(app_t *app, const gfx_rect_t *view)
{
	canvas_t *canvas = &app->canvas;
	bool hover = app->hover == hover_open;
	const gfx_rect_t *list;
	start_t start;

	start_places(app, view, &start);
	canvas_round(canvas, start.middle - 32, start.top, 64, 64, 14,
	    THEME_RAISED, THEME_BORDER_DIM);
	canvas_icon(canvas, "image", start.middle - 18, start.top + 14, 36,
	    THEME_ACCENT);
	paint_middle(canvas, start.middle, start.top + 90, 20, true, THEME_TEXT,
	    "Preview");
	paint_middle(canvas, start.middle, start.top + 118, 13, false,
	    THEME_TEXT_DIM, "Open a document or a picture, or drop files here.");
	canvas_round(canvas, start.button.p0.x, start.button.p0.y, 120, 32, 6,
	    hover ? THEME_ACCENT_TOP : THEME_ACCENT_BOTTOM, THEME_ACCENT);
	paint_middle(canvas, start.middle, start.button.p0.y + 16, 13, false,
	    THEME_ACCENT_TEXT, "Open...");
	if (start.count == 0)
		return;

	list = &start.list;
	(void) canvas_text(canvas, list->p0.x + 2, list->p0.y - 14, 0, 13,
	    false, THEME_TEXT, "Recent");
	canvas_round(canvas, list->p0.x, list->p0.y, list->p1.x - list->p0.x,
	    list->p1.y - list->p0.y, 8, THEME_RAISED, THEME_BORDER_DIM);
	for (int i = 0; i < start.count; i++) {
		const char *path = app->recent[i];
		const char *name = str_rchr(path, '/');
		int y = list->p0.y + i * start_row;
		char dir[128];
		int w;

		if (app->hover == hover_recent + i)
			canvas_round(canvas, list->p0.x + 3, y + 3, list->p1.x -
			    list->p0.x - 6, start_row - 6, 6, THEME_BUTTON_TOP,
			    THEME_BUTTON_TOP);
		if (i > 0)
			canvas_fill(canvas, list->p0.x + 12, y, list->p1.x - 12,
			    y + 1, THEME_LINE);
		name = name != NULL ? name + 1 : path;
		str_ncpy(dir, sizeof(dir), path, max((int) (name - path) - 1,
		    1));
		canvas_icon(canvas, preview_format_by_name(path) ==
		    preview_format_pdf ? "file" : "image", list->p0.x + 14,
		    y + 10, 18, THEME_TEXT_DIM);
		w = min(text_width(12, false, dir) + 2, 150);
		(void) canvas_text(canvas, list->p1.x - 14 - w, y + start_row /
		    2, w, 12, false, THEME_TEXT_DIM, dir);
		(void) canvas_text(canvas, list->p0.x + 44, y + start_row / 2,
		    list->p1.x - list->p0.x - 70 - w, 13, false, THEME_TEXT,
		    name);
	}
}

/** Get what is at a position when nothing is open. */
static int start_item(app_t *app, int x, int y)
{
	const gfx_coord2_t pos = { x, y };
	gfx_rect_t view;
	start_t start;

	if (app->current != NULL)
		return hover_none;
	view_rect(app, &view);
	start_places(app, &view, &start);
	if (gfx_pix_inside_rect((gfx_coord2_t *) &pos, &start.button))
		return hover_open;
	if (gfx_pix_inside_rect((gfx_coord2_t *) &pos, &start.list))
		return hover_recent + (y - start.list.p0.y) / start_row;
	return hover_none;
}

/** Show a message for the user above the document. */
static void paint_status(app_t *app, const gfx_rect_t *view)
{
	canvas_t *canvas = &app->canvas;
	int space = view->p1.x - view->p0.x - 60;
	int w = min(text_width(13, false, app->status), space);
	int x = (view->p0.x + view->p1.x - w) / 2;
	int y = view->p1.y - 52;

	if (space < 40)
		return;
	canvas_round(canvas, x - 16, y, w + 32, 34, 8, THEME_RAISED,
	    THEME_BORDER);
	(void) canvas_text(canvas, x, y + 17, w + 2, 13, false, THEME_TEXT,
	    app->status);
}

static void paint_message(app_t *app, const gfx_rect_t *view,
    const char *title, const char *text)
{
	canvas_t *canvas = &app->canvas;
	int y = (view->p0.y + view->p1.y) / 2;
	int middle = (view->p0.x + view->p1.x) / 2;

	(void) canvas_text(canvas, middle - text_width(16, true, title) / 2,
	    y - 14, 0, 16, true, THEME_TEXT, title);
	(void) canvas_text(canvas, middle - text_width(13, false, text) / 2,
	    y + 12, 0, 13, false, THEME_TEXT_DIM, text);
}

static const char *open_error(const document_t *document)
{
	switch (document->error) {
	case EPERM:
		return "It is protected by a password. Click here to enter it.";
	case ENOTSUP:
		return "This format or its encryption is not supported.";
	case EINVAL:
		return "The file is damaged.";
	case ENOENT:
		return "There is no such file.";
	case ELIMIT:
		return "The file is too large.";
	case ENOMEM:
		return "There is not enough memory.";
	default:
		return "The file cannot be read.";
	}
}

/** Draw pages. */
void view_paint(app_t *app)
{
	document_t *document = app->current;
	canvas_t *canvas = &app->canvas;
	size_t first, last;
	gfx_rect_t view;

	if (canvas->pixels == NULL)
		return;
	if (document != NULL)
		view_layout(app, document);
	view_rect(app, &view);
	canvas_clip(canvas, view.p0.x, view.p0.y, view.p1.x, view.p1.y);
	canvas_fill(canvas, view.p0.x, view.p0.y, view.p1.x, view.p1.y,
	    app->full ? 0 : document == NULL ? THEME_FACE : VIEW_COLOR);
	if (document == NULL) {
		paint_start(app, &view);
	} else if (document->state == doc_loading) {
		paint_message(app, &view, document_name(document),
		    "Opening...");
	} else if (document->state == doc_failed) {
		paint_message(app, &view, document_name(document),
		    open_error(document));
	} else if (visible_pages(app, document, &first, &last)) {
		for (size_t i = first; i <= last; i++)
			paint_page(app, document, i, &view);
		canvas_clip(canvas, 0, 0, canvas->width, canvas->height);
		if (!app->full) {
			paint_bars(app, document, &view);
			view.p1.x = canvas->width;
			view.p1.y = canvas->height;
		}
	}
	if (app->status[0] != '\0')
		paint_status(app, &view);
	canvas_clip(canvas, 0, 0, canvas->width, canvas->height);
	window_paint_part(app, view.p0.x, view.p0.y, view.p1.x, view.p1.y);
}

/*
 * Movement
 */

/** Move the view, it is limited to the pages. */
void view_scroll(app_t *app, int dx, int dy)
{
	document_t *document = app->current;
	int x, y, w, h;
	gfx_rect_t view;
	size_t page;

	if (document == NULL || document->state != doc_ready ||
	    !document->layout_valid || app->full)
		return;
	view_rect(app, &view);
	w = view.p1.x - view.p0.x;
	h = view.p1.y - view.p0.y;
	x = min(document->scroll_x + dx, document->width + 2 * margin - w);
	y = min(document->scroll_y + dy,
	    document->tops[document->model->npages] - h);
	document->scroll_x = max(x, 0);
	document->scroll_y = max(y, 0);

	/* The current page is the one in the upper half */
	page = page_at(document, document->scroll_y + h / 3);
	if (page != document->page) {
		document->page = page;
		side_show_page(app);
	}
}

/** Go to a page. */
void view_go(app_t *app, size_t page)
{
	document_t *document = app->current;

	if (document == NULL || document->state != doc_ready)
		return;
	view_layout(app, document);
	document->page = min(page, document->model->npages - 1);
	if (app->full || document->mode == zoom_page) {
		document->layout_valid = false;
		if (document->tops != NULL)
			document->scroll_y = document->tops[document->page];
		view_layout(app, document);
	}
	if (!app->full && document->layout_valid) {
		page = document->page;
		document->scroll_y = max(document->tops[page] - margin, 0);
		view_scroll(app, 0, 0);
		/* Short pages at the end cannot be at the top */
		document->page = page;
	}
	side_show_page(app);
	document_wake(document);
	window_paint(app);
}

/** Show character of a page. */
void view_show_char(app_t *app, size_t index, size_t pos)
{
	document_t *document = app->current;
	const pdf_text_t *text;
	double x, y;
	gfx_rect_t view;
	place_t place;

	view_layout(app, document);
	text = document_text(document, document->model->pages[index].source);
	if (text == NULL || pos >= text->count || !document->layout_valid)
		return;
	if (app->full) {
		view_go(app, index);
		return;
	}
	view_rect(app, &view);
	get_place(app, document, index, &place);
	to_canvas(document, &place, (double) text->chars[pos].quad[0].x /
	    vgfx_fix_one, (double) text->chars[pos].quad[0].y / vgfx_fix_one,
	    &x, &y);
	if (y < view.p0.y + 40 || y > view.p1.y - 40)
		document->scroll_y += (int) y - (2 * view.p0.y + view.p1.y) /
		    3;
	if (x < view.p0.x + 20 || x > view.p1.x - 60)
		document->scroll_x += (int) x - (view.p0.x + view.p1.x) / 2;
	view_scroll(app, 0, 0);
	document->page = index;
	side_show_page(app);
	document_wake(document);
	window_paint(app);
}

/** Change zoom, the middle of the view stays where it is. */
void view_zoom(app_t *app, zoom_mode_t mode, double zoom)
{
	document_t *document = app->current;
	int middle, h;
	gfx_rect_t view;
	double old;

	if (document == NULL || document->state != doc_ready || app->full)
		return;
	view_layout(app, document);
	view_rect(app, &view);
	h = view.p1.y - view.p0.y;
	middle = document->scroll_x + (view.p1.x - view.p0.x) / 2;
	old = document->zoom;
	document->mode = mode;
	if (mode == zoom_fixed)
		document->zoom = zoom;
	document->layout_valid = false;
	view_layout(app, document);
	if (mode == zoom_fixed) {
		double k = document->zoom / old;

		document->scroll_x = middle * k - (view.p1.x - view.p0.x) / 2;
		document->scroll_y += h / 2 * (k - 1);
	} else {
		document->scroll_x = 0;
		if (mode == zoom_page)
			document->scroll_y = max(document->tops[
			    document->page] - margin, 0);
	}
	view_scroll(app, 0, 0);
	document_wake(document);
	window_paint(app);
}

/** Find page and position on it. */
void view_point(app_t *app, int x, int y, size_t *index, double *px,
    double *py)
{
	document_t *document = app->current;
	const preview_page_t *size;
	size_t first, last;
	place_t place;

	*index = SIZE_MAX;
	if (!visible_pages(app, document, &first, &last))
		return;
	*index = last;
	for (size_t i = first; i <= last; i++) {
		get_place(app, document, i, &place);
		if (y < place.y + place.height + page_gap / 2) {
			*index = i;
			break;
		}
	}
	get_place(app, document, *index, &place);
	size = preview_doc_page(document->doc, place.page->source);
	preview_unrotate_point(size, place.page->rotate, (x - place.x) /
	    place.scale, (y - place.y) / place.scale, px, py);
}

/*
 * Pointer
 */

/** Find character that is the nearest to a point.
 *
 * @param rdist Place to store distance in units of the page
 */
static size_t char_at(const pdf_text_t *text, double x, double y,
    double *rdist)
{
	double best = 1e18;
	size_t found = 0;

	for (size_t i = 0; i < text->count; i++) {
		const vgfx_point_t *q = text->chars[i].quad;
		double x0 = min(min(q[0].x, q[1].x), min(q[2].x, q[3].x));
		double x1 = max(max(q[0].x, q[1].x), max(q[2].x, q[3].x));
		double y0 = min(min(q[0].y, q[1].y), min(q[2].y, q[3].y));
		double y1 = max(max(q[0].y, q[1].y), max(q[2].y, q[3].y));
		double dx, dy, dist;

		if (x0 >= x1)
			continue;
		dx = fmax(fmax(x0 / vgfx_fix_one - x, x - x1 / vgfx_fix_one),
		    0);
		dy = fmax(fmax(y0 / vgfx_fix_one - y, y - y1 / vgfx_fix_one),
		    0);
		/* Lines are more important than columns */
		dist = dx * dx + 9 * dy * dy;
		if (dist < best) {
			best = dist;
			found = i;
		}
	}
	*rdist = sqrt(best);
	return found;
}

static bool word_char(uint32_t c)
{
	return c > ' ' && (c >= 128 || (c >= '0' && c <= '9') ||
	    (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '_');
}

static void select_word(document_t *document, const pdf_text_t *text,
    size_t pos)
{
	size_t start = pos, end = pos + 1;

	while (start > 0 && word_char(text->chars[start - 1].unicode))
		start--;
	while (end < text->count && word_char(text->chars[end].unicode))
		end++;
	document->sel_start = start;
	document->sel_end = end;
	document->selected = true;
}

/** Continue selecting of text or area. */
static void drag_select(app_t *app, document_t *document, int x, int y)
{
	const page_t *page = &document->model->pages[document->sel_page];
	const preview_page_t *size = preview_doc_page(document->doc,
	    page->source);
	const pdf_text_t *text;
	double px, py, dist;
	place_t place;

	get_place(app, document, document->sel_page, &place);
	preview_unrotate_point(size, page->rotate, (x - place.x) /
	    place.scale, (y - place.y) / place.scale, &px, &py);

	if (app->drag == drag_text) {
		size_t pos;

		text = document_text(document, page->source);
		if (text == NULL || text->count == 0)
			return;
		pos = char_at(text, px, py, &dist);
		document->sel_start = min(pos, app->drag_index);
		document->sel_end = max(pos, app->drag_index) + 1;
		document->selected = true;
		return;
	}

	px = fmin(fmax(px, 0), size->width);
	py = fmin(fmax(py, 0), size->height);
	if (app->drag == drag_ink) {
		vgfx_point_t *ink = realloc(app->ink, (app->nink + 1) *
		    sizeof(vgfx_point_t));

		if (ink == NULL)
			return;
		app->ink = ink;
		ink[app->nink].x = px * vgfx_fix_one;
		ink[app->nink].y = py * vgfx_fix_one;
		app->nink++;
		return;
	}
	/* The first corner is remembered in the note */
	document->area[0] = fmin(app->note_x, px);
	document->area[1] = fmin(app->note_y, py);
	document->area[2] = fmax(app->note_x, px);
	document->area[3] = fmax(app->note_y, py);
	document->area_selected = true;
}

/** Follow link at a point.
 *
 * @return @c true if there is one
 */
static bool follow_link(app_t *app, document_t *document, size_t source,
    double x, double y)
{
	for (size_t i = 0; i < document->nlinks[source]; i++) {
		const preview_item_t *link = &document->links[source][i];

		if (x < link->x0 || x > link->x1 || y < link->y0 ||
		    y > link->y1)
			continue;
		if (link->page != SIZE_MAX) {
			/* Pages can be in another order */
			for (size_t j = 0; j < document->model->npages; j++) {
				if (document->model->pages[j].source ==
				    link->page) {
					view_go(app, j);
					return true;
				}
			}
			set_status(app, "The page was removed.");
		} else if (link->value != NULL) {
			set_status(app, "%s", link->value);
		}
		return true;
	}
	return false;
}

static void finish_drag(app_t *app, document_t *document)
{
	const page_t *page;
	vgfx_point_t points[2];

	if (document->sel_page >= document->model->npages)
		return;
	page = &document->model->pages[document->sel_page];

	switch (app->tool) {
	case tool_highlight:
	case tool_underline:
		if (app->drag == drag_text && document->selected)
			edit_text_note(document, app->tool == tool_highlight ?
			    pdf_note_highlight : pdf_note_underline);
		break;
	case tool_box:
		if (app->drag != drag_area || !document->area_selected ||
		    !app->moved)
			break;
		for (int i = 0; i < 2; i++) {
			points[i].x = document->area[2 * i] * vgfx_fix_one;
			points[i].y = document->area[2 * i + 1] *
			    vgfx_fix_one;
		}
		(void) edit_add_note(document, page->source, pdf_note_box,
		    app->note_color, points, 2, NULL, 1.5);
		break;
	case tool_ink:
		if (app->drag == drag_ink && app->nink > 1)
			(void) edit_add_note(document, page->source,
			    pdf_note_ink, app->note_color, app->ink,
			    app->nink, NULL, 2);
		app->nink = 0;
		break;
	default:
		break;
	}
	if (app->drag == drag_area && !app->moved)
		document->area_selected = false;
	command_update(app);
}

static void press(app_t *app, document_t *document, int x, int y, bool twice)
{
	const pdf_text_t *text;
	size_t index, source;
	double px, py, dist = 0;

	document->selected = false;
	document->area_selected = false;
	document->sel_note = SIZE_MAX;
	view_point(app, x, y, &index, &px, &py);
	if (index == SIZE_MAX)
		return;
	document->sel_page = index;
	source = document->model->pages[index].source;
	text = document->kind == preview_kind_pdf ?
	    document_text(document, source) : NULL;

	switch (app->tool) {
	case tool_text:
		app->note_source = source;
		app->note_x = px;
		app->note_y = py;
		app->tool = tool_select;
		ask_for(app, ask_note, document, "");
		return;
	case tool_area:
	case tool_box:
		app->drag = drag_area;
		app->note_x = px;
		app->note_y = py;
		return;
	case tool_ink:
		app->drag = drag_ink;
		app->nink = 0;
		drag_select(app, document, x, y);
		return;
	case tool_select:
		document->sel_note = edit_note_at(document, source, px, py);
		if (document->sel_note != SIZE_MAX)
			return;
		break;
	default:
		break;
	}

	app->drag = drag_pan;
	if (text != NULL && text->count > 0) {
		size_t pos = char_at(text, px, py, &dist);

		if (dist < 40) {
			app->drag = drag_text;
			app->drag_index = pos;
			if (twice)
				select_word(document, text, pos);
		}
	}
}

/** Process event of the pointer.
 *
 * @return @c true if it belongs to the pages
 */
bool view_pos_event(app_t *app, pos_event_t *event)
{
	document_t *document = app->current;
	int x = event->hpos, y = event->vpos;
	gfx_rect_t view;
	int w, h, start, size, total;
	bool inside;

	view_rect(app, &view);
	inside = x >= view.p0.x && x < view.p1.x && y >= view.p0.y &&
	    y < view.p1.y;
	if (document == NULL) {
		int item = start_item(app, x, y);

		if (event->type == POS_UPDATE && inside) {
			if (item != app->hover) {
				app->hover = item;
				view_paint(app);
			}
		}
		if (event->type == POS_PRESS && item == hover_open)
			command(app, cmd_open);
		else if (event->type == POS_PRESS && item >= hover_recent)
			command_open(app, app->recent[item - hover_recent],
			    SIZE_MAX);
		return inside;
	}
	if (document->state == doc_failed && document->error == EPERM &&
	    event->type == POS_PRESS && inside)
		ask_for(app, ask_password, document, "");
	if (document->state != doc_ready || !document->layout_valid)
		return false;
	w = view.p1.x - view.p0.x;
	h = view.p1.y - view.p0.y;
	total = document->tops[document->model->npages];

	if (event->type == POS_PRESS || event->type == POS_DCLICK) {
		if (event->type == POS_DCLICK && app->tool != tool_select)
			return inside;
		app->moved = false;
		app->press_pos.x = x;
		app->press_pos.y = y;
		app->last_pos = app->press_pos;
		if (app->full) {
			view_go(app, event->btn_num == 1 ? document->page + 1 :
			    max(document->page, (size_t) 1) - 1);
			return true;
		}
		if (x >= view.p1.x && y >= view.p0.y && y < view.p1.y) {
			bar_thumb(h, total, h, document->scroll_y, &start,
			    &size);
			start += view.p0.y;
			if (y >= start && y < start + size)
				app->drag = drag_bar_v;
			else
				view_scroll(app, 0, y < start ? -h : h);
		} else if (document->mode == zoom_fixed && y >= view.p1.y &&
		    y < view.p1.y + bar_w && x >= view.p0.x) {
			app->drag = drag_bar_h;
		} else if (!inside) {
			return false;
		} else {
			press(app, document, x, y, event->type == POS_DCLICK);
		}
		document_wake(document);
		view_paint(app);
		command_update(app);
		return true;
	}

	if (event->type == POS_RELEASE && app->drag != drag_none) {
		if (app->drag > drag_bar_h)
			return false;
		if (app->tool == tool_select && !app->moved &&
		    (app->drag == drag_text || app->drag == drag_pan)) {
			size_t index;
			double px, py;

			view_point(app, x, y, &index, &px, &py);
			app->drag = drag_none;
			if (index != SIZE_MAX)
				(void) follow_link(app, document,
				    document->model->pages[index].source, px,
				    py);
		} else {
			finish_drag(app, document);
		}
		app->drag = drag_none;
		view_paint(app);
		return true;
	}

	if (event->type != POS_UPDATE)
		return inside;
	if (app->drag == drag_none) {
		if (inside)
			ui_window_set_ctl_cursor(app->window,
			    document->kind == preview_kind_pdf &&
			    app->tool <= tool_underline && app->tool !=
			    tool_area ? ui_curs_ibeam : ui_curs_arrow);
		return inside;
	}
	if (abs(x - app->press_pos.x) > 3 || abs(y - app->press_pos.y) > 3)
		app->moved = true;
	switch (app->drag) {
	case drag_pan:
		view_scroll(app, app->last_pos.x - x, app->last_pos.y - y);
		break;
	case drag_bar_v:
		bar_thumb(h, total, h, document->scroll_y, &start, &size);
		if (h > size)
			view_scroll(app, 0, (int64_t) (y - app->last_pos.y) *
			    (total - h) / (h - size));
		break;
	case drag_bar_h:
		total = document->width + 2 * margin;
		bar_thumb(w, total, w, document->scroll_x, &start, &size);
		if (w > size)
			view_scroll(app, (int64_t) (x - app->last_pos.x) *
			    (total - w) / (w - size), 0);
		break;
	case drag_text:
	case drag_area:
	case drag_ink:
		if (!app->moved)
			return true;
		/* Move the page if the pointer is at the edge */
		if (y < view.p0.y + 10)
			view_scroll(app, 0, -20);
		else if (y > view.p1.y - 10)
			view_scroll(app, 0, 20);
		drag_select(app, document, x, y);
		break;
	default:
		return false;
	}
	app->last_pos.x = x;
	app->last_pos.y = y;
	document_wake(document);
	view_paint(app);
	return true;
}

/** @}
 */
