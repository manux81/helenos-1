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
 * @file Window, tabs, tools and status
 */

#include <errno.h>
#include <gfx/context.h>
#include <gfx/render.h>
#include <io/keycode.h>
#include <macros.h>
#include <mem.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <str.h>
#include <toaru/theme.h>
#include <ui/control.h>
#include <ui/menu.h>
#include <ui/menudd.h>
#include <ui/wdecor.h>
#include "preview.h"

enum {
	window_w = 1000,
	window_h = 720,
	tab_w = 190,
	button_size = 28,
	search_w = 170,
	/** Lines for one step of the wheel are three */
	line_step = 28
};

/** Item of a menu */
typedef struct {
	const char *caption;
	const char *shortcut;
	command_t command;
} item_t;

/** Button above the document */
typedef struct {
	const char *icon;
	/** Text or shape of an icon that is not in the system */
	const char *text;
	command_t command;
	/** Space before the button */
	int space;
	const char *help;
} button_t;

static const item_t file_items[] = {
	{ "~O~pen...", "Ctrl-O", cmd_open },
	{ "Open ~R~ecent...", "", cmd_recent },
	{ "", NULL, 0 },
	{ "~S~ave", "Ctrl-S", cmd_save },
	{ "Save ~A~s...", "Ctrl-Shift-S", cmd_save_as },
	{ "~E~xport...", "Ctrl-E", cmd_export },
	{ "", NULL, 0 },
	{ "~P~rint...", "Ctrl-P", cmd_print },
	{ "", NULL, 0 },
	{ "~C~lose", "Ctrl-W", cmd_close },
	{ "E~x~it", "Ctrl-Q", cmd_quit },
	{ NULL, NULL, 0 }
};

static const item_t edit_items[] = {
	{ "~U~ndo", "Ctrl-Z", cmd_undo },
	{ "~R~edo", "Ctrl-Y", cmd_redo },
	{ "", NULL, 0 },
	{ "~C~opy", "Ctrl-C", cmd_copy },
	{ "Select ~A~ll", "Ctrl-A", cmd_select_all },
	{ "~D~elete Annotation", "Del", cmd_delete },
	{ "", NULL, 0 },
	{ "~F~ind", "Ctrl-F", cmd_find },
	{ "Find ~N~ext", "Ctrl-G", cmd_find_next },
	{ "Find ~P~revious", "Ctrl-Shift-G", cmd_find_prev },
	{ NULL, NULL, 0 }
};

static const item_t view_items[] = {
	{ "Zoom ~I~n", "Ctrl-+", cmd_zoom_in },
	{ "Zoom ~O~ut", "Ctrl--", cmd_zoom_out },
	{ "~A~ctual Size", "Ctrl-1", cmd_zoom_100 },
	{ "Fit ~P~age", "Ctrl-0", cmd_fit_page },
	{ "Fit ~W~idth", "Ctrl-2", cmd_fit_width },
	{ "", NULL, 0 },
	{ "~S~ide Panel", "F9", cmd_sidebar },
	{ "~M~iniatures", "", cmd_side_pages },
	{ "~C~hapters", "", cmd_side_outline },
	{ "~D~ocument Info", "Ctrl-I", cmd_side_info },
	{ "", NULL, 0 },
	{ "~F~ull Screen", "F11", cmd_full_screen },
	{ NULL, NULL, 0 }
};

static const item_t go_items[] = {
	{ "~P~revious Page", "PgUp", cmd_page_prev },
	{ "~N~ext Page", "PgDn", cmd_page_next },
	{ "~F~irst Page", "Home", cmd_page_first },
	{ "~L~ast Page", "End", cmd_page_last },
	{ "~G~o to Page...", "Ctrl-L", cmd_page_go },
	{ "", NULL, 0 },
	{ "Next ~D~ocument", "Ctrl-Tab", cmd_tab_next },
	{ NULL, NULL, 0 }
};

static const item_t tools_items[] = {
	{ "Select ~T~ext", "", cmd_tool_select },
	{ "Select ~A~rea", "", cmd_tool_area },
	{ "~H~ighlight", "", cmd_tool_highlight },
	{ "~U~nderline", "", cmd_tool_underline },
	{ "Add Te~x~t", "", cmd_tool_text },
	{ "~B~ox", "", cmd_tool_box },
	{ "~D~raw", "", cmd_tool_ink },
	{ "", NULL, 0 },
	{ "Rotate ~L~eft", "Ctrl-Shift-R", cmd_rotate_left },
	{ "~R~otate Right", "Ctrl-R", cmd_rotate_right },
	{ "~C~rop to Area", "Ctrl-K", cmd_crop },
	{ "Sh~o~w Whole Picture", "", cmd_uncrop },
	{ "", NULL, 0 },
	{ "Move Page U~p~", "Alt-Up", cmd_page_up },
	{ "Move Page Dow~n~", "Alt-Down", cmd_page_down },
	{ "D~e~lete Page", "", cmd_page_delete },
	{ "Extract Pa~g~es...", "", cmd_extract },
	{ NULL, NULL, 0 }
};

static const button_t buttons[] = {
	{ "list", NULL, cmd_sidebar, 0, "Side panel" },
	{ "up", NULL, cmd_page_prev, 10, "Previous page" },
	{ "down", NULL, cmd_page_next, 86, "Next page" },
	{ NULL, "-", cmd_zoom_out, 10, "Zoom out" },
	{ NULL, "+", cmd_zoom_in, 50, "Zoom in" },
	{ NULL, "P", cmd_fit_page, 0, "Fit page" },
	{ NULL, "W", cmd_fit_width, 0, "Fit width" },
	{ NULL, "L", cmd_rotate_left, 10, "Rotate left" },
	{ NULL, "R", cmd_rotate_right, 0, "Rotate right" },
	{ NULL, "I", cmd_tool_select, 10, "Select text" },
	{ NULL, "A", cmd_tool_area, 0, "Select area" },
	{ NULL, "H", cmd_tool_highlight, 0, "Highlight text" },
	{ NULL, "U", cmd_tool_underline, 0, "Underline text" },
	{ NULL, "T", cmd_tool_text, 0, "Add text" },
	{ NULL, "B", cmd_tool_box, 0, "Add a box" },
	{ NULL, "D", cmd_tool_ink, 0, "Draw" },
	{ "print", NULL, cmd_print, 10, "Print" }
};

enum {
	button_count = sizeof(buttons) / sizeof(buttons[0]),
	/** Numbers of places in @c hover */
	hover_find_prev = 100,
	hover_find_next,
	hover_tab = 200,
	hover_tab_close = 400
};

static errno_t content_paint(void *);
static ui_evclaim_t content_pos(void *, pos_event_t *);
static void content_destroy(void *);

static ui_control_ops_t content_ops = {
	.destroy = content_destroy,
	.paint = content_paint,
	.pos_event = content_pos
};

static void wnd_close(ui_window_t *, void *);
static void wnd_kbd(ui_window_t *, void *, kbd_event_t *);
static void wnd_resize(ui_window_t *, void *);
static void wnd_drop(ui_window_t *, void *, gfx_coord2_t *, const char *);

static ui_window_cb_t window_cb = {
	.close = wnd_close,
	.kbd = wnd_kbd,
	.resize = wnd_resize,
	.drop = wnd_drop
};

static app_t *menu_app;

/** Get height of the row with tabs, it is hidden for one document. */
int tabs_height(app_t *app)
{
	return list_count(&app->documents) > 1 ? tabs_h : 0;
}

/** Show a part of the canvas in the window. */
void window_paint_part(app_t *app, int x0, int y0, int x1, int y1)
{
	const gfx_rect_t rect = {
		{ max(x0, 0), max(y0, 0) },
		{ min(x1, app->canvas.width), min(y1, app->canvas.height) }
	};

	if (app->bitmap == NULL || rect.p0.x >= rect.p1.x ||
	    rect.p0.y >= rect.p1.y)
		return;
	ui_window_begin_paint(app->window);
	(void) gfx_bitmap_render(app->bitmap, (gfx_rect_t *) &rect,
	    &app->rect.p0);
	/* The search field is above the bitmap */
	if (!app->full && app->search != NULL && y0 < tabs_height(app) +
	    tools_h && y1 > tabs_height(app))
		(void) ui_entry_paint(app->search);
	(void) gfx_update(ui_window_get_gc(app->window));
	ui_window_end_paint(app->window);
}

static void set_caption(app_t *app, char *text, size_t size)
{
	const document_t *document = app->current;

	if (document != NULL)
		snprintf(text, size, "%s%s - %s", document_modified(document) ?
		    "* " : "", document_name(document), NAME);
	else
		str_cpy(text, size, NAME);
}

/** Update caption of the window. */
void window_caption(app_t *app)
{
	char text[256];

	if (app->window == NULL)
		return;
	set_caption(app, text, sizeof(text));
	(void) ui_window_set_caption(app->window, text);
}

static bool command_active(const app_t *app, command_t cmd)
{
	const document_t *document = app->current;

	switch (cmd) {
	case cmd_sidebar:
		return app->side;
	case cmd_fit_page:
		return document != NULL && document->mode == zoom_page;
	case cmd_fit_width:
		return document != NULL && document->mode == zoom_width;
	default:
		return cmd >= cmd_tool_select && cmd <= cmd_tool_ink &&
		    (int) app->tool == (int) (cmd - cmd_tool_select);
	}
}

/** Draw shape of a button that is not among icons of the system. */
static void paint_shape(canvas_t *canvas, char shape, int x, int y,
    uint32_t color)
{
	const double cx = x + button_size / 2.0;
	const double cy = y + button_size / 2.0;
	int d;

	switch (shape) {
	case '+':
		canvas_line(canvas, cx, cy - 5, cx, cy + 5, 1.6, color);
		/* Fallthrough */
	case '-':
		canvas_line(canvas, cx - 5, cy, cx + 5, cy, 1.6, color);
		break;
	case 'P':
	case 'W':
		canvas_line(canvas, cx - 6, cy - 8, cx + 6, cy - 8, 1.4, color);
		canvas_line(canvas, cx - 6, cy + 8, cx + 6, cy + 8, 1.4, color);
		canvas_line(canvas, cx - 6, cy - 8, cx - 6, cy + 8, 1.4, color);
		canvas_line(canvas, cx + 6, cy - 8, cx + 6, cy + 8, 1.4, color);
		if (shape == 'P') {
			canvas_line(canvas, cx, cy - 5, cx, cy + 5, 1.4, color);
			for (d = -1; d <= 1; d += 2) {
				canvas_line(canvas, cx, cy + 5 * d, cx - 2, cy +
				    3 * d, 1.4, color);
				canvas_line(canvas, cx, cy + 5 * d, cx + 2, cy +
				    3 * d, 1.4, color);
			}
		} else {
			canvas_line(canvas, cx - 4, cy, cx + 4, cy, 1.4, color);
			for (d = -1; d <= 1; d += 2) {
				canvas_line(canvas, cx + 4 * d, cy, cx + 2 * d,
				    cy - 2, 1.4, color);
				canvas_line(canvas, cx + 4 * d, cy, cx + 2 * d,
				    cy + 2, 1.4, color);
			}
		}
		break;
	case 'L':
	case 'R':
		d = shape == 'R' ? 1 : -1;
		/* Page and an arrow above it */
		canvas_line(canvas, cx - 5, cy - 1, cx + 5, cy - 1, 1.4, color);
		canvas_line(canvas, cx - 5, cy + 8, cx + 5, cy + 8, 1.4, color);
		canvas_line(canvas, cx - 5, cy - 1, cx - 5, cy + 8, 1.4, color);
		canvas_line(canvas, cx + 5, cy - 1, cx + 5, cy + 8, 1.4, color);
		canvas_line(canvas, cx - 7 * d, cy - 5, cx - 4 * d, cy - 8, 1.4,
		    color);
		canvas_line(canvas, cx - 4 * d, cy - 8, cx + 7 * d, cy - 8, 1.4,
		    color);
		canvas_line(canvas, cx + 7 * d, cy - 8, cx + 4 * d, cy - 10.5,
		    1.4, color);
		canvas_line(canvas, cx + 7 * d, cy - 8, cx + 4 * d, cy - 5.5,
		    1.4, color);
		break;
	case 'I':
		canvas_line(canvas, cx, cy - 7, cx, cy + 7, 1.4, color);
		canvas_line(canvas, cx - 3, cy - 8, cx + 3, cy - 8, 1.4, color);
		canvas_line(canvas, cx - 3, cy + 8, cx + 3, cy + 8, 1.4, color);
		break;
	case 'A':
		canvas_dashed(canvas, cx - 7, cy - 6, cx + 8, cy + 7);
		break;
	case 'H':
		canvas_fill(canvas, cx - 8, cy + 2, cx + 8, cy + 8, 0xe0c030);
		(void) canvas_text(canvas, cx - 5, cy - 1, 0, 14, true, color,
		    "A");
		break;
	case 'U':
		(void) canvas_text(canvas, cx - 5, cy - 2, 0, 14, true, color,
		    "A");
		canvas_line(canvas, cx - 7, cy + 7, cx + 7, cy + 7, 1.6,
		    0xf07070);
		break;
	case 'T':
		(void) canvas_text(canvas, cx - 5, cy, 0, 16, false, color,
		    "T");
		break;
	case 'B':
		canvas_round(canvas, cx - 8, cy - 6, 16, 13, 2, THEME_FACE,
		    0xf07070);
		break;
	case 'D':
		canvas_line(canvas, cx - 6, cy + 6, cx + 5, cy - 5, 2.4, color);
		canvas_line(canvas, cx - 8, cy + 8, cx - 6, cy + 6, 1, color);
		break;
	}
}

static int search_left(app_t *app)
{
	return app->canvas.width - search_w - 8 - 2 * button_size;
}

/** Get position of a button.
 *
 * @return @c false if there is not enough space
 */
static bool button_place(app_t *app, size_t index, int *x)
{
	*x = 6;
	for (size_t i = 0; i <= index; i++) {
		*x += buttons[i].space;
		if (i < index)
			*x += button_size + 2;
	}
	return *x + button_size < search_left(app) - 80;
}

static void paint_tabs(app_t *app)
{
	canvas_t *canvas = &app->canvas;
	int count = list_count(&app->documents);
	int w = min(tab_w, canvas->width / max(count, 1));
	int i = 0;

	if (count < 2)
		return;
	canvas_fill(canvas, 0, 0, canvas->width, tabs_h, THEME_PAPER);
	canvas_fill(canvas, 0, tabs_h - 1, canvas->width, tabs_h, THEME_LINE);
	list_foreach(app->documents, link, document_t, document) {
		bool on = document == app->current;
		int x = i * w;
		char text[200];

		if (on) {
			canvas_fill(canvas, x, 0, x + w, tabs_h, THEME_FACE);
			canvas_fill(canvas, x, 0, x + w, 2, THEME_ACCENT);
		} else if (app->hover == hover_tab + i) {
			canvas_fill(canvas, x, 0, x + w, tabs_h - 1,
			    THEME_STRIPE);
		}
		canvas_fill(canvas, x + w - 1, 6, x + w, tabs_h - 6,
		    THEME_LINE);
		snprintf(text, sizeof(text), "%s%s",
		    document_modified(document) ? "* " : "",
		    document_name(document));
		(void) canvas_text(canvas, x + 12, tabs_h / 2 + 1, w - 44, 13,
		    false, on ? THEME_TEXT : THEME_TEXT_DIM, text);
		if (app->hover == hover_tab_close + i)
			canvas_round(canvas, x + w - 27, 6, 18, 18, 4,
			    THEME_BUTTON_TOP, THEME_BUTTON_TOP);
		canvas_icon(canvas, "close", x + w - 24, 9, 12, on ?
		    THEME_TEXT : THEME_TEXT_DIM);
		i++;
	}
}

/** Draw tabs and buttons. */
void tools_paint(app_t *app)
{
	canvas_t *canvas = &app->canvas;
	document_t *document = app->current;
	bool ready = document != NULL && document->state == doc_ready;
	int top = tabs_height(app);
	int x, right;
	char text[64];

	if (canvas->pixels == NULL || app->full)
		return;
	canvas_clip(canvas, 0, 0, canvas->width, top + tools_h);
	paint_tabs(app);
	canvas_fill(canvas, 0, top, canvas->width, top + tools_h, THEME_FACE);
	canvas_fill(canvas, 0, top + tools_h - 1, canvas->width, top + tools_h,
	    THEME_LINE);
	for (size_t i = 0; i < button_count; i++) {
		const button_t *button = &buttons[i];
		uint32_t color = ready ? THEME_TEXT : THEME_TEXT_OFF;
		int y = top + (tools_h - button_size) / 2;

		if (!button_place(app, i, &x))
			break;
		if (command_active(app, button->command))
			canvas_round(canvas, x, y, button_size, button_size, 6,
			    THEME_SELECT, THEME_SELECT);
		else if (app->hover == (int) i && ready)
			canvas_round(canvas, x, y, button_size, button_size, 6,
			    THEME_RAISED, THEME_BORDER_DIM);
		if (button->icon != NULL)
			canvas_icon(canvas, button->icon, x + 5, y + 5, 18,
			    color);
		else
			paint_shape(canvas, button->text[0], x, y, color);
		if (!ready)
			continue;
		if (button->command == cmd_page_next) {
			snprintf(text, sizeof(text), "%zu / %zu",
			    document->page + 1, view_count(document));
			(void) canvas_text(canvas, x - 84 + (82 - text_width(13,
			    false, text)) / 2, top + tools_h / 2, 82, 13,
			    false, THEME_TEXT, text);
		} else if (button->command == cmd_zoom_in) {
			snprintf(text, sizeof(text), "%d%%",
			    (int) (document->zoom + 0.5));
			(void) canvas_text(canvas, x - 49 + (48 - text_width(13,
			    false, text)) / 2, top + tools_h / 2, 48, 13,
			    false, THEME_TEXT, text);
		}
	}

	right = search_left(app);
	if (ready && document->find != NULL) {
		search_status(document, text, sizeof(text));
		(void) canvas_text(canvas, right - 8 - text_width(12, false,
		    text), top + tools_h / 2, 0, 12, false, THEME_TEXT_DIM,
		    text);
	}
	for (int i = 0; i < 2; i++) {
		int y = top + (tools_h - button_size) / 2;

		x = right + search_w + 4 + i * button_size;
		if (app->hover == hover_find_prev + i && ready)
			canvas_round(canvas, x, y, button_size, button_size, 6,
			    THEME_RAISED, THEME_BORDER_DIM);
		canvas_icon(canvas, i == 0 ? "up" : "down", x + 6, y + 6, 16,
		    ready && document->find != NULL ? THEME_TEXT :
		    THEME_TEXT_OFF);
	}
	canvas_clip(canvas, 0, 0, canvas->width, canvas->height);
	window_paint_part(app, 0, 0, canvas->width, top + tools_h);
}

/** Draw the line at the bottom. */
void status_paint(app_t *app)
{
	canvas_t *canvas = &app->canvas;
	const document_t *document = app->current;
	int top = canvas->height - status_h;
	const char *text = app->status;

	if (canvas->pixels == NULL || app->full)
		return;
	canvas_fill(canvas, 0, top, canvas->width, canvas->height, THEME_FACE);
	canvas_fill(canvas, 0, top, canvas->width, top + 1, THEME_LINE);
	if (app->hover >= 0 && app->hover < button_count)
		text = buttons[app->hover].help;
	else if (text[0] == '\0' && document != NULL)
		text = document->path;
	(void) canvas_text(canvas, 10, top + status_h / 2 + 1, canvas->width -
	    20, 12, false, THEME_TEXT_DIM, text);
	window_paint_part(app, 0, top, canvas->width, canvas->height);
}

/** Set message for the user. */
void set_status(app_t *app, const char *fmt, ...)
{
	va_list args;

	va_start(args, fmt);
	(void) vsnprintf(app->status, sizeof(app->status), fmt, args);
	va_end(args);
	status_paint(app);
}

void clear_status(app_t *app)
{
	app->status[0] = '\0';
	status_paint(app);
}

/** Draw everything below the menu. */
void window_paint(app_t *app)
{
	if (app->window == NULL)
		return;
	ui_window_begin_paint(app->window);
	if (app->current != NULL)
		view_layout(app, app->current);
	tools_paint(app);
	status_paint(app);
	side_paint(app);
	view_paint(app);
	ui_window_end_paint(app->window);
}

static void content_destroy(void *arg)
{
	app_t *app = (app_t *) arg;

	ui_control_delete(app->control);
	app->control = NULL;
}

static errno_t content_paint(void *arg)
{
	window_paint((app_t *) arg);
	return EOK;
}

/** Update positions of controls after the size has changed. */
static errno_t set_rects(app_t *app)
{
	gfx_context_t *gc = ui_window_get_gc(app->window);
	gfx_bitmap_alloc_t alloc;
	gfx_bitmap_params_t params;
	gfx_rect_t rect;
	gfx_coord2_t dims;
	int top;
	errno_t rc;

	ui_window_get_app_rect(app->window, &rect);
	if (app->menu != NULL) {
		gfx_rect_t menu = rect;

		menu.p1.y = menu.p0.y + (ui_has_shared_menus(app->ui) ?
		    0 : menu_h);
		ui_menu_bar_set_rect(app->menu, &menu);
		rect.p0.y = menu.p1.y;
	}
	app->rect = rect;
	gfx_rect_dims(&rect, &dims);
	if (app->bitmap == NULL || dims.x != app->canvas.width ||
	    dims.y != app->canvas.height) {
		if (app->bitmap != NULL)
			gfx_bitmap_destroy(app->bitmap);
		app->bitmap = NULL;
		app->canvas.pixels = NULL;
		if (dims.x <= 0 || dims.y <= 0)
			return EINVAL;
		gfx_bitmap_params_init(&params);
		params.rect.p1 = dims;
		rc = gfx_bitmap_create(gc, &params, NULL, &app->bitmap);
		if (rc != EOK)
			return rc;
		rc = gfx_bitmap_get_alloc(app->bitmap, &alloc);
		if (rc != EOK)
			return rc;
		app->canvas.pixels = alloc.pixels;
		app->canvas.pitch = alloc.pitch / sizeof(uint32_t);
		app->canvas.width = dims.x;
		app->canvas.height = dims.y;
		canvas_clip(&app->canvas, 0, 0, dims.x, dims.y);
	}
	if (app->search != NULL) {
		top = tabs_height(app);
		rect.p0.x += search_left(app);
		rect.p1.x = rect.p0.x + search_w;
		rect.p0.y += top + 8;
		rect.p1.y = rect.p0.y + 24;
		ui_entry_set_rect(app->search, &rect);
	}
	list_foreach(app->documents, link, document_t, document)
		document->layout_valid = false;
	return EOK;
}

static void wnd_resize(ui_window_t *window, void *arg)
{
	app_t *app = (app_t *) arg;

	(void) set_rects(app);
	if (app->current != NULL)
		document_wake(app->current);
	(void) ui_window_paint(window);
}

/** Update window after a row with tabs could appear or disappear. */
void window_update(app_t *app)
{
	if (app->window == NULL)
		return;
	(void) set_rects(app);
	(void) ui_window_paint(app->window);
}

static void wnd_close(ui_window_t *window, void *arg)
{
	(void) window;
	command((app_t *) arg, cmd_quit);
}

/** Open files that were dragged to the window. */
static void wnd_drop(ui_window_t *window, void *arg, gfx_coord2_t *pos,
    const char *text)
{
	app_t *app = (app_t *) arg;

	(void) window;
	(void) pos;
	while (*text != '\0') {
		const char *end = str_chr(text, '\n');
		size_t size = end != NULL ? (size_t) (end - text) :
		    str_size(text);
		char *path = str_ndup(text, size);

		if (path != NULL && path[0] == '/')
			command_open(app, path, SIZE_MAX);
		free(path);
		text += size + (end != NULL ? 1 : 0);
	}
}

/** Look for the text in the field. */
static void run_search(app_t *app, int dir)
{
	if (app->current == NULL)
		return;
	search_start(app->current, ui_entry_get_text(app->search), dir);
	tools_paint(app);
	view_paint(app);
}

/** Process key with Ctrl. */
static bool ctrl_key(app_t *app, const kbd_event_t *event)
{
	bool shift = (event->mods & KM_SHIFT) != 0;

	switch (event->key) {
	case KC_O:
		command(app, cmd_open);
		return true;
	case KC_S:
		command(app, shift ? cmd_save_as : cmd_save);
		return true;
	case KC_E:
		command(app, cmd_export);
		return true;
	case KC_P:
		command(app, cmd_print);
		return true;
	case KC_W:
		command(app, cmd_close);
		return true;
	case KC_Q:
		command(app, cmd_quit);
		return true;
	case KC_F:
		command(app, cmd_find);
		return true;
	case KC_G:
		command(app, shift ? cmd_find_prev : cmd_find_next);
		return true;
	case KC_EQUALS:
	case KC_NPLUS:
		command(app, cmd_zoom_in);
		return true;
	case KC_MINUS:
	case KC_NMINUS:
		command(app, cmd_zoom_out);
		return true;
	case KC_0:
		command(app, cmd_fit_page);
		return true;
	case KC_1:
		command(app, cmd_zoom_100);
		return true;
	case KC_2:
		command(app, cmd_fit_width);
		return true;
	case KC_I:
		command(app, cmd_side_info);
		return true;
	case KC_L:
		command(app, cmd_page_go);
		return true;
	case KC_R:
		command(app, shift ? cmd_rotate_left : cmd_rotate_right);
		return true;
	case KC_K:
		command(app, cmd_crop);
		return true;
	case KC_TAB:
		command(app, cmd_tab_next);
		return true;
	default:
		break;
	}
	/* These belong to the search field if it is active */
	if (app->search_active)
		return false;
	switch (event->key) {
	case KC_Z:
		command(app, shift ? cmd_redo : cmd_undo);
		return true;
	case KC_Y:
		command(app, cmd_redo);
		return true;
	case KC_C:
		command(app, cmd_copy);
		return true;
	case KC_A:
		command(app, cmd_select_all);
		return true;
	default:
		return false;
	}
}

/** Scroll by a key or by the wheel that sends keys. */
static void scroll_keys(app_t *app, int dx, int dy)
{
	document_t *document = app->current;

	if (document == NULL || document->state != doc_ready)
		return;
	if (app->full) {
		if (dx + dy > 0)
			command(app, cmd_page_next);
		else
			command(app, cmd_page_prev);
		return;
	}
	if (app->side && app->last_pos.x < side_w && app->hover == -2) {
		document->side_scroll += dy * 2;
		side_paint(app);
		document_wake(document);
		return;
	}
	view_scroll(app, dx, dy);
	document_wake(document);
	view_paint(app);
}

static bool plain_key(app_t *app, const kbd_event_t *event)
{
	gfx_rect_t view;
	int page;

	view_rect(app, &view);
	page = max(view.p1.y - view.p0.y - 40, 40);
	switch (event->key) {
	case KC_UP:
		scroll_keys(app, 0, -line_step);
		return true;
	case KC_DOWN:
		scroll_keys(app, 0, line_step);
		return true;
	case KC_PAGE_UP:
		scroll_keys(app, 0, -page);
		return true;
	case KC_PAGE_DOWN:
		scroll_keys(app, 0, page);
		return true;
	case KC_F9:
		command(app, cmd_sidebar);
		return true;
	case KC_F11:
		command(app, cmd_full_screen);
		return true;
	case KC_ESCAPE:
		if (app->full) {
			command(app, cmd_full_screen);
		} else if (app->search_active) {
			ui_entry_deactivate(app->search);
			app->search_active = false;
			if (app->current != NULL)
				search_clear(app->current);
			window_paint(app);
		} else if (app->tool != tool_select) {
			command(app, cmd_tool_select);
		} else if (app->current != NULL) {
			app->current->selected = false;
			app->current->area_selected = false;
			app->current->sel_note = SIZE_MAX;
			view_paint(app);
		}
		return true;
	default:
		break;
	}
	if (app->search_active) {
		if (event->key != KC_ENTER && event->key != KC_NENTER)
			return false;
		run_search(app, (event->mods & KM_SHIFT) != 0 ? -1 : 1);
		return true;
	}
	switch (event->key) {
	case KC_LEFT:
		scroll_keys(app, -line_step, 0);
		return true;
	case KC_RIGHT:
		scroll_keys(app, line_step, 0);
		return true;
	case KC_SPACE:
		scroll_keys(app, 0, page);
		return true;
	case KC_HOME:
		command(app, cmd_page_first);
		return true;
	case KC_END:
		command(app, cmd_page_last);
		return true;
	case KC_DELETE:
		command(app, cmd_delete);
		return true;
	default:
		return false;
	}
}

static void wnd_kbd(ui_window_t *window, void *arg, kbd_event_t *event)
{
	app_t *app = (app_t *) arg;

	if (event->type == KEY_PRESS && app->ask == ask_none &&
	    app->print == NULL) {
		if ((event->mods & KM_CTRL) != 0) {
			if (ctrl_key(app, event))
				return;
		} else if ((event->mods & KM_ALT) != 0) {
			if (event->key == KC_UP || event->key == KC_DOWN) {
				command(app, event->key == KC_UP ?
				    cmd_page_up : cmd_page_down);
				return;
			}
		} else if (plain_key(app, event)) {
			return;
		}
	}
	(void) ui_window_def_kbd(window, event);
}

/** Find tab or button. */
static int find_place(app_t *app, int x, int y)
{
	int top = tabs_height(app);
	int left;

	if (y < top) {
		int count = list_count(&app->documents);
		int w = min(tab_w, app->canvas.width / max(count, 1));
		int i = x / w;

		if (i >= count)
			return -1;
		return (x - i * w >= w - 28 ? hover_tab_close : hover_tab) + i;
	}
	if (y >= top + tools_h)
		return -1;
	for (size_t i = 0; i < button_count; i++) {
		if (!button_place(app, i, &left))
			break;
		if (x >= left && x < left + button_size)
			return i;
	}
	left = search_left(app) + search_w + 4;
	if (x >= left && x < left + 2 * button_size)
		return hover_find_prev + (x - left) / button_size;
	return -1;
}

static void press_place(app_t *app, int place)
{
	document_t *found = NULL;
	int i = 0;

	if (place >= hover_tab) {
		int index = place >= hover_tab_close ? place -
		    hover_tab_close : place - hover_tab;

		list_foreach(app->documents, link, document_t, document) {
			if (i++ == index)
				found = document;
		}
		if (found == NULL)
			return;
		app->current = found;
		window_caption(app);
		command_update(app);
		document_wake(found);
		if (place >= hover_tab_close)
			command(app, cmd_close);
		window_paint(app);
	} else if (place >= hover_find_prev) {
		run_search(app, place == hover_find_prev ? -1 : 1);
	} else if (place >= 0) {
		command(app, buttons[place].command);
	}
}

static ui_evclaim_t content_pos(void *arg, pos_event_t *event)
{
	app_t *app = (app_t *) arg;
	pos_event_t local = *event;
	gfx_coord2_t pos = { event->hpos, event->vpos };
	bool inside = gfx_pix_inside_rect(&pos, &app->rect);
	gfx_rect_t field;
	int top, place;

	if (app->canvas.pixels == NULL)
		return ui_unclaimed;
	if (app->ask != ask_none || app->print != NULL) {
		if (event->type == POS_PRESS)
			set_status(app, "Answer the other window first.");
		return ui_claimed;
	}
	if (!inside && app->drag == drag_none)
		return ui_unclaimed;
	local.hpos = pos.x - app->rect.p0.x;
	local.vpos = pos.y - app->rect.p0.y;
	pos.x = (int) local.hpos;
	pos.y = (int) local.vpos;
	if (app->full || app->drag != drag_none) {
		if (!side_pos_event(app, &local))
			(void) view_pos_event(app, &local);
		return ui_claimed;
	}

	top = tabs_height(app);
	field.p0.x = search_left(app);
	field.p0.y = top + 8;
	field.p1.x = field.p0.x + search_w;
	field.p1.y = field.p0.y + 24;
	if (gfx_pix_inside_rect(&pos, &field)) {
		/* The field gets the event after this */
		if (event->type == POS_PRESS)
			app->search_active = true;
		return ui_unclaimed;
	}
	if (event->type == POS_PRESS && app->search_active) {
		ui_entry_deactivate(app->search);
		app->search_active = false;
	}
	place = find_place(app, pos.x, pos.y);
	if (event->type == POS_UPDATE)
		ui_window_set_ctl_cursor(app->window, ui_curs_arrow);
	if (pos.y < top + tools_h) {
		if (event->type == POS_PRESS)
			press_place(app, place);
		else if (event->type == POS_UPDATE && place != app->hover) {
			app->hover = place;
			tools_paint(app);
			status_paint(app);
		}
		return ui_claimed;
	}
	if (app->hover >= 0 && app->hover < 1000) {
		app->hover = -1;
		tools_paint(app);
		status_paint(app);
	}
	if (side_pos_event(app, &local)) {
		if (app->drag == drag_none)
			app->last_pos = pos;
		app->hover = -2;
		return ui_claimed;
	}
	if (app->hover == -2)
		app->hover = -1;
	(void) view_pos_event(app, &local);
	return ui_claimed;
}

/*
 * Creation
 */

static void entry_command(ui_menu_entry_t *entry, void *arg)
{
	(void) entry;
	command(menu_app, (command_t) (uintptr_t) arg);
}

static errno_t add_menu(app_t *app, const char *caption, const item_t *items)
{
	ui_menu_t *menu;
	errno_t rc;

	rc = ui_menu_dd_create(app->menu, caption, NULL, &menu);
	for (size_t i = 0; rc == EOK && items[i].caption != NULL; i++) {
		ui_menu_entry_t *entry;

		if (items[i].caption[0] == '\0') {
			rc = ui_menu_entry_sep_create(menu, &entry);
			continue;
		}
		rc = ui_menu_entry_create(menu, items[i].caption,
		    items[i].shortcut, &entry);
		if (rc != EOK)
			break;
		app->entries[items[i].command] = entry;
		ui_menu_entry_set_cb(entry, entry_command,
		    (void *) (uintptr_t) items[i].command);
	}
	return rc;
}

/** Create window for the current mode. */
errno_t window_create(app_t *app)
{
	ui_wnd_params_t params;
	gfx_rect_t rect, wrect;
	gfx_coord2_t off;
	char caption[256];
	errno_t rc;

	set_caption(app, caption, sizeof(caption));
	menu_app = app;
	ui_wnd_params_init(&params);
	params.caption = caption;
	if (app->full) {
		params.style = 0;
		params.placement = ui_wnd_place_full_screen;
		params.flags |= ui_wndf_topmost;
	} else {
		gfx_rect_t screen;

		params.style |= ui_wds_maximize_btn | ui_wds_resizable;
		rect.p0.x = 0;
		rect.p0.y = 0;
		rect.p1.x = window_w;
		rect.p1.y = window_h;
		if (ui_get_rect(app->ui, &screen) == EOK) {
			rect.p1.x = min(rect.p1.x, screen.p1.x - screen.p0.x -
			    120);
			rect.p1.y = min(rect.p1.y, screen.p1.y - screen.p0.y -
			    90);
		}
		ui_wdecor_rect_from_app(app->ui, params.style, &rect, &wrect);
		off = wrect.p0;
		gfx_rect_rtranslate(&off, &wrect, &params.rect);
		params.min_size.x = 480;
		params.min_size.y = 320;
	}
	rc = ui_window_create(app->ui, &params, &app->window);
	if (rc != EOK)
		return rc;
	ui_window_set_cb(app->window, &window_cb, app);
	rc = ui_fixed_create(&app->fixed);
	if (rc != EOK)
		return rc;
	rc = ui_control_new(&content_ops, app, &app->control);
	if (rc != EOK)
		return rc;

	if (!app->full) {
		rc = ui_menu_bar_create(app->ui, app->window, &app->menu);
		if (rc == EOK)
			rc = add_menu(app, "~F~ile", file_items);
		if (rc == EOK)
			rc = add_menu(app, "~E~dit", edit_items);
		if (rc == EOK)
			rc = add_menu(app, "~V~iew", view_items);
		if (rc == EOK)
			rc = add_menu(app, "~G~o", go_items);
		if (rc == EOK)
			rc = add_menu(app, "~T~ools", tools_items);
		if (rc == EOK)
			rc = ui_entry_create(app->window, "", &app->search);
		if (rc == EOK)
			rc = ui_fixed_add(app->fixed, ui_menu_bar_ctl(
			    app->menu));
	}
	if (rc == EOK)
		rc = ui_fixed_add(app->fixed, app->control);
	if (rc == EOK && app->search != NULL)
		rc = ui_fixed_add(app->fixed, ui_entry_ctl(app->search));
	if (rc != EOK)
		return rc;
	ui_window_add(app->window, ui_fixed_ctl(app->fixed));
	rc = set_rects(app);
	if (rc != EOK)
		return rc;
	command_update(app);
	return ui_window_paint(app->window);
}

/** Destroy window, open documents stay in memory. */
void window_destroy(app_t *app)
{
	if (app->bitmap != NULL)
		gfx_bitmap_destroy(app->bitmap);
	app->bitmap = NULL;
	app->canvas.pixels = NULL;
	/* Controls are destroyed with the window */
	if (app->window != NULL)
		ui_window_destroy(app->window);
	app->window = NULL;
	app->fixed = NULL;
	app->menu = NULL;
	app->control = NULL;
	app->search = NULL;
	app->search_active = false;
	memset(app->entries, 0, sizeof(app->entries));
}

/** @}
 */
