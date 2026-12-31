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
 * Texts with HTML for scripts, such as in innerHTML.
 */

#include <stdlib.h>
#include <string.h>
#include <dom/bindings/hubbub/parser.h>

#include "javascript/quickjs/binding.h"

/** Text which gets longer */
typedef struct {
	char *data;
	size_t size;
	size_t capacity;
	bool failed;
} text_t;


/** Move children of a node to another one. */
static void move_children(struct dom_node *from, struct dom_node *to)
{
	struct dom_node *child = NULL, *added;

	while (dom_node_get_first_child(from, &child) == DOM_NO_ERR &&
			child != NULL) {
		dom_exception exc = dom_node_append_child(to, child, &added);

		dom_node_unref(child);
		child = NULL;
		if (exc != DOM_NO_ERR) {
			break;
		}
		dom_node_unref(added);
	}
}


/** Get the first element in a node and drop the reference of the node. */
static struct dom_node *enter(struct dom_node *node, bool last)
{
	struct dom_node *child = NULL, *next;
	dom_node_type type;

	if (last) {
		(void) dom_node_get_last_child(node, &child);
	} else {
		(void) dom_node_get_first_child(node, &child);
	}
	dom_node_unref(node);
	while (child != NULL && dom_node_get_node_type(child, &type) ==
			DOM_NO_ERR && type != DOM_ELEMENT_NODE) {
		next = NULL;
		(void) (last ? dom_node_get_previous_sibling(child, &next) :
				dom_node_get_next_sibling(child, &next));
		dom_node_unref(child);
		child = next;
	}

	return child;
}


/* exported function documented in binding.h */
bool qjs_set_html(struct dom_node *node, const char *text, size_t size)
{
	/* The parser always thinks that it is in body */
	const char *start = "<html><body>";
	int depth = 0;
	dom_html_element_type tag = DOM_HTML_ELEMENT_TYPE__UNKNOWN;
	dom_node_type type = 0;
	dom_hubbub_parser_params params = {
		.enc = "UTF-8",
		.fix_enc = true,
		.enable_script = false
	};
	dom_hubbub_parser *parser = NULL;
	struct dom_document *doc = NULL;
	struct dom_document_fragment *fragment = NULL;
	struct dom_node *place = NULL;
	bool result = false;

	(void) dom_node_get_node_type(node, &type);
	if (type == DOM_ELEMENT_NODE) {
		(void) dom_html_element_get_tag_type(node, &tag);
	}
	switch (tag) {
	case DOM_HTML_ELEMENT_TYPE_TABLE:
		start = "<html><body><table>";
		depth = 1;
		break;
	case DOM_HTML_ELEMENT_TYPE_TBODY:
	case DOM_HTML_ELEMENT_TYPE_THEAD:
	case DOM_HTML_ELEMENT_TYPE_TFOOT:
		start = "<html><body><table><tbody>";
		depth = 2;
		break;
	case DOM_HTML_ELEMENT_TYPE_TR:
		start = "<html><body><table><tbody><tr>";
		depth = 3;
		break;
	case DOM_HTML_ELEMENT_TYPE_SELECT:
		start = "<html><body><select>";
		depth = 1;
		break;
	default:
		break;
	}

	if (dom_node_get_owner_document(node, &doc) != DOM_NO_ERR ||
			doc == NULL) {
		return false;
	}
	if (dom_hubbub_fragment_parser_create(&params, doc, &parser,
			&fragment) != DOM_HUBBUB_OK) {
		dom_node_unref(doc);
		return false;
	}
	if (dom_hubbub_parser_parse_chunk(parser, (const uint8_t *) start,
			strlen(start)) == DOM_HUBBUB_OK &&
			dom_hubbub_parser_parse_chunk(parser,
			(const uint8_t *) text, size) == DOM_HUBBUB_OK &&
			dom_hubbub_parser_completed(parser) ==
			DOM_HUBBUB_OK) {
		place = enter(dom_node_ref((struct dom_node *) fragment),
				false);
		if (place != NULL) {
			place = enter(place, true);
		}
		/* What does not fit is put before a table */
		for (int i = 0; i < depth && place != NULL; i++) {
			place = enter(place, i == 0);
		}
	}
	if (place != NULL) {
		move_children(place, node);
		dom_node_unref(place);
		result = true;
	}
	dom_hubbub_parser_destroy(parser);
	dom_node_unref(fragment);
	dom_node_unref(doc);

	return result;
}


static void add(text_t *out, const char *text, size_t size)
{
	if (out->failed) {
		return;
	}
	if (out->size + size > out->capacity) {
		size_t capacity = (out->size + size) * 2 + 256;
		char *data = realloc(out->data, capacity);

		if (data == NULL) {
			out->failed = true;
			return;
		}
		out->data = data;
		out->capacity = capacity;
	}
	memcpy(out->data + out->size, text, size);
	out->size += size;
}


/** Add a text with characters which are special in HTML. */
static void add_escaped(text_t *out, dom_string *s, bool attribute)
{
	const char *text = dom_string_data(s);
	size_t size = dom_string_byte_length(s), start = 0;

	for (size_t i = 0; i < size; i++) {
		const char *to = NULL;
		size_t length = 1;

		if (text[i] == '&') {
			to = "&amp;";
		} else if (attribute && text[i] == '"') {
			to = "&quot;";
		} else if (!attribute && text[i] == '<') {
			to = "&lt;";
		} else if (!attribute && text[i] == '>') {
			to = "&gt;";
		} else if (text[i] == '\xc2' && i + 1 < size &&
				text[i + 1] == '\xa0') {
			to = "&nbsp;";
			length = 2;
		}
		if (to != NULL) {
			add(out, text + start, i - start);
			add(out, to, strlen(to));
			i += length - 1;
			start = i + 1;
		}
	}
	add(out, text + start, size - start);
}


static bool is_one_of(const char *name, size_t size, const char *const *list)
{
	for (; *list != NULL; list++) {
		if (strlen(*list) == size && strncasecmp(*list, name, size) ==
				0) {
			return true;
		}
	}

	return false;
}


static void write_children(text_t *, struct dom_node *, bool);


static void write_node(text_t *out, struct dom_node *node, bool raw)
{
	static const char *const empty[] = {
		"area", "base", "br", "col", "embed", "hr", "img", "input",
		"link", "meta", "source", "track", "wbr", NULL
	};
	static const char *const raws[] = {
		"script", "style", "xmp", "iframe", "noembed", "noframes",
		"plaintext", NULL
	};
	dom_node_type type = 0;
	dom_string *s = NULL, *ns = NULL;
	dom_namednodemap *map = NULL;
	dom_ulong length = 0;
	char name[64];
	size_t size;

	(void) dom_node_get_node_type(node, &type);
	switch (type) {
	case DOM_TEXT_NODE:
	case DOM_CDATA_SECTION_NODE:
		if (dom_node_get_node_value(node, &s) == DOM_NO_ERR &&
				s != NULL) {
			if (raw) {
				add(out, dom_string_data(s),
						dom_string_byte_length(s));
			} else {
				add_escaped(out, s, false);
			}
			dom_string_unref(s);
		}
		return;
	case DOM_COMMENT_NODE:
		add(out, "<!--", 4);
		if (dom_node_get_node_value(node, &s) == DOM_NO_ERR &&
				s != NULL) {
			add(out, dom_string_data(s),
					dom_string_byte_length(s));
			dom_string_unref(s);
		}
		add(out, "-->", 3);
		return;
	case DOM_ELEMENT_NODE:
		break;
	default:
		write_children(out, node, false);
		return;
	}

	if (dom_node_get_node_name(node, &s) != DOM_NO_ERR || s == NULL) {
		return;
	}
	size = dom_string_byte_length(s);
	if (size > sizeof(name)) {
		size = sizeof(name);
	}
	memcpy(name, dom_string_data(s), size);
	dom_string_unref(s);
	(void) dom_node_get_namespace(node, &ns);
	if (ns == NULL || strstr(dom_string_data(ns), "xhtml") != NULL) {
		for (size_t i = 0; i < size; i++) {
			if (name[i] >= 'A' && name[i] <= 'Z') {
				name[i] += 'a' - 'A';
			}
		}
	}
	if (ns != NULL) {
		dom_string_unref(ns);
	}

	add(out, "<", 1);
	add(out, name, size);
	if (dom_node_get_attributes(node, &map) == DOM_NO_ERR && map != NULL) {
		(void) dom_namednodemap_get_length(map, &length);
		for (dom_ulong i = 0; i < length; i++) {
			dom_attr *attr = NULL;

			if (dom_namednodemap_item(map, i, (void *) &attr) !=
					DOM_NO_ERR || attr == NULL) {
				continue;
			}
			s = NULL;
			(void) dom_attr_get_name(attr, &s);
			add(out, " ", 1);
			if (s != NULL) {
				add(out, dom_string_data(s),
						dom_string_byte_length(s));
				dom_string_unref(s);
			}
			add(out, "=\"", 2);
			s = NULL;
			(void) dom_attr_get_value(attr, &s);
			if (s != NULL) {
				add_escaped(out, s, true);
				dom_string_unref(s);
			}
			add(out, "\"", 1);
			dom_node_unref(attr);
		}
		dom_namednodemap_unref(map);
	}
	add(out, ">", 1);
	if (is_one_of(name, size, empty)) {
		return;
	}
	write_children(out, node, is_one_of(name, size, raws));
	add(out, "</", 2);
	add(out, name, size);
	add(out, ">", 1);
}


static void write_children(text_t *out, struct dom_node *node, bool raw)
{
	struct dom_node *child = NULL, *next;

	(void) dom_node_get_first_child(node, &child);
	while (child != NULL) {
		write_node(out, child, raw);
		next = NULL;
		(void) dom_node_get_next_sibling(child, &next);
		dom_node_unref(child);
		child = next;
	}
}


/* exported function documented in binding.h */
JSValue qjs_get_html(JSContext *ctx, struct dom_node *node, bool outer)
{
	text_t out = { NULL, 0, 0, false };
	JSValue v;

	if (outer) {
		write_node(&out, node, false);
	} else {
		write_children(&out, node, false);
	}
	v = out.failed ? JS_ThrowOutOfMemory(ctx) :
			JS_NewStringLen(ctx, out.data != NULL ? out.data : "",
			out.size);
	free(out.data);

	return v;
}
