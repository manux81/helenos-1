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
#include <fibril.h>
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
	button_size = 28,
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
	const char *help;
} button_t;

static const item_t file_items[] = {
	{ "~O~pen...", "Ctrl-O", cmd_open },
	{ "Open ~R~ecent...", "", cmd_recent },
	{ "", NULL, 0 },
	{ "~S~ave", "Ctrl-S", cmd_save },
	{ "Save ~A~s...", "Ctrl-Shift-S", cmd_save_as },
	{ "~E~xport...", "Ctrl-E", cmd_export },
	{ "Edit in ~I~mage Lab", "", cmd_edit },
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
	{ "list", NULL, cmd_sidebar, "Side panel" },
	{ "up", NULL, cmd_page_prev, "Previous page" },
	{ "down", NULL, cmd_page_next, "Next page" },
	{ NULL, "-", cmd_zoom_out, "Zoom out" },
	{ NULL, "+", cmd_zoom_in, "Zoom in" },
	{ NULL, "P", cmd_fit_page, "Fit page" },
	{ NULL, "W", cmd_fit_width, "Fit width" },
	{ NULL, "L", cmd_rotate_left, "Rotate left" },
	{ NULL, "R", cmd_rotate_right, "Rotate right" },
	{ NULL, "I", cmd_tool_select, "Select text" },
	{ NULL, "A", cmd_tool_area, "Select area" },
	{ NULL, "H", cmd_tool_highlight, "Highlight text" },
	{ NULL, "U", cmd_tool_underline, "Underline text" },
	{ NULL, "T", cmd_tool_text, "Add text" },
	{ NULL, "B", cmd_tool_box, "Add a box" },
	{ NULL, "D", cmd_tool_ink, "Draw" },
	{ "print", NULL, cmd_print, "Print" }
};

/** Buttons which belong together */
typedef struct {
	int first;
	int count;
	/** Space for a text between the first two buttons */
	int text;
	/** Groups with small numbers disappear first */
	int priority;
} group_t;

static const group_t groups[] = {
	{ 1, 2, 0, 5 },
	{ 3, 2, 48, 4 },
	{ 5, 2, 0, 2 },
	{ 7, 2, 0, 0 },
	{ 9, 7, 0, 3 },
	{ 16, 1, 0, 1 }
};

enum {
	button_count = sizeof(buttons) / sizeof(buttons[0]),
	group_count = sizeof(groups) / sizeof(groups[0]),
	group_h = button_size + 2,
	group_gap = 8,
	title_min = 130,
	/** How long messages are shown */
	status_time = 5000000
};

/** Places of parts above the document */
typedef struct {
	/** Left side of buttons or -1 if there is not enough space */
	int buttons[button_count];
	/** Left side of groups or -1 */
	int groups[group_count];
	int title;
	int title_end;
} head_t;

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
	if (!app->full && app->side && app->search != NULL) {
		gfx_rect_t field;

		side_search_rect(app, &field);
		if (gfx_rect_is_incident(&field, (gfx_rect_t *) &rect))
			(void) ui_entry_paint(app->search);
	}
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

/** Find places of buttons, those which are less important can be hidden. */
static void head_places(app_t *app, head_t *head)
{
	int left = app->side ? side_w : 0;
	int widths[group_count];
	int sum = 0, space, x;

	head->buttons[0] = left + 10;
	head->title = left + 10 + button_size + 12;
	space = app->canvas.width - 14 - head->title - title_min;
	for (int i = 0; i < group_count; i++) {
		widths[i] = groups[i].count * button_size + groups[i].text + 2;
		sum += widths[i] + group_gap;
	}
	for (int next = 0; next < group_count && sum > space; next++) {
		for (int i = 0; i < group_count; i++) {
			if (groups[i].priority != next)
				continue;
			sum -= widths[i] + group_gap;
			widths[i] = 0;
		}
	}

	x = app->canvas.width - 14 - sum + group_gap;
	head->title_end = x - 14;
	for (int i = 0; i < group_count; i++) {
		const group_t *group = &groups[i];

		head->groups[i] = widths[i] > 0 ? x : -1;
		for (int j = 0; j < group->count; j++) {
			head->buttons[group->first + j] = widths[i] == 0 ? -1 :
			    x + 1 + j * button_size + (j > 0 ? group->text : 0);
		}
		if (widths[i] > 0)
			x += widths[i] + group_gap;
	}
}

static void paint_button(app_t *app, int index, int x)
{
	canvas_t *canvas = &app->canvas;
	const button_t *button = &buttons[index];
	bool enabled = command_enabled(app, button->command);
	uint32_t color = enabled ? THEME_TEXT : THEME_TEXT_OFF;
	int y = (head_h - button_size) / 2;

	if (enabled && index > 0 && command_active(app, button->command)) {
		canvas_round(canvas, x + 1, y + 1, button_size - 2,
		    button_size - 2, 5, THEME_SELECT, THEME_SELECT);
		color = THEME_SELECT_TEXT;
	} else if (enabled && app->hover == index) {
		canvas_round(canvas, x + 1, y + 1, button_size - 2,
		    button_size - 2, 5, THEME_BUTTON_TOP, THEME_BUTTON_TOP);
	}
	if (button->icon != NULL)
		canvas_icon(canvas, button->icon, x + 5, y + 5, 18, color);
	else
		paint_shape(canvas, button->text[0], x, y, color);
}

/** Draw name of the document and what is known about it. */
static void paint_title(app_t *app, const head_t *head)
{
	canvas_t *canvas = &app->canvas;
	const document_t *document = app->current;
	int width = head->title_end - head->title;
	char title[200], text[64];
	const char *second = text;

	if (width < 20)
		return;
	if (document == NULL) {
		(void) canvas_text(canvas, head->title, head_h / 2, width, 14,
		    true, THEME_TEXT, NAME);
		return;
	}
	snprintf(title, sizeof(title), "%s%s", document_modified(document) ?
	    "* " : "", document_name(document));
	if (app->hover >= 0 && app->hover < button_count) {
		second = buttons[app->hover].help;
	} else if (document->state == doc_loading) {
		second = "Opening...";
	} else if (document->state == doc_failed) {
		second = "Cannot be shown";
	} else if (view_count(document) > 1) {
		snprintf(text, sizeof(text), "Page %zu of %zu",
		    document->page + 1, view_count(document));
	} else if (document->kind == preview_kind_pdf) {
		second = "1 page";
	} else {
		double w, h;

		document_page_size(document, 0, &w, &h);
		snprintf(text, sizeof(text), "%d x %d pixels", (int) w,
		    (int) h);
	}
	(void) canvas_text(canvas, head->title, 18, width, 14, true, THEME_TEXT,
	    title);
	(void) canvas_text(canvas, head->title, 36, width, 12, false,
	    THEME_TEXT_DIM, second);
}

/** Draw the title and buttons. */
static void head_paint(app_t *app)
{
	canvas_t *canvas = &app->canvas;
	const document_t *document = app->current;
	int left = app->side ? side_w : 0;
	head_t head;
	char text[16];

	if (canvas->pixels == NULL || app->full)
		return;
	head_places(app, &head);
	canvas_clip(canvas, left, 0, canvas->width, head_h);
	canvas_fill(canvas, left, 0, canvas->width, head_h, THEME_FACE);
	canvas_fill(canvas, left, head_h - 1, canvas->width, head_h,
	    THEME_LINE);
	paint_button(app, 0, head.buttons[0]);
	paint_title(app, &head);
	for (int i = 0; i < group_count && document != NULL; i++) {
		const group_t *group = &groups[i];
		int x = head.groups[i];

		if (x < 0)
			continue;
		canvas_round(canvas, x, (head_h - group_h) / 2, group->count *
		    button_size + group->text + 2, group_h, 6, THEME_RAISED,
		    THEME_BORDER_DIM);
		for (int j = group->first; j < group->first + group->count; j++)
			paint_button(app, j, head.buttons[j]);
		if (group->text > 0 && document->state == doc_ready) {
			snprintf(text, sizeof(text), "%d%%",
			    (int) (document->zoom + 0.5));
			(void) canvas_text(canvas, x + 1 + button_size +
			    (group->text - text_width(12, false, text)) / 2,
			    head_h / 2, group->text, 12, false, THEME_TEXT,
			    text);
		}
	}
	canvas_clip(canvas, 0, 0, canvas->width, canvas->height);
	window_paint_part(app, left, 0, canvas->width, head_h);
}

/** Draw everything around the document. */
void tools_paint(app_t *app)
{
	head_paint(app);
	side_paint(app);
}

/** Remove the message after some time. */
static errno_t status_fibril(void *arg)
{
	app_t *app = menu_app;
	unsigned id = (unsigned) (uintptr_t) arg;

	fibril_usleep(status_time);
	ui_lock(app->ui);
	if (app->status_id == id)
		clear_status(app);
	ui_unlock(app->ui);
	return EOK;
}

/** Set message for the user. */
void set_status(app_t *app, const char *fmt, ...)
{
	va_list args;
	fid_t fibril;

	va_start(args, fmt);
	(void) vsnprintf(app->status, sizeof(app->status), fmt, args);
	va_end(args);
	app->status_id++;
	if (app->status[0] != '\0') {
		fibril = fibril_create(status_fibril,
		    (void *) (uintptr_t) app->status_id);
		if (fibril != 0)
			fibril_add_ready(fibril);
	}
	view_paint(app);
}

void clear_status(app_t *app)
{
	if (app->status[0] == '\0')
		return;
	app->status[0] = '\0';
	app->status_id++;
	view_paint(app);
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
		gfx_rect_t field, text;

		side_search_rect(app, &field);
		/* Its frame is drawn with the panel */
		field.p0.x += 30;
		field.p0.y += 6;
		field.p1.x -= 8;
		field.p1.y -= 3;
		if (!app->side)
			field.p1 = field.p0;
		gfx_rect_translate(&rect.p0, &field, &text);
		ui_entry_set_rect(app->search, &text);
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
void window_search(app_t *app, int dir)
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
	if (app->side && app->over_side) {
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
		window_search(app, (event->mods & KM_SHIFT) != 0 ? -1 : 1);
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

/** Find button. */
static int find_button(app_t *app, int x, int y)
{
	head_t head;

	if (y < (head_h - button_size) / 2 || y >= (head_h + button_size) / 2)
		return hover_none;
	head_places(app, &head);
	for (int i = 0; i < button_count; i++) {
		if (head.buttons[i] >= 0 && x >= head.buttons[i] &&
		    x < head.buttons[i] + button_size && (i == 0 ||
		    app->current != NULL))
			return i;
	}
	return hover_none;
}

/** Show or close a document from the list. */
void window_select(app_t *app, int index, bool close)
{
	document_t *found = NULL;
	int i = 0;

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
	if (close)
		command(app, cmd_close);
	window_paint(app);
}

static ui_evclaim_t content_pos(void *arg, pos_event_t *event)
{
	app_t *app = (app_t *) arg;
	pos_event_t local = *event;
	gfx_coord2_t pos = { event->hpos, event->vpos };
	bool inside = gfx_pix_inside_rect(&pos, &app->rect);
	gfx_rect_t field;
	int place;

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

	app->over_side = app->side && pos.x < side_w;
	side_search_rect(app, &field);
	if (app->side && gfx_pix_inside_rect(&pos, &field)) {
		/* The field gets the event after this */
		if (event->type == POS_PRESS && !app->search_active) {
			app->search_active = true;
			side_paint(app);
		}
		return ui_unclaimed;
	}
	if (event->type == POS_PRESS && app->search_active) {
		ui_entry_deactivate(app->search);
		app->search_active = false;
		side_paint(app);
	}
	if (event->type == POS_UPDATE)
		ui_window_set_ctl_cursor(app->window, ui_curs_arrow);

	place = !app->over_side && pos.y < head_h ? find_button(app, pos.x,
	    pos.y) : hover_none;
	if (event->type == POS_UPDATE && place != app->hover &&
	    (place >= 0 || (app->hover >= 0 && app->hover < button_count))) {
		app->hover = place;
		head_paint(app);
	}
	if (app->over_side) {
		(void) side_pos_event(app, &local);
		return ui_claimed;
	}
	if (app->hover >= hover_find_prev && app->hover < hover_open) {
		app->hover = hover_none;
		side_paint(app);
	}
	if (pos.y < head_h) {
		if (event->type == POS_PRESS && place >= 0)
			command(app, buttons[place].command);
		return ui_claimed;
	}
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
		if (rc == EOK) {
			ui_entry_set_frameless(app->search, true);
			rc = ui_entry_set_hint(app->search, "Search");
		}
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
