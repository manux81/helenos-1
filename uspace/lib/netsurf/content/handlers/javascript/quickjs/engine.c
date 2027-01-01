/*
 * Copyright 2026 Manuele Conti
 *
 * This file is part of NetSurf, http://www.netsurf-browser.org/
 *
 * NetSurf is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; version 2 of the License.
 *
 * NetSurf is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <http://www.gnu.org/licenses/>.
 */

/**
 * \file
 * Interface between QuickJS and pages of NetSurf.
 */

#include <assert.h>
#include <netsurf_port.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <dom/dom.h>
#include <libcss/libcss.h>

#include "utils/config.h"
#include "utils/corestrings.h"
#include "utils/errors.h"
#include "utils/nsurl.h"
#include "utils/useragent.h"
#include "netsurf/browser_window.h"
#include "netsurf/console.h"
#include "netsurf/content.h"
#include "netsurf/fetch.h"
#include "netsurf/misc.h"
#include "netsurf/types.h"
#include "netsurf/window.h"
#include "content/content_protected.h"
#include "content/urldb.h"
#include "desktop/browser_history.h"
#include "desktop/browser_private.h"
#include "desktop/gui_internal.h"
#include "desktop/scrollbar.h"
#include "desktop/textarea.h"
#include "html/html.h"
#include "html/box.h"
#include "html/box_inspect.h"
#include "html/box_construct.h"
#include "html/form_internal.h"
#include "html/private.h"
#include "html/interaction.h"
#include "html/layout_internal.h"
#include "html/rebuild.h"

#include "javascript/content.h"
#include "javascript/js.h"
#include "javascript/quickjs/binding.h"
#include "javascript/quickjs/request.h"

/** Every page has its own runtime, so there is nothing for a window */
struct jsheap {
	int timeout;
};

/** Event which is sent later, because boxes can be in use now */
typedef struct posted {
	struct posted *next;
	struct jsthread *thread;
	struct dom_node *node;
	char *type;
	/** Call a function instead */
	bool notify;
	js_event event;
} posted_t;

/** Page of a thread */
typedef struct {
	struct browser_window *bw;
	html_content *html;
} page_t;

static posted_t *posted;

/** Text of web.js */
static const uint8_t *web_js;
static size_t web_js_size;


/* What scripts ask for ------------------------------------------------------*/

static void host_schedule(int ms, void (*func)(void *), void *arg)
{
	(void) port_schedule_script(ms, func, arg);
}


static void host_log(void *arg, char level, const char *text, size_t size)
{
	page_t *page = arg;
	browser_window_console_flags flags = BW_CS_FLAG_LEVEL_LOG;

	if (page->html->bw == NULL && page->bw == NULL) {
		return;
	}
	switch (level) {
	case 'i':
		flags = BW_CS_FLAG_LEVEL_INFO;
		break;
	case 'w':
		flags = BW_CS_FLAG_LEVEL_WARN;
		break;
	case 'e':
		flags = BW_CS_FLAG_LEVEL_ERROR;
		break;
	}
	(void) browser_window_console_log(page->bw, BW_CS_SCRIPT_CONSOLE,
			text, size, flags);
}


static const char *host_url(void *arg, bool base)
{
	page_t *page = arg;

	return nsurl_access(base ? page->html->base_url :
			content_get_url(&page->html->base));
}


static void host_navigate(void *arg, const char *text, bool replace)
{
	page_t *page = arg;
	nsurl *url;

	if (nsurl_join(page->html->base_url, text, &url) != NSERROR_OK) {
		return;
	}
	(void) browser_window_navigate(page->bw, url,
			content_get_url(&page->html->base), replace ?
			BW_NAVIGATE_NONE : BW_NAVIGATE_HISTORY, NULL, NULL,
			NULL);
	nsurl_unref(url);
}


static void go_back(void *arg)
{
	(void) browser_window_history_back(arg, false);
}


static void go_forward(void *arg)
{
	(void) browser_window_history_forward(arg, false);
}


static void host_history(void *arg, int count)
{
	page_t *page = arg;

	/* The page can end by this, but not while its script runs */
	guit->misc->schedule(0, count < 0 ? go_back : go_forward,
			browser_window_get_root(page->bw));
}


static char *host_get_cookie(void *arg)
{
	page_t *page = arg;

	return urldb_get_cookie(content_get_url(&page->html->base), false);
}


static void host_set_cookie(void *arg, const char *text)
{
	page_t *page = arg;

	(void) urldb_set_cookie(text, content_get_url(&page->html->base),
			NULL);
}


static void *host_request(void *arg, const char *method, const char *url,
		const char *headers, const uint8_t *data, size_t size,
		int credentials, qjs_answer_cb_t cb, void *cb_arg)
{
	page_t *page = arg;

	return js_request_start(content_get_url(&page->html->base), method,
			url, headers, data, size, credentials, cb, cb_arg);
}


static void *host_socket(void *arg, const char *url, const char *protocols,
		qjs_socket_cb_t cb, void *cb_arg)
{
	page_t *page = arg;

	return js_socket_start(content_get_url(&page->html->base), url,
			protocols, cb, cb_arg);
}


static bool host_socket_send(void *socket, bool text, const uint8_t *data,
		size_t size)
{
	return port_socket_send(socket, text, data, size);
}


static void host_socket_close(void *socket, int code, const char *reason)
{
	port_socket_close(socket, code, reason);
}


static void host_socket_drop(void *socket)
{
	port_socket_drop(socket);
}


/** Add the area of a box to a rectangle. */
static void add_box(struct box *box, struct rect *r, bool *any)
{
	int x, y, x1, y1;

	if (box->width == UNKNOWN_WIDTH || box->height == AUTO) {
		return;
	}
	box_coords(box, &x, &y);
	x1 = x + box->padding[LEFT] + box->width + box->padding[RIGHT] +
			box->border[RIGHT].width;
	y1 = y + box->padding[TOP] + box->height + box->padding[BOTTOM] +
			box->border[BOTTOM].width;
	x -= box->border[LEFT].width;
	y -= box->border[TOP].width;
	if (!*any) {
		r->x0 = x;
		r->y0 = y;
		r->x1 = x1;
		r->y1 = y1;
		*any = true;
		return;
	}
	r->x0 = x < r->x0 ? x : r->x0;
	r->y0 = y < r->y0 ? y : r->y0;
	r->x1 = x1 > r->x1 ? x1 : r->x1;
	r->y1 = y1 > r->y1 ? y1 : r->y1;
}


/** Get the box of a node after changes of the page. */
static struct box *current_box(page_t *page, struct dom_node *node)
{
	html_rebuild_now(page->html);
	if (page->html->layout == NULL || !page->html->had_initial_layout) {
		return NULL;
	}

	return box_for_node(node);
}


static bool host_rect(void *arg, struct dom_node *node, qjs_rect_t *out)
{
	struct box *box = current_box(arg, node);
	struct rect r = { 0, 0, 0, 0 };
	bool any = false;

	if (box == NULL) {
		return false;
	}
	if (box->type == BOX_INLINE && box->inline_end != NULL) {
		/* It can be on more lines */
		for (struct box *b = box->next; b != NULL &&
				b != box->inline_end; b = b->next) {
			if (b->type == BOX_TEXT || b->type ==
					BOX_INLINE_BLOCK || b->object != NULL) {
				add_box(b, &r, &any);
			}
		}
	}
	if (!any) {
		add_box(box, &r, &any);
	}
	if (!any) {
		return false;
	}
	out->x = r.x0;
	out->y = r.y0;
	out->width = r.x1 - r.x0;
	out->height = r.y1 - r.y0;
	out->client_width = out->width - box->border[LEFT].width -
			box->border[RIGHT].width;
	out->client_height = out->height - box->border[TOP].width -
			box->border[BOTTOM].width;
	out->scroll_width = box->descendant_x1 > out->client_width ?
			box->descendant_x1 : out->client_width;
	out->scroll_height = box->descendant_y1 > out->client_height ?
			box->descendant_y1 : out->client_height;

	return true;
}


/** Make a text with a number of pixels. */
static char *pixels(int value)
{
	char text[24];

	snprintf(text, sizeof(text), "%dpx", value);

	return strdup(text);
}


/** Make a text with a color. */
static char *color_text(css_color color)
{
	unsigned a = color >> 24;
	char text[40];

	if (a == 0xff) {
		snprintf(text, sizeof(text), "rgb(%u, %u, %u)",
				(unsigned) (color >> 16 & 0xff),
				(unsigned) (color >> 8 & 0xff),
				(unsigned) (color & 0xff));
	} else {
		snprintf(text, sizeof(text), "rgba(%u, %u, %u, %u.%02u)",
				(unsigned) (color >> 16 & 0xff),
				(unsigned) (color >> 8 & 0xff),
				(unsigned) (color & 0xff), a / 255,
				a * 100 / 255 % 100);
	}

	return strdup(text);
}


static const char *display_text(const css_computed_style *style, bool root)
{
	switch (css_computed_display(style, root)) {
	case CSS_DISPLAY_INLINE:
		return "inline";
	case CSS_DISPLAY_LIST_ITEM:
		return "list-item";
	case CSS_DISPLAY_INLINE_BLOCK:
		return "inline-block";
	case CSS_DISPLAY_TABLE:
		return "table";
	case CSS_DISPLAY_INLINE_TABLE:
		return "inline-table";
	case CSS_DISPLAY_TABLE_ROW_GROUP:
		return "table-row-group";
	case CSS_DISPLAY_TABLE_HEADER_GROUP:
		return "table-header-group";
	case CSS_DISPLAY_TABLE_FOOTER_GROUP:
		return "table-footer-group";
	case CSS_DISPLAY_TABLE_ROW:
		return "table-row";
	case CSS_DISPLAY_TABLE_COLUMN_GROUP:
		return "table-column-group";
	case CSS_DISPLAY_TABLE_COLUMN:
		return "table-column";
	case CSS_DISPLAY_TABLE_CELL:
		return "table-cell";
	case CSS_DISPLAY_TABLE_CAPTION:
		return "table-caption";
	case CSS_DISPLAY_NONE:
		return "none";
	case CSS_DISPLAY_FLEX:
		return "flex";
	case CSS_DISPLAY_INLINE_FLEX:
		return "inline-flex";
	case CSS_DISPLAY_GRID:
		return "grid";
	case CSS_DISPLAY_INLINE_GRID:
		return "inline-grid";
	default:
		return "block";
	}
}


static const char *overflow_text(uint8_t value)
{
	switch (value) {
	case CSS_OVERFLOW_HIDDEN:
		return "hidden";
	case CSS_OVERFLOW_SCROLL:
		return "scroll";
	case CSS_OVERFLOW_AUTO:
		return "auto";
	default:
		return "visible";
	}
}


/** Get a side from the end of a name. */
static int side_of(const char *name)
{
	if (strstr(name, "-top") != NULL) {
		return TOP;
	} else if (strstr(name, "-right") != NULL) {
		return RIGHT;
	} else if (strstr(name, "-bottom") != NULL) {
		return BOTTOM;
	}

	return LEFT;
}


static char *host_style(void *arg, struct dom_node *node, const char *name)
{
	page_t *page = arg;
	struct box *box = current_box(page, node);
	const css_computed_style *style;
	const char *text = NULL;
	char number[24];
	css_color color;
	css_fixed length = 0;
	css_unit unit = CSS_UNIT_PX;
	int32_t z = 0;

	if (strcmp(name, "transition-duration") == 0 ||
	    strcmp(name, "transition-delay") == 0 ||
	    strcmp(name, "animation-duration") == 0 ||
	    strcmp(name, "animation-delay") == 0) {
		return strdup("0s");
	}
	if (strcmp(name, "animation-name") == 0) {
		return strdup("none");
	}
	if (box == NULL || box->style == NULL) {
		if (page->html->layout == NULL) {
			return NULL;
		}
		/* Something without a box is not shown */
		return strcmp(name, "display") == 0 ? strdup("none") : NULL;
	}
	style = box->style;

	if (strcmp(name, "display") == 0) {
		text = display_text(style, box->parent == NULL);
	} else if (strcmp(name, "position") == 0) {
		switch (css_computed_position(style)) {
		case CSS_POSITION_ABSOLUTE:
			text = "absolute";
			break;
		case CSS_POSITION_FIXED:
			text = "fixed";
			break;
		case CSS_POSITION_RELATIVE:
			text = "relative";
			break;
		default:
			text = "static";
			break;
		}
	} else if (strcmp(name, "visibility") == 0) {
		text = css_computed_visibility(style) ==
				CSS_VISIBILITY_HIDDEN ? "hidden" : "visible";
	} else if (strcmp(name, "float") == 0) {
		switch (css_computed_float(style)) {
		case CSS_FLOAT_LEFT:
			text = "left";
			break;
		case CSS_FLOAT_RIGHT:
			text = "right";
			break;
		default:
			text = "none";
			break;
		}
	} else if (strcmp(name, "overflow-x") == 0 ||
			strcmp(name, "overflow") == 0) {
		text = overflow_text(css_computed_overflow_x(style));
	} else if (strcmp(name, "overflow-y") == 0) {
		text = overflow_text(css_computed_overflow_y(style));
	} else if (strcmp(name, "box-sizing") == 0) {
		text = css_computed_box_sizing(style) ==
				CSS_BOX_SIZING_BORDER_BOX ? "border-box" :
				"content-box";
	} else if (strcmp(name, "direction") == 0) {
		text = css_computed_direction(style) == CSS_DIRECTION_RTL ?
				"rtl" : "ltr";
	} else if (strcmp(name, "font-style") == 0) {
		text = css_computed_font_style(style) ==
				CSS_FONT_STYLE_NORMAL ? "normal" : "italic";
	} else if (strcmp(name, "font-weight") == 0) {
		switch (css_computed_font_weight(style)) {
		case CSS_FONT_WEIGHT_BOLD:
		case CSS_FONT_WEIGHT_700:
			text = "700";
			break;
		case CSS_FONT_WEIGHT_100:
			text = "100";
			break;
		case CSS_FONT_WEIGHT_200:
			text = "200";
			break;
		case CSS_FONT_WEIGHT_300:
			text = "300";
			break;
		case CSS_FONT_WEIGHT_500:
			text = "500";
			break;
		case CSS_FONT_WEIGHT_600:
			text = "600";
			break;
		case CSS_FONT_WEIGHT_800:
			text = "800";
			break;
		case CSS_FONT_WEIGHT_900:
			text = "900";
			break;
		default:
			text = "400";
			break;
		}
	} else if (strcmp(name, "color") == 0) {
		(void) css_computed_color(style, &color);
		return color_text(color);
	} else if (strcmp(name, "background-color") == 0) {
		(void) css_computed_background_color(style, &color);
		return color_text(color);
	} else if (strcmp(name, "opacity") == 0) {
		if (css_computed_opacity(style, &length) != CSS_OPACITY_SET) {
			length = INTTOFIX(1);
		}
		snprintf(number, sizeof(number), "%g", FIXTOFLT(length));
		return strdup(number);
	} else if (strcmp(name, "z-index") == 0) {
		if (css_computed_z_index(style, &z) != CSS_Z_INDEX_SET) {
			return strdup("auto");
		}
		snprintf(number, sizeof(number), "%d", (int) z);
		return strdup(number);
	} else if (strcmp(name, "font-size") == 0) {
		(void) css_computed_font_size(style, &length, &unit);
		length = css_unit_len2device_px(style,
				&page->html->unit_len_ctx, length, unit);
		return pixels(FIXTOINT(length));
	} else if (strcmp(name, "width") == 0 && box->width != UNKNOWN_WIDTH) {
		z = box->width;
		if (css_computed_box_sizing(style) ==
				CSS_BOX_SIZING_BORDER_BOX) {
			z += box->padding[LEFT] + box->padding[RIGHT] +
					box->border[LEFT].width +
					box->border[RIGHT].width;
		}
		return pixels(z);
	} else if (strcmp(name, "height") == 0 && box->height != AUTO) {
		z = box->height;
		if (css_computed_box_sizing(style) ==
				CSS_BOX_SIZING_BORDER_BOX) {
			z += box->padding[TOP] + box->padding[BOTTOM] +
					box->border[TOP].width +
					box->border[BOTTOM].width;
		}
		return pixels(z);
	} else if (strncmp(name, "margin-", 7) == 0) {
		return pixels(box->margin[side_of(name)]);
	} else if (strncmp(name, "padding-", 8) == 0) {
		return pixels(box->padding[side_of(name)]);
	} else if (strncmp(name, "border-", 7) == 0 &&
			strstr(name, "-width") != NULL) {
		return pixels(box->border[side_of(name)].width);
	} else if (strcmp(name, "transform") == 0) {
		text = "none";
	}

	return text != NULL ? strdup(text) : NULL;
}


static void host_view(void *arg, int out[4])
{
	page_t *page = arg;
	struct browser_window *bw = page->bw;

	(void) browser_window_get_dimensions(bw, &out[0], &out[1]);
	out[2] = 0;
	out[3] = 0;
	if (bw->window != NULL) {
		(void) guit->window->get_scroll(bw->window, &out[2], &out[3]);
	} else {
		out[2] = scrollbar_get_offset(bw->scroll_x);
		out[3] = scrollbar_get_offset(bw->scroll_y);
	}
	/* Scripts do not know about zoom */
	if (bw->scale > 0) {
		for (int i = 0; i < 4; i++) {
			out[i] = (int) (out[i] / bw->scale + 0.5f);
		}
	}
}


static void host_scroll(void *arg, int x, int y)
{
	page_t *page = arg;
	struct browser_window *bw = page->bw;
	struct rect r;

	if (bw->scale > 0) {
		x = (int) (x * bw->scale + 0.5f);
		y = (int) (y * bw->scale + 0.5f);
	}
	r = (struct rect) { x, y, x, y };
	html_rebuild_now(page->html);
	if (bw->window != NULL) {
		(void) guit->window->set_scroll(bw->window, &r);
	} else {
		if (bw->scroll_x != NULL) {
			scrollbar_set(bw->scroll_x, x, false);
		}
		if (bw->scroll_y != NULL) {
			scrollbar_set(bw->scroll_y, y, false);
		}
	}
}


static void host_focus(void *arg, struct dom_node *node)
{
	page_t *page = arg;
	union html_focus_owner owner = { .self = true };
	struct box *box = NULL;

	if (node != NULL) {
		box = current_box(page, node);
	}
	if (box != NULL && box->gadget != NULL && (
	    box->gadget->type == GADGET_TEXTAREA ||
	    box->gadget->type == GADGET_TEXTBOX ||
	    box->gadget->type == GADGET_PASSWORD) &&
	    box->gadget->data.text.ta != NULL) {
		textarea_set_caret(box->gadget->data.text.ta, 0);
	} else if (page->html->focus_type == HTML_FOCUS_TEXTAREA) {
		html_set_focus(page->html, HTML_FOCUS_SELF, owner, true, 0, 0,
				0, NULL);
	}
}


/** Submit a form, the node can be its button too. */
static void host_submit(void *arg, struct dom_node *node)
{
	page_t *page = arg;
	html_content *html = page->html;
	struct form_control *button = NULL;
	struct form *form;

	html_rebuild_now(html);
	for (form = html->forms; form != NULL; form = form->prev) {
		if (form->node == node) {
			break;
		}
		for (button = form->controls; button != NULL;
				button = button->next) {
			if (button->node == node) {
				break;
			}
		}
		if (button != NULL) {
			break;
		}
	}
	if (form != NULL) {
		(void) form_submit(content_get_url(&html->base),
				browser_window_find_target(page->bw,
				form->target, 0), form, button);
	}
}


static void host_show_url(void *arg, const char *text)
{
	page_t *page = arg;
	nsurl *url;

	if (page->bw->window == NULL ||
			nsurl_create(text, &url) != NSERROR_OK) {
		return;
	}
	(void) guit->window->set_url(page->bw->window, url);
	nsurl_unref(url);
}


static void host_set_title(void *arg, const char *text)
{
	page_t *page = arg;

	(void) content__set_title(&page->html->base, text);
}


static bool host_write(void *arg, const char *text, size_t size)
{
	page_t *page = arg;

	if (page->html->parser == NULL || page->html->parse_completed) {
		return false;
	}
	(void) dom_hubbub_parser_insert_chunk(page->html->parser,
			(const uint8_t *) text, size);

	return true;
}


static const char *host_agent(void)
{
	return user_agent_string();
}


static bool host_random(uint8_t *data, size_t size)
{
	return port_random != NULL && port_random(data, size);
}


static int64_t host_clock(bool real)
{
	struct timespec ts;

	if (real) {
		getrealtime(&ts);
	} else {
		getuptime(&ts);
	}

	return (int64_t) ts.tv_sec * 1000000000 + ts.tv_nsec;
}


static int host_timezone(int64_t time)
{
	/* The system has only one time */
	return 0;
}


static void host_value_changing(void *arg, bool changing)
{
	page_t *page = arg;

	page->html->value_changing = changing;
}


/** A script has changed the state of a checkbox or an option. */
static void host_state_changed(void *arg, struct dom_node *node)
{
	page_t *page = arg;
	struct box *box = box_for_node(node);
	bool checked = false;

	if (page->html->layout == NULL) {
		return;
	}
	if (box != NULL && box->gadget != NULL && (
	    box->gadget->type == GADGET_CHECKBOX ||
	    box->gadget->type == GADGET_RADIO)) {
		(void) dom_html_input_element_get_checked(
				(dom_html_input_element *) node, &checked);
		box->gadget->selected = checked;
		/* Styles can depend on it */
		html__redraw_a_box(page->html, box);
	}
	html_rebuild_later(page->html, false);
}


static void destroy_thread(struct jsthread *t)
{
	page_t *page = t->page;

	qjs_close(t);
	free(page);
	free(t);
}


static const qjs_host_t host = {
	.schedule = host_schedule,
	.log = host_log,
	.url = host_url,
	.navigate = host_navigate,
	.history = host_history,
	.get_cookie = host_get_cookie,
	.set_cookie = host_set_cookie,
	.request = host_request,
	.cancel = js_request_cancel,
	.rect = host_rect,
	.style = host_style,
	.view = host_view,
	.scroll = host_scroll,
	.focus = host_focus,
	.submit = host_submit,
	.show_url = host_show_url,
	.set_title = host_set_title,
	.write = host_write,
	.agent = host_agent,
	.random = host_random,
	.clock = host_clock,
	.timezone = host_timezone,
	.value_changing = host_value_changing,
	.state_changed = host_state_changed,
	.destroyed = destroy_thread,
	.socket = host_socket,
	.socket_send = host_socket_send,
	.socket_close = host_socket_close,
	.socket_drop = host_socket_drop
};


/* Interface for NetSurf -----------------------------------------------------*/

/* exported function documented in js.h */
void js_initialise(void)
{
	javascript_init();
}


/* exported function documented in js.h */
void js_finalise(void)
{
	qjs_runtime_fini();
	if (web_js != NULL) {
		(void) guit->fetch->release_resource_data(web_js);
		web_js = NULL;
	}
}


/* exported function documented in js.h */
nserror js_newheap(int timeout, jsheap **heap)
{
	*heap = calloc(1, sizeof(jsheap));
	if (*heap == NULL) {
		return NSERROR_NOMEM;
	}
	(*heap)->timeout = timeout;

	return NSERROR_OK;
}


/* exported function documented in js.h */
void js_destroyheap(jsheap *heap)
{
	free(heap);
}


/* exported function documented in js.h */
nserror js_newthread(jsheap *heap, void *win_priv, void *doc_priv,
		jsthread **thread)
{
	html_content *html = doc_priv;
	page_t *page;
	jsthread *t;
	nserror error;
	bool opened;

	if (web_js == NULL) {
		error = guit->fetch->get_resource_data("web.js", &web_js,
				&web_js_size);
		if (error != NSERROR_OK) {
			web_js = NULL;
			return error;
		}
	}
	page = calloc(1, sizeof(page_t));
	t = calloc(1, sizeof(jsthread));
	if (page == NULL || t == NULL) {
		free(page);
		free(t);
		return NSERROR_NOMEM;
	}
	page->bw = win_priv;
	page->html = html;

	port_trace_begin(port_work_script, "web.js");
	opened = qjs_open(t, &host, page, html->document,
			(const char *) web_js, web_js_size);
	port_trace_end();
	if (!opened) {
		if (t->rt != NULL) {
			qjs_close(t);
		}
		free(page);
		free(t);
		return NSERROR_INIT_FAILED;
	}
	*thread = t;

	return NSERROR_OK;
}


/** Forget events of a page. */
static void forget_posted(jsthread *thread)
{
	posted_t **link = &posted;

	while (*link != NULL) {
		posted_t *p = *link;

		if (p->thread == thread) {
			*link = p->next;
			dom_node_unref(p->node);
			free(p->type);
			free(p);
		} else {
			link = &p->next;
		}
	}
}


/* exported function documented in js.h */
nserror js_closethread(jsthread *thread)
{
	forget_posted(thread);
	qjs_stop(thread);

	return NSERROR_OK;
}


/* exported function documented in js.h */
void js_destroythread(jsthread *thread)
{
	forget_posted(thread);
	qjs_stop(thread);
	thread->pending_destroy = true;
	if (thread->in_use == 0) {
		destroy_thread(thread);
	}
}


/* exported function documented in js.h */
bool js_exec(jsthread *thread, const uint8_t *txt, size_t txtlen,
		const char *name)
{
	bool result;

	if (thread == NULL || txt == NULL || txtlen == 0) {
		return false;
	}
	port_trace_begin(port_work_script, name);
	result = qjs_run(thread, (const char *) txt, txtlen,
			name != NULL ? name : "?unknown source?");
	port_trace_end();

	return result;
}


/* exported function documented in js.h */
void js_exec_module(jsthread *thread, const uint8_t *txt, size_t txtlen,
		const char *url, struct dom_node *node)
{
	port_trace_begin(port_work_script, url != NULL ? url : "module");
	qjs_run_module(thread, (const char *) txt, txtlen, url, node);
	port_trace_end();
}


/** Get the node which can have listeners. */
static struct dom_node *target_of(struct dom_node *node)
{
	dom_node_type type = DOM_ELEMENT_NODE;
	struct dom_node *parent = NULL;

	(void) dom_node_get_node_type(node, &type);
	if (type == DOM_ELEMENT_NODE || type == DOM_DOCUMENT_NODE) {
		return dom_node_ref(node);
	}
	(void) dom_node_get_parent_node(node, &parent);

	return parent;
}


/* exported function documented in js.h */
bool js_send_event(jsthread *thread, struct dom_node *node, const char *type,
		const js_event *event)
{
	struct dom_node *target;
	bool result;

	if (thread == NULL || node == NULL || !qjs_listens(thread, type)) {
		return true;
	}
	target = target_of(node);
	if (target == NULL) {
		return true;
	}
	port_trace_begin(port_work_script, type);
	result = qjs_fire(thread, target, type, event);
	port_trace_end();
	dom_node_unref(target);

	return result;
}


/** Send events which had to wait. */
static void send_posted(void *arg)
{
	posted_t *last = posted;

	/* New ones wait for the next time */
	while (last != NULL && last->next != NULL) {
		last = last->next;
	}
	while (posted != NULL) {
		posted_t *p = posted;
		bool end = p == last;

		posted = p->next;
		if (p->notify) {
			js_notify(p->thread, p->type, p->node);
		} else {
			(void) js_send_event(p->thread, p->node, p->type,
					&p->event);
		}
		dom_node_unref(p->node);
		free(p->type);
		free(p);
		if (end) {
			break;
		}
	}
	if (posted != NULL) {
		guit->misc->schedule(0, send_posted, NULL);
	}
}


static void post(jsthread *thread, struct dom_node *node, const char *type,
		const js_event *event, bool notify)
{
	posted_t **link = &posted, *p;

	while (*link != NULL) {
		p = *link;
		/* Only the last place of the mouse is interesting */
		if (p->thread == thread && p->node == node &&
				strcmp(p->type, type) == 0) {
			if (event != NULL) {
				p->event = *event;
			}
			return;
		}
		link = &p->next;
	}
	p = calloc(1, sizeof(posted_t));
	if (p == NULL) {
		return;
	}
	p->thread = thread;
	p->type = strdup(type);
	p->notify = notify;
	if (p->type == NULL) {
		free(p);
		return;
	}
	if (event != NULL) {
		p->event = *event;
	}
	p->node = dom_node_ref(node);
	*link = p;
	guit->misc->schedule(0, send_posted, NULL);
}


/* exported function documented in js.h */
void js_post_event(jsthread *thread, struct dom_node *node, const char *type,
		const js_event *event)
{
	if (thread != NULL && node != NULL && !thread->closed &&
			qjs_listens(thread, type)) {
		post(thread, node, type, event, false);
	}
}


/* exported function documented in js.h */
void js_post_notify(jsthread *thread, struct dom_node *node, const char *what)
{
	if (thread != NULL && node != NULL && !thread->closed) {
		post(thread, node, what, NULL, true);
	}
}


/* exported function documented in js.h */
void js_notify(jsthread *thread, const char *what, struct dom_node *node)
{
	if (thread != NULL) {
		port_trace_begin(port_work_script, what);
		qjs_notify(thread, what, node);
		port_trace_end();
	}
}


/* exported function documented in js.h */
bool js_ask(jsthread *thread, const char *what, int number)
{
	return thread != NULL && qjs_ask(thread, what, number);
}


/* exported function documented in js.h */
bool js_follow(jsthread *thread, const char *url)
{
	return thread != NULL && qjs_follow(thread, url);
}


/* exported function documented in js.h */
struct dom_node *js_key_target(jsthread *thread)
{
	return thread != NULL ? qjs_find(thread, "keyTarget") : NULL;
}


/* exported function documented in js.h */
void js_handle_new_element(jsthread *thread, struct dom_element *node)
{
	dom_namednodemap *map = NULL;
	dom_ulong length = 0;

	/* Functions are made when they are needed, but somebody waits now */
	if (dom_node_get_attributes(node, &map) != DOM_NO_ERR || map == NULL) {
		return;
	}
	(void) dom_namednodemap_get_length(map, &length);
	for (dom_ulong i = 0; i < length; i++) {
		dom_attr *attr = NULL;
		dom_string *name = NULL;

		if (dom_namednodemap_item(map, i, (void *) &attr) !=
				DOM_NO_ERR || attr == NULL) {
			continue;
		}
		if (dom_attr_get_name(attr, &name) == DOM_NO_ERR &&
				name != NULL) {
			if (strncmp(dom_string_data(name), "on", 2) == 0) {
				qjs_listen(thread, dom_string_data(name) + 2);
			}
			dom_string_unref(name);
		}
		dom_node_unref(attr);
	}
	dom_namednodemap_unref(map);
}


/* exported function documented in js.h */
bool js_is_running(void)
{
	return qjs_is_running();
}
