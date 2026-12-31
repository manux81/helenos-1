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
 * @file Contents of pages for programs, agents and assistive tools
 */

/*
 * Elements get numbers in the order in which they are in the document. They
 * are valid until the page changes. A click on an element is a click of the
 * mouse on its place, so the page cannot tell the difference and elements
 * which are not visible cannot be used.
 */

#include <ctype.h>
#include <errno.h>
#include <ipc/webview.h>
#include <macros.h>
#include <stdlib.h>
#include <str.h>
#include <strbuf.h>
#include <string.h>
#include <dom/dom.h>
#include <dom/walk.h>
#include "server.h"

#include "content/hlcache.h"
#include "html/box.h"
#include "html/box_construct.h"
#include "html/box_inspect.h"
#include "html/form_internal.h"
#include "html/private.h"
#include "netsurf/form.h"
#include "netsurf/keypress.h"
#include "utils/nsurl.h"

enum {
	max_name = 32,
	/** Longest text of one element */
	max_text = 2000,
	max_output = 8 * 1024 * 1024
};

typedef enum {
	/** Its contents are not visible */
	kind_hidden,
	/** Only its contents are interesting */
	kind_none,
	kind_heading,
	kind_image,
	/* The rest can be used */
	kind_link,
	kind_button,
	kind_field,
	kind_check,
	kind_radio,
	kind_list,
	kind_file
} kind_t;

static const char *const kind_names[] = {
	[kind_heading] = "heading",
	[kind_image] = "image",
	[kind_link] = "link",
	[kind_button] = "button",
	[kind_field] = "field",
	[kind_check] = "check",
	[kind_radio] = "radio",
	[kind_list] = "list",
	[kind_file] = "file"
};

/** Walk through the document */
typedef struct {
	struct gui_window *view;
	strbuf_t *out;
	/** Also texts, headings and pictures */
	bool all;
	bool first;
	unsigned count;
	/** Number of the element that is searched or zero */
	unsigned wanted;
	dom_node *found;
	kind_t found_kind;
} walk_t;

/** Get the document or @c NULL if it is not HTML. */
static html_content *get_html(struct gui_window *view)
{
	struct hlcache_handle *page = browser_window_get_content(view->bw);

	if (page == NULL || content_get_type(page) != CONTENT_HTML)
		return NULL;
	return (html_content *) hlcache_handle_get_content(page);
}

/** Get attribute.
 *
 * @return Copy or @c NULL if there is none
 */
static char *get_attribute(dom_node *node, const char *name)
{
	dom_string *key;
	dom_string *value = NULL;
	char *copy = NULL;

	if (dom_string_create((const uint8_t *) name, str_size(name), &key) !=
	    DOM_NO_ERR)
		return NULL;
	if (dom_element_get_attribute(node, key, &value) == DOM_NO_ERR &&
	    value != NULL) {
		copy = str_ndup(dom_string_data(value),
		    dom_string_byte_length(value));
		dom_string_unref(value);
	}
	dom_string_unref(key);
	return copy;
}

/** Get name of an element in capitals. */
static void get_name(dom_node *node, char *name)
{
	dom_string *value = NULL;

	name[0] = '\0';
	if (dom_node_get_node_name(node, &value) != DOM_NO_ERR ||
	    value == NULL)
		return;
	snprintf(name, max_name, "%.*s", (int) dom_string_byte_length(value),
	    dom_string_data(value));
	for (char *p = name; *p != '\0'; p++)
		*p = toupper((unsigned char) *p);
	dom_string_unref(value);
}

static bool is_one_of(const char *name, const char *const *names)
{
	for (; *names != NULL; names++) {
		if (str_cmp(name, *names) == 0)
			return true;
	}
	return false;
}

static kind_t get_kind(dom_node *node, const char *name)
{
	static const char *const hidden[] = {
		"HEAD", "SCRIPT", "STYLE", "TEMPLATE", "NOSCRIPT", NULL
	};
	static const char *const buttons[] = {
		"submit", "button", "reset", "image", NULL
	};
	char *type;
	kind_t kind;

	if (is_one_of(name, hidden))
		return kind_hidden;
	if (str_cmp(name, "A") == 0) {
		type = get_attribute(node, "href");
		kind = type != NULL ? kind_link : kind_none;
		free(type);
		return kind;
	}
	if (str_cmp(name, "BUTTON") == 0)
		return kind_button;
	if (str_cmp(name, "TEXTAREA") == 0)
		return kind_field;
	if (str_cmp(name, "SELECT") == 0)
		return kind_list;
	if (str_cmp(name, "IMG") == 0)
		return kind_image;
	if (name[0] == 'H' && name[1] >= '1' && name[1] <= '6' &&
	    name[2] == '\0')
		return kind_heading;
	if (str_cmp(name, "INPUT") != 0)
		return kind_none;
	type = get_attribute(node, "type");
	if (type == NULL)
		return kind_field;
	if (str_casecmp(type, "hidden") == 0)
		kind = kind_hidden;
	else if (str_casecmp(type, "checkbox") == 0)
		kind = kind_check;
	else if (str_casecmp(type, "radio") == 0)
		kind = kind_radio;
	else if (str_casecmp(type, "file") == 0)
		kind = kind_file;
	else
		kind = is_one_of(type, buttons) ? kind_button : kind_field;
	free(type);
	return kind;
}

/** Add a text to JSON, white space is only between words. */
static void add_words(strbuf_t *out, const char *text, size_t size)
{
	strbuf_t words = { 0 };
	bool space = false;

	for (size_t i = 0; i < size && words.len < max_text; i++) {
		if (isspace((unsigned char) text[i])) {
			space = words.len > 0;
			continue;
		}
		if (space)
			strbuf_add_bytes(&words, " ", 1);
		space = false;
		strbuf_add_bytes(&words, text + i, 1);
	}
	/* Do not leave a part of a character */
	while (words.len >= max_text && words.len > 0 &&
	    ((unsigned char) words.str[words.len - 1] & 0xc0) == 0x80)
		words.str[--words.len] = '\0';
	strbuf_json(out, strbuf_get(&words));
	strbuf_free(&words);
}

static void add_attribute(strbuf_t *out, dom_node *node, const char *name)
{
	char *value = get_attribute(node, name);

	if (value != NULL && value[0] != '\0') {
		strbuf_printf(out, ",\"%s\":", name);
		add_words(out, value, str_size(value));
	}
	free(value);
}

/** Get place of an element on the page.
 *
 * @return @c false if it is not visible
 */
static bool get_place(struct gui_window *view, dom_node *node, struct rect *r)
{
	float scale = browser_window_get_scale(view->bw);
	struct box *box = box_for_node(node);
	struct box *end;
	int x, y;

	if (box == NULL)
		return false;
	/* Inline elements have no size, but texts and pictures in them do */
	if (box->type == BOX_INLINE && box->inline_end != NULL) {
		end = box->inline_end;
		for (box = box->next; box != NULL && box != end;
		    box = box->next) {
			if (box->width > 0 && box->height > 0)
				break;
		}
		if (box == end)
			box = NULL;
	}
	if (box == NULL || box->width + box->padding[1] + box->padding[3] <=
	    0 || box->height + box->padding[0] + box->padding[2] <= 0)
		return false;
	box_coords(box, &x, &y);
	r->x0 = x * scale;
	r->y0 = y * scale;
	r->x1 = (x + box->padding[3] + box->width + box->padding[1]) * scale;
	r->y1 = (y + box->padding[0] + box->height + box->padding[2]) * scale;
	return true;
}

static struct form_control *get_control(dom_node *node)
{
	struct box *box = box_for_node(node);

	return box != NULL ? box->gadget : NULL;
}

static void describe(walk_t *walk, dom_node *node, const char *name,
    kind_t kind)
{
	struct form_control *control = get_control(node);
	strbuf_t *out = walk->out;
	dom_string *text = NULL;
	struct rect r;

	strbuf_printf(out, "%s{\"role\":\"%s\"", walk->first ? "" : ",",
	    kind_names[kind]);
	walk->first = false;
	if (kind >= kind_link)
		strbuf_printf(out, ",\"number\":%u", walk->count);
	if (kind == kind_heading)
		strbuf_printf(out, ",\"level\":%c", name[1]);
	if (kind == kind_image) {
		add_attribute(out, node, "alt");
		add_attribute(out, node, "src");
	} else if (kind != kind_field && kind != kind_list &&
	    dom_node_get_text_content(node, &text) == DOM_NO_ERR &&
	    text != NULL) {
		if (dom_string_byte_length(text) > 0) {
			strbuf_add(out, ",\"text\":");
			add_words(out, dom_string_data(text),
			    dom_string_byte_length(text));
		}
		dom_string_unref(text);
	}
	if (kind == kind_link)
		add_attribute(out, node, "href");
	add_attribute(out, node, "title");
	add_attribute(out, node, "aria-label");
	if (kind >= kind_button) {
		add_attribute(out, node, "name");
		add_attribute(out, node, "id");
		add_attribute(out, node, "placeholder");
	}
	if (control != NULL) {
		if (control->type == GADGET_PASSWORD)
			strbuf_add(out, ",\"password\":true");
		else if (control->value != NULL && kind != kind_list) {
			strbuf_add(out, ",\"value\":");
			strbuf_json(out, control->value);
		}
		if (kind == kind_check || kind == kind_radio)
			strbuf_printf(out, ",\"checked\":%s",
			    control->selected ? "true" : "false");
		if (kind == kind_list) {
			struct form_option *option =
			    control->data.select.items;

			strbuf_add(out, ",\"options\":[");
			for (; option != NULL; option = option->next) {
				strbuf_json(out, option->text != NULL ?
				    option->text : "");
				if (option->next != NULL)
					strbuf_add(out, ",");
			}
			strbuf_add(out, "]");
			if (control->data.select.current != NULL) {
				strbuf_add(out, ",\"value\":");
				strbuf_json(out,
				    control->data.select.current->text);
			}
		}
		if (control->disabled)
			strbuf_add(out, ",\"disabled\":true");
	}
	if (get_place(walk->view, node, &r))
		strbuf_printf(out, ",\"x\":%d,\"y\":%d,\"w\":%d,\"h\":%d",
		    r.x0, r.y0, r.x1 - r.x0, r.y1 - r.y0);
	strbuf_add(out, "}");
}

static enum dom_walk_cmd on_node(enum dom_walk_stage stage,
    dom_node_type type, dom_node *node, void *arg)
{
	walk_t *walk = arg;
	dom_string *text = NULL;
	char name[max_name];
	kind_t kind;

	(void) stage;
	if (walk->out != NULL && walk->out->len > max_output)
		return DOM_WALK_CMD_ABORT;
	if (type == DOM_TEXT_NODE && walk->all) {
		const char *data;
		size_t size, i = 0;

		if (dom_node_get_node_value(node, &text) != DOM_NO_ERR ||
		    text == NULL)
			return DOM_WALK_CMD_CONTINUE;
		data = dom_string_data(text);
		size = dom_string_byte_length(text);
		while (i < size && isspace((unsigned char) data[i]))
			i++;
		if (i < size) {
			strbuf_printf(walk->out, "%s{\"role\":\"text\","
			    "\"text\":", walk->first ? "" : ",");
			add_words(walk->out, data, size);
			strbuf_add(walk->out, "}");
			walk->first = false;
		}
		dom_string_unref(text);
		return DOM_WALK_CMD_CONTINUE;
	}
	if (type != DOM_ELEMENT_NODE)
		return DOM_WALK_CMD_CONTINUE;
	get_name(node, name);
	kind = get_kind(node, name);
	/* Elements without a box are not displayed */
	if (kind == kind_hidden || (kind != kind_none &&
	    box_for_node(node) == NULL))
		return DOM_WALK_CMD_SKIP;
	if (kind == kind_none)
		return DOM_WALK_CMD_CONTINUE;
	if (kind >= kind_link)
		walk->count++;
	if (walk->wanted != 0) {
		if (kind >= kind_link && walk->count == walk->wanted) {
			walk->found = dom_node_ref(node);
			walk->found_kind = kind;
			return DOM_WALK_CMD_ABORT;
		}
		return DOM_WALK_CMD_CONTINUE;
	}
	if (kind >= kind_link || walk->all)
		describe(walk, node, name, kind);
	/* The text of a heading or a link is there already, but a picture or
	 * another link can be inside
	 */
	if (kind == kind_button || kind == kind_list)
		return DOM_WALK_CMD_SKIP;
	return DOM_WALK_CMD_CONTINUE;
}

/** List elements in JSON.
 *
 * @param all Also headings, pictures and texts, not only what can be used
 */
errno_t inspect_elements(struct gui_window *view, bool all, strbuf_t *out)
{
	html_content *html = get_html(view);
	walk_t walk = { .view = view, .out = out, .all = all, .first = true };

	strbuf_add(out, "[");
	if (html != NULL && html->document != NULL)
		(void) libdom_treewalk(DOM_WALK_ENABLE_ENTER, on_node,
		    (dom_node *) html->document, &walk);
	strbuf_add(out, "]");
	return EOK;
}

/** Find an element by its number, the caller has to unreference it. */
static dom_node *find_element(struct gui_window *view, unsigned number,
    kind_t *kind)
{
	html_content *html = get_html(view);
	walk_t walk = { .view = view, .wanted = number };

	if (html == NULL || html->document == NULL || number == 0)
		return NULL;
	(void) libdom_treewalk(DOM_WALK_ENABLE_ENTER, on_node,
	    (dom_node *) html->document, &walk);
	*kind = walk.found_kind;
	return walk.found;
}

errno_t inspect_click(struct gui_window *view, unsigned number)
{
	kind_t kind;
	dom_node *node = find_element(view, number, &kind);
	struct rect r;
	bool visible;

	if (node == NULL)
		return ENOENT;
	visible = get_place(view, node, &r);
	dom_node_unref(node);
	if (!visible)
		return ENOTSUP;
	if (r.y0 < view->scroll_y || r.y1 > view->scroll_y + view->height)
		view_scroll_to(view, view->scroll_x,
		    (r.y0 + r.y1 - view->height) / 2);
	view_click(view, (r.x0 + r.x1) / 2, (r.y0 + r.y1) / 2);
	return EOK;
}

static errno_t choose_option(struct form_control *control, const char *text)
{
	struct form_option *option = control->data.select.items;

	for (int i = 0; option != NULL; option = option->next, i++) {
		if ((option->text != NULL && str_cmp(option->text, text) ==
		    0) || (option->value != NULL &&
		    str_cmp(option->value, text) == 0))
			return form_select_process_selection(control, i) ==
			    NSERROR_OK ? EOK : EINVAL;
	}
	return ENOENT;
}

/** Write a text to a field or choose an option with it. */
errno_t inspect_fill(struct gui_window *view, unsigned number,
    const char *text)
{
	kind_t kind;
	dom_node *node = find_element(view, number, &kind);
	struct form_control *control;
	size_t pos = 0;
	char32_t c;
	errno_t rc;

	if (node == NULL)
		return ENOENT;
	control = get_control(node);
	dom_node_unref(node);
	if (control == NULL)
		return ENOTSUP;
	if (kind == kind_list)
		return choose_option(control, text);
	if (kind != kind_field)
		return ENOTSUP;
	rc = inspect_click(view, number);
	if (rc != EOK)
		return rc;
	(void) browser_window_key_press(view->bw, NS_KEY_SELECT_ALL);
	(void) browser_window_key_press(view->bw, NS_KEY_DELETE_LEFT);
	while ((c = str_decode(text, &pos, STR_NO_LIMIT)) != '\0') {
		/* The end of a line would send the form */
		if (c == '\n' && control->type != GADGET_TEXTAREA)
			c = ' ';
		if (c >= ' ' || c == '\n')
			(void) browser_window_key_press(view->bw, c);
	}
	return EOK;
}

/** Start a new line unless there is one. */
static void end_line(strbuf_t *out)
{
	while (out->len > 0 && out->str[out->len - 1] == ' ')
		out->str[--out->len] = '\0';
	if (out->len > 0 && out->str[out->len - 1] != '\n')
		strbuf_add_bytes(out, "\n", 1);
}

static void add_box(const struct box *box, strbuf_t *out)
{
	for (; box != NULL && out->len < max_output; box = box->next) {
		bool row = box->type == BOX_TABLE_CELL;
		bool block = box->type == BOX_BLOCK || box->type ==
		    BOX_TABLE || box->type == BOX_TABLE_ROW || box->type ==
		    BOX_INLINE_CONTAINER || box->type == BOX_FLEX;

		if (box->type == BOX_BR) {
			strbuf_add_bytes(out, "\n", 1);
			continue;
		}
		if (block)
			end_line(out);
		if (box->list_marker != NULL && box->list_marker->text != NULL)
			strbuf_printf(out, "%.*s ",
			    (int) box->list_marker->length,
			    box->list_marker->text);
		if (box->text != NULL && box->length > 0)
			strbuf_add_bytes(out, box->text, box->length);
		if (box->space != 0 && (box->type == BOX_TEXT ||
		    box->type == BOX_INLINE_END))
			strbuf_add_bytes(out, " ", 1);
		if (row && box->children != NULL) {
			strbuf_t cell = { 0 };

			/* Cells of one row are on one line */
			add_box(box->children, &cell);
			while (cell.len > 0 &&
			    isspace((unsigned char) cell.str[cell.len - 1]))
				cell.len--;
			for (size_t i = 0; i < cell.len; i++) {
				if (cell.str[i] == '\n')
					cell.str[i] = ' ';
			}
			strbuf_add_bytes(out, cell.str, cell.len);
			strbuf_free(&cell);
			if (box->next != NULL)
				strbuf_add_bytes(out, "\t", 1);
		} else if (box->children != NULL) {
			add_box(box->children, out);
		}
		if (block)
			end_line(out);
	}
}

/** Is there anything to see in boxes? */
static bool is_shown(const struct box *box)
{
	for (; box != NULL; box = box->next) {
		if (box->object != NULL || box->gadget != NULL ||
		    box->background != NULL || box->iframe != NULL)
			return true;
		if (box->text != NULL) {
			for (size_t i = 0; i < box->length; i++) {
				if (!isspace((unsigned char) box->text[i]))
					return true;
			}
		}
		if (is_shown(box->children))
			return true;
	}
	return false;
}

/** Has a page nothing which can be seen? */
bool inspect_empty(struct gui_window *view)
{
	html_content *html = get_html(view);

	return html != NULL && html->layout != NULL &&
	    html->frameset == NULL && !is_shown(html->layout);
}

/** Get text of the page as it is displayed. */
errno_t inspect_text(struct gui_window *view, strbuf_t *out)
{
	struct hlcache_handle *page = browser_window_get_content(view->bw);
	html_content *html = get_html(view);
	const uint8_t *data;
	size_t size;

	if (page == NULL)
		return ENOENT;
	if (html != NULL) {
		if (html->layout != NULL)
			add_box(html->layout, out);
	} else if (content_get_type(page) == CONTENT_TEXTPLAIN) {
		data = content_get_source_data(page, &size);
		if (data != NULL)
			strbuf_add_bytes(out, (const char *) data, size);
	}
	return EOK;
}

/** Add a text where special characters are written by their names. */
static void add_escaped(strbuf_t *out, const char *text, size_t size,
    bool attribute)
{
	for (size_t i = 0; i < size; i++) {
		if (text[i] == '&')
			strbuf_add(out, "&amp;");
		else if (text[i] == '<')
			strbuf_add(out, "&lt;");
		else if (text[i] == '"' && attribute)
			strbuf_add(out, "&quot;");
		else
			strbuf_add_bytes(out, text + i, 1);
	}
}

static void add_attributes(strbuf_t *out, dom_node *node)
{
	dom_namednodemap *map = NULL;
	uint32_t count = 0;

	if (dom_node_get_attributes(node, &map) != DOM_NO_ERR || map == NULL)
		return;
	(void) dom_namednodemap_get_length(map, &count);
	for (uint32_t i = 0; i < count; i++) {
		dom_node *item = NULL;
		dom_string *name = NULL;
		dom_string *value = NULL;

		if (dom_namednodemap_item(map, i, &item) != DOM_NO_ERR ||
		    item == NULL)
			continue;
		if (dom_node_get_node_name(item, &name) == DOM_NO_ERR &&
		    name != NULL) {
			strbuf_printf(out, " %.*s=\"",
			    (int) dom_string_byte_length(name),
			    dom_string_data(name));
			if (dom_node_get_node_value(item, &value) ==
			    DOM_NO_ERR && value != NULL) {
				add_escaped(out, dom_string_data(value),
				    dom_string_byte_length(value), true);
				dom_string_unref(value);
			}
			strbuf_add(out, "\"");
			dom_string_unref(name);
		}
		dom_node_unref(item);
	}
	dom_namednodemap_unref(map);
}

static enum dom_walk_cmd on_dom_node(enum dom_walk_stage stage,
    dom_node_type type, dom_node *node, void *arg)
{
	static const char *const empty[] = {
		"AREA", "BASE", "BR", "COL", "EMBED", "HR", "IMG", "INPUT",
		"LINK", "META", "PARAM", "SOURCE", "TRACK", "WBR", NULL
	};
	strbuf_t *out = arg;
	dom_string *text = NULL;
	char name[max_name];

	if (out->len > max_output)
		return DOM_WALK_CMD_ABORT;
	if (type == DOM_ELEMENT_NODE) {
		get_name(node, name);
		if (stage == DOM_WALK_STAGE_LEAVE && is_one_of(name, empty))
			return DOM_WALK_CMD_CONTINUE;
		strbuf_add(out, stage == DOM_WALK_STAGE_LEAVE ? "</" : "<");
		for (const char *p = name; *p != '\0'; p++) {
			char c = tolower((unsigned char) *p);

			strbuf_add_bytes(out, &c, 1);
		}
		if (stage == DOM_WALK_STAGE_ENTER)
			add_attributes(out, node);
		strbuf_add(out, ">");
	} else if (type == DOM_TEXT_NODE && stage == DOM_WALK_STAGE_ENTER &&
	    dom_node_get_node_value(node, &text) == DOM_NO_ERR &&
	    text != NULL) {
		add_escaped(out, dom_string_data(text),
		    dom_string_byte_length(text), false);
		dom_string_unref(text);
	}
	return DOM_WALK_CMD_CONTINUE;
}

/** Write the document as HTML, with all changes made by scripts. */
errno_t inspect_dom(struct gui_window *view, strbuf_t *out)
{
	html_content *html = get_html(view);

	if (html == NULL || html->document == NULL)
		return ENOENT;
	(void) libdom_treewalk(DOM_WALK_ENABLE_ALL, on_dom_node,
	    (dom_node *) html->document, out);
	return EOK;
}

/** Say what is at a position of the view. */
errno_t inspect_context(struct gui_window *view, int x, int y, strbuf_t *out)
{
	struct browser_window_features f = { 0 };
	browser_editor_flags edit = browser_window_get_editor_flags(view->bw);
	const char *separator = "";

	if (browser_window_get_features(view->bw, x + view->scroll_x,
	    y + view->scroll_y, &f) != NSERROR_OK)
		return EIO;
	strbuf_add(out, "{");
	if (f.link != NULL) {
		strbuf_add(out, "\"link\":");
		strbuf_json(out, nsurl_access(f.link));
		separator = ",";
	}
	if (f.object != NULL && content_get_type(f.object) == CONTENT_IMAGE) {
		strbuf_printf(out, "%s\"image\":", separator);
		strbuf_json(out, nsurl_access(hlcache_handle_get_url(
		    f.object)));
		separator = ",";
	}
	strbuf_printf(out, "%s\"field\":%s,\"can_copy\":%s,\"can_cut\":%s,"
	    "\"can_paste\":%s}", separator, f.form_features == CTX_FORM_TEXT ?
	    "true" : "false", (edit & BW_EDITOR_CAN_COPY) != 0 ? "true" :
	    "false", (edit & BW_EDITOR_CAN_CUT) != 0 ? "true" : "false",
	    (edit & BW_EDITOR_CAN_PASTE) != 0 ? "true" : "false");
	return EOK;
}

/** Run a script and get its value as a text.
 *
 * NetSurf does not return values, so it goes through the console. Pages can
 * change that too, the value is as trustworthy as the page.
 */
errno_t inspect_value(struct gui_window *view, const char *script,
    strbuf_t *out)
{
	strbuf_t code = { 0 };
	/* Errors are not always in the console */
	errno_t rc = EINVAL;

	strbuf_add(&code, "console.log(\"" value_mark "\" + String((0, eval)(");
	strbuf_json(&code, script);
	strbuf_add(&code, ")));");
	if (code.failed) {
		strbuf_free(&code);
		return ENOMEM;
	}
	free(view->result);
	view->result = NULL;
	view->want_result = true;
	(void) browser_window_exec(view->bw, strbuf_get(&code), code.len);
	view->want_result = false;
	if (view->result != NULL && str_lcmp(view->result, value_mark,
	    str_length(value_mark)) == 0) {
		strbuf_add(out, view->result + str_size(value_mark));
		rc = EOK;
	} else if (view->result != NULL) {
		/* The message is in the console */
		view_log(view, 'e', view->result, str_size(view->result));
	}
	free(view->result);
	view->result = NULL;
	strbuf_free(&code);
	return rc;
}

/** @}
 */
