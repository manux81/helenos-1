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
 * Selectors for scripts, such as in querySelector().
 *
 * A selector which is not known is an error. Libraries depend on it, they use
 * their own way then.
 */

#include <ctype.h>
#include <stdlib.h>
#include <string.h>

#include "javascript/quickjs/binding.h"

/** Number of selectors which are remembered */
#define CACHE_SIZE 64

typedef enum {
	sel_tag, sel_id, sel_class, sel_attribute, sel_not, sel_is, sel_nth,
	sel_nth_type, sel_nth_last, sel_nth_last_type, sel_only, sel_only_type,
	sel_empty, sel_checked, sel_disabled, sel_enabled, sel_root, sel_scope,
	sel_has, sel_focus, sel_focus_within, sel_never
} simple_type_t;

struct selector;

/** One condition */
typedef struct simple {
	struct simple *next;
	simple_type_t type;
	dom_string *name;
	/** Value of an attribute */
	char *value;
	/** Operator of an attribute: 0, =, ~, |, ^, $ or * */
	char op;
	bool any_case;
	/** An + B */
	int a;
	int b;
	struct selector *list;
} simple_t;

/** Node with the focus of keys, only to compare it */
static struct dom_node *focused;

/** Conditions for one element */
typedef struct compound {
	/** The one to the left */
	struct compound *left;
	/** How it is related to it: space, >, + or ~ */
	char relation;
	simple_t *simples;
} compound_t;

/** Selector, commas make a list */
typedef struct selector {
	struct selector *next;
	/** The last compound */
	compound_t *last;
	/** Relation before the first compound, only in :has() */
	char start;
} selector_t;

typedef struct {
	char *text;
	selector_t *list;
} cached_t;

static cached_t cache[CACHE_SIZE];
static unsigned cache_next;

static selector_t *parse_list(const char **, bool);


static void free_list(selector_t *list)
{
	while (list != NULL) {
		selector_t *next = list->next;
		compound_t *c = list->last;

		while (c != NULL) {
			compound_t *left = c->left;

			while (c->simples != NULL) {
				simple_t *s = c->simples;

				c->simples = s->next;
				if (s->name != NULL) {
					dom_string_unref(s->name);
				}
				free(s->value);
				free_list(s->list);
				free(s);
			}
			free(c);
			c = left;
		}
		free(list);
		list = next;
	}
}


static void skip_space(const char **p)
{
	while (isspace((unsigned char) **p)) {
		(*p)++;
	}
}


static bool is_name_char(unsigned char c)
{
	return isalnum(c) || c == '-' || c == '_' || c == '\\' || c >= 0x80;
}


/** Read a character which can be escaped. */
static size_t read_char(const char **p, char *out)
{
	uint32_t code = 0;
	int digits = 0;

	if (**p != '\\') {
		*out = *(*p)++;
		return 1;
	}
	(*p)++;
	while (digits < 6 && isxdigit((unsigned char) **p)) {
		char c = tolower((unsigned char) *(*p)++);

		code = code * 16 + (isdigit((unsigned char) c) ? c - '0' :
				c - 'a' + 10);
		digits++;
	}
	if (digits == 0) {
		if (**p == '\0') {
			return 0;
		}
		*out = *(*p)++;
		return 1;
	}
	if (isspace((unsigned char) **p)) {
		(*p)++;
	}
	if (code < 0x80) {
		out[0] = code;
		return 1;
	}
	if (code < 0x800) {
		out[0] = 0xc0 | code >> 6;
		out[1] = 0x80 | (code & 0x3f);
		return 2;
	}
	out[0] = 0xe0 | (code >> 12 & 0xf);
	out[1] = 0x80 | (code >> 6 & 0x3f);
	out[2] = 0x80 | (code & 0x3f);
	return 3;
}


/** Read a name, the caller frees it. */
static char *read_name(const char **p)
{
	char *name = malloc(strlen(*p) + 4);
	size_t length = 0;

	if (name == NULL) {
		return NULL;
	}
	while (is_name_char(**p)) {
		length += read_char(p, name + length);
	}
	name[length] = '\0';
	if (length == 0) {
		free(name);
		return NULL;
	}

	return name;
}


static bool set_name(simple_t *s, char *name, bool lower)
{
	dom_exception exc;

	if (name == NULL) {
		return false;
	}
	for (char *c = name; lower && *c != '\0'; c++) {
		*c = tolower((unsigned char) *c);
	}
	exc = dom_string_create_interned((const uint8_t *) name, strlen(name),
			&s->name);
	free(name);

	return exc == DOM_NO_ERR;
}


static bool parse_attribute(const char **p, simple_t *s)
{
	size_t length = 0;
	char quote;

	skip_space(p);
	/* Upper case is kept for elements which are not from HTML */
	if (!set_name(s, read_name(p), false)) {
		return false;
	}
	skip_space(p);
	if (**p == ']') {
		(*p)++;
		return true;
	}
	if (**p != '=') {
		s->op = *(*p)++;
		if (strchr("~|^$*", s->op) == NULL) {
			return false;
		}
	} else {
		s->op = '=';
	}
	if (*(*p)++ != '=') {
		return false;
	}
	skip_space(p);
	if (**p == '"' || **p == '\'') {
		quote = *(*p)++;
		s->value = malloc(strlen(*p) + 4);
		if (s->value == NULL) {
			return false;
		}
		while (**p != quote) {
			if (**p == '\0') {
				return false;
			}
			length += read_char(p, s->value + length);
		}
		s->value[length] = '\0';
		(*p)++;
	} else {
		s->value = read_name(p);
		if (s->value == NULL) {
			return false;
		}
	}
	skip_space(p);
	if (**p == 'i' || **p == 'I') {
		s->any_case = true;
		(*p)++;
		skip_space(p);
	}

	return *(*p)++ == ']';
}


/** Parse An + B, odd or even. */
static bool parse_nth(const char **p, simple_t *s)
{
	char *end;
	int sign = 1;

	skip_space(p);
	if (strncmp(*p, "odd", 3) == 0 || strncmp(*p, "even", 4) == 0) {
		s->a = 2;
		s->b = **p == 'o' ? 1 : 0;
		*p += **p == 'o' ? 3 : 4;
	} else {
		if (**p == '-' || **p == '+') {
			sign = *(*p)++ == '-' ? -1 : 1;
		}
		if (isdigit((unsigned char) **p)) {
			s->b = strtol(*p, &end, 10);
			*p = end;
		} else {
			s->b = 1;
			if (**p != 'n') {
				return false;
			}
		}
		if (**p == 'n') {
			(*p)++;
			s->a = sign * s->b;
			s->b = 0;
			skip_space(p);
			if (**p == '-' || **p == '+') {
				sign = *(*p)++ == '-' ? -1 : 1;
				skip_space(p);
				if (!isdigit((unsigned char) **p)) {
					return false;
				}
				s->b = sign * strtol(*p, &end, 10);
				*p = end;
			}
		} else {
			s->b *= sign;
		}
	}
	skip_space(p);

	return *(*p)++ == ')';
}


static bool parse_pseudo(const char **p, simple_t *s)
{
	static const struct {
		const char *name;
		simple_type_t type;
		/** l takes a list, n takes a formula */
		char argument;
		int b;
	} known[] = {
		{ "not", sel_not, 'l', 0 },
		{ "is", sel_is, 'l', 0 },
		{ "where", sel_is, 'l', 0 },
		{ "matches", sel_is, 'l', 0 },
		{ "has", sel_has, 'l', 0 },
		{ "nth-child", sel_nth, 'n', 0 },
		{ "nth-last-child", sel_nth_last, 'n', 0 },
		{ "nth-of-type", sel_nth_type, 'n', 0 },
		{ "nth-last-of-type", sel_nth_last_type, 'n', 0 },
		{ "first-child", sel_nth, 0, 1 },
		{ "last-child", sel_nth_last, 0, 1 },
		{ "first-of-type", sel_nth_type, 0, 1 },
		{ "last-of-type", sel_nth_last_type, 0, 1 },
		{ "only-child", sel_only, 0, 0 },
		{ "only-of-type", sel_only_type, 0, 0 },
		{ "empty", sel_empty, 0, 0 },
		{ "checked", sel_checked, 0, 0 },
		{ "disabled", sel_disabled, 0, 0 },
		{ "enabled", sel_enabled, 0, 0 },
		{ "root", sel_root, 0, 0 },
		{ "scope", sel_scope, 0, 0 },
		{ "hover", sel_never, 0, 0 },
		{ "active", sel_never, 0, 0 },
		{ "focus", sel_focus, 0, 0 },
		{ "focus-within", sel_focus_within, 0, 0 },
		{ "focus-visible", sel_focus, 0, 0 },
		{ "visited", sel_never, 0, 0 },
		{ "target", sel_never, 0, 0 }
	};
	char *name = read_name(p);
	bool result = false;

	if (name == NULL) {
		return false;
	}
	for (size_t i = 0; i < sizeof(known) / sizeof(known[0]); i++) {
		if (strcmp(known[i].name, name) != 0) {
			continue;
		}
		s->type = known[i].type;
		s->b = known[i].b;
		if (known[i].argument == 0) {
			result = **p != '(';
		} else if (*(*p)++ == '(') {
			if (known[i].argument == 'n') {
				result = parse_nth(p, s);
			} else {
				s->list = parse_list(p, true);
				result = s->list != NULL && *(*p)++ == ')';
			}
		}
		break;
	}
	free(name);

	return result;
}


static bool parse_compound(const char **p, compound_t *c)
{
	bool any = false;

	while (true) {
		simple_t *s;
		char start = **p;
		bool ok;

		if (start == '*') {
			(*p)++;
			any = true;
			continue;
		}
		if (strchr("#.[:", start) == NULL && !is_name_char(start)) {
			return any;
		}
		if (start == '\0') {
			return any;
		}
		s = calloc(1, sizeof(simple_t));
		if (s == NULL) {
			return false;
		}
		s->next = c->simples;
		c->simples = s;
		if (is_name_char(start)) {
			s->type = sel_tag;
			ok = !any && set_name(s, read_name(p), true);
		} else {
			(*p)++;
			switch (start) {
			case '#':
				s->type = sel_id;
				ok = set_name(s, read_name(p), false);
				break;
			case '.':
				s->type = sel_class;
				ok = set_name(s, read_name(p), false);
				break;
			case '[':
				s->type = sel_attribute;
				ok = parse_attribute(p, s);
				break;
			default:
				ok = parse_pseudo(p, s);
				break;
			}
		}
		if (!ok) {
			return false;
		}
		any = true;
	}
}


/** Parse selectors with commas, NULL if there is an error. */
static selector_t *parse_list(const char **p, bool inner)
{
	selector_t *first = NULL, **link = &first, *list;
	char relation;

	do {
		list = calloc(1, sizeof(selector_t));
		if (list == NULL) {
			goto error;
		}
		*link = list;
		link = &list->next;
		skip_space(p);
		if (inner && **p != '\0' && strchr(">+~", **p) != NULL) {
			list->start = *(*p)++;
			skip_space(p);
		}
		relation = 0;
		while (true) {
			compound_t *c = calloc(1, sizeof(compound_t));
			bool space;

			if (c == NULL) {
				goto error;
			}
			c->left = list->last;
			c->relation = relation;
			list->last = c;
			if (!parse_compound(p, c)) {
				goto error;
			}
			space = isspace((unsigned char) **p);
			skip_space(p);
			if (**p == '\0' || **p == ',' ||
					(inner && **p == ')')) {
				break;
			}
			if (strchr(">+~", **p) != NULL) {
				relation = *(*p)++;
				skip_space(p);
			} else if (space) {
				relation = ' ';
			} else {
				goto error;
			}
		}
	} while (**p == ',' && (*p)++ != NULL);

	return first;

error:
	free_list(first);
	return NULL;
}


static bool has_type(struct dom_node *node, dom_string *name)
{
	dom_string *s = NULL;
	bool same;

	if (dom_node_get_node_name(node, &s) != DOM_NO_ERR || s == NULL) {
		return false;
	}
	same = dom_string_caseless_isequal(s, name);
	dom_string_unref(s);

	return same;
}


/** Get the value of an attribute which can have another case. */
static dom_string *attribute_value(struct dom_node *node, dom_string *name)
{
	dom_string *value = NULL, *lower = NULL;

	(void) dom_element_get_attribute(node, name, &value);
	if (value == NULL && dom_string_tolower(name, true, &lower) ==
			DOM_NO_ERR) {
		if (!dom_string_isequal(lower, name)) {
			(void) dom_element_get_attribute(node, lower, &value);
		}
		dom_string_unref(lower);
	}

	return value;
}


static bool same_text(const char *a, const char *b, size_t size, bool any_case)
{
	return any_case ? strncasecmp(a, b, size) == 0 :
			memcmp(a, b, size) == 0;
}


static bool match_attribute(struct dom_node *node, const simple_t *s)
{
	dom_string *value = attribute_value(node, s->name);
	const char *text;
	size_t size, wanted;
	bool result = false;

	if (value == NULL) {
		return false;
	}
	if (s->op == 0) {
		dom_string_unref(value);
		return true;
	}
	text = dom_string_data(value);
	size = dom_string_byte_length(value);
	wanted = strlen(s->value);
	switch (s->op) {
	case '=':
		result = size == wanted && same_text(text, s->value, size,
				s->any_case);
		break;
	case '|':
		result = size >= wanted && same_text(text, s->value, wanted,
				s->any_case) && (size == wanted ||
				text[wanted] == '-');
		break;
	case '^':
		result = wanted > 0 && size >= wanted && same_text(text,
				s->value, wanted, s->any_case);
		break;
	case '$':
		result = wanted > 0 && size >= wanted && same_text(text + size -
				wanted, s->value, wanted, s->any_case);
		break;
	default:
		for (size_t i = 0; wanted > 0 && i + wanted <= size &&
				!result; i++) {
			result = same_text(text + i, s->value, wanted,
					s->any_case) && (s->op == '*' ||
				((i == 0 || isspace((unsigned char)
					text[i - 1])) &&
				(i + wanted == size || isspace((unsigned char)
					text[i + wanted]))));
		}
		break;
	}
	dom_string_unref(value);

	return result;
}


static bool match_class(struct dom_node *node, dom_string *name)
{
	lwc_string *lwc = NULL;
	bool has = false;

	if (dom_string_intern(name, &lwc) != DOM_NO_ERR) {
		return false;
	}
	(void) dom_element_has_class(node, lwc, &has);
	lwc_string_unref(lwc);

	return has;
}


static bool is_element(struct dom_node *node)
{
	dom_node_type type;

	return dom_node_get_node_type(node, &type) == DOM_NO_ERR &&
		type == DOM_ELEMENT_NODE;
}


/** Get an element next to another one and drop the reference of that. */
static struct dom_node *move(struct dom_node *node, bool forward)
{
	struct dom_node *next;

	do {
		next = NULL;
		(void) (forward ? dom_node_get_next_sibling(node, &next) :
				dom_node_get_previous_sibling(node, &next));
		dom_node_unref(node);
		node = next;
	} while (node != NULL && !is_element(node));

	return node;
}


/** Get the number of elements to one side, only of the same type. */
static int count_siblings(struct dom_node *node, bool forward, bool same)
{
	dom_string *name = NULL;
	int count = 0;

	if (same) {
		(void) dom_node_get_node_name(node, &name);
	}
	node = move(dom_node_ref(node), forward);
	while (node != NULL) {
		if (name == NULL || has_type(node, name)) {
			count++;
		}
		node = move(node, forward);
	}
	if (name != NULL) {
		dom_string_unref(name);
	}

	return count;
}


static bool match_nth(int position, const simple_t *s)
{
	int rest = position - s->b;

	return s->a == 0 ? rest == 0 : rest % s->a == 0 && rest / s->a >= 0;
}


static bool match_selector(struct dom_node *, const selector_t *,
		struct dom_node *);


static bool match_list(struct dom_node *node, const selector_t *list,
		struct dom_node *scope)
{
	for (; list != NULL; list = list->next) {
		if (match_selector(node, list, scope)) {
			return true;
		}
	}

	return false;
}


/** Look for an element after or in another one. */
static bool match_has(struct dom_node *node, const selector_t *list)
{
	struct dom_node *child = NULL, *next;
	bool found = false;

	for (const selector_t *s = list; s != NULL && !found; s = s->next) {
		if (s->start == '+' || s->start == '~') {
			child = move(dom_node_ref(node), true);
		} else {
			(void) dom_node_get_first_child(node, &child);
		}
		while (child != NULL) {
			if (!found && is_element(child)) {
				selector_t one = *s;

				one.next = NULL;
				found = match_selector(child, s, node) ||
						(s->start == 0 &&
						match_has(child, &one));
			}
			next = NULL;
			if (!found && s->start != '+') {
				(void) dom_node_get_next_sibling(child, &next);
			}
			dom_node_unref(child);
			child = next;
		}
	}

	return found;
}


static bool match_state(struct dom_node *node, simple_type_t type)
{
	dom_html_element_type tag = DOM_HTML_ELEMENT_TYPE__UNKNOWN;
	dom_string *name = NULL;
	bool on = false;

	(void) dom_html_element_get_tag_type(node, &tag);
	if (type == sel_checked) {
		if (tag == DOM_HTML_ELEMENT_TYPE_INPUT) {
			(void) dom_html_input_element_get_checked(
					(dom_html_input_element *) node, &on);
		} else if (tag == DOM_HTML_ELEMENT_TYPE_OPTION) {
			(void) dom_html_option_element_get_selected(
					(dom_html_option_element *) node, &on);
		}
		return on;
	}
	if (tag != DOM_HTML_ELEMENT_TYPE_INPUT &&
	    tag != DOM_HTML_ELEMENT_TYPE_BUTTON &&
	    tag != DOM_HTML_ELEMENT_TYPE_SELECT &&
	    tag != DOM_HTML_ELEMENT_TYPE_OPTION &&
	    tag != DOM_HTML_ELEMENT_TYPE_FIELDSET &&
	    tag != DOM_HTML_ELEMENT_TYPE_TEXTAREA) {
		return false;
	}
	if (dom_string_create((const uint8_t *) "disabled", 8, &name) !=
			DOM_NO_ERR) {
		return false;
	}
	(void) dom_element_has_attribute(node, name, &on);
	dom_string_unref(name);

	return on == (type == sel_disabled);
}


static bool match_simple(struct dom_node *node, const simple_t *s,
		struct dom_node *scope)
{
	struct dom_node *other = NULL;
	dom_string *id = NULL;
	bool result;

	switch (s->type) {
	case sel_tag:
		return has_type(node, s->name);
	case sel_id:
		(void) dom_html_element_get_id((dom_html_element *) node, &id);
		result = id != NULL && dom_string_isequal(id, s->name);
		if (id != NULL) {
			dom_string_unref(id);
		}
		return result;
	case sel_class:
		return match_class(node, s->name);
	case sel_attribute:
		return match_attribute(node, s);
	case sel_not:
		return !match_list(node, s->list, scope);
	case sel_is:
		return match_list(node, s->list, scope);
	case sel_has:
		return match_has(node, s->list);
	case sel_nth:
		return match_nth(count_siblings(node, false, false) + 1, s);
	case sel_nth_last:
		return match_nth(count_siblings(node, true, false) + 1, s);
	case sel_nth_type:
		return match_nth(count_siblings(node, false, true) + 1, s);
	case sel_nth_last_type:
		return match_nth(count_siblings(node, true, true) + 1, s);
	case sel_only:
	case sel_only_type:
		return count_siblings(node, false, s->type == sel_only_type) +
			count_siblings(node, true, s->type == sel_only_type) ==
			0;
	case sel_empty:
		(void) dom_node_get_first_child(node, &other);
		if (other != NULL) {
			dom_node_unref(other);
		}
		return other == NULL;
	case sel_checked:
	case sel_disabled:
	case sel_enabled:
		return match_state(node, s->type);
	case sel_root:
		(void) dom_node_get_parent_node(node, &other);
		result = other != NULL && !is_element(other);
		if (other != NULL) {
			dom_node_unref(other);
		}
		return result;
	case sel_focus:
		return node == focused;
	case sel_focus_within:
		other = focused == NULL ? NULL : dom_node_ref(focused);
		while (other != NULL && other != node) {
			struct dom_node *next = NULL;

			(void) dom_node_get_parent_node(other, &next);
			dom_node_unref(other);
			other = next;
		}
		result = other != NULL;
		if (other != NULL) {
			dom_node_unref(other);
		}
		return result;
	case sel_scope:
		return node == scope || (scope != NULL && !is_element(scope));
	default:
		return false;
	}
}


/** Do an element and those around it match? */
static bool match_compound(struct dom_node *node, const compound_t *c,
		char start, struct dom_node *scope)
{
	struct dom_node *other = NULL, *next;
	bool result = false;

	for (const simple_t *s = c->simples; s != NULL; s = s->next) {
		if (!match_simple(node, s, scope)) {
			return false;
		}
	}
	if (c->left == NULL) {
		if (start != '>') {
			return true;
		}
		(void) dom_node_get_parent_node(node, &other);
		if (other != NULL) {
			dom_node_unref(other);
		}
		return other == scope;
	}

	switch (c->relation) {
	case '+':
	case '~':
		other = move(dom_node_ref(node), false);
		while (other != NULL) {
			result = match_compound(other, c->left, start, scope);
			if (result || c->relation == '+') {
				break;
			}
			other = move(other, false);
		}
		break;
	default:
		(void) dom_node_get_parent_node(node, &other);
		while (other != NULL && is_element(other)) {
			result = match_compound(other, c->left, start, scope);
			if (result || c->relation == '>') {
				break;
			}
			next = NULL;
			(void) dom_node_get_parent_node(other, &next);
			dom_node_unref(other);
			other = next;
		}
		break;
	}
	if (other != NULL) {
		dom_node_unref(other);
	}

	return result;
}


static bool match_selector(struct dom_node *node, const selector_t *s,
		struct dom_node *scope)
{
	return match_compound(node, s->last, s->start, scope);
}


/** Get a parsed selector, it throws if there is an error. */
static const selector_t *get_selector(JSContext *ctx, const char *text)
{
	struct jsthread *t = JS_GetContextOpaque(ctx);
	const char *p = text;
	selector_t *list;
	JSValue args[2], f, error;
	char *copy;

	for (int i = 0; i < CACHE_SIZE; i++) {
		if (cache[i].text != NULL && strcmp(cache[i].text, text) == 0) {
			return cache[i].list;
		}
	}
	list = parse_list(&p, false);
	copy = strdup(text);
	if (list == NULL || *p != '\0' || copy == NULL) {
		free_list(list);
		free(copy);
		args[0] = JS_NewString(ctx, text);
		args[1] = JS_NewString(ctx, "SyntaxError");
		f = JS_GetPropertyStr(ctx, t->ns, "error");
		error = JS_Call(ctx, f, JS_UNDEFINED, 2,
				(JSValueConst *) args);
		JS_FreeValue(ctx, f);
		JS_FreeValue(ctx, args[0]);
		JS_FreeValue(ctx, args[1]);
		if (!JS_IsException(error)) {
			JS_Throw(ctx, error);
		}
		return NULL;
	}
	free(cache[cache_next].text);
	free_list(cache[cache_next].list);
	cache[cache_next].text = copy;
	cache[cache_next].list = list;
	cache_next = (cache_next + 1) % CACHE_SIZE;

	return list;
}


/** Find elements in a node, true if no more is needed. */
static bool search(JSContext *ctx, struct dom_node *node,
		const selector_t *list, struct dom_node *scope, bool all,
		JSValue *result, uint32_t *count)
{
	struct dom_node *child = NULL, *next;
	bool done = false;

	(void) dom_node_get_first_child(node, &child);
	while (child != NULL) {
		if (is_element(child)) {
			if (match_list(child, list, scope)) {
				JSValue v = qjs_wrap(ctx, child);

				if (all) {
					JS_SetPropertyUint32(ctx, *result,
							(*count)++, v);
				} else {
					*result = v;
					done = true;
				}
			}
			done = done || search(ctx, child, list, scope, all,
					result, count);
		}
		next = NULL;
		if (!done) {
			(void) dom_node_get_next_sibling(child, &next);
		}
		dom_node_unref(child);
		child = next;
	}

	return done;
}


/* exported function documented in binding.h */
JSValue qjs_query(JSContext *ctx, struct dom_node *node, const char *text,
		bool all)
{
	const selector_t *list = get_selector(ctx, text);
	JSValue result = JS_NULL;
	uint32_t count = 0;

	focused = ((struct jsthread *) JS_GetContextOpaque(ctx))->focus;
	if (list == NULL) {
		return JS_EXCEPTION;
	}
	if (all) {
		result = JS_NewArray(ctx);
	}
	(void) search(ctx, node, list, node, all, &result, &count);

	return result;
}


/* exported function documented in binding.h */
JSValue qjs_matches(JSContext *ctx, struct dom_node *node, const char *text,
		bool closest)
{
	const selector_t *list = get_selector(ctx, text);
	struct dom_node *next, *scope = node;
	JSValue result;

	focused = ((struct jsthread *) JS_GetContextOpaque(ctx))->focus;
	if (list == NULL) {
		return JS_EXCEPTION;
	}
	if (!closest) {
		return JS_NewBool(ctx, match_list(node, list, scope));
	}
	dom_node_ref(node);
	while (node != NULL && is_element(node)) {
		if (match_list(node, list, scope)) {
			result = qjs_wrap(ctx, node);
			dom_node_unref(node);
			return result;
		}
		next = NULL;
		(void) dom_node_get_parent_node(node, &next);
		dom_node_unref(node);
		node = next;
	}
	if (node != NULL) {
		dom_node_unref(node);
	}

	return JS_NULL;
}


/* exported function documented in binding.h */
void qjs_select_fini(void)
{
	for (int i = 0; i < CACHE_SIZE; i++) {
		free(cache[i].text);
		free_list(cache[i].list);
		cache[i].text = NULL;
		cache[i].list = NULL;
	}
}
