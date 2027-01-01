/*
 * Copyright (c) 2026 Jiri Svoboda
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

/** @file Layout, hit testing and rendering of a directory view. */

#include <inttypes.h>
#include <macros.h>
#include <stdio.h>
#include <str.h>
#include <toaru/frame.h>
#include <toaru/label.h>
#include <toaru/theme.h>
#include <toaru/vector.h>
#include <ui/fileview.h>

enum {
	header = 54,
	column_header = 30,
	button = 32,
	place_height = 36,
	gutter = 12
};

static void fill(gfx_context_t *gc, int x, int y, int w, int h, uint32_t color)
{
	if (w > 0 && h > 0)
		draw_rectangle_solid(gc, x, y, w, h, THEME_OPAQUE(color));
}

static void box(gfx_context_t *gc, int x, int y, int w, int h, int r,
    uint32_t color)
{
	if (w > 0 && h > 0)
		toaru_vec_box(gc, x, y, w, h, r, THEME_OPAQUE(color),
		    THEME_OPAQUE(color));
}

static int width(const char *text, int len)
{
	return toaru_text_width(toaru_font_sans, 14, text, len);
}

static void label(gfx_context_t *gc, int x, int y, int w, const char *text,
    uint32_t color)
{
	if (w > 10)
		toaru_text_draw_fit(gc, toaru_font_sans, 14, x, y + 5, w,
		    text, color);
}

static void centered(gfx_context_t *gc, int x, int y, int w, const char *text,
    uint32_t color)
{
	label(gc, x + max(0, (w - width(text, -1)) / 2), y, w, text, color);
}

static void icon(gfx_context_t *gc, int x, int y, int size, const char *name,
    uint32_t color)
{
	(void) toaru_vec_icon(gc, name, x, y, size, THEME_OPAQUE(color));
}

void ui_file_view_size(char *out, size_t size, uint64_t bytes)
{
	static const char *const units[] = { "B", "KiB", "MiB", "GiB", "TiB" };
	uint64_t unit = 1;
	int i = 0;

	while (i < 4 && bytes >= unit * 1024) {
		unit *= 1024;
		++i;
	}
	if (i == 0)
		snprintf(out, size, "%" PRIu64 " B", bytes);
	else
		snprintf(out, size, "%" PRIu64 ".%u %s", bytes / unit,
		    (unsigned) (bytes % unit * 10 / unit), units[i]);
}

/** Fit components starting at the leaf so the current folder stays visible. */
static void breadcrumbs(ui_file_view_t *v)
{
	size_t end = str_size(v->dir);
	int used = 0;

	v->ncrumbs = 0;
	while (v->ncrumbs < ui_fv_max_crumbs) {
		size_t start = end;
		while (start > 1 && v->dir[start - 1] != '/')
			start--;
		int w = end == 1 ? 34 : width(v->dir + start, end - start) + 18;
		if (used && used + w > v->field_width - 8)
			break;
		int i = v->ncrumbs++;
		v->crumbs[i].start = start;
		v->crumbs[i].end = end;
		v->crumbs[i].width = min(w, v->field_width - 8);
		used += w + 14;
		if (end == 1)
			break;
		end = max((size_t) 1, start - 1);
	}

	int x = v->field + 4;
	for (int i = v->ncrumbs - 1; i >= 0; --i) {
		v->crumbs[i].x = x;
		x += v->crumbs[i].width + 14;
	}
}

void ui_file_view_layout(ui_file_view_t *v, int w, int h)
{
	v->width = w;
	v->height = h;
	v->side = w >= 590 ? min(200, w / 4) : 0;
	v->field = v->side + 114;
	v->field_width = w - v->field - 118;
	v->top = header + (v->mode == ui_fv_list ? column_header : 10);
	v->left = v->side + gutter;
	int available = max(1, w - v->left - gutter);
	int cell = v->mode == ui_fv_tiles ? 240 : 108;
	v->columns = v->mode == ui_fv_list ? 1 : max(1, available / cell);
	v->cell = available / v->columns;
	v->left += (available - v->columns * v->cell) / 2;
	v->row = v->mode == ui_fv_grid ? 104 : v->mode == ui_fv_tiles ? 76 : 40;

	int rows = (v->visible + v->columns - 1) / v->columns;
	int viewport = max(1, h - v->top);
	int total = rows * v->row + 8;
	v->maximum = max(0, total - viewport);
	v->scroll = min(max(0, v->scroll), v->maximum);
	v->thumb = v->maximum ? max(22, (int) ((int64_t) viewport * viewport /
	    total)) : 0;
	v->thumb_y = v->top + (int) ((int64_t) (viewport - v->thumb) *
	    v->scroll / max(1, v->maximum));
	for (int i = 0; i < v->nplaces; ++i)
		v->places[i].y = 44 + i * place_height + (i >= v->storage ? 44 : 0);
	breadcrumbs(v);
}

void ui_file_view_scroll(ui_file_view_t *v, int y)
{
	int range = max(1, v->height - v->top - v->thumb);
	int pos = max(0, min(range, y - v->top - v->thumb / 2));

	v->scroll = (int) ((int64_t) v->maximum * pos / range);
}

int ui_file_view_hit(ui_file_view_t *v, int x, int y)
{
	if (x < 0 || y < 0 || x >= v->width || y >= v->height)
		return ui_fv_none;
	if (x < v->side) {
		for (int i = 0; i < v->nplaces; ++i) {
			int top = v->places[i].y;
			if (y >= top && y < top + place_height &&
			    top + place_height <= v->height)
				return ui_fv_place + i;
		}
		return ui_fv_none;
	}
	if (y >= 10 && y < 10 + button) {
		int dx = x - v->side - 10;
		if (dx >= 0 && dx < 3 * button)
			return ui_fv_back + dx / button;
		dx = x - (v->width - 10 - 3 * button);
		if (dx >= 0 && dx < 3 * button)
			return ui_fv_search + dx / button;
		if (x >= v->field && x < v->field + v->field_width) {
			if (v->editing == ui_fv_none) {
				for (int i = 1; i < v->ncrumbs; ++i) {
					if (x >= v->crumbs[i].x &&
					    x < v->crumbs[i].x + v->crumbs[i].width)
						return ui_fv_crumb + i;
				}
			}
			return ui_fv_location;
		}
	}
	if (y < v->top)
		return ui_fv_none;
	if (x >= v->width - 10 && v->maximum)
		return ui_fv_scrollbar;
	if (x < v->left || x >= v->left + v->columns * v->cell)
		return ui_fv_space;
	int row = (y - v->top + v->scroll) / v->row;
	int index = row * v->columns + (x - v->left) / v->cell;
	return index < v->visible ? index : ui_fv_space;
}

static void sidebar(ui_file_view_t *v, gfx_context_t *gc)
{
	int side = v->side;

	fill(gc, 0, 0, side, v->height, THEME_FACE);
	fill(gc, side - 1, 0, 1, v->height, THEME_LINE);
	label(gc, 21, 25, side - 32, "Places", THEME_TEXT_DIM);
	for (int i = 0; i < v->nplaces; i++) {
		ui_file_place_t *p = &v->places[i];
		int y = p->y;
		bool active = str_cmp(v->dir, p->path) == 0;
		uint32_t color = active ? THEME_SELECT_TEXT : THEME_TEXT;

		if (y + place_height > v->height)
			break;
		if (i == v->storage) {
			fill(gc, 18, y - 36, side - 36, 1, THEME_LINE);
			label(gc, 21, y - 16, side - 32, "Storage", THEME_TEXT_DIM);
		}
		if (active || v->hover == ui_fv_place + i)
			box(gc, 8, y + 1, side - 17, 34, 8,
			    active ? THEME_SELECT : THEME_LINE);
		icon(gc, 19, y + 8, 20, p->icon, color);
		label(gc, 49, y + 18, side - 62, p->title, color);
	}
}

static void tool(ui_file_view_t *v, gfx_context_t *gc, int id, int x,
    const char *name, bool disabled, bool active)
{
	if (active || (v->hover == id && !disabled))
		box(gc, x, 10, button, button, 8, active ? THEME_SELECT : THEME_LINE);
	icon(gc, x + 6, 16, 20, name, disabled ? THEME_TEXT_OFF :
	    active ? THEME_SELECT_TEXT : THEME_TEXT);
}

static void path_bar(ui_file_view_t *v, gfx_context_t *gc)
{
	int x = v->field;
	int w = v->field_width;

	if (w < 20)
		return;
	box(gc, x, 9, w, 34, 9, THEME_FACE);
	if (v->editing != ui_fv_none) {
		toaru_vec_outline(gc, x + 1, 10, w - 2, 32, 8, 2,
		    THEME_OPAQUE(THEME_ACCENT));
		int start = 0;
		while (start < (int) v->caret &&
		    width(v->input + start, v->caret - start) > w - 26) {
			uint32_t c;
			start += toaru_text_decode(v->input + start, v->caret - start, &c);
		}
		int dx = width(v->input + start, v->caret - start);
		if (v->select_all)
			box(gc, x + 8, 15, dx + 4, 22, 3, THEME_SELECT);
		if (v->editing == ui_fv_search && v->input[0] == '\0')
			label(gc, x + 13, 26, w - 24, "Search in folder", THEME_TEXT_DIM);
		else
			label(gc, x + 10, 26, w - 20, v->input + start, THEME_TEXT);
		fill(gc, x + 10 + dx, 17, 1, 18, THEME_TEXT);
		return;
	}
	for (int i = v->ncrumbs - 1; i >= 0; --i) {
		x = v->crumbs[i].x;
		w = v->crumbs[i].width;
		if (v->hover == ui_fv_crumb + i || (!i && v->hover == ui_fv_location))
			box(gc, x, 12, w, 28, 7, THEME_LINE);
		if (v->crumbs[i].end == 1) {
			icon(gc, x + 7, 16, 20, "home", THEME_TEXT);
			if (!i && v->field_width > 94)
				label(gc, x + 34, 26, v->field_width - 44, "Home", THEME_TEXT);
		} else {
			const char *part = v->dir + v->crumbs[i].start;
			if (i == 0)
				label(gc, x + 9, 26, w - 18, part, THEME_TEXT);
			else
				toaru_text_draw(gc, toaru_font_sans, 14, x + 9, 31, part,
				    v->crumbs[i].end - v->crumbs[i].start, THEME_TEXT_DIM);
		}
		if (i)
			icon(gc, x + w, 19, 14, "forward", THEME_TEXT_OFF);
	}
}

static void toolbar(ui_file_view_t *v, gfx_context_t *gc)
{
	int x = v->side + 10;
	int right = v->width - 10 - 3 * button;

	tool(v, gc, ui_fv_back, x, "back", v->current == 0, false);
	tool(v, gc, ui_fv_forward, x + button, "forward", v->current == v->last, false);
	tool(v, gc, ui_fv_up, x + 2 * button, "up", str_cmp(v->dir, "/") == 0, false);
	tool(v, gc, ui_fv_search, right, "search", false, v->editing == ui_fv_search);
	tool(v, gc, ui_fv_icons, right + button, "grid", false, v->mode == ui_fv_grid);
	tool(v, gc, ui_fv_details, right + 2 * button, "rows", false, v->mode == ui_fv_list);
	path_bar(v, gc);
	fill(gc, v->side, header - 1, v->width - v->side, 1, THEME_LINE);
	if (v->mode == ui_fv_list) {
		x = v->left;
		label(gc, x + 12, header + 15, 95, "Name", THEME_TEXT_DIM);
		if (v->cell >= 430)
			label(gc, x + v->cell - 238, header + 15, 110, "Type", THEME_TEXT_DIM);
		label(gc, x + v->cell - 94, header + 15, 80, "Size", THEME_TEXT_DIM);
		fill(gc, x, v->top - 1, v->cell, 1, THEME_LINE);
	}
}

/** A tab, the back, a paper edge and the front cover. */
static void folder(gfx_context_t *gc, int x, int y, int w)
{
	int r = max(2, w / 11);
	uint32_t color = theme_is_light() ? 0x4284de : 0x619fee;
	uint32_t back = theme_mix(color, 0x173969, 110);

	box(gc, x, y, w / 2, w / 3, r, back);
	box(gc, x, y + w / 9, w, w * 2 / 3, r, back);
	box(gc, x + r, y + w / 5, w - 2 * r, w / 3, 2, 0xe6f1ff);
	toaru_vec_box(gc, x, y + w / 4, w, w * 8 / 15, r,
	    THEME_OPAQUE(theme_mix(color, 0xffffff, 55)), THEME_OPAQUE(color));
}

static void draw_item(ui_file_view_t *v, gfx_context_t *gc, int i, int y)
{
	ui_file_item_t *item = v->items[i];
	int w = v->cell;
	int x = v->left + (i % v->columns) * w;
	uint32_t color = item->selected ? THEME_SELECT_TEXT : THEME_TEXT;
	uint32_t dim = item->selected ? THEME_SELECT_TEXT : THEME_TEXT_DIM;
	char size[40];

	if (item->selected || v->hover == i)
		box(gc, x + 2, y + 2, w - 4, v->row - 4, 9,
		    item->selected ? THEME_SELECT : THEME_FACE);
	ui_file_view_size(size, sizeof(size), item->size);
	if (v->mode == ui_fv_list) {
		if (item->directory)
			folder(gc, x + 10, y + 11, 22);
		else
			(void) toaru_vec_icon(gc, item->icon, x + 8, y + 7, 26, 0);
		label(gc, x + 44, y + 20, w - (w >= 430 ? 295 : 151), item->name, color);
		if (w >= 430)
			label(gc, x + w - 238, y + 20, 132, item->kind, dim);
		label(gc, x + w - 94, y + 20, 88, item->directory ? "—" : size, dim);
	} else if (v->mode == ui_fv_tiles) {
		if (item->directory)
			folder(gc, x + 13, y + 20, 46);
		else
			(void) toaru_vec_icon(gc, item->icon, x + 10, y + 12, 52, 0);
		label(gc, x + 72, y + 26, w - 86, item->name, color);
		label(gc, x + 72, y + 49, w - 86, item->directory ? item->kind : size, dim);
	} else {
		int mid = x + w / 2;
		if (item->directory)
			folder(gc, mid - 32, y + 17, 64);
		else
			(void) toaru_vec_icon(gc, item->icon, mid - 32, y + 9, 64, 0);
		centered(gc, x + 6, y + 84, w - 12, item->name, color);
	}
}

/** Draw just the visible rows into a clipped subregion. Memory usage is
 * independent of the total pixel height of the listing.
 */
void ui_file_view_draw(ui_file_view_t *v, void *pixels, int pitch)
{
	gfx_context_t gc = {
		.width = v->width, .height = v->height, .depth = 32,
		.buffer = pixels, .backbuffer = pixels, .stride = pitch
	};

	fill(&gc, 0, 0, v->width, v->height, THEME_PAPER);
	if (v->side)
		sidebar(v, &gc);
	toolbar(v, &gc);
	if (v->height <= v->top)
		return;
	gc.backbuffer += v->top * pitch;
	gc.buffer = gc.backbuffer;
	gc.height -= v->top;
	if (!v->visible) {
		int x = v->side;
		int w = v->width - x;
		int y = gc.height / 2;
		bool search = v->editing == ui_fv_search;

		icon(&gc, x + w / 2 - 25, y - 44, 50, search ? "search" : "folder",
		    THEME_TEXT_OFF);
		centered(&gc, x, y + 25, w, search ? "No matching files" :
		    "This folder is empty", THEME_TEXT_DIM);
	}
	for (int i = v->scroll / v->row * v->columns; i < v->visible; ++i) {
		int y = i / v->columns * v->row - v->scroll;
		if (y >= gc.height)
			break;
		draw_item(v, &gc, i, y);
	}
	if (v->thumb)
		box(&gc, v->width - 8, v->thumb_y - v->top, 5, v->thumb, 3,
		    v->hover == ui_fv_scrollbar ? THEME_THUMB_HELD : THEME_THUMB);
	if (v->error) {
		int x = v->side + 10;
		box(&gc, x, gc.height - 42, v->width - x - 10, 34, 8, THEME_RAISED);
		label(&gc, x + 10, gc.height - 25, v->width - x - 30, v->error, THEME_BAD);
	}
}
