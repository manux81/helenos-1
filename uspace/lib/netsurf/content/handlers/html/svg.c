/*
 * Copyright 2026 Manuele Conti <conti.manuele@gmail.com>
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
 * Pictures SVG which are written in a page
 *
 * The element is written to a text again and it is used like a picture from
 * another file. Equal ones have equal addresses, so they are not read again
 * when the page is changed.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <dom/dom.h>
#include <nsutils/base64.h>

#include "utils/corestrings.h"
#include "utils/nsurl.h"
#include "html/svg.h"

/** Most elements inside each other */
#define MAX_DEPTH 64
/** Most elements from other places of the page */
#define MAX_LINKS 32

struct writer {
	char *data;
	size_t size;
	size_t capacity;
	bool failed;
	dom_node *root;
	/** Elements which are used, but they are somewhere else */
	dom_node *links[MAX_LINKS];
	int link_count;
};


static void add(struct writer *w, const char *text, size_t size)
{
	if (w->failed) {
		return;
	}
	if (w->size + size > w->capacity) {
		size_t capacity = (w->size + size) * 2 + 256;
		char *data = realloc(w->data, capacity);

		if (data == NULL) {
			w->failed = true;
			return;
		}
		w->data = data;
		w->capacity = capacity;
	}
	memcpy(w->data + w->size, text, size);
	w->size += size;
}


static void add_text(struct writer *w, const char *text)
{
	add(w, text, strlen(text));
}


/** Add a text without letters which mean something else. */
static void add_escaped(struct writer *w, dom_string *s)
{
	const char *text = dom_string_data(s);
	size_t size = dom_string_byte_length(s);
	size_t start = 0;

	for (size_t i = 0; i < size; i++) {
		const char *to = text[i] == '&' ? "&amp;" :
				text[i] == '<' ? "&lt;" :
				text[i] == '"' ? "&quot;" : NULL;

		if (to != NULL) {
			add(w, text + start, i - start);
			add_text(w, to);
			start = i + 1;
		}
	}
	add(w, text + start, size - start);
}


/** Remember an element from another part of the page. */
static void add_link(struct writer *w, dom_node *node, dom_string *href)
{
	dom_document *document = NULL;
	dom_element *to = NULL;
	dom_string *id = NULL;
	dom_node *parent;
	const char *text = dom_string_data(href);

	if (*text != '#' || w->link_count == MAX_LINKS ||
			dom_node_get_owner_document(node, &document) !=
			DOM_NO_ERR || document == NULL) {
		return;
	}
	if (dom_string_create((const uint8_t *) text + 1, strlen(text) - 1,
			&id) == DOM_NO_ERR) {
		(void) dom_document_get_element_by_id(document, id, &to);
		dom_string_unref(id);
	}
	dom_node_unref(document);
	if (to == NULL) {
		return;
	}

	for (int i = 0; i < w->link_count; i++) {
		if (w->links[i] == (dom_node *) to) {
			dom_node_unref(to);
			return;
		}
	}

	/* Those which are inside are written anyway */
	parent = dom_node_ref((dom_node *) to);
	while (parent != NULL && parent != w->root) {
		dom_node *next = NULL;

		(void) dom_node_get_parent_node(parent, &next);
		dom_node_unref(parent);
		parent = next;
	}
	if (parent != NULL) {
		dom_node_unref(parent);
		dom_node_unref(to);
		return;
	}
	w->links[w->link_count++] = (dom_node *) to;
}


static void write_node(struct writer *w, dom_node *node, uint32_t colour,
		int depth)
{
	dom_node_type type = 0;
	dom_namednodemap *map = NULL;
	dom_node *child = NULL;
	dom_ulong count = 0;
	dom_string *name = NULL;
	dom_string *s = NULL;

	(void) dom_node_get_node_type(node, &type);
	if (type == DOM_TEXT_NODE || type == DOM_CDATA_SECTION_NODE) {
		if (dom_node_get_node_value(node, &s) == DOM_NO_ERR &&
				s != NULL) {
			add_escaped(w, s);
			dom_string_unref(s);
		}
		return;
	}
	if (type != DOM_ELEMENT_NODE || depth > MAX_DEPTH ||
			dom_node_get_node_name(node, &name) != DOM_NO_ERR ||
			name == NULL) {
		return;
	}

	add_text(w, "<");
	add(w, dom_string_data(name), dom_string_byte_length(name));
	if (node == w->root) {
		char text[24];

		snprintf(text, sizeof(text), " color=\"#%06x\"",
				(unsigned) (colour & 0xffffff));
		add_text(w, text);
	}
	if (dom_node_get_attributes(node, &map) == DOM_NO_ERR && map != NULL) {
		(void) dom_namednodemap_get_length(map, &count);
		for (dom_ulong i = 0; i < count; i++) {
			dom_attr *attr = NULL;
			dom_string *key = NULL;

			if (dom_namednodemap_item(map, i, (void *) &attr) !=
					DOM_NO_ERR || attr == NULL) {
				continue;
			}
			s = NULL;
			(void) dom_attr_get_name(attr, &key);
			(void) dom_attr_get_value(attr, &s);
			if (key != NULL && s != NULL) {
				const char *k = dom_string_data(key);

				add_text(w, " ");
				add_text(w, k);
				add_text(w, "=\"");
				add_escaped(w, s);
				add_text(w, "\"");
				if (strcasecmp(k, "href") == 0 ||
						strcasecmp(k, "xlink:href") ==
						0) {
					add_link(w, node, s);
				}
			}
			if (key != NULL) {
				dom_string_unref(key);
			}
			if (s != NULL) {
				dom_string_unref(s);
			}
			dom_node_unref(attr);
		}
		dom_namednodemap_unref(map);
	}
	add_text(w, ">");

	(void) dom_node_get_first_child(node, &child);
	while (child != NULL) {
		dom_node *next = NULL;

		write_node(w, child, colour, depth + 1);
		(void) dom_node_get_next_sibling(child, &next);
		dom_node_unref(child);
		child = next;
	}

	if (node == w->root && w->link_count > 0) {
		add_text(w, "<defs>");
		/* They can add more of them */
		for (int i = 0; i < w->link_count; i++) {
			write_node(w, w->links[i], colour, depth + 1);
		}
		add_text(w, "</defs>");
	}

	add_text(w, "</");
	add(w, dom_string_data(name), dom_string_byte_length(name));
	add_text(w, ">");
	dom_string_unref(name);
}


/* exported function documented in html/svg.h */
bool html_is_svg(struct dom_node *node)
{
	dom_string *name = NULL;
	bool result;

	if (dom_node_get_node_name(node, &name) != DOM_NO_ERR ||
			name == NULL) {
		return false;
	}
	result = strcasecmp(dom_string_data(name), "svg") == 0;
	dom_string_unref(name);

	return result;
}


/* exported function documented in html/svg.h */
struct nsurl *html_svg_url(struct dom_node *node, uint32_t colour)
{
	static const char start[] = "data:image/svg+xml;base64,";
	struct writer w = { .root = node };
	nsurl *url = NULL;
	char *text;
	size_t size;

	write_node(&w, node, colour, 0);
	for (int i = 0; i < w.link_count; i++) {
		dom_node_unref(w.links[i]);
	}
	if (!w.failed) {
		size = (w.size + 2) / 3 * 4 + 1;
		text = malloc(sizeof(start) + size);
		if (text != NULL) {
			strcpy(text, start);
			if (nsu_base64_encode((const uint8_t *) w.data, w.size,
					(uint8_t *) text + sizeof(start) - 1,
					&size) == NSUERROR_OK) {
				text[sizeof(start) - 1 + size] = '\0';
				if (nsurl_create(text, &url) != NSERROR_OK) {
					url = NULL;
				}
			}
			free(text);
		}
	}
	free(w.data);

	return url;
}
