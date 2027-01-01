/*
 * This file is part of LibCSS
 * Licensed under the MIT License,
 *		  http://www.opensource.org/licenses/mit-license.php
 * Copyright 2026 Manuele Conti
 */

/** \file Custom properties and var()
 *
 * Values are kept as text. A declaration with var() is parsed when it is
 * known what the variables are, see CSS Custom Properties for Cascading
 * Variables Module Level 1.
 */

#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "bytecode/bytecode.h"
#include "select/variables.h"
#include "utils/utils.h"

/** Replaced text cannot be longer, it could grow without limits */
#define TEXT_MAX 32768

/** Depth of var() in fallbacks and other variables */
#define DEPTH_MAX 32

/** The cache is forgotten when it has so many styles */
#define CACHE_MAX 1024
#define CACHE_BINS 256

typedef struct css_variable {
	lwc_string *name;
	/** NULL if the value is not valid */
	lwc_string *value;
} css_variable;

struct css_variables {
	uint32_t refcount;
	css_variables *parent;
	uint32_t count;
	css_variable items[];
};

typedef struct declared {
	css_variable var;
	uint32_t specificity;
	bool important;
	enum { WAITING, COMPUTING, COMPUTED } state;
} declared;

struct css_variable_list {
	uint32_t count;
	uint32_t allocated;
	declared *items;
};

typedef struct cached {
	struct cached *next;
	/** Sheet that owns the style, NULL if the text was not valid */
	css_stylesheet *sheet;
	/** Sheet with the declaration, addresses are relative to it */
	const css_stylesheet *origin;
	lwc_string *text;
} cached;

struct css_variable_cache {
	uint32_t count;
	cached *bins[CACHE_BINS];
};

/** Text which grows */
typedef struct text {
	char *data;
	size_t len;
	size_t allocated;
	css_error error;
} text;

/** Where variables are looked for */
typedef struct scope {
	/** Declared ones, they are computed on demand, or NULL */
	css_variable_list *list;
	const css_variables *variables;
} scope;

/** Allocation failures and too long texts are remembered */
static void text_append(text *t, const char *data, size_t len)
{
	if (t->error != CSS_OK)
		return;

	if (len > TEXT_MAX || t->len + len > TEXT_MAX) {
		t->error = CSS_INVALID;
		return;
	}

	if (t->len + len > t->allocated) {
		size_t size = (t->len + len) * 2 + 64;
		char *more = realloc(t->data, size);

		if (more == NULL) {
			t->error = CSS_NOMEM;
			return;
		}
		t->data = more;
		t->allocated = size;
	}

	if (len > 0)
		memcpy(t->data + t->len, data, len);
	t->len += len;
}

static bool is_name(char c)
{
	return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
			(c >= '0' && c <= '9') || c == '-' || c == '_' ||
			(unsigned char) c >= 0x80;
}

static bool is_space(char c)
{
	return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f';
}

/** Skip a string in quotes, i is at the first quote */
static size_t skip_string(const char *s, size_t len, size_t i)
{
	char quote = s[i++];

	while (i < len && s[i] != quote)
		i += s[i] == '\\' ? 2 : 1;

	return i < len ? i + 1 : len;
}

static css_error substitute(scope *sc, const char *s, size_t len, text *out,
		int depth);

/** Compute a declared variable, its value is NULL if it is not valid */
static css_error compute(scope *sc, declared *d, int depth)
{
	text t = { 0 };
	lwc_string *value = NULL;
	css_error error;

	if (d->state == COMPUTED)
		return CSS_OK;

	if (d->state == COMPUTING)
		return CSS_INVALID; /* It depends on itself */

	d->state = COMPUTING;

	error = d->var.value == NULL ? CSS_INVALID :
			substitute(sc, lwc_string_data(d->var.value),
			lwc_string_length(d->var.value), &t, depth);
	if (error == CSS_OK) {
		error = css_error_from_lwc_error(lwc_intern_string(
				t.data != NULL ? t.data : "", t.len, &value));
	}
	free(t.data);

	if (error == CSS_NOMEM)
		return error;

	lwc_string_unref(d->var.value);
	d->var.value = value;
	d->state = COMPUTED;

	return CSS_OK;
}

/** Find value of a variable, NULL if there is none or it is not valid */
static css_error lookup(scope *sc, lwc_string *name, int depth,
		lwc_string **value)
{
	const css_variables *v;
	css_error error;
	uint32_t i;

	*value = NULL;

	if (sc->list != NULL) {
		for (i = 0; i < sc->list->count; i++) {
			declared *d = &sc->list->items[i];

			if (d->var.name != name)
				continue;

			error = compute(sc, d, depth + 1);
			if (error == CSS_OK)
				*value = d->var.value;
			return error == CSS_NOMEM ? error : CSS_OK;
		}
	}

	for (v = sc->variables; v != NULL; v = v->parent) {
		for (i = 0; i < v->count; i++) {
			if (v->items[i].name == name) {
				*value = v->items[i].value;
				return CSS_OK;
			}
		}
	}

	return CSS_OK;
}

/** Replace every var() in a text */
static css_error substitute(scope *sc, const char *s, size_t len, text *out,
		int depth)
{
	size_t start = 0;
	size_t i = 0;

	if (depth > DEPTH_MAX)
		return CSS_INVALID;

	while (i < len) {
		size_t name, name_end, end, comma;
		lwc_string *n, *value;
		css_error error;
		int nested = 0;

		if (s[i] == '"' || s[i] == '\'') {
			i = skip_string(s, len, i);
			continue;
		}
		if (i + 4 > len || strncasecmp(s + i, "var(", 4) != 0 ||
				(i > 0 && is_name(s[i - 1]))) {
			i++;
			continue;
		}

		text_append(out, s + start, i - start);

		/* Name, then the end or a comma and a fallback */
		name = i + 4;
		while (name < len && is_space(s[name]))
			name++;
		name_end = name;
		while (name_end < len && is_name(s[name_end]))
			name_end++;

		comma = name_end;
		while (comma < len && is_space(s[comma]))
			comma++;

		for (end = comma; end < len; end++) {
			if (s[end] == '"' || s[end] == '\'') {
				end = skip_string(s, len, end) - 1;
			} else if (s[end] == '(') {
				nested++;
			} else if (s[end] == ')' && nested-- == 0) {
				break;
			}
		}
		if (end >= len || name_end - name < 3 ||
				(comma != end && s[comma] != ','))
			return CSS_INVALID;

		if (lwc_intern_string(s + name, name_end - name, &n) !=
				lwc_error_ok)
			return CSS_NOMEM;

		error = lookup(sc, n, depth, &value);
		lwc_string_unref(n);
		if (error != CSS_OK)
			return error;

		if (value != NULL) {
			text_append(out, lwc_string_data(value),
					lwc_string_length(value));
		} else if (comma != end) {
			error = substitute(sc, s + comma + 1, end - comma - 1,
					out, depth + 1);
			if (error != CSS_OK)
				return error;
		} else {
			return CSS_INVALID;
		}

		i = start = end + 1;
	}

	text_append(out, s + start, len - start);

	return out->error;
}

/* Internal function, documented in variables.h */
css_variables *css__variables_ref(css_variables *variables)
{
	if (variables != NULL)
		variables->refcount++;

	return variables;
}

/* Internal function, documented in variables.h */
void css__variables_unref(css_variables *variables)
{
	while (variables != NULL && --variables->refcount == 0) {
		css_variables *parent = variables->parent;

		for (uint32_t i = 0; i < variables->count; i++) {
			lwc_string_unref(variables->items[i].name);
			lwc_string_unref(variables->items[i].value);
		}
		free(variables);
		variables = parent;
	}
}

/* Internal function, documented in variables.h */
css_error css__variables_declare(css_variable_list **list,
		const css_style *style, uint32_t specificity)
{
	if (*list == NULL) {
		*list = calloc(1, sizeof(**list));
		if (*list == NULL)
			return CSS_NOMEM;
	}

	for (uint32_t i = 0; i + 2 < style->used; i += 3) {
		bool important = isImportant(style->bytecode[i]);
		css_variable_list *l = *list;
		lwc_string *name, *value;
		declared *d = NULL;
		uint32_t j;

		css__stylesheet_string_get(style->sheet,
				style->bytecode[i + 1], &name);
		css__stylesheet_string_get(style->sheet,
				style->bytecode[i + 2], &value);

		for (j = 0; j < l->count && d == NULL; j++) {
			if (l->items[j].var.name == name)
				d = &l->items[j];
		}

		if (d != NULL) {
			if (d->important && !important)
				continue;
			if (d->important == important &&
					d->specificity > specificity)
				continue;
			lwc_string_unref(d->var.value);
		} else {
			if (l->count == l->allocated) {
				uint32_t n = l->allocated * 2 + 16;
				declared *more = realloc(l->items,
						n * sizeof(*more));

				if (more == NULL)
					return CSS_NOMEM;
				l->items = more;
				l->allocated = n;
			}
			d = &l->items[l->count++];
			d->var.name = lwc_string_ref(name);
		}
		d->var.value = lwc_string_ref(value);
		d->specificity = specificity;
		d->important = important;
		d->state = WAITING;
	}

	return CSS_OK;
}

/** Is the value a keyword? */
static bool is_keyword(lwc_string *value, const char *keyword)
{
	return value != NULL && lwc_string_length(value) == strlen(keyword) &&
			strncasecmp(lwc_string_data(value), keyword,
			strlen(keyword)) == 0;
}

/* Internal function, documented in variables.h */
css_error css__variables_compute(css_variable_list *list,
		css_variables *parent, css_variables **result)
{
	scope sc = { list, parent };
	css_variables *v;
	uint32_t i;

	*result = NULL;

	if (list == NULL) {
		*result = css__variables_ref(parent);
		return CSS_OK;
	}

	/* Keywords for every property */
	for (i = 0; i < list->count; i++) {
		css_variable *var = &list->items[i].var;

		if (is_keyword(var->value, "initial")) {
			lwc_string_unref(var->value);
			var->value = NULL;
		} else if (is_keyword(var->value, "inherit") ||
				is_keyword(var->value, "unset") ||
				is_keyword(var->value, "revert")) {
			lwc_string_unref(var->name);
			lwc_string_unref(var->value);
			list->items[i--] = list->items[--list->count];
		}
	}

	v = malloc(sizeof(*v) + list->count * sizeof(v->items[0]));
	if (v == NULL) {
		css__variable_list_destroy(list);
		return CSS_NOMEM;
	}

	for (i = 0; i < list->count; i++) {
		if (compute(&sc, &list->items[i], 0) != CSS_OK) {
			free(v);
			css__variable_list_destroy(list);
			return CSS_NOMEM;
		}
	}

	v->refcount = 1;
	v->parent = css__variables_ref(parent);
	v->count = list->count;
	for (i = 0; i < list->count; i++)
		v->items[i] = list->items[i].var;

	/* References went to the result */
	list->count = 0;
	css__variable_list_destroy(list);

	*result = v;
	return CSS_OK;
}

/* Internal function, documented in variables.h */
void css__variable_list_destroy(css_variable_list *list)
{
	if (list == NULL)
		return;

	for (uint32_t i = 0; i < list->count; i++) {
		lwc_string_unref(list->items[i].var.name);
		lwc_string_unref(list->items[i].var.value);
	}
	free(list->items);
	free(list);
}

static void cache_clear(css_variable_cache *cache)
{
	for (int i = 0; i < CACHE_BINS; i++) {
		while (cache->bins[i] != NULL) {
			cached *c = cache->bins[i];

			cache->bins[i] = c->next;
			if (c->sheet != NULL)
				css_stylesheet_destroy(c->sheet);
			lwc_string_unref(c->text);
			free(c);
		}
	}
	cache->count = 0;
}

/* Internal function, documented in variables.h */
void css__variable_cache_destroy(css_variable_cache *cache)
{
	if (cache != NULL) {
		cache_clear(cache);
		free(cache);
	}
}

/** Get the only style of a sheet with a declaration, NULL if it had none */
static const css_style *sheet_style(const css_stylesheet *sheet)
{
	if (sheet == NULL || sheet->rule_list == NULL ||
			sheet->rule_list->type != CSS_RULE_SELECTOR)
		return NULL;

	return ((const css_rule_selector *) sheet->rule_list)->style;
}

/** Parse a declaration in the same way as if it was in the sheet */
static css_error parse_declaration(const css_stylesheet *origin,
		const char *data, size_t len, css_stylesheet **result)
{
	css_stylesheet_params params = {
		.params_version = CSS_STYLESHEET_PARAMS_VERSION_1,
		.level = origin->level,
		.charset = "UTF-8",
		.url = origin->url,
		.title = NULL,
		.allow_quirks = origin->quirks_allowed,
		.inline_style = true,
		.resolve = origin->resolve,
		.resolve_pw = origin->resolve_pw,
		.color = origin->color,
		.color_pw = origin->color_pw,
		.font = origin->font,
		.font_pw = origin->font_pw,
	};
	css_stylesheet *sheet;
	css_error error;

	*result = NULL;

	error = css_stylesheet_create(&params, &sheet);
	if (error != CSS_OK)
		return error;

	error = css_stylesheet_append_data(sheet, (const uint8_t *) data, len);
	if (error == CSS_OK || error == CSS_NEEDDATA)
		error = css_stylesheet_data_done(sheet);

	if (error == CSS_NOMEM) {
		css_stylesheet_destroy(sheet);
		return error;
	}
	if (sheet_style(sheet) == NULL) {
		css_stylesheet_destroy(sheet);
		return CSS_OK;
	}

	*result = sheet;
	return CSS_OK;
}

/* Internal function, documented in variables.h */
css_error css__variables_style(css_variable_cache **cache,
		const css_stylesheet *sheet, lwc_string *property,
		lwc_string *value, bool important,
		const css_variables *variables, const css_style **style)
{
	const css_stylesheet *origin = sheet->inline_style ? NULL : sheet;
	scope sc = { NULL, variables };
	text t = { 0 };
	lwc_string *key;
	css_error error;
	cached *c, **bin;

	*style = NULL;

	if (*cache == NULL) {
		*cache = calloc(1, sizeof(**cache));
		if (*cache == NULL)
			return CSS_NOMEM;
	}

	text_append(&t, lwc_string_data(property),
			lwc_string_length(property));
	text_append(&t, ":", 1);
	error = substitute(&sc, lwc_string_data(value),
			lwc_string_length(value), &t, 0);
	if (error == CSS_INVALID) {
		/* The declaration is still there, but it has no value */
		t.error = CSS_OK;
		t.len = lwc_string_length(property) + 1;
		text_append(&t, "unset", 5);
		error = t.error;
	}
	if (error == CSS_OK && important)
		text_append(&t, " !important", 11);
	if (error == CSS_OK)
		error = t.error;
	if (error == CSS_OK) {
		error = css_error_from_lwc_error(lwc_intern_string(t.data,
				t.len, &key));
	}
	if (error != CSS_OK) {
		free(t.data);
		return error;
	}

	bin = &(*cache)->bins[lwc_string_hash_value(key) % CACHE_BINS];
	for (c = *bin; c != NULL; c = c->next) {
		if (c->text == key && c->origin == origin)
			break;
	}

	if (c == NULL) {
		if ((*cache)->count >= CACHE_MAX)
			cache_clear(*cache);

		c = calloc(1, sizeof(*c));
		if (c == NULL)
			error = CSS_NOMEM;
		else
			error = parse_declaration(sheet, t.data, t.len,
					&c->sheet);
		if (error != CSS_OK) {
			free(c);
			lwc_string_unref(key);
			free(t.data);
			return error;
		}
		c->origin = origin;
		c->text = lwc_string_ref(key);
		c->next = *bin;
		*bin = c;
		(*cache)->count++;
	}

	*style = sheet_style(c->sheet);

	lwc_string_unref(key);
	free(t.data);
	return CSS_OK;
}

/* Internal function, documented in variables.h */
lwc_string *css__variables_get(const css_variables *v, const char *name,
		size_t size)
{
	for (; v != NULL; v = v->parent) {
		for (uint32_t i = 0; i < v->count; i++) {
			if (lwc_string_length(v->items[i].name) == size &&
					memcmp(lwc_string_data(v->items[i].name),
					name, size) == 0)
				return v->items[i].value;
		}
	}

	return NULL;
}
