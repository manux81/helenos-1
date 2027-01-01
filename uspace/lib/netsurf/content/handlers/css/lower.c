/*
 * Copyright 2027 Manuele Conti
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
 * Newer parts of CSS written with older ones.
 */

#include <ctype.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "css/lower.h"

/** Most selectors which one list can become */
#define MOST_SELECTORS 400

/** Most blocks inside of each other */
#define DEEPEST 32

/** Text which grows */
typedef struct {
	char *text;
	size_t size;
	size_t room;
	bool failed;
} buffer_t;

/** List of texts */
typedef struct {
	char **items;
	size_t count;
	bool failed;
} list_t;

/** Rules of one layer */
typedef struct layer {
	struct layer *next;
	char *name;
	buffer_t out;
} layer_t;

typedef struct {
	/** Rules without a layer */
	buffer_t out;
	/** Rules which have to be the first ones */
	buffer_t first;
	layer_t *layers;
	unsigned unnamed;
} sheet_t;

/** Names of properties which the engine reads, see propstrings.c of LibCSS */
static const char *const properties[] = {
	"align-content", "align-items", "align-self", "background",
	"background-attachment", "background-color", "background-image",
	"background-position", "background-repeat", "background-size",
	"border", "border-bottom", "border-collapse", "border-color",
	"border-left", "border-radius", "border-right", "border-spacing",
	"border-style", "border-top", "border-width", "bottom", "box-shadow",
	"box-sizing", "clear", "clip", "color", "column-gap", "content",
	"cursor", "direction", "display", "fill-opacity", "flex",
	"flex-basis", "flex-direction", "flex-flow", "flex-grow",
	"flex-shrink", "flex-wrap", "float", "font", "font-family",
	"font-size", "font-style", "font-variant", "font-weight", "gap",
	"grid-column", "grid-gap", "grid-row", "grid-template-columns",
	"grid-template-rows", "height", "inset", "justify-content",
	"justify-items", "justify-self", "left", "letter-spacing",
	"line-height", "list-style", "margin", "margin-bottom", "margin-left",
	"margin-right", "margin-top", "max-height", "max-width", "min-height",
	"min-width", "object-fit", "opacity", "order", "outline", "overflow",
	"overflow-x", "overflow-y", "padding", "padding-bottom",
	"padding-left", "padding-right", "padding-top", "place-content",
	"place-items", "place-self", "pointer-events", "position", "right",
	"row-gap", "table-layout", "text-align", "text-decoration",
	"text-indent", "text-transform", "top", "transform", "vertical-align",
	"visibility", "white-space", "width", "word-spacing", "z-index"
};


/* Texts ---------------------------------------------------------------------*/

static void add(buffer_t *b, const char *text, size_t size)
{
	if (b->failed) {
		return;
	}
	if (b->size + size + 1 > b->room) {
		size_t room = (b->size + size + 1) * 2;
		char *bigger = realloc(b->text, room);

		if (bigger == NULL) {
			b->failed = true;
			return;
		}
		b->text = bigger;
		b->room = room;
	}
	memcpy(b->text + b->size, text, size);
	b->size += size;
	b->text[b->size] = '\0';
}


static void adds(buffer_t *b, const char *text)
{
	add(b, text, strlen(text));
}


static char *copy(const char *text, size_t size)
{
	char *s = malloc(size + 1);

	if (s != NULL) {
		memcpy(s, text, size);
		s[size] = '\0';
	}

	return s;
}


static bool is_space(char c)
{
	return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f';
}


static bool is_name(char c)
{
	return isalnum((unsigned char) c) || c == '-' || c == '_' ||
			(unsigned char) c >= 0x80 || c == '\\';
}


/** Copy a text without spaces around it. */
static char *trimmed(const char *text, size_t size)
{
	while (size > 0 && is_space(*text)) {
		text++;
		size--;
	}
	while (size > 0 && is_space(text[size - 1]) &&
			(size < 2 || text[size - 2] != '\\')) {
		size--;
	}

	return copy(text, size);
}


/** Take a text into a list, which owns it then. */
static void push(list_t *l, char *text)
{
	char **bigger = text == NULL ? NULL : realloc(l->items,
			(l->count + 1) * sizeof(char *));

	if (bigger == NULL) {
		free(text);
		l->failed = true;
		return;
	}
	l->items = bigger;
	l->items[l->count++] = text;
}


static void free_list(list_t *l)
{
	for (size_t i = 0; i < l->count; i++) {
		free(l->items[i]);
	}
	free(l->items);
	memset(l, 0, sizeof(list_t));
}


/** Go over one character, comment, text in quotes or whole pair of brackets. */
static size_t skip(const char *s, size_t i, size_t size, bool brackets)
{
	char c = s[i], end;
	int depth = 0;

	if (c == '\\') {
		return i + 2 < size ? i + 2 : size;
	}
	if (c == '/' && i + 1 < size && s[i + 1] == '*') {
		for (i += 2; i + 1 < size; i++) {
			if (s[i] == '*' && s[i + 1] == '/') {
				return i + 2;
			}
		}
		return size;
	}
	if (c == '"' || c == '\'') {
		for (i++; i < size && s[i] != c && s[i] != '\n'; i++) {
			if (s[i] == '\\') {
				i++;
			}
		}
		return i < size ? i + 1 : size;
	}
	if (!brackets || (c != '(' && c != '[' && c != '{')) {
		return i + 1;
	}
	if (c == '(' && i >= 3 && strncasecmp(s + i - 3, "url", 3) == 0) {
		size_t k = i + 1;

		while (k < size && is_space(s[k])) {
			k++;
		}
		if (k < size && s[k] != '"' && s[k] != '\'') {
			/* Addresses can have all characters, for example // */
			for (; k < size && s[k] != ')'; k++) {
				if (s[k] == '\\') {
					k++;
				}
			}
			return k < size ? k + 1 : size;
		}
	}
	end = c == '(' ? ')' : c == '[' ? ']' : '}';
	for (; i < size; ) {
		if (s[i] == c) {
			depth++;
			i++;
		} else if (s[i] == end) {
			i++;
			if (--depth == 0) {
				return i;
			}
		} else {
			i = skip(s, i, size, s[i] != '{' && s[i] != '[');
		}
	}

	return size;
}


/** Split a text at a character which is not in brackets. */
static list_t split(const char *s, size_t size, char at)
{
	list_t l = { 0 };
	size_t start = 0, i = 0;

	while (i < size) {
		if (s[i] == at) {
			push(&l, trimmed(s + start, i - start));
			start = ++i;
		} else {
			i = skip(s, i, size, true);
		}
	}
	push(&l, trimmed(s + start, size - start));

	return l;
}


/** Copy a text without comments. */
static char *without_comments(const char *s, size_t size)
{
	buffer_t b = { 0 };
	size_t i = 0;

	adds(&b, "");
	while (i < size) {
		size_t next = skip(s, i, size, false);

		if (s[i] == '/' && i + 1 < size && s[i + 1] == '*') {
			adds(&b, " ");
		} else {
			add(&b, s + i, next - i);
		}
		i = next;
	}
	if (b.failed) {
		free(b.text);
		return NULL;
	}

	return b.text;
}


/* Selectors -----------------------------------------------------------------*/

/** Find a function in a selector: its start and end, and the argument. */
static const char *find_function(const char *s, const char *name,
		size_t *argument, size_t *end)
{
	size_t size = strlen(s), length = strlen(name), i = 0;

	while (i < size) {
		if (s[i] == ':' && strncasecmp(s + i + 1, name, length) == 0 &&
				s[i + 1 + length] == '(' &&
				(i == 0 || s[i - 1] != ':')) {
			*argument = i + length + 2;
			*end = skip(s, i + length + 1, size, true);
			return s + i;
		}
		i = skip(s, i, size, s[i] == '[');
	}

	return NULL;
}


/** Where does the last compound of a selector start? */
static size_t last_compound(const char *s)
{
	size_t size = strlen(s), i = 0, start = 0;

	while (i < size) {
		if (is_space(s[i]) || s[i] == '>' || s[i] == '+' ||
				s[i] == '~') {
			start = ++i;
		} else {
			i = skip(s, i, size, true);
		}
	}

	return start;
}


/** Does a compound start with the name of an element? */
static bool has_tag(const char *s)
{
	return is_name(*s) || *s == '*';
}


/** Put two compounds together, the name of an element has to be the first. */
static void add_compound(buffer_t *b, const char *one, size_t one_size,
		const char *two, size_t two_size)
{
	size_t tag = 0;

	if (one_size > 0 && two_size > 0 && has_tag(two)) {
		if (*two == '*') {
			tag = 1;
		} else {
			while (tag < two_size && is_name(two[tag])) {
				tag += two[tag] == '\\' ? 2 : 1;
			}
		}
		if (has_tag(one)) {
			if (*one == '*') {
				add(b, two, tag);
				add(b, one + 1, one_size - 1);
			} else {
				/* Two names can only be the same one */
				add(b, one, one_size);
			}
		} else {
			add(b, two, tag);
			add(b, one, one_size);
		}
		add(b, two + tag, two_size - tag);
		return;
	}
	add(b, one, one_size);
	add(b, two, two_size);
}


static void expand(const char *selector, list_t *out);

/** Write a selector with :is() once for each part of its list. */
static void expand_is(const char *s, const char *at, size_t argument,
		size_t end, list_t *out)
{
	list_t parts = split(s + argument, end - argument - 1, ',');
	size_t from, to = end, size = strlen(s);
	char *before = copy(s, at - s);

	/* All of the compound around it */
	from = before == NULL ? 0 : last_compound(before);
	while (to < size && !is_space(s[to]) && s[to] != '>' && s[to] != '+' &&
			s[to] != '~') {
		to = skip(s, to, size, true);
	}
	for (size_t i = 0; i < parts.count && out->count < MOST_SELECTORS;
			i++) {
		const char *part = parts.items[i];
		size_t last = last_compound(part);
		buffer_t rest = { 0 }, b = { 0 };

		if (*part == '\0') {
			continue;
		}
		/* What stands around it in the same compound */
		add(&rest, s + from, at - s - from);
		add(&rest, s + end, to - end);
		adds(&rest, "");

		/* Ancestors are usually further out than those in the list */
		add(&b, s, from);
		add(&b, part, last);
		if (!rest.failed) {
			add_compound(&b, rest.text, rest.size, part + last,
					strlen(part + last));
		}
		add(&b, s + to, size - to);
		if (b.failed || rest.failed) {
			out->failed = true;
		} else {
			expand(b.text, out);
		}
		free(b.text);

		/* The first of them can be the last one which is outside */
		if (last > 0 && from > 0 && !rest.failed) {
			char *outer = trimmed(s, from);
			size_t i2 = 0, n = strlen(part), edge;

			while (i2 < n && !is_space(part[i2]) && part[i2] != '>' &&
					part[i2] != '+' && part[i2] != '~') {
				i2 = skip(part, i2, n, true);
			}
			if (outer != NULL && *outer != '\0' &&
					strchr(">+~", outer[strlen(outer) -
					1]) == NULL) {
				memset(&b, 0, sizeof(b));
				edge = last_compound(outer);
				add(&b, outer, edge);
				add_compound(&b, outer + edge,
						strlen(outer + edge), part, i2);
				add(&b, part + i2, last - i2);
				add_compound(&b, rest.text, rest.size,
						part + last,
						strlen(part + last));
				add(&b, s + to, size - to);
				if (!b.failed) {
					expand(b.text, out);
				}
				free(b.text);
			}
			free(outer);
		}
		free(rest.text);
	}
	free(before);
	free_list(&parts);
}


/** Write one selector as some which LibCSS knows. */
static void expand(const char *selector, list_t *out)
{
	static const char *const lists[] = { "is", "where", "matches",
			"-webkit-any", "-moz-any" };
	size_t argument, end;
	const char *at;

	if (out->count >= MOST_SELECTORS) {
		return;
	}
	for (size_t i = 0; i < sizeof(lists) / sizeof(lists[0]); i++) {
		at = find_function(selector, lists[i], &argument, &end);
		if (at != NULL) {
			expand_is(selector, at, argument, end, out);
			return;
		}
	}

	/* Not one of them is the same as none of them */
	at = find_function(selector, "not", &argument, &end);
	if (at != NULL) {
		buffer_t b = { 0 };
		size_t i = 0, size = strlen(selector);
		bool never = false;

		while (at != NULL) {
			size_t start = at - selector;
			list_t parts = split(selector + start + argument -
					start, end - argument - 1, ',');

			add(&b, selector + i, start - i);
			for (size_t k = 0; k < parts.count; k++) {
				const char *p = parts.items[k];

				if (strcmp(p, ":focus-visible") == 0) {
					p = ":focus";
				}
				if (strcmp(p, ":focus-within") == 0) {
					continue;
				}
				if (strcmp(p, "*") == 0) {
					never = true;
				}
				adds(&b, ":n\001t(");
				adds(&b, p);
				adds(&b, ")");
			}
			free_list(&parts);
			i = end;
			at = find_function(selector + i, "not", &argument,
					&end);
			argument += i;
			end += i;
		}
		add(&b, selector + i, size - i);
		if (b.failed) {
			out->failed = true;
			free(b.text);
			return;
		}
		if (never) {
			free(b.text);
			return;
		}
		for (char *c = b.text; *c != '\0'; c++) {
			if (*c == '\001') {
				*c = 'o';
			}
		}
		push(out, b.text);
		return;
	}
	push(out, copy(selector, strlen(selector)));
}


/** Is there a pseudo class with exactly this name? */
static char *find_class(char *s, const char *name)
{
	size_t length = strlen(name);

	for (char *at = strstr(s, name); at != NULL;
			at = strstr(at + 1, name)) {
		if (!is_name(at[length]) && at[length] != '(' &&
				(at == s || at[-1] != '\\')) {
			return at;
		}
	}

	return NULL;
}


/** Put selectors of a nested rule together with those around it. */
static char *nest(const list_t *parents, const char *selector)
{
	buffer_t b = { 0 }, all = { 0 };
	size_t size = strlen(selector), i = 0;
	bool used = false;

	adds(&b, "");
	for (size_t k = 0; k < parents->count; k++) {
		adds(&all, k == 0 ? "" : ", ");
		adds(&all, parents->items[k]);
	}
	if (all.failed || all.text == NULL) {
		free(all.text);
		return NULL;
	}
	/* A list is taken apart again by expand() */
	while (i < size) {
		size_t next = skip(selector, i, size, selector[i] == '[');

		if (selector[i] == '&') {
			bool tag = i + 1 < size && is_name(selector[i + 1]);

			used = true;
			if (parents->count == 1 && !tag && (i == 0 ||
					is_space(selector[i - 1]) ||
					strchr(">+~(", selector[i - 1]) !=
					NULL)) {
				adds(&b, all.text);
			} else {
				adds(&b, ":is(");
				adds(&b, all.text);
				adds(&b, ")");
			}
		} else {
			add(&b, selector + i, next - i);
		}
		i = next;
	}
	if (!used) {
		buffer_t c = { 0 };

		if (parents->count == 1) {
			adds(&c, all.text);
		} else {
			adds(&c, ":is(");
			adds(&c, all.text);
			adds(&c, ")");
		}
		adds(&c, " ");
		adds(&c, b.text == NULL ? "" : b.text);
		free(b.text);
		b = c;
	}
	free(all.text);
	if (b.failed) {
		free(b.text);
		return NULL;
	}

	return b.text;
}


/** Make the list of selectors of a rule. */
static list_t read_selectors(const char *s, size_t size,
		const list_t *parents)
{
	char *clean = without_comments(s, size);
	list_t out = { 0 }, all = { 0 }, parts;

	if (clean == NULL) {
		out.failed = true;
		return out;
	}
	parts = split(clean, strlen(clean), ',');
	free(clean);
	for (size_t i = 0; i < parts.count; i++) {
		if (parents != NULL) {
			char *full = nest(parents, parts.items[i]);

			if (full == NULL) {
				out.failed = true;
				continue;
			}
			expand(full, &all);
			free(full);
		} else {
			expand(parts.items[i], &all);
		}
	}
	free_list(&parts);

	for (size_t i = 0; i < all.count; i++) {
		char *text = all.items[i], *at;

		/* Nothing is inside of the focus, as far as LibCSS knows */
		if (find_class(text, ":focus-within") != NULL) {
			continue;
		}
		while ((at = find_class(text, ":focus-visible")) != NULL) {
			memmove(at + 6, at + 14, strlen(at + 14) + 1);
		}
		push(&out, copy(text, strlen(text)));
	}
	out.failed = out.failed || all.failed;
	free_list(&all);

	return out;
}


/* Conditions ----------------------------------------------------------------*/

static bool supported(const char *s, size_t size);

/** Does the engine know a declaration or a selector? */
static bool is_known(const char *s, size_t size)
{
	char *text = trimmed(s, size), *colon, *value;
	bool known = false;

	if (text == NULL) {
		return false;
	}
	colon = strchr(text, ':');
	if (*text == '(' || strncasecmp(text, "not ", 4) == 0 ||
			strncasecmp(text, "not(", 4) == 0 || colon == NULL) {
		known = (*text == '(' || *text == 'n' || *text == 'N') &&
				supported(text, strlen(text));
		free(text);
		return known;
	}
	*colon = '\0';
	value = colon + 1;
	while (colon > text && is_space(colon[-1])) {
		*--colon = '\0';
	}
	if (strncmp(text, "--", 2) == 0) {
		known = true;
	}
	for (size_t i = 0; i < sizeof(properties) / sizeof(properties[0]);
			i++) {
		if (strcasecmp(text, properties[i]) == 0) {
			known = true;
			break;
		}
	}
	/* Some values of them are not read */
	if (strstr(value, "color(") != NULL || strstr(value, "lab(") != NULL ||
			strstr(value, "lch(") != NULL ||
			strstr(value, "from ") != NULL ||
			strstr(value, "subgrid") != NULL ||
			strstr(value, "masonry") != NULL ||
			strstr(value, "image-set(") != NULL) {
		known = false;
	}
	free(text);

	return known;
}


/** Find out if a condition of @supports is true. */
static bool supported(const char *s, size_t size)
{
	size_t i = 0;
	bool result = true, first = true, either = false, no = false;

	while (i < size) {
		if (is_space(s[i])) {
			i++;
		} else if (s[i] == '(') {
			size_t end = skip(s, i, size, true);
			bool one = is_known(s + i + 1, end - i - 2);

			if (no) {
				one = !one;
				no = false;
			}
			result = first ? one : either ? result || one :
					result && one;
			first = false;
			i = end;
		} else if (is_name(s[i])) {
			size_t start = i, length;

			while (i < size && is_name(s[i])) {
				i++;
			}
			length = i - start;
			if (i < size && s[i] == '(' && !(length == 3 && (
					strncasecmp(s + start, "not", 3) == 0 ||
					strncasecmp(s + start, "and", 3) ==
					0)) && !(length == 2 && strncasecmp(
					s + start, "or", 2) == 0)) {
				/* selector() and others */
				size_t end = skip(s, i, size, true);
				char *text = copy(s + i, end - i);
				bool one = length == 8 && strncasecmp(s +
					start, "selector", 8) == 0 &&
					text != NULL &&
					strstr(text, ":has(") == NULL &&
					strstr(text, "::") == NULL;

				free(text);
				if (no) {
					one = !one;
					no = false;
				}
				result = first ? one : either ?
						result || one : result && one;
				first = false;
				i = end;
			} else if (strncasecmp(s + start, "not", 3) == 0) {
				no = true;
			} else if (strncasecmp(s + start, "or", 2) == 0) {
				either = true;
			} else {
				either = false;
			}
		} else {
			i = skip(s, i, size, true);
		}
	}

	return !first && result;
}


/** Write widths which are compared in the older way. */
static char *media_query(const char *s, size_t size)
{
	static const char *const sizes[] = { "width", "height" };
	buffer_t b = { 0 };
	size_t i = 0;

	adds(&b, "");
	while (i < size) {
		size_t end, name;
		char *part, *op, *left, *right;
		const char *which = NULL;
		bool less, equal;

		if (s[i] != '(') {
			size_t next = skip(s, i, size, false);

			add(&b, s + i, next - i);
			i = next;
			continue;
		}
		end = skip(s, i, size, true);
		part = trimmed(s + i + 1, end - i - 2);
		if (part == NULL || (op = strpbrk(part, "<>")) == NULL ||
				*part == '(') {
			if (part != NULL && strchr(part, '(') != NULL &&
					strchr(part, ':') == NULL) {
				char *inner = media_query(part, strlen(part));

				adds(&b, "(");
				adds(&b, inner == NULL ? "" : inner);
				adds(&b, ")");
				free(inner);
			} else {
				add(&b, s + i, end - i);
			}
			free(part);
			i = end;
			continue;
		}
		less = *op == '<';
		equal = op[1] == '=';
		left = trimmed(part, op - part);
		right = trimmed(op + (equal ? 2 : 1),
				strlen(op + (equal ? 2 : 1)));
		for (name = 0; left != NULL && right != NULL && name < 2;
				name++) {
			char *second = strpbrk(right, "<>");

			if (strcasecmp(left, sizes[name]) == 0) {
				which = sizes[name];
				adds(&b, less ? "(max-" : "(min-");
				adds(&b, which);
				adds(&b, ": ");
				adds(&b, right);
				adds(&b, ")");
			} else if (strncasecmp(right, sizes[name],
					strlen(sizes[name])) == 0) {
				/* 400px <= width <= 700px */
				which = sizes[name];
				adds(&b, less ? "(min-" : "(max-");
				adds(&b, which);
				adds(&b, ": ");
				adds(&b, left);
				adds(&b, ")");
				if (second != NULL) {
					adds(&b, *second == '<' ?
							" and (max-" :
							" and (min-");
					adds(&b, which);
					adds(&b, ": ");
					adds(&b, second + (second[1] == '=' ?
							2 : 1));
					adds(&b, ")");
				}
			}
			if (which != NULL) {
				break;
			}
		}
		if (which == NULL) {
			add(&b, s + i, end - i);
		}
		free(left);
		free(right);
		free(part);
		i = end;
	}
	if (b.failed) {
		free(b.text);
		return NULL;
	}

	return b.text;
}


/* Rules ---------------------------------------------------------------------*/

/** Find or add a layer. */
static buffer_t *find_layer(sheet_t *sheet, const char *outer,
		const char *name)
{
	char full[200];
	layer_t **p = &sheet->layers;

	if (*name == '\0') {
		snprintf(full, sizeof(full), "%s.#%u", outer == NULL ? "" :
				outer, ++sheet->unnamed);
	} else if (outer != NULL) {
		snprintf(full, sizeof(full), "%s.%s", outer, name);
	} else {
		snprintf(full, sizeof(full), "%s", name);
	}
	for (; *p != NULL; p = &(*p)->next) {
		if (strcmp((*p)->name, full) == 0) {
			return &(*p)->out;
		}
		/* A layer in another one comes before the rest of that one */
		if (strncmp(full, (*p)->name, strlen((*p)->name)) == 0 &&
				full[strlen((*p)->name)] == '.') {
			break;
		}
	}
	{
		layer_t *l = calloc(1, sizeof(layer_t));

		if (l == NULL || (l->name = strdup(full)) == NULL) {
			free(l);
			return NULL;
		}
		l->next = *p;
		*p = l;
		return &l->out;
	}
}


static const char *layer_name(sheet_t *sheet, buffer_t *out)
{
	for (layer_t *l = sheet->layers; l != NULL; l = l->next) {
		if (&l->out == out) {
			return l->name;
		}
	}

	return NULL;
}


static void write_rules(sheet_t *sheet, buffer_t *out, const char *s,
		size_t size, const list_t *parents, int depth);


/** Write a block of an at-rule with what was written for its contents. */
static void write_group(sheet_t *sheet, buffer_t *out, const char *head,
		const char *s, size_t size, const list_t *parents, int depth)
{
	size_t before = out->size, start;

	adds(out, head);
	adds(out, " {");
	start = out->size;
	write_rules(sheet, out, s, size, parents, depth + 1);
	if (out->size == start && !out->failed && out->text != NULL) {
		out->size = before;
		out->text[before] = '\0';
		return;
	}
	adds(out, "}\n");
}


/** Write selectors and declarations. */
static void write_rule(buffer_t *out, const list_t *selectors,
		const buffer_t *declarations)
{
	if (selectors->count == 0 || declarations->size == 0) {
		return;
	}
	for (size_t i = 0; i < selectors->count; i++) {
		adds(out, i == 0 ? "" : ", ");
		adds(out, selectors->items[i]);
	}
	adds(out, " {");
	add(out, declarations->text, declarations->size);
	adds(out, "}\n");
}


/** Write an at-rule. The block is empty if it has none. */
static void write_at(sheet_t *sheet, buffer_t *out, const char *head,
		size_t head_size, const char *block, size_t size,
		bool has_block, const list_t *parents, int depth)
{
	char *text = trimmed(head, head_size);
	size_t name = 1;
	const char *rest;

	if (text == NULL) {
		out->failed = true;
		return;
	}
	while (is_name(text[name])) {
		name++;
	}
	rest = text + name;
	while (is_space(*rest)) {
		rest++;
	}
#define IS(word) (name == sizeof(word) && strncasecmp(text + 1, word, \
		name - 1) == 0)
	if (IS("layer")) {
		const char *outer = layer_name(sheet, out);

		if (!has_block) {
			list_t names = split(rest, strlen(rest), ',');

			for (size_t i = 0; i < names.count; i++) {
				(void) find_layer(sheet, outer,
						names.items[i]);
			}
			free_list(&names);
		} else if (parents != NULL || depth > 0) {
			/* It is in a condition which would get lost */
			write_rules(sheet, out, block, size, parents,
					depth + 1);
		} else {
			buffer_t *to = find_layer(sheet, outer, rest);

			write_rules(sheet, to == NULL ? out : to, block, size,
					parents, 0);
		}
	} else if (IS("supports")) {
		if (has_block && supported(rest, strlen(rest))) {
			write_rules(sheet, out, block, size, parents, depth);
		}
	} else if (IS("container") || IS("property") ||
			IS("starting-style") || IS("view-transition") ||
			IS("counter-style") || IS("position-try") ||
			IS("keyframes") || IS("-webkit-keyframes") ||
			IS("-moz-keyframes") || IS("-o-keyframes")) {
		/* These are not used */
	} else if (IS("scope")) {
		write_rules(sheet, out, block, size, parents, depth);
	} else if (IS("media") && has_block) {
		char *query = media_query(text, strlen(text));

		if (query != NULL) {
			write_group(sheet, out, query, block, size, parents,
					depth);
			free(query);
		}
	} else if (!has_block) {
		/* Imports have to be at the start, and can have a layer */
		char *layer = strstr(text, " layer");

		if (IS("import") && layer != NULL) {
			char *end = layer + 6;

			if (*end == '(') {
				end = text + skip(text, end - text,
						strlen(text), true);
			}
			memmove(layer, end, strlen(end) + 1);
		}
		adds(&sheet->first, text);
		adds(&sheet->first, ";\n");
	} else {
		adds(out, text);
		adds(out, " {");
		add(out, block, size);
		adds(out, "}\n");
	}
#undef IS
	free(text);
}


/** Write rules of a block, or declarations if there are selectors around. */
static void write_rules(sheet_t *sheet, buffer_t *out, const char *s,
		size_t size, const list_t *parents, int depth)
{
	buffer_t own = { 0 };
	size_t i = 0;

	if (depth > DEEPEST) {
		return;
	}
	while (i < size) {
		size_t start, end;
		bool block;

		if (is_space(s[i]) || s[i] == ';' || s[i] == '}') {
			i++;
			continue;
		}
		if (s[i] == '/' && i + 1 < size && s[i + 1] == '*') {
			i = skip(s, i, size, false);
			continue;
		}
		if (strncmp(s + i, "<!--", size - i < 4 ? size - i : 4) == 0) {
			i += 4;
			continue;
		}
		if (strncmp(s + i, "-->", size - i < 3 ? size - i : 3) == 0) {
			i += 3;
			continue;
		}
		start = i;
		while (i < size && s[i] != ';' && s[i] != '{' && s[i] != '}') {
			i = skip(s, i, size, true);
		}
		block = i < size && s[i] == '{';
		if (block && parents != NULL && s[start] == '-' &&
				s[start + 1] == '-') {
			/* A variable can have a value in brackets */
			i = skip(s, i, size, true);
			while (i < size && s[i] != ';' && s[i] != '}') {
				i = skip(s, i, size, true);
			}
			block = false;
		}
		if (!block) {
			if (s[start] == '@') {
				write_at(sheet, out, s + start, i - start,
						"", 0, false, parents, depth);
			} else if (parents != NULL) {
				add(&own, s + start, i - start);
				adds(&own, ";");
			}
			continue;
		}

		end = skip(s, i, size, true);
		{
			size_t inner = i + 1;
			size_t inner_size = end - inner;

			if (inner_size > 0 && s[end - 1] == '}') {
				inner_size--;
			}
			/* What comes first has to stay first */
			if (parents != NULL) {
				write_rule(out, parents, &own);
				own.size = 0;
			}
			if (s[start] == '@') {
				write_at(sheet, out, s + start, i - start,
						s + inner, inner_size, true,
						parents, depth);
			} else {
				list_t selectors = read_selectors(s + start,
						i - start, parents);

				write_rules(sheet, out, s + inner, inner_size,
						&selectors, depth + 1);
				out->failed = out->failed || selectors.failed;
				free_list(&selectors);
			}
		}
		i = end;
	}
	if (parents != NULL) {
		write_rule(out, parents, &own);
	}
	out->failed = out->failed || own.failed;
	free(own.text);
}


/* exported function documented in css/lower.h */
char *css_lower(const char *text, size_t size, size_t *out)
{
	sheet_t sheet;
	buffer_t all = { 0 };
	layer_t *l, *next;

	memset(&sheet, 0, sizeof(sheet));
	if (size >= 3 && memcmp(text, "\xef\xbb\xbf", 3) == 0) {
		text += 3;
		size -= 3;
	}
	write_rules(&sheet, &sheet.out, text, size, NULL, 0);

	adds(&all, "");
	add(&all, sheet.first.text == NULL ? "" : sheet.first.text,
			sheet.first.size);
	all.failed = all.failed || sheet.first.failed || sheet.out.failed;
	for (l = sheet.layers; l != NULL; l = next) {
		next = l->next;
		add(&all, l->out.text == NULL ? "" : l->out.text, l->out.size);
		all.failed = all.failed || l->out.failed;
		free(l->out.text);
		free(l->name);
		free(l);
	}
	add(&all, sheet.out.text == NULL ? "" : sheet.out.text,
			sheet.out.size);
	free(sheet.first.text);
	free(sheet.out.text);
	if (all.failed) {
		free(all.text);
		return NULL;
	}
	*out = all.size;

	return all.text;
}
