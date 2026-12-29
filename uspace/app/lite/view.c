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
 * @file Document view, tab strip, project tree and command palette
 */

#include <macros.h>
#include <stdio.h>
#include <str.h>
#include <toaru/frame.h>
#include <toaru/label.h>
#include <toaru/theme.h>
#include <toaru/vector.h>
#include "view.h"

int view_cell(unsigned size)
{
	return max(1, toaru_text_advance(toaru_font_mono, size, 'M'));
}

/** Column within the current screen row. */
size_t view_column(view_t *v)
{
	document_t *doc = v->doc;
	line_t *line = &doc->lines[document_line(doc, doc->caret)];

	return document_column(doc, doc->caret) -
	    (document_row(doc, doc->caret) - line->row) * doc->wrap;
}

/** Keep the active tab and, after keyboard input, caret on screen. */
void view_layout(view_t *v, bool reveal)
{
	document_t *doc = v->doc;
	size_t active = 0;
	size_t count = 0;
	int width = v->width - add_width - 6;
	size_t tabs = max(1, width / 118);
	size_t row;
	size_t col;
	int track;

	list_foreach(v->documents, link, document_t, tab) {
		if (doc == tab)
			active = count;
		count++;
	}
	v->first_tab = min(v->first_tab, active);
	if (active >= v->first_tab + tabs)
		v->first_tab = active - tabs + 1;
	if (count <= tabs)
		v->first_tab = 0;
	else
		v->first_tab = min(v->first_tab, count - tabs);
	v->tab_width = width / (int) min(tabs, count);

	v->cell = view_cell(v->settings.font);
	v->line = v->settings.font + 6;
	v->side = v->sidebar ? min(side_width, v->width / 3) : 0;
	v->x = v->side + (v->numbers ? 68 : 15);
	v->y = tab_height + 9;
	v->bottom = v->height - (v->status || v->message != NULL ?
	    status_height : 0);
	v->rows = max(1, (v->bottom - v->y - 4) / v->line);
	v->columns = max(1, (v->width - v->x - scroll_width - 6) / v->cell);
	/* Keep tab stops aligned across continuation rows. */
	size_t wrap = max(v->settings.tab, v->columns -
	    v->columns % v->settings.tab);
	document_layout(doc, v->wrap ? wrap : 0, v->settings.tab);
	if (v->wrap)
		doc->left = 0;
	if (reveal) {
		row = document_row(doc, doc->caret);
		col = view_column(v);
		doc->top = min(doc->top, row);
		if (row >= doc->top + v->rows)
			doc->top = row + 1 - v->rows;
		doc->left = min(doc->left, col);
		if (!v->wrap && col >= doc->left + v->columns)
			doc->left = col + 1 - v->columns;
	}
	doc->top = min(doc->top, doc->rows - min(doc->rows, v->rows));
	track = v->bottom - tab_height;
	v->thumb_height = doc->rows > v->rows ?
	    max(22, (int) (track * v->rows / doc->rows)) : 0;
	v->thumb_top = tab_height;
	if (v->thumb_height > 0)
		v->thumb_top += (track - v->thumb_height) * doc->top /
		    (doc->rows - v->rows);

	v->panel_width = min(v->width - 24, 510);
	v->panel_x = (v->width - v->panel_width) / 2;
	v->page = min(9, max(1, (v->bottom - panel_top - panel_head - 12) /
	    item_height));
}

size_t view_position(view_t *v, int x, int y)
{
	size_t row = v->doc->top + max(0, y - v->y) / v->line;
	size_t col = v->doc->left + max(0, x - v->x + v->cell / 2) / v->cell;

	return document_at_column(v->doc, row, col);
}

static void fill(gfx_context_t *gc, int x, int y, int w, int h, uint32_t color)
{
	if (w <= 0 || h <= 0)
		return;
	draw_rectangle_solid(gc, x, y, w, h, THEME_OPAQUE(color));
}

static void box(gfx_context_t *gc, int x, int y, int w, int h, int r,
    uint32_t color)
{
	toaru_vec_box(gc, x, y, w, h, r, THEME_OPAQUE(color),
	    THEME_OPAQUE(color));
}

static void label(gfx_context_t *gc, int x, int y, int width, const char *s,
    uint32_t color)
{
	if (width >= 12)
		toaru_text_draw_fit(gc, toaru_font_sans, 13, x, y + 5, width,
		    s, color);
}

static void icon(gfx_context_t *gc, int x, int y, const char *name,
    uint32_t color)
{
	(void) toaru_vec_icon(gc, name, x, y - 8, 16, THEME_OPAQUE(color));
}

static void tabs_draw(view_t *v, gfx_context_t *gc)
{
	int i = 0;
	int x = 6;
	int w = v->tab_width;
	int center = tab_height / 2;

	fill(gc, 0, 0, v->width, tab_height, THEME_FACE);
	fill(gc, 0, tab_height - 1, v->width, 1, THEME_LINE);
	list_foreach(v->documents, link, document_t, doc) {
		bool active = doc == v->doc;
		bool hover = v->hover == i;
		const char *name = document_name(doc);
		int tw = toaru_text_width(toaru_font_sans, 13, name, -1);

		if ((size_t) i++ < v->first_tab)
			continue;
		if (x + w > v->width - add_width)
			break;
		if (active || hover)
			box(gc, x, 5, w - 3, 29, 14, active ?
			    THEME_BUTTON_TOP : THEME_RAISED);
		if (active)
			toaru_vec_outline(gc, x, 5, w - 3, 29, 14, 1,
			    THEME_OPAQUE(THEME_BUTTON_BORDER));
		if (doc->revision != doc->saved && !hover)
			box(gc, x + 12, 16, 8, 8, 4, THEME_ACCENT);
		else if (hover)
			icon(gc, x + 8, center, "close", THEME_TEXT);
		label(gc, x + max(27, (w - tw) / 2), center, w - 50, name,
		    active ? THEME_TEXT : THEME_TEXT_DIM);
		x += w;
	}
	x = v->width - add_width / 2;
	box(gc, x - 14, 5, 28, 29, 14, v->hover == -2 ?
	    THEME_BUTTON_BORDER : THEME_BUTTON_TOP);
	fill(gc, x - 6, center - 1, 12, 2, THEME_TEXT);
	fill(gc, x - 1, center - 6, 2, 12, THEME_TEXT);
}

static void tree_draw(view_t *v, gfx_context_t *gc)
{
	project_t *p = &v->project;
	int y = tab_height + item_height / 2;

	fill(gc, 0, tab_height, v->side, v->height - tab_height, THEME_FACE);
	fill(gc, v->side - 1, tab_height, 1, v->height - tab_height, THEME_LINE);
	icon(gc, 8, y, "folder", THEME_ACCENT);
	label(gc, 30, y, v->side - 58, p->root, THEME_TEXT);
	icon(gc, v->side - 24, y, "close", THEME_TEXT_DIM);
	for (size_t i = p->top; i < p->rows; i++) {
		project_item_t *item = &p->items[p->visible[i]];
		const char *name = str_rchr(item->path, '/') + 1;
		int x = min(v->side - 58, 12 + 14 * (int) item->depth);
		bool active = v->doc->path != NULL &&
		    str_cmp(item->path, v->doc->path) == 0;

		y += item_height;
		if (y + item_height / 2 >= v->bottom)
			break;
		if (active)
			box(gc, 5, y - 12, v->side - 11, 24, 5, THEME_SELECT);
		if (item->directory)
			icon(gc, x, y, item->expanded ? "down" : "forward",
			    THEME_ACCENT);
		else
			icon(gc, x, y, syntax_language(name) == lang_text ?
			    "file" : "code", THEME_TEXT_DIM);
		label(gc, x + 21, y, v->side - x - 30, name,
		    active ? THEME_SELECT_TEXT : THEME_TEXT);
	}
}

static uint32_t token_color(token_t token)
{
	switch (token) {
	case tok_keyword:
		return theme_is_light() ? 0x862d94 : 0xe899cb;
	case tok_number:
		return theme_is_light() ? 0xae5114 : 0xffb869;
	case tok_string:
		return theme_is_light() ? 0x257337 : 0xaddda5;
	case tok_comment:
		return THEME_TEXT_DIM;
	case tok_function:
		return THEME_INFO;
	case tok_directive:
		return theme_is_light() ? 0x97610d : 0xf7cf7e;
	default:
		return THEME_TEXT;
	}
}

/** Draw only visible cells of a logical line, including soft wraps. */
static void line_draw(view_t *v, gfx_context_t *gc, size_t index)
{
	document_t *doc = v->doc;
	line_t *line = &doc->lines[index];
	syntax_t state = line->state;
	size_t start = min(doc->caret, doc->anchor);
	size_t finish = max(doc->caret, doc->anchor);
	size_t pos = line->start;
	size_t end = document_end(doc, index);
	size_t token_end = pos;
	uint32_t color = THEME_TEXT;
	size_t col = 0;
	int y = v->y + ((int) line->row - (int) doc->top) * v->line;

	if (v->numbers && y >= v->y) {
		char number[24];
		int w;

		snprintf(number, sizeof(number), "%zu", index + 1);
		w = toaru_text_width(toaru_font_mono, 12, number, -1);
		toaru_text_draw(gc, toaru_font_mono, 12, v->x - 17 - w,
		    y + v->line / 2 + 4, number, -1,
		    document_line(doc, doc->caret) == index ?
		    THEME_TEXT : THEME_TEXT_DIM);
	}

	while (pos < end) {
		size_t prev = pos;
		char32_t c;
		size_t cells;
		int x;

		if (doc->wrap && col == doc->wrap) {
			col = 0;
			y += v->line;
		}
		if (y >= v->y + (int) v->rows * v->line ||
		    col >= doc->left + v->columns)
			break;
		if (pos == token_end && v->settings.highlight) {
			color = token_color(syntax_next(doc->language,
			    &state, doc->text, end, &token_end));
		}
		c = str_decode(doc->text, &pos, end);
		cells = c == '\t' ? doc->tab - col % doc->tab : 1;
		x = v->x + ((int) col - (int) doc->left) * v->cell;
		col += cells;
		if (y < v->y || col <= doc->left)
			continue;
		bool selected = prev >= start && prev < finish;
		if (selected) {
			int x0 = max(x, v->x);

			fill(gc, x0, y, x + (int) cells * v->cell - x0,
			    v->line, THEME_SELECT);
		}
		if (c > ' ')
			toaru_text_draw(gc, toaru_font_mono, v->settings.font,
			    x, y + v->settings.font + 1, doc->text + prev,
			    pos - prev, selected ? THEME_SELECT_TEXT : color);
	}
	if (pos == end && end >= start && end < finish && col >= doc->left &&
	    y >= v->y && y < v->y + (int) v->rows * v->line)
		fill(gc, v->x + (col - doc->left) * v->cell, y, v->cell,
		    v->line, THEME_SELECT);
}

static void text_draw(view_t *v, gfx_context_t *gc)
{
	document_t *doc = v->doc;
	size_t row = document_row(doc, doc->caret);
	size_t col = view_column(v);
	int y = v->y + ((int) row - (int) doc->top) * v->line;
	bool visible = row >= doc->top && row < doc->top + v->rows;

	if (v->numbers && visible)
		fill(gc, v->side, y, v->width - v->side, v->line, THEME_STRIPE);
	for (size_t i = document_at_row(doc, doc->top); i < doc->count &&
	    doc->lines[i].row < doc->top + v->rows; i++)
		line_draw(v, gc, i);
	if (visible && v->panel == panel_none && col >= doc->left &&
	    col <= doc->left + v->columns)
		fill(gc, v->x + (col - doc->left) * v->cell, y + 1, 2,
		    v->line - 2, THEME_INFO);
	if (v->thumb_height > 0)
		box(gc, v->width - 9, v->thumb_top, 6, v->thumb_height, 3,
		    THEME_THUMB);
}

static void status_draw(view_t *v, gfx_context_t *gc)
{
	document_t *doc = v->doc;
	int y = v->bottom + status_height / 2;
	char buf[192];
	int w;

	fill(gc, 0, v->bottom, v->width, status_height, THEME_FACE);
	fill(gc, 0, v->bottom, v->width, 1, THEME_LINE);
	snprintf(buf, sizeof(buf), "Ln %zu    Col %zu      %s    UTF-8    %s",
	    document_line(doc, doc->caret) + 1, document_column(doc,
	    doc->caret) + 1, doc->language == lang_c ? "C" :
	    doc->language == lang_lua ? "Lua" : "Plain text",
	    doc->crlf ? "CRLF" : "LF");
	w = toaru_text_width(toaru_font_sans, 13, buf, -1);
	label(gc, v->width - w - 14, y, w, buf, THEME_TEXT_DIM);
	label(gc, 12, y, v->width - w - 40, v->message != NULL ? v->message :
	    doc->path != NULL ? doc->path : document_name(doc), THEME_TEXT_DIM);
}

size_t view_first_result(view_t *v)
{
	return v->selected < v->page ? 0 : v->selected + 1 - v->page;
}

static void panel_draw(view_t *v, gfx_context_t *gc)
{
	static const char *const titles[] = {
		[panel_commands] = "Command",
		[panel_files] = "Find file",
		[panel_find] = "Find",
		[panel_replace_find] = "Replace all",
		[panel_replace] = "Replace with",
		[panel_line] = "Go to line",
		[panel_folder] = "Open folder"
	};
	int x = v->panel_x;
	int w = v->panel_width;
	int y = panel_top;
	bool list = v->panel == panel_files || v->panel == panel_commands;
	size_t rows = list ? max(1, min(v->page, v->nresults)) : 0;
	int h = panel_head + rows * item_height + 5;

	box(gc, x, y, w, h, 9, THEME_RAISED);
	toaru_vec_outline(gc, x, y, w, h, 9, 1, THEME_OPAQUE(THEME_BORDER));
	label(gc, x + 15, y + 22, panel_label - 20, titles[v->panel],
	    THEME_TEXT);
	icon(gc, x + w - 26, y + 22, "close", THEME_TEXT_DIM);
	y += panel_head;
	if (list && v->nresults == 0)
		label(gc, x + 15, y + 12, w - 30, "No matches", THEME_TEXT_DIM);
	for (size_t i = view_first_result(v); i < v->nresults && rows > 0;
	    i++, rows--) {
		result_t *result = &v->results[i];
		bool active = i == v->selected;

		if (active)
			box(gc, x + 6, y, w - 12, 25, 5, THEME_SELECT);
		label(gc, x + 15, y + 12, w - (result->shortcut ? 138 : 30),
		    result->label, active ? THEME_SELECT_TEXT : THEME_TEXT);
		if (result->shortcut != NULL)
			label(gc, x + w - 116, y + 12, 106, result->shortcut,
			    THEME_TEXT_DIM);
		y += item_height;
	}
}

void view_draw(view_t *v)
{
	gfx_context_t gc = {
		.width = v->width,
		.height = v->height,
		.depth = 32,
		.size = v->stride * v->height,
		.buffer = (char *) v->pixels,
		.backbuffer = (char *) v->pixels,
		.stride = v->stride
	};

	fill(&gc, 0, 0, v->width, v->height, THEME_PAPER);
	tabs_draw(v, &gc);
	if (v->side)
		tree_draw(v, &gc);
	text_draw(v, &gc);
	if (v->status || v->message != NULL)
		status_draw(v, &gc);
	if (v->panel != panel_none)
		panel_draw(v, &gc);
}

/** @}
 */
