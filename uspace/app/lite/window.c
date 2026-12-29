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

/** @addtogroup lite
 * @{
 */
/**
 * @file Window and mouse
 */

#include <gfx/bitmap.h>
#include <gfx/context.h>
#include <gfx/coord.h>
#include <gfx/render.h>
#include <macros.h>
#include <stdio.h>
#include <stdlib.h>
#include <str.h>
#include <ui/wdecor.h>
#include "lite.h"

enum {
	menu_height = 22,
	min_width = 420,
	min_height = 280,
	/** Width of the area where the button closes a tab */
	close_width = 27,
	hover_none = -1,
	hover_add = -2
};

static void wnd_close(ui_window_t *, void *);
static void wnd_kbd(ui_window_t *, void *, kbd_event_t *);
static errno_t wnd_paint(ui_window_t *, void *);
static void wnd_pos(ui_window_t *, void *, pos_event_t *);
static void wnd_resize(ui_window_t *, void *);
static void wnd_drop(ui_window_t *, void *, gfx_coord2_t *, const char *);

static ui_window_cb_t window_cb = {
	.close = wnd_close,
	.drop = wnd_drop,
	.kbd = wnd_kbd,
	.paint = wnd_paint,
	.pos = wnd_pos,
	.resize = wnd_resize
};

/** Create a bitmap for the current size of the window. */
static errno_t set_rects(editor_t *ed)
{
	view_t *v = &ed->view;
	gfx_bitmap_alloc_t alloc;
	gfx_bitmap_params_t params;
	gfx_coord2_t dims;
	gfx_rect_t rect;
	gfx_rect_t menu;
	errno_t rc;

	ui_window_get_app_rect(ed->window, &rect);
	menu = rect;
	menu.p1.y = menu.p0.y + (ui_has_shared_menus(ed->ui) ? 0 :
	    menu_height);
	ui_menu_bar_set_rect(ed->menu, &menu);
	rect.p0.y = menu.p1.y;
	ed->rect = rect;

	gfx_rect_dims(&rect, &dims);
	if (ed->bitmap != NULL && dims.x == v->width && dims.y == v->height)
		return EOK;
	if (ed->bitmap != NULL)
		(void) gfx_bitmap_destroy(ed->bitmap);
	ed->bitmap = NULL;
	v->pixels = NULL;
	if (dims.x <= 0 || dims.y <= 0)
		return EINVAL;
	gfx_bitmap_params_init(&params);
	params.rect.p1 = dims;
	rc = gfx_bitmap_create(ui_window_get_gc(ed->window), &params, NULL,
	    &ed->bitmap);
	if (rc == EOK)
		rc = gfx_bitmap_get_alloc(ed->bitmap, &alloc);
	if (rc != EOK)
		return rc;
	v->pixels = alloc.pixels;
	v->stride = alloc.pitch;
	v->width = dims.x;
	v->height = dims.y;
	return EOK;
}

/** Draw everything below the menu. */
static void draw(editor_t *ed)
{
	view_t *v = &ed->view;
	gfx_rect_t rect;

	if (v->pixels == NULL)
		return;
	ui_window_begin_paint(ed->window);
	view_draw(v);
	(void) gfx_bitmap_render(ed->bitmap, NULL, &ed->rect.p0);
	if (v->panel != panel_none) {
		rect.p0.x = ed->rect.p0.x + v->panel_x + panel_label;
		rect.p0.y = ed->rect.p0.y + panel_top + 8;
		rect.p1.x = ed->rect.p0.x + v->panel_x + v->panel_width - 36;
		rect.p1.y = rect.p0.y + 28;
		ui_entry_set_rect(ed->query, &rect);
		(void) ui_entry_paint(ed->query);
	}
	(void) gfx_update(ui_window_get_gc(ed->window));
	ui_window_end_paint(ed->window);
}

/** Show the name of the document and if it was changed. */
static void set_caption(editor_t *ed)
{
	document_t *doc = ed->view.doc;
	bool dirty = doc->revision != doc->saved;
	char text[200];

	if (ed->caption_doc == doc && ed->dirty == dirty)
		return;
	ed->caption_doc = doc;
	ed->dirty = dirty;
	(void) snprintf(text, sizeof(text), "%s%s - Text Editor",
	    dirty ? "* " : "", document_name(doc));
	(void) ui_window_set_caption(ed->window, text);
}

/** Draw the window after a change.
 *
 * @param ed Editor
 * @param reveal Scroll the text so that the caret is visible
 */
void window_update(editor_t *ed, bool reveal)
{
	if (ed->window == NULL || ed->view.pixels == NULL)
		return;
	set_caption(ed);
	view_layout(&ed->view, reveal);
	draw(ed);
}

void window_message(editor_t *ed, const char *text)
{
	ed->view.message = text;
	window_update(ed, false);
}

static errno_t wnd_paint(ui_window_t *window, void *arg)
{
	editor_t *ed = arg;
	errno_t rc = ui_window_def_paint(window);

	window_update(ed, false);
	return rc;
}

static void wnd_resize(ui_window_t *window, void *arg)
{
	editor_t *ed = arg;

	(void) set_rects(ed);
	if (ed->view.pixels != NULL)
		view_layout(&ed->view, true);
	(void) ui_window_paint(window);
}

static void wnd_close(ui_window_t *window, void *arg)
{
	editor_t *ed = arg;

	(void) window;
	if (ed->ask == ask_none)
		editor_command(ed, cmd_quit);
}

static void wnd_kbd(ui_window_t *window, void *arg, kbd_event_t *event)
{
	editor_t *ed = arg;

	if (ed->ask != ask_none)
		return;
	if (!editor_key(ed, event))
		(void) ui_window_def_kbd(window, event);
	else
		window_update(ed, true);
}

/** Open files which were dragged to the window. */
static void wnd_drop(ui_window_t *window, void *arg, gfx_coord2_t *pos,
    const char *text)
{
	editor_t *ed = arg;

	(void) window;
	(void) pos;
	while (*text != '\0' && ed->ask == ask_none) {
		const char *end = str_chr(text, '\n');
		size_t size = end != NULL ? (size_t) (end - text) :
		    str_size(text);
		char *path = str_ndup(text, size);

		if (path != NULL && path[0] == '/')
			editor_open(ed, path);
		free(path);
		text += size + (end != NULL ? 1 : 0);
	}
	window_update(ed, true);
}

/** Find what is under the pointer in the row with tabs.
 *
 * @param v View
 * @param x Position
 * @param rx Place to store position inside of the tab
 * @return Number of the tab, hover_add or hover_none
 */
static int tab_at(view_t *v, int x, int *rx)
{
	size_t index;

	if (x >= v->width - add_width)
		return hover_add;
	if (x < 6)
		return hover_none;
	index = v->first_tab + (x - 6) / v->tab_width;
	*rx = (x - 6) % v->tab_width;
	return index < list_count(&v->documents) ? (int) index : hover_none;
}

static void press_tab(editor_t *ed, int index, int rx)
{
	document_t *found = NULL;
	int i = 0;

	if (index == hover_add) {
		editor_command(ed, cmd_new);
		return;
	}
	list_foreach(ed->view.documents, link, document_t, doc) {
		if (i++ == index)
			found = doc;
	}
	if (found == NULL)
		return;
	if (rx < close_width)
		editor_close(ed, found);
	else
		ed->view.doc = found;
}

static void press_tree(editor_t *ed, int x, int y)
{
	view_t *v = &ed->view;
	project_t *p = &v->project;
	size_t row;

	y -= tab_height;
	if (y < item_height) {
		if (x >= v->side - 30)
			v->sidebar = false;
		return;
	}
	row = p->top + (y - item_height) / item_height;
	if (row >= p->rows)
		return;
	if (p->items[p->visible[row]].directory)
		editor_error(ed, project_expand(p, p->visible[row]));
	else
		editor_open(ed, p->items[p->visible[row]].path);
}

/** Press in the panel with commands, files or a question. */
static void press_panel(editor_t *ed, pos_event_t *event, int x, int y)
{
	view_t *v = &ed->view;
	size_t rows = min(v->page, v->nresults);
	size_t row;

	x -= v->panel_x;
	y -= panel_top;
	if (x < 0 || y < 0 || x >= v->panel_width ||
	    y >= panel_head + (int) rows * item_height + 5 ||
	    (y < panel_head && x >= v->panel_width - 34)) {
		editor_panel(ed, panel_none);
		return;
	}
	if (y < panel_head) {
		(void) ui_entry_pos_event(ed->query, event);
		return;
	}
	row = (y - panel_head) / item_height;
	if (row < rows) {
		v->selected = view_first_result(v) + row;
		editor_choose(ed);
	}
}

/** Scroll by moving the scroll bar. */
static void drag_bar(view_t *v, int y)
{
	document_t *doc = v->doc;
	int track = v->bottom - tab_height - v->thumb_height;

	if (track <= 0 || doc->rows <= v->rows)
		return;
	y = min(max(y - tab_height, 0), track);
	doc->top = (doc->rows - v->rows) * y / track;
}

static void press_text(editor_t *ed, pos_event_t *event, int x, int y)
{
	view_t *v = &ed->view;
	size_t pos;

	if (y >= v->bottom)
		return;
	if (x >= v->width - scroll_width && v->thumb_height > 0) {
		if (y < v->thumb_top || y >= v->thumb_top + v->thumb_height)
			drag_bar(v, y - v->thumb_height / 2);
		view_layout(v, false);
		ed->grab = y - v->thumb_top;
		ed->drag = drag_scroll;
		return;
	}
	pos = view_position(v, x, y);
	if (event->type == POS_DCLICK) {
		editor_word(v->doc, pos);
		return;
	}
	document_select(v->doc, pos, pos);
	ed->drag = drag_text;
}

/** Continue with what has started by a press. */
static void drag(editor_t *ed, pos_event_t *event, int x, int y)
{
	view_t *v = &ed->view;
	document_t *doc = v->doc;
	bool text = ed->drag == drag_text;

	if (text) {
		if (y < v->y && doc->top > 0)
			doc->top--;
		else if (y >= v->bottom)
			doc->top++;
		view_layout(v, false);
		document_select(doc, doc->anchor, view_position(v, x,
		    min(y, v->bottom - 1)));
	} else {
		drag_bar(v, y - ed->grab);
	}
	if (event->type == POS_RELEASE)
		ed->drag = drag_none;
	window_update(ed, false);
}

static void wnd_pos(ui_window_t *window, void *arg, pos_event_t *event)
{
	editor_t *ed = arg;
	view_t *v = &ed->view;
	gfx_coord2_t pos = { event->hpos, event->vpos };
	bool inside = gfx_pix_inside_rect(&pos, &ed->rect);
	bool press = event->type == POS_PRESS || event->type == POS_DCLICK;
	int x = pos.x - ed->rect.p0.x;
	int y = pos.y - ed->rect.p0.y;
	int hover = hover_none;
	int rx = 0;

	if (ed->ask != ask_none || v->pixels == NULL)
		return;
	if (ed->drag != drag_none) {
		drag(ed, event, x, y);
		return;
	}
	if (inside && v->panel != panel_none) {
		if (press) {
			press_panel(ed, event, x, y);
			window_update(ed, true);
		}
		return;
	}
	if (inside && y < tab_height)
		hover = tab_at(v, x, &rx);
	if (hover != v->hover) {
		v->hover = hover;
		window_update(ed, false);
	}
	if (!inside) {
		ui_window_def_pos(window, event);
		return;
	}
	if (event->type == POS_UPDATE) {
		ui_window_set_ctl_cursor(window, x >= v->x && y >= tab_height &&
		    y < v->bottom && x < v->width - scroll_width ?
		    ui_curs_ibeam : ui_curs_arrow);
	}
	if (!press)
		return;
	v->message = NULL;
	if (y < tab_height) {
		/* The second press of a double click is for tabs too */
		press_tab(ed, hover, rx);
		window_update(ed, true);
	} else if (x < v->side) {
		press_tree(ed, x, y);
		window_update(ed, true);
	} else {
		press_text(ed, event, x, y);
		window_update(ed, false);
	}
}

errno_t window_create(editor_t *ed)
{
	const settings_t *s = &ed->view.settings;
	ui_wnd_params_t params;
	gfx_rect_t rect;
	gfx_rect_t wrect;
	gfx_rect_t screen;
	gfx_coord2_t off;
	errno_t rc;

	ui_wnd_params_init(&params);
	params.caption = "Text Editor";
	params.style |= ui_wds_maximize_btn | ui_wds_resizable;
	rect.p0.x = 0;
	rect.p0.y = 0;
	rect.p1.x = s->width;
	rect.p1.y = s->height;
	if (ui_get_rect(ed->ui, &screen) == EOK) {
		rect.p1.x = min(rect.p1.x, screen.p1.x - screen.p0.x - 100);
		rect.p1.y = min(rect.p1.y, screen.p1.y - screen.p0.y - 90);
	}
	ui_wdecor_rect_from_app(ed->ui, params.style, &rect, &wrect);
	off = wrect.p0;
	gfx_rect_rtranslate(&off, &wrect, &params.rect);
	params.min_size.x = min_width;
	params.min_size.y = min_height;

	rc = ui_window_create(ed->ui, &params, &ed->window);
	if (rc != EOK)
		return rc;
	rc = editor_menus(ed);
	if (rc == EOK)
		rc = ui_entry_create(ed->window, "", &ed->query);
	if (rc == EOK)
		rc = set_rects(ed);
	if (rc != EOK)
		return rc;
	ui_window_set_cb(ed->window, &window_cb, ed);
	return ui_window_paint(ed->window);
}

void window_destroy(editor_t *ed)
{
	if (ed->query != NULL)
		ui_entry_destroy(ed->query);
	if (ed->bitmap != NULL)
		(void) gfx_bitmap_destroy(ed->bitmap);
	if (ed->window != NULL)
		ui_window_destroy(ed->window);
	ed->query = NULL;
	ed->bitmap = NULL;
	ed->window = NULL;
	ed->menu = NULL;
}

/** @}
 */
