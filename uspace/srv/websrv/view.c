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

/** @addtogroup websrv
 * @{
 */
/**
 * @file Views with pages
 */

#include <as.h>
#include <errno.h>
#include <ipc/webview.h>
#include <macros.h>
#include <mem.h>
#include <nsutils/base64.h>
#include <nsutils/time.h>
#include <stdlib.h>
#include <str.h>
#include <strbuf.h>
#include <vfs/vfs.h>
#include "server.h"

#include "desktop/browser_history.h"
#include "desktop/search.h"
#include "html/form_internal.h"
#include "html/html.h"
#include "netsurf/form.h"
#include "netsurf/keypress.h"
#include "netsurf/search.h"
#include "utils/nsurl.h"

enum {
	/** Pixels for one step of the wheel and for an arrow */
	wheel_step = 90,
	arrow_step = 40,
	/** More than the size of any page */
	far = INT_MAX / 4,
	/** The mouse has to move so far to start dragging */
	drag_distance = 4,
	double_click_time = 500,
	/** How often an empty page is looked at, in milliseconds */
	check_time = 3000,

	/* Flags of mouse actions */
	flag_buttons = 3,
	flag_shift = 4,
	flag_ctrl = 8
};

struct gui_window *views;

static unsigned last_id;
/** Size of the view that is being created by the client */
static int create_width;
static int create_height;
static struct gui_window *created;

struct gui_window *view_find(unsigned id)
{
	struct gui_window *view = views;

	while (view != NULL && view->id != id)
		view = view->next;
	return view;
}

static void set_text(char **text, const char *value)
{
	char *copy = str_dup(value != NULL ? value : "");

	if (copy != NULL) {
		free(*text);
		*text = copy;
	}
}

/** Add an area of the page to what has to be drawn. */
static void invalidate(struct gui_window *view, int x0, int y0, int x1,
    int y1)
{
	struct rect *d = &view->dirty;

	/* Only what is visible */
	x0 = max(x0, view->scroll_x);
	y0 = max(y0, view->scroll_y);
	x1 = min(x1, view->scroll_x + view->width);
	y1 = min(y1, view->scroll_y + view->height);
	if (x0 >= x1 || y0 >= y1)
		return;
	if (d->x0 >= d->x1 || d->y0 >= d->y1) {
		*d = (struct rect) { x0, y0, x1, y1 };
	} else {
		d->x0 = min(d->x0, x0);
		d->y0 = min(d->y0, y0);
		d->x1 = max(d->x1, x1);
		d->y1 = max(d->y1, y1);
	}
	engine_changed();
}

static void invalidate_all(struct gui_window *view)
{
	view->drawn = false;
	invalidate(view, view->scroll_x, view->scroll_y,
	    view->scroll_x + view->width, view->scroll_y + view->height);
}

static void page_size(struct gui_window *view, int *width, int *height)
{
	*width = 0;
	*height = 0;
	(void) browser_window_get_extents(view->bw, true, width, height);
}

void view_scroll_to(struct gui_window *view, int x, int y)
{
	int width, height;

	page_size(view, &width, &height);
	x = max(min(x, width - view->width), 0);
	y = max(min(y, height - view->height), 0);
	if (x == view->scroll_x && y == view->scroll_y)
		return;
	view->scroll_x = x;
	view->scroll_y = y;
	engine_changed();
	port_scrolled(view->bw);
}

static struct gui_window *table_create(struct browser_window *bw,
    struct gui_window *existing, gui_window_create_flags flags)
{
	struct gui_window *view;

	/* Views which are opened by pages have to be allowed */
	if (create_width == 0 && (setup.flags & WEBVIEW_POPUPS) == 0)
		return NULL;
	view = calloc(1, sizeof(struct gui_window));
	if (view == NULL)
		return NULL;
	view->id = ++last_id;
	view->bw = bw;
	if (create_width > 0) {
		view->width = create_width;
		view->height = create_height;
	} else if (existing != NULL) {
		view->opener = existing->id;
		view->width = existing->width;
		view->height = existing->height;
	}
	view->foreground = (flags & GW_CREATE_FOREGROUND) != 0;
	set_text(&view->title, "");
	set_text(&view->url, "");
	set_text(&view->status, "");
	view->next = views;
	views = view;
	created = view;
	engine_changed();
	return view;
}

static void check_empty(void *);

static void table_destroy(struct gui_window *view)
{
	for (struct gui_window **link = &views; *link != NULL;
	    link = &(*link)->next) {
		if (*link == view) {
			*link = view->next;
			break;
		}
	}
	(void) engine_schedule(-1, check_empty, view);
	if (view->pixels != NULL)
		as_area_destroy(view->pixels);
	for (size_t i = 0; i < view->nconsole; i++)
		free(view->console[i].text);
	free(view->title);
	free(view->url);
	free(view->status);
	free(view->result);
	free(view);
	engine_changed();
}

static nserror table_invalidate(struct gui_window *view, const struct rect *r)
{
	if (r == NULL)
		invalidate_all(view);
	else
		invalidate(view, r->x0, r->y0, r->x1, r->y1);
	return NSERROR_OK;
}

static bool table_get_scroll(struct gui_window *view, int *x, int *y)
{
	*x = view->scroll_x;
	*y = view->scroll_y;
	return true;
}

/** Make an area visible, or move to it if it is a point. */
static nserror table_set_scroll(struct gui_window *view, const struct rect *r)
{
	int x = view->scroll_x;
	int y = view->scroll_y;

	if (r->x0 == r->x1 && r->y0 == r->y1) {
		x = r->x0;
		y = r->y0;
	} else {
		if (r->x0 < x || r->x1 > x + view->width)
			x = (r->x0 + r->x1 - view->width) / 2;
		if (r->y0 < y || r->y1 > y + view->height)
			y = (r->y0 + r->y1 - view->height) / 2;
	}
	view_scroll_to(view, x, y);
	return NSERROR_OK;
}

static nserror table_get_dimensions(struct gui_window *view, int *width,
    int *height)
{
	*width = view->width;
	*height = view->height;
	return NSERROR_OK;
}

static void remove_caret(struct gui_window *view)
{
	if (!view->caret)
		return;
	view->caret = false;
	invalidate(view, view->caret_x, view->caret_y, view->caret_x + 1,
	    view->caret_y + view->caret_height);
}

static nserror table_event(struct gui_window *view,
    enum gui_window_event event)
{
	switch (event) {
	case GW_EVENT_UPDATE_EXTENT:
		view_scroll_to(view, view->scroll_x, view->scroll_y);
		engine_changed();
		break;
	case GW_EVENT_REMOVE_CARET:
		remove_caret(view);
		break;
	case GW_EVENT_START_THROBBER:
		if (!view->loading)
			trace_load(&view->load);
		view->loading = true;
		view->empty = false;
		engine_changed();
		break;
	case GW_EVENT_STOP_THROBBER:
		view->loading = false;
		view->load.end = trace_now();
		engine_changed();
		break;
	case GW_EVENT_NEW_CONTENT:
		/* They belong to the previous page */
		view->menu = NULL;
		view->file = NULL;
		view->file_page = NULL;
		view->caret = false;
		view->scroll_x = 0;
		view->scroll_y = 0;
		view->fresh = true;
		invalidate_all(view);
		break;
	case GW_EVENT_PAGE_INFO_CHANGE:
		engine_changed();
		break;
	default:
		break;
	}
	return NSERROR_OK;
}

static void table_set_title(struct gui_window *view, const char *title)
{
	set_text(&view->title, title);
	engine_changed();
}

static nserror table_set_url(struct gui_window *view, struct nsurl *url)
{
	const char *text = nsurl_access(url);

	/* The rest is the page itself */
	set_text(&view->url, str_lcmp(text, "data:", 5) == 0 ? "data:" : text);
	engine_changed();
	return NSERROR_OK;
}

static void table_set_status(struct gui_window *view, const char *text)
{
	if (str_cmp(view->status, text) == 0)
		return;
	set_text(&view->status, text);
	engine_changed();
}

static void table_set_pointer(struct gui_window *view,
    enum gui_pointer_shape shape)
{
	if (view->pointer == shape)
		return;
	view->pointer = shape;
	engine_changed();
}

static void table_place_caret(struct gui_window *view, int x, int y,
    int height, const struct rect *clip)
{
	remove_caret(view);
	if (clip != NULL && (x < clip->x0 || x >= clip->x1))
		return;
	view->caret = true;
	view->caret_x = x;
	view->caret_y = y;
	view->caret_height = height;
	invalidate(view, x, y, x + 1, y + height);
}

static void table_menu(struct gui_window *view, struct form_control *control)
{
	view->menu = control;
	engine_changed();
}

static void table_file(struct gui_window *view, struct hlcache_handle *page,
    struct form_control *control)
{
	view->file = control;
	view->file_page = page;
	engine_changed();
}

/** Look if a page with an error in a script stays empty. */
static void check_empty(void *arg)
{
	struct gui_window *view = arg;
	bool empty = !view->loading && inspect_empty(view);

	if (empty != view->empty) {
		view->empty = empty;
		engine_changed();
	}
	if (empty || view->loading)
		(void) engine_schedule(check_time, check_empty, view);
}

/** Remember a message of a page. */
void view_log(struct gui_window *view, char level, const char *text,
    size_t size)
{
	char *copy = malloc(size + 1);

	if (copy == NULL)
		return;
	memcpy(copy, text, size);
	copy[size] = '\0';
	if (view->nconsole == console_max) {
		free(view->console[0].text);
		memmove(view->console, view->console + 1,
		    (console_max - 1) * sizeof(console_t));
		view->nconsole--;
	}
	view->console[view->nconsole++] = (console_t) {
		.number = ++view->console_number,
		.level = level,
		.text = copy
	};
	if (level == 'e')
		(void) engine_schedule(check_time, check_empty, view);
	engine_changed();
}

static void table_log(struct gui_window *view,
    browser_window_console_source source, const char *text, size_t size,
    browser_window_console_flags flags)
{
	char level;

	/* It is the value of a script that is being evaluated */
	if (view->want_result && (source == BW_CS_SCRIPT_ERROR ||
	    (size >= str_size(value_mark) && memcmp(text, value_mark,
	    str_size(value_mark)) == 0))) {
		free(view->result);
		view->result = str_ndup(text, size);
		return;
	}
	switch (flags & BW_CS_FLAG_LEVEL_MASK) {
	case BW_CS_FLAG_LEVEL_WARN:
		level = 'w';
		break;
	case BW_CS_FLAG_LEVEL_ERROR:
		level = 'e';
		break;
	case BW_CS_FLAG_LEVEL_INFO:
		level = 'i';
		break;
	default:
		level = source == BW_CS_SCRIPT_ERROR ? 'e' : 'l';
		break;
	}
	view_log(view, level, text, size);
}

struct gui_window_table view_table = {
	.create = table_create,
	.destroy = table_destroy,
	.invalidate = table_invalidate,
	.get_scroll = table_get_scroll,
	.set_scroll = table_set_scroll,
	.get_dimensions = table_get_dimensions,
	.event = table_event,
	.set_title = table_set_title,
	.set_url = table_set_url,
	.set_status = table_set_status,
	.set_pointer = table_set_pointer,
	.place_caret = table_place_caret,
	.create_form_select_menu = table_menu,
	.file_gadget_open = table_file,
	.console_log = table_log
};

static void search_status(bool found, void *arg)
{
	struct gui_window *view = arg;

	view->find_found = found ? 1 : 0;
	engine_changed();
}

struct gui_search_table search_table = {
	.status = search_status
};

errno_t view_create(int width, int height, unsigned *id)
{
	struct browser_window *bw;
	nserror ret;

	*id = 0;
	if (width < 1 || height < 1 || width > webview_max_side ||
	    height > webview_max_side)
		return EINVAL;
	create_width = width;
	create_height = height;
	created = NULL;
	ret = browser_window_create(BW_CREATE_HISTORY, NULL, NULL, NULL, &bw);
	create_width = 0;
	if (ret != NSERROR_OK || created == NULL)
		return ENOMEM;
	*id = created->id;
	return EOK;
}

void view_close(struct gui_window *view)
{
	browser_window_destroy(view->bw);
}

/** Take new memory for pixels. */
errno_t view_share(struct gui_window *view, uint32_t *pixels, int width,
    int height)
{
	bool changed = view->width != width || view->height != height;

	if (view->pixels != NULL)
		as_area_destroy(view->pixels);
	view->pixels = pixels;
	view->width = width;
	view->height = height;
	if (changed)
		(void) browser_window_schedule_reformat(view->bw);
	view_scroll_to(view, view->scroll_x, view->scroll_y);
	invalidate_all(view);
	return EOK;
}

/** Draw a part of the page.
 *
 * @param area Area in pixels of the view
 */
static errno_t draw_area(struct gui_window *view, struct rect area)
{
	plot_target_t target;
	struct redraw_context ctx = {
		.interactive = true,
		.background_images = true,
		.plot = &plot_table,
		.priv = &target
	};
	errno_t rc;

	area.x0 = max(area.x0, 0);
	area.y0 = max(area.y0, 0);
	area.x1 = min(area.x1, view->width);
	area.y1 = min(area.y1, view->height);
	if (area.x0 >= area.x1 || area.y0 >= area.y1)
		return EOK;
	for (int y = area.y0; y < area.y1; y++) {
		uint32_t *line = view->pixels + (size_t) y * view->width;

		for (int x = area.x0; x < area.x1; x++)
			line[x] = 0xffffffff;
	}
	rc = plot_begin_bitmap(&target, view->pixels, view->width,
	    view->height);
	if (rc != EOK)
		return rc;
	target.clip = area;
	if (browser_window_redraw_ready(view->bw))
		(void) browser_window_redraw(view->bw, -view->scroll_x,
		    -view->scroll_y, &area, &ctx);
	plot_end(&target);

	if (view->caret) {
		int x = view->caret_x - view->scroll_x;
		int y0 = max(view->caret_y - view->scroll_y, area.y0);
		int y1 = min(view->caret_y - view->scroll_y +
		    view->caret_height, area.y1);

		if (x >= area.x0 && x < area.x1) {
			for (int y = y0; y < y1; y++)
				view->pixels[(size_t) y * view->width + x] =
				    0xff000000;
		}
	}
	return EOK;
}

/** Draw again what stays in the window while the page moves.
 *
 * Its pixels were moved with the page, so the place where they are now is
 * drawn too.
 */
static errno_t draw_fixed(struct gui_window *view, int moved)
{
	struct rect r;
	errno_t rc = EOK;

	for (unsigned i = 0; rc == EOK && port_fixed_area(view->bw, i, &r);
	    i++) {
		r.y0 = min(r.y0, r.y0 - moved);
		r.y1 = max(r.y1, r.y1 - moved);
		r.x0 = max(r.x0, 0);
		r.y0 = max(r.y0, 0);
		r.x1 = min(r.x1, view->width);
		r.y1 = min(r.y1, view->height);
		if (r.x0 < r.x1 && r.y0 < r.y1)
			rc = draw_area(view, r);
	}
	return rc;
}

/** Move pixels after scrolling and draw the area that has appeared. */
static errno_t draw_scrolled(struct gui_window *view)
{
	int moved = view->scroll_y - view->drawn_y;
	int rows = view->height - abs(moved);
	size_t row = view->width;
	struct rect strip = { 0, 0, view->width, -moved };
	errno_t rc;

	if (moved > 0) {
		memmove(view->pixels, view->pixels + moved * row,
		    rows * row * sizeof(uint32_t));
		strip.y0 = rows;
		strip.y1 = view->height;
	} else {
		memmove(view->pixels - moved * row, view->pixels,
		    rows * row * sizeof(uint32_t));
	}
	rc = draw_area(view, strip);
	return rc == EOK ? draw_fixed(view, moved) : rc;
}

/** Draw what is needed.
 *
 * @param drawn Place to store the area which is different now
 */
errno_t view_draw(struct gui_window *view, struct rect *drawn)
{
	struct rect area = view->dirty;
	int moved = abs(view->scroll_y - view->drawn_y);
	errno_t rc = EOK;

	*drawn = (struct rect) { 0, 0, 0, 0 };
	if (view->pixels == NULL)
		return ENOENT;
	area.x0 -= view->scroll_x;
	area.x1 -= view->scroll_x;
	area.y0 -= view->scroll_y;
	area.y1 -= view->scroll_y;
	view->dirty = (struct rect) { 0, 0, 0, 0 };
	trace_begin(port_work_draw, NULL);

	if (!view->drawn || view->scroll_x != view->drawn_x ||
	    moved >= view->height) {
		area = (struct rect) { 0, 0, view->width, view->height };
	} else if (moved > 0) {
		rc = draw_scrolled(view);
		*drawn = (struct rect) { 0, 0, view->width, view->height };
	}
	area.x0 = max(area.x0, 0);
	area.y0 = max(area.y0, 0);
	area.x1 = min(area.x1, view->width);
	area.y1 = min(area.y1, view->height);
	if (rc == EOK && area.x0 < area.x1 && area.y0 < area.y1) {
		rc = draw_area(view, area);
		if (moved == 0 || !view->drawn || drawn->x1 == 0)
			*drawn = area;
	}
	view->drawn = rc == EOK;
	view->drawn_x = view->scroll_x;
	view->drawn_y = view->scroll_y;
	trace_end();
	if (view->fresh && rc == EOK) {
		view->fresh = false;
		view->load.first_drawn = trace_now();
	}
	return rc;
}

static errno_t to_errno(nserror ret)
{
	switch (ret) {
	case NSERROR_OK:
		return EOK;
	case NSERROR_NOMEM:
		return ENOMEM;
	case NSERROR_NO_FETCH_HANDLER:
		return ENOTSUP;
	default:
		return EINVAL;
	}
}

static errno_t navigate(struct gui_window *view, const char *address)
{
	struct nsurl *url;
	nserror ret = nsurl_create(address, &url);

	if (ret != NSERROR_OK)
		return to_errno(ret);
	ret = browser_window_navigate(view->bw, url, NULL,
	    BW_NAVIGATE_HISTORY, NULL, NULL, NULL);
	nsurl_unref(url);
	return to_errno(ret);
}

/** Show HTML that does not have an address. */
static errno_t load(struct gui_window *view, const char *html)
{
	static const char prefix[] = "data:text/html;charset=utf-8;base64,";
	uint8_t *encoded;
	size_t size;
	char *address;
	errno_t rc;

	if (nsu_base64_encode_alloc((const uint8_t *) html, str_size(html),
	    &encoded, &size) != NSUERROR_OK)
		return ENOMEM;
	address = malloc(sizeof(prefix) + size);
	if (address == NULL) {
		free(encoded);
		return ENOMEM;
	}
	memcpy(address, prefix, sizeof(prefix) - 1);
	memcpy(address + sizeof(prefix) - 1, encoded, size);
	address[sizeof(prefix) - 1 + size] = '\0';
	free(encoded);
	rc = navigate(view, address);
	free(address);
	return rc;
}

static browser_mouse_state modifiers(unsigned flags)
{
	return ((flags & flag_shift) != 0 ? BROWSER_MOUSE_MOD_1 : 0) |
	    ((flags & flag_ctrl) != 0 ? BROWSER_MOUSE_MOD_2 : 0);
}

static void mouse_down(struct gui_window *view, int x, int y, unsigned flags)
{
	int button = flags & flag_buttons;

	/* The right button opens a menu in the application */
	if (button != 1 && button != 2)
		return;
	view->button = button;
	view->dragging = false;
	view->press_x = x;
	view->press_y = y;
	browser_window_mouse_click(view->bw, (button == 1 ?
	    BROWSER_MOUSE_PRESS_1 : BROWSER_MOUSE_PRESS_2) | modifiers(flags),
	    x, y);
}

static void mouse_move(struct gui_window *view, int x, int y, unsigned flags)
{
	browser_mouse_state mods = modifiers(flags);
	bool first = view->button == 1;

	if (view->button == 0) {
		browser_window_mouse_track(view->bw, mods, x, y);
		return;
	}
	if (!view->dragging) {
		if (abs(x - view->press_x) < drag_distance &&
		    abs(y - view->press_y) < drag_distance)
			return;
		view->dragging = true;
		browser_window_mouse_click(view->bw, (first ?
		    BROWSER_MOUSE_DRAG_1 : BROWSER_MOUSE_DRAG_2) | mods,
		    view->press_x, view->press_y);
	}
	browser_window_mouse_track(view->bw, (first ?
	    BROWSER_MOUSE_HOLDING_1 : BROWSER_MOUSE_HOLDING_2) |
	    BROWSER_MOUSE_DRAG_ON | mods, x, y);
}

static void mouse_up(struct gui_window *view, int x, int y, unsigned flags)
{
	int button = view->button;
	browser_mouse_state state;
	uint64_t now = 0;

	view->button = 0;
	if (button == 0)
		return;
	if (view->dragging) {
		view->dragging = false;
		browser_window_mouse_track(view->bw, modifiers(flags), x, y);
		return;
	}
	state = button == 1 ? BROWSER_MOUSE_CLICK_1 : BROWSER_MOUSE_CLICK_2;
	(void) nsu_getmonotonic_ms(&now);
	view->clicks = now - view->click_time < double_click_time ?
	    view->clicks % 3 + 1 : 1;
	view->click_time = now;
	if (view->clicks == 2)
		state |= BROWSER_MOUSE_DOUBLE_CLICK;
	else if (view->clicks == 3)
		state |= BROWSER_MOUSE_TRIPLE_CLICK;
	browser_window_mouse_click(view->bw, state | modifiers(flags), x, y);
}

/** Click at a position of the page. */
void view_click(struct gui_window *view, int x, int y)
{
	browser_window_mouse_track(view->bw, BROWSER_MOUSE_HOVER, x, y);
	mouse_down(view, x, y, 1);
	view->clicks = 0;
	view->click_time = 0;
	mouse_up(view, x, y, 0);
}

/** Move what is under the pointer, the page or what is in its middle. */
static void scroll_by(struct gui_window *view, int dx, int dy)
{
	int x = view->scroll_x;
	int y = view->scroll_y;

	if (view->pointed && browser_window_scroll_at_point(view->bw,
	    view->pointer_x + x, view->pointer_y + y, dx, dy))
		return;
	view_scroll_to(view, x + dx, y + dy);
	if (x == view->scroll_x && y == view->scroll_y)
		(void) browser_window_scroll_at_point(view->bw,
		    x + view->width / 2, y + view->height / 2, dx, dy);
}

/** Press a key, those which the page does not need move it. */
static errno_t press(struct gui_window *view, webview_key_t key)
{
	static const uint32_t keys[] = {
		[webview_key_enter] = NS_KEY_NL,
		[webview_key_tab] = NS_KEY_TAB,
		[webview_key_back_tab] = NS_KEY_SHIFT_TAB,
		[webview_key_escape] = NS_KEY_ESCAPE,
		[webview_key_backspace] = NS_KEY_DELETE_LEFT,
		[webview_key_delete] = NS_KEY_DELETE_RIGHT,
		[webview_key_left] = NS_KEY_LEFT,
		[webview_key_right] = NS_KEY_RIGHT,
		[webview_key_up] = NS_KEY_UP,
		[webview_key_down] = NS_KEY_DOWN,
		[webview_key_home] = NS_KEY_LINE_START,
		[webview_key_end] = NS_KEY_LINE_END,
		[webview_key_page_up] = NS_KEY_PAGE_UP,
		[webview_key_page_down] = NS_KEY_PAGE_DOWN,
		[webview_key_word_left] = NS_KEY_WORD_LEFT,
		[webview_key_word_right] = NS_KEY_WORD_RIGHT,
		[webview_key_top] = NS_KEY_TEXT_START,
		[webview_key_bottom] = NS_KEY_TEXT_END,
		[webview_key_select_all] = NS_KEY_SELECT_ALL,
		[webview_key_copy] = NS_KEY_COPY_SELECTION,
		[webview_key_cut] = NS_KEY_CUT_SELECTION,
		[webview_key_undo] = NS_KEY_UNDO,
		[webview_key_redo] = NS_KEY_REDO
	};
	int dx = 0;
	int dy = 0;
	int page = max(view->height - arrow_step, arrow_step);

	if ((size_t) key >= ARRAY_SIZE(keys) || keys[key] == 0)
		return EINVAL;
	if (browser_window_key_press(view->bw, keys[key]))
		return EOK;
	switch (key) {
	case webview_key_left:
		dx = -arrow_step;
		break;
	case webview_key_right:
		dx = arrow_step;
		break;
	case webview_key_up:
		dy = -arrow_step;
		break;
	case webview_key_down:
		dy = arrow_step;
		break;
	case webview_key_page_up:
		dy = -page;
		break;
	case webview_key_page_down:
		dy = page;
		break;
	case webview_key_home:
	case webview_key_top:
		dy = -far;
		break;
	case webview_key_end:
	case webview_key_bottom:
		dy = far;
		break;
	default:
		return EOK;
	}
	scroll_by(view, dx, dy);
	return EOK;
}

static void write_text(struct gui_window *view, const char *text)
{
	size_t pos = 0;
	char32_t c;

	while ((c = str_decode(text, &pos, STR_NO_LIMIT)) != '\0') {
		if (c < ' ' && c != '\n')
			continue;
		if (!browser_window_key_press(view->bw, c) && c == ' ')
			(void) press(view, webview_key_page_down);
	}
}

static void wheel(struct gui_window *view, int x, int y, unsigned direction)
{
	int dx = direction == 2 ? -wheel_step : direction == 3 ? wheel_step :
	    0;
	int dy = direction == 0 ? -wheel_step : direction == 1 ? wheel_step :
	    0;

	/* A part of the page can have its own position */
	if (!browser_window_scroll_at_point(view->bw, x + view->scroll_x,
	    y + view->scroll_y, dx, dy))
		view_scroll_to(view, view->scroll_x + dx, view->scroll_y + dy);
}

static void find(struct gui_window *view, const char *text, bool back,
    bool exact)
{
	view->find_found = -1;
	if (text == NULL || text[0] == '\0') {
		browser_window_search_clear(view->bw);
		engine_changed();
		return;
	}
	browser_window_search(view->bw, view, (back ? SEARCH_FLAG_BACKWARDS :
	    SEARCH_FLAG_FORWARDS) | (exact ? SEARCH_FLAG_CASE_SENSITIVE : 0),
	    text);
}

errno_t view_action(struct gui_window *view, unsigned action, int x, int y,
    unsigned flags, const char *text)
{
	int px = x + view->scroll_x;
	int py = y + view->scroll_y;
	struct form_control *control;

	switch (action) {
	case webview_navigate:
		return text != NULL ? navigate(view, text) : EINVAL;
	case webview_load:
		return load(view, text != NULL ? text : "");
	case webview_reload:
		return to_errno(browser_window_reload(view->bw, x != 0));
	case webview_stop:
		browser_window_stop(view->bw);
		return EOK;
	case webview_back:
		if (!browser_window_back_available(view->bw))
			return ENOENT;
		return to_errno(browser_window_history_back(view->bw, false));
	case webview_forward:
		if (!browser_window_forward_available(view->bw))
			return ENOENT;
		return to_errno(browser_window_history_forward(view->bw,
		    false));
	case webview_scroll:
		view_scroll_to(view, px, py);
		return EOK;
	case webview_scroll_to:
		view_scroll_to(view, x, y);
		return EOK;
	case webview_zoom:
		if (x < 25 || x > 500)
			return EINVAL;
		return to_errno(browser_window_set_scale(view->bw, x / 100.0f,
		    true));
	case webview_mouse_down:
		mouse_down(view, px, py, flags);
		return EOK;
	case webview_mouse_up:
		mouse_up(view, px, py, flags);
		return EOK;
	case webview_mouse_move:
		view->pointed = true;
		view->pointer_x = px - view->scroll_x;
		view->pointer_y = py - view->scroll_y;
		mouse_move(view, px, py, flags);
		return EOK;
	case webview_mouse_leave:
		view->pointed = false;
		if (view->button == 0)
			browser_window_mouse_track(view->bw,
			    BROWSER_MOUSE_LEAVE, px, py);
		return EOK;
	case webview_wheel:
		wheel(view, x, y, flags);
		return EOK;
	case webview_press:
		return press(view, x);
	case webview_write:
		if (text != NULL)
			write_text(view, text);
		return EOK;
	case webview_paste:
		engine_set_clipboard(text != NULL ? text : "");
		(void) browser_window_key_press(view->bw, NS_KEY_PASTE);
		return EOK;
	case webview_find:
		find(view, text, x != 0, y != 0);
		return EOK;
	case webview_choose:
		control = view->menu;
		view->menu = NULL;
		engine_changed();
		if (control == NULL)
			return ENOENT;
		if (x < 0)
			return EOK;
		return to_errno(form_select_process_selection(control, x));
	case webview_choose_file:
		control = view->file;
		view->file = NULL;
		engine_changed();
		if (control == NULL)
			return ENOENT;
		if (text != NULL && text[0] != '\0')
			html_set_file_gadget_filename(view->file_page, control,
			    text);
		return EOK;
	case webview_click:
		return inspect_click(view, x);
	case webview_fill:
		return inspect_fill(view, x, text != NULL ? text : "");
	case webview_export:
		return text != NULL ? export_pdf(view, text) : EINVAL;
	default:
		return ENOTSUP;
	}
}

static const char *pointer_name(gui_pointer_shape shape)
{
	switch (shape) {
	case GUI_POINTER_POINT:
	case GUI_POINTER_MENU:
		return "link";
	case GUI_POINTER_CARET:
		return "text";
	case GUI_POINTER_UP:
	case GUI_POINTER_DOWN:
		return "vertical";
	case GUI_POINTER_LEFT:
	case GUI_POINTER_RIGHT:
		return "horizontal";
	case GUI_POINTER_MOVE:
		return "move";
	case GUI_POINTER_CROSS:
		return "cross";
	case GUI_POINTER_NO_DROP:
	case GUI_POINTER_NOT_ALLOWED:
		return "forbidden";
	default:
		return "default";
	}
}

static const char *yes(bool value)
{
	return value ? "true" : "false";
}

/** Describe the view in JSON. */
void view_state(struct gui_window *view, strbuf_t *out)
{
	browser_editor_flags edit = browser_window_get_editor_flags(view->bw);
	int width, height;

	page_size(view, &width, &height);
	strbuf_printf(out, "{\"id\":%u,\"opener\":%u,\"title\":", view->id,
	    view->opener);
	strbuf_json(out, view->title);
	strbuf_add(out, ",\"url\":");
	strbuf_json(out, view->url);
	strbuf_add(out, ",\"status\":");
	strbuf_json(out, view->status);
	/* The certificate was verified, there is no other way */
	strbuf_printf(out, ",\"loading\":%s,\"secure\":%s,\"back\":%s,"
	    "\"forward\":%s", yes(view->loading),
	    yes(str_lcmp(view->url, "https:", 6) == 0),
	    yes(browser_window_back_available(view->bw)),
	    yes(browser_window_forward_available(view->bw)));
	strbuf_printf(out, ",\"x\":%d,\"y\":%d,\"width\":%d,\"height\":%d,"
	    "\"page_width\":%d,\"page_height\":%d,\"zoom\":%d,"
	    "\"pointer\":\"%s\"", view->scroll_x, view->scroll_y, view->width,
	    view->height, width, height,
	    (int) (browser_window_get_scale(view->bw) * 100 + 0.5f),
	    pointer_name(view->pointer));
	strbuf_printf(out, ",\"can_copy\":%s,\"can_paste\":%s,\"copies\":%u,"
	    "\"console\":%u,\"find\":%d,\"choose_file\":%s,\"empty\":%s",
	    yes((edit & BW_EDITOR_CAN_COPY) != 0),
	    yes((edit & BW_EDITOR_CAN_PASTE) != 0), engine_copies,
	    view->console_number, view->find_found, yes(view->file != NULL),
	    yes(view->empty));

	if (view->menu != NULL) {
		struct form_option *option = view->menu->data.select.items;
		struct rect r = { 0 };

		(void) form_control_bounding_rect(view->menu, &r);
		strbuf_printf(out, ",\"menu\":{\"x\":%d,\"y\":%d,"
		    "\"items\":[", r.x0 - view->scroll_x,
		    r.y1 - view->scroll_y);
		for (; option != NULL; option = option->next) {
			strbuf_add(out, "{\"text\":");
			strbuf_json(out, option->text != NULL ? option->text :
			    "");
			strbuf_printf(out, ",\"selected\":%s}%s",
			    yes(option->selected), option->next != NULL ?
			    "," : "");
		}
		strbuf_add(out, "]}");
	}
	strbuf_add(out, "}");
}

/** @}
 */
