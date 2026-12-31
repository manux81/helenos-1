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
 * @file Pictures in the format SVG
 *
 * The whole text is read to a tree. It is drawn when the size is known, so
 * lines are sharp at every size. Coordinates are changed to pixels here, the
 * graphics library gets only the result.
 *
 * Scripts, animations, filters, masks and patterns are ignored.
 */

#include <ctype.h>
#include <macros.h>
#include <math.h>
#include <mem.h>
#include <stdlib.h>
#include <str.h>
#include <string.h>
#include <vgfx/bitmap.h>
#include <vgfx/context.h>
#include <vgfx/font.h>
#include <vgfx/matrix.h>
#include <vgfx/path.h>
#include "server.h"
#include "svg.h"
#include "svg_colors.h"

enum {
	/** Elements inside each other, also through links */
	max_depth = 48,
	max_nodes = 200000,
	max_rules = 1024,
	max_runs = 128,
	/** Greatest side of the picture in the memory */
	max_side = 4096
};

typedef struct {
	const char *name;
	const char *value;
} attr_t;

/** Element, or a text if the name is empty */
typedef struct node {
	const char *name;
	attr_t *attrs;
	int nattrs;
	/** Value of a text */
	const char *text;
	struct node *parent;
	struct node *first;
	struct node *last;
	struct node *next;
} node_t;

typedef struct {
	/** Selector of one element without spaces */
	const char *selector;
	const char *body;
} rule_t;

struct svg {
	char *text;
	node_t *root;
	rule_t *rules;
	int nrules;
	int nnodes;
};

typedef struct {
	double a, b, c, d, e, f;
} matrix_t;

typedef enum {
	paint_none,
	paint_color,
	paint_link
} paint_kind_t;

typedef struct {
	paint_kind_t kind;
	/** It is the color of the text */
	bool current;
	uint32_t color;
	/** Identifier without quotes, ends with a bracket */
	const char *link;
} paint_t;

typedef struct {
	paint_t fill;
	paint_t stroke;
	double fill_opacity;
	double stroke_opacity;
	/** Of the element and all around it */
	double opacity;
	double width;
	bool fixed_width;
	vgfx_cap_t cap;
	vgfx_join_t join;
	double miter;
	double dash[vgfx_dash_max];
	int ndash;
	double dash_start;
	bool even_odd;
	bool clip_even_odd;
	bool hidden;
	bool none;
	uint32_t color;
	double font_size;
	bool bold;
	bool italic;
	bool mono;
	/** s, m or e */
	char anchor;
	/** Part of the size of the font */
	double baseline;
	/** These are not inherited */
	const char *clip;
	uint32_t stop_color;
	double stop_opacity;
} style_t;

/** Drawing */
typedef struct {
	svg_t *svg;
	vgfx_context_t *context;
	/** Size of the area for percents */
	double w, h;
	int depth;
} draw_t;

/** Path in pixels and its bounds before the transformation */
typedef struct {
	vgfx_path_t *path;
	matrix_t m;
	double x0, y0, x1, y1;
} shape_t;

/*
 * Reading of the text
 */

static bool same(const char *a, const char *b)
{
	return str_casecmp(a, b) == 0;
}

static void decode(char *text)
{
	static const struct {
		const char *name;
		char c;
	} names[] = {
		{ "amp;", '&' }, { "lt;", '<' }, { "gt;", '>' },
		{ "quot;", '"' }, { "apos;", '\'' }, { "nbsp;", ' ' }
	};
	char *out = text;

	while (*text != '\0') {
		bool found = false;

		if (*text != '&') {
			*out++ = *text++;
			continue;
		}
		if (text[1] == '#') {
			bool hex = text[2] == 'x' || text[2] == 'X';
			char *end;
			unsigned long c = strtoul(text + (hex ? 3 : 2), &end,
			    hex ? 16 : 10);
			size_t offs = 0;

			/* The letter is never longer than its code */
			if (*end == ';' && c >= ' ' &&
			    chr_encode(c, out, &offs, end + 1 - out) == EOK) {
				out += offs;
				text = end + 1;
				continue;
			}
		}
		for (size_t i = 0; i < ARRAY_SIZE(names) && !found; i++) {
			size_t n = str_size(names[i].name);

			if (str_lcmp(text + 1, names[i].name, n) == 0) {
				*out++ = names[i].c;
				text += n + 1;
				found = true;
			}
		}
		if (!found)
			*out++ = *text++;
	}
	*out = '\0';
}

static node_t *add_node(svg_t *svg, node_t *parent, const char *name)
{
	node_t *n;

	if (svg->nnodes >= max_nodes)
		return NULL;
	n = calloc(1, sizeof(node_t));
	if (n == NULL)
		return NULL;
	svg->nnodes++;
	n->name = name;
	n->parent = parent;
	if (parent != NULL) {
		if (parent->last != NULL)
			parent->last->next = n;
		else
			parent->first = n;
		parent->last = n;
	}
	return n;
}

static void free_nodes(node_t *n)
{
	/* Pictures can be deep, do not use the stack */
	while (n != NULL) {
		node_t *next = n->first;

		if (next != NULL) {
			n->first = NULL;
			n = next;
			continue;
		}
		next = n->next != NULL ? n->next : n->parent;
		free(n->attrs);
		free(n);
		n = next;
	}
}

static bool is_name(char c)
{
	return c != '\0' && !isspace(c) && c != '=' && c != '>' && c != '/' &&
	    c != '<';
}

/** Read attributes, returns the position of the end of the tag. */
static char *read_attrs(node_t *n, char *p)
{
	int capacity = 0;

	while (true) {
		char *name, *name_end, *value, *next;
		char quote;

		while (isspace(*p))
			p++;
		if (!is_name(*p))
			return p;
		name = p;
		while (is_name(*p))
			p++;
		name_end = p;
		while (isspace(*p))
			p++;
		value = name_end;
		next = p;
		if (*p == '=') {
			p++;
			while (isspace(*p))
				p++;
			quote = *p;
			if (quote == '"' || quote == '\'') {
				value = ++p;
				while (*p != '\0' && *p != quote)
					p++;
			} else {
				value = p;
				while (*p != '\0' && *p != '>' && !isspace(*p))
					p++;
				if (*p == '>')
					return p;
			}
			if (*p == '\0')
				return p;
			*p = '\0';
			next = p + 1;
		} else if (*name_end == '>' || *name_end == '/' ||
		    *name_end == '\0') {
			return p;
		}
		*name_end = '\0';
		p = next;
		if (n->nattrs == capacity) {
			attr_t *attrs;

			capacity = capacity * 2 + 4;
			attrs = realloc(n->attrs, capacity * sizeof(attr_t));
			if (attrs == NULL)
				return p;
			n->attrs = attrs;
		}
		if (value == name_end)
			value = name_end;
		else
			decode(value);
		n->attrs[n->nattrs].name = name;
		n->attrs[n->nattrs++].value = value;
	}
}

/** Read rules of a style sheet. */
static void read_rules(svg_t *svg, char *css)
{
	char *p = css;

	/* Remove comments */
	while ((p = strstr(p, "/*")) != NULL) {
		char *end = strstr(p + 2, "*/");

		if (end == NULL)
			end = p + strlen(p) - 2;
		memset(p, ' ', end + 2 - p);
	}
	p = css;
	while (*p != '\0') {
		char *start = p;
		char *body, *end;

		body = strchr(p, '{');
		if (body == NULL)
			return;
		end = strchr(body, '}');
		if (end == NULL)
			return;
		p = end + 1;
		*body++ = '\0';
		*end = '\0';
		if (strchr(start, '@') != NULL)
			continue;
		while (start != NULL) {
			char *next = strchr(start, ',');
			char *last;

			if (next != NULL)
				*next++ = '\0';
			last = start + strlen(start);
			while (last > start && isspace(last[-1]))
				*--last = '\0';
			while (last > start && !isspace(last[-1]) &&
			    last[-1] != '>')
				last--;
			if (*last != '\0' && svg->nrules < max_rules) {
				svg->rules[svg->nrules].selector = last;
				svg->rules[svg->nrules++].body = body;
			}
			start = next;
		}
	}
}

errno_t svg_open(const char *data, size_t size, svg_t **rsvg)
{
	svg_t *svg = calloc(1, sizeof(svg_t));
	node_t *at = NULL;
	char *p;

	if (svg == NULL)
		return ENOMEM;
	svg->text = malloc(size + 1);
	svg->rules = calloc(max_rules, sizeof(rule_t));
	if (svg->text == NULL || svg->rules == NULL) {
		svg_close(svg);
		return ENOMEM;
	}
	memcpy(svg->text, data, size);
	svg->text[size] = '\0';

	p = svg->text;
	while (*p != '\0') {
		char *name, *start;
		node_t *n;
		bool ends;

		start = p;
		while (*p != '<' && *p != '\0')
			p++;
		if (p > start && at != NULL) {
			char *text = start;

			n = add_node(svg, at, "");
			if (n == NULL)
				break;
			n->text = text;
		}
		if (*p == '\0')
			break;
		*p++ = '\0';
		if (at != NULL && at->last != NULL && at->last->text == start)
			decode(start);
		if (strncmp(p, "!--", 3) == 0) {
			p = strstr(p, "-->");
			if (p == NULL)
				break;
			p += 3;
			continue;
		}
		if (strncmp(p, "![CDATA[", 8) == 0) {
			start = p + 8;
			p = strstr(p, "]]>");
			if (p == NULL)
				break;
			*p = '\0';
			p += 3;
			n = at != NULL ? add_node(svg, at, "") : NULL;
			if (n != NULL)
				n->text = start;
			continue;
		}
		if (*p == '!' || *p == '?') {
			int depth = 0;

			while (*p != '\0' && (*p != '>' || depth > 0)) {
				depth += (*p == '[') - (*p == ']');
				p++;
			}
			p += *p != '\0';
			continue;
		}
		ends = *p == '/';
		p += ends;
		name = p;
		while (is_name(*p))
			p++;
		if (ends) {
			while (*p != '>' && *p != '\0')
				*p++ = '\0';
			if (*p == '>')
				*p++ = '\0';
			/* Close also those which are not closed inside */
			for (n = at; n != NULL && !same(n->name, name);)
				n = n->parent;
			if (n != NULL)
				at = n->parent;
			if (at == NULL && svg->root != NULL)
				break;
			continue;
		}
		if (*p == '\0')
			break;
		start = p;
		{
			char c = *p;

			/* The first letter after the name is needed */
			n = add_node(svg, at, name);
			if (n == NULL)
				break;
			if (at == NULL)
				svg->root = n;
			if (c != '>' && c != '/') {
				p = read_attrs(n, p + 1);
				c = *p;
			}
			*start = '\0';
			ends = false;
			while (c != '>' && c != '\0') {
				ends = c == '/';
				c = *++p;
			}
			if (*p != '\0' || c == '>')
				p++;
			/* Remove the prefix of the name */
			if (strchr(name, ':') != NULL)
				n->name = strchr(name, ':') + 1;
		}
		if (!ends)
			at = n;
		else if (at == NULL)
			break;
	}

	if (svg->root == NULL || !same(svg->root->name, "svg")) {
		svg_close(svg);
		return EINVAL;
	}
	for (node_t *n = svg->root; n != NULL;) {
		if (same(n->name, "style")) {
			for (node_t *t = n->first; t != NULL; t = t->next) {
				if (t->text != NULL)
					read_rules(svg, (char *) t->text);
			}
		}
		if (n->first != NULL) {
			n = n->first;
			continue;
		}
		while (n != NULL && n->next == NULL)
			n = n->parent;
		if (n != NULL)
			n = n->next;
	}
	*rsvg = svg;
	return EOK;
}

void svg_close(svg_t *svg)
{
	if (svg == NULL)
		return;
	free_nodes(svg->root);
	free(svg->rules);
	free(svg->text);
	free(svg);
}

static const char *get(const node_t *n, const char *name)
{
	for (int i = 0; i < n->nattrs; i++) {
		if (same(n->attrs[i].name, name))
			return n->attrs[i].value;
	}
	return NULL;
}

/** Read a number. Paths can have them without anything between. */
static bool number(const char **text, double *value)
{
	const char *p = *text;
	double v = 0;
	double scale = 1;
	bool minus, any = false;

	while (isspace(*p) || *p == ',')
		p++;
	minus = *p == '-';
	if (*p == '-' || *p == '+')
		p++;
	for (; isdigit(*p); p++, any = true)
		v = v * 10 + (*p - '0');
	if (*p == '.') {
		for (p++; isdigit(*p); p++, any = true) {
			scale /= 10;
			v += (*p - '0') * scale;
		}
	}
	if (!any)
		return false;
	if ((*p == 'e' || *p == 'E') && (isdigit(p[1]) ||
	    ((p[1] == '-' || p[1] == '+') && isdigit(p[2])))) {
		bool down = p[1] == '-';
		int e = 0;

		p += isdigit(p[1]) ? 1 : 2;
		for (; isdigit(*p); p++)
			e = min(e * 10 + (*p - '0'), 60);
		while (e-- > 0)
			v = down ? v / 10 : v * 10;
	}
	*value = minus ? -v : v;
	*text = p;
	return true;
}

/** Read a length, percents are of the given one. */
static bool length(const char *text, double whole, double em, double *value)
{
	static const struct {
		const char *name;
		double size;
	} units[] = {
		{ "pt", 96.0 / 72 }, { "pc", 16 }, { "mm", 96 / 25.4 },
		{ "cm", 96 / 2.54 }, { "in", 96 }, { "rem", 16 }
	};

	if (text == NULL || !number(&text, value))
		return false;
	if (*text == '%') {
		if (whole <= 0)
			return false;
		*value *= whole / 100;
	} else if (strncmp(text, "em", 2) == 0) {
		*value *= em;
	} else if (strncmp(text, "ex", 2) == 0) {
		*value *= em / 2;
	}
	for (size_t i = 0; i < ARRAY_SIZE(units); i++) {
		if (strncmp(text, units[i].name, strlen(units[i].name)) == 0)
			*value *= units[i].size;
	}
	return true;
}

static double get_length(const node_t *n, const char *name, double whole,
    double em, double other)
{
	double value;

	return length(get(n, name), whole, em, &value) ? value : other;
}

/*
 * Colors and styles
 */

static uint32_t from_hsl(double h, double s, double l)
{
	uint32_t color = 0xff;

	h = fmod(h, 360);
	if (h < 0)
		h += 360;
	for (int i = 0; i < 3; i++) {
		/* Distance of components on the circle */
		double k = fmod((i == 0 ? 0 : i == 1 ? 8 : 4) + h / 30, 12);
		double a = s * min(l, 1 - l);
		double v = min(k - 3, 9 - k);

		v = max(min(v, 1), -1);
		color = color << 8 | (uint32_t) ((l - a * v) * 255 + 0.5);
	}
	return color;
}

static bool read_color(const char *text, uint32_t *color)
{
	while (isspace(*text))
		text++;
	if (*text == '#') {
		uint32_t v = 0;
		int n = 0;

		for (text++; isxdigit(*text) && n < 8; text++, n++)
			v = v << 4 | (isdigit(*text) ? *text - '0' :
			    (*text | 32) - 'a' + 10);
		if (n == 3 || n == 4) {
			uint32_t a = n == 4 ? v & 15 : 15;

			if (n == 4)
				v >>= 4;
			*color = a * 17 << 24 | (v >> 8 & 15) * 17 << 16 |
			    (v >> 4 & 15) * 17 << 8 | (v & 15) * 17;
		} else if (n == 6) {
			*color = 0xff000000 | v;
		} else if (n == 8) {
			*color = v << 24 | v >> 8;
		} else {
			return false;
		}
		return true;
	}
	if (str_lcasecmp(text, "rgb", 3) == 0 ||
	    str_lcasecmp(text, "hsl", 3) == 0) {
		bool hsl = (*text | 32) == 'h';
		double v[4] = { 0, 0, 0, 1 };

		text = strchr(text, '(');
		if (text == NULL)
			return false;
		text++;
		for (int i = 0; i < 4; i++) {
			while (*text == '/' || isspace(*text) || *text == ',')
				text++;
			if (!number(&text, &v[i])) {
				if (i < 3)
					return false;
				break;
			}
			if (strncmp(text, "deg", 3) == 0)
				text += 3;
			if (*text == '%') {
				text++;
				v[i] = v[i] / 100 * (hsl || i == 3 ? 1 : 255);
			}
			if (i > 0 || !hsl)
				v[i] = max(min(v[i], hsl || i == 3 ? 1 : 255),
				    0);
		}
		if (hsl) {
			*color = from_hsl(v[0], v[1], v[2]);
		} else {
			*color = 0xff000000 | (uint32_t) (v[0] + 0.5) << 16 |
			    (uint32_t) (v[1] + 0.5) << 8 |
			    (uint32_t) (v[2] + 0.5);
		}
		*color = (*color & 0xffffff) |
		    (uint32_t) (v[3] * 255 + 0.5) << 24;
		return true;
	}
	for (size_t i = 0; i < ARRAY_SIZE(color_names); i++) {
		size_t n = strlen(color_names[i].name);

		if (str_lcasecmp(text, color_names[i].name, n) == 0 &&
		    !isalpha(text[n])) {
			*color = color_names[i].color;
			return true;
		}
	}
	return false;
}

/** Get an identifier from url(#name). */
static const char *read_link(const char *text)
{
	text = strchr(text, '#');
	return text != NULL ? text + 1 : NULL;
}

static void read_paint(const char *text, paint_t *paint)
{
	uint32_t color;

	while (isspace(*text))
		text++;
	if (str_lcasecmp(text, "none", 4) == 0) {
		paint->kind = paint_none;
	} else if (str_lcasecmp(text, "url(", 4) == 0) {
		paint->link = read_link(text);
		paint->kind = paint->link != NULL ? paint_link : paint_none;
		/* What is used if there is no such gradient */
		text = strchr(text, ')');
		paint->color = 0;
		if (text != NULL)
			(void) read_color(text + 1, &paint->color);
	} else if (str_lcasecmp(text, "currentcolor", 12) == 0) {
		paint->kind = paint_color;
		paint->current = true;
	} else if (read_color(text, &color)) {
		paint->kind = paint_color;
		paint->current = false;
		paint->color = color;
	}
}

static double read_opacity(const char *text, double old)
{
	double v = old;

	if (!length(text, 1, 1, &v))
		return old;
	return max(min(v, 1), 0);
}

static bool is(const char *value, const char *word)
{
	size_t n = strlen(word);

	while (isspace(*value))
		value++;
	return str_lcasecmp(value, word, n) == 0 && !isalpha(value[n]) &&
	    value[n] != '-';
}

/** Use one property. */
static void apply(style_t *s, const char *name, size_t size, const char *value)
{
	double v;

#define IS(word) (size == sizeof(word) - 1 && \
    str_lcasecmp(name, word, size) == 0)
	if (is(value, "inherit"))
		return;
	if (IS("fill")) {
		read_paint(value, &s->fill);
	} else if (IS("stroke")) {
		read_paint(value, &s->stroke);
	} else if (IS("color")) {
		(void) read_color(value, &s->color);
	} else if (IS("fill-opacity")) {
		s->fill_opacity = read_opacity(value, s->fill_opacity);
	} else if (IS("stroke-opacity")) {
		s->stroke_opacity = read_opacity(value, s->stroke_opacity);
	} else if (IS("opacity")) {
		s->opacity *= read_opacity(value, 1);
	} else if (IS("stroke-width")) {
		if (length(value, 100, s->font_size, &v))
			s->width = max(v, 0);
	} else if (IS("vector-effect")) {
		s->fixed_width = is(value, "non-scaling-stroke");
	} else if (IS("stroke-linecap")) {
		s->cap = is(value, "round") ? vgfx_cap_round :
		    is(value, "square") ? vgfx_cap_square : vgfx_cap_butt;
	} else if (IS("stroke-linejoin")) {
		s->join = is(value, "round") ? vgfx_join_round :
		    is(value, "bevel") ? vgfx_join_bevel : vgfx_join_miter;
	} else if (IS("stroke-miterlimit")) {
		if (number(&value, &v))
			s->miter = max(v, 1);
	} else if (IS("stroke-dasharray")) {
		double all = 0;

		s->ndash = 0;
		while (s->ndash < vgfx_dash_max && number(&value, &v)) {
			while (isalpha(*value) || *value == '%')
				value++;
			s->dash[s->ndash++] = max(v, 0);
			all += max(v, 0);
		}
		if (all <= 0)
			s->ndash = 0;
		/* An odd number of them is used twice */
		if (s->ndash % 2 == 1 && s->ndash * 2 <= vgfx_dash_max) {
			memcpy(s->dash + s->ndash, s->dash, s->ndash *
			    sizeof(double));
			s->ndash *= 2;
		}
	} else if (IS("stroke-dashoffset")) {
		if (length(value, 100, s->font_size, &v))
			s->dash_start = v;
	} else if (IS("fill-rule")) {
		s->even_odd = is(value, "evenodd");
	} else if (IS("clip-rule")) {
		s->clip_even_odd = is(value, "evenodd");
	} else if (IS("clip-path")) {
		s->clip = is(value, "none") ? NULL : read_link(value);
	} else if (IS("display")) {
		s->none = is(value, "none");
	} else if (IS("visibility")) {
		s->hidden = is(value, "hidden") || is(value, "collapse");
	} else if (IS("font-size")) {
		if (length(value, s->font_size, s->font_size, &v))
			s->font_size = max(min(v, 2000), 0);
	} else if (IS("font-weight")) {
		if (number(&value, &v))
			s->bold = v >= 600;
		else
			s->bold = is(value, "bold") || is(value, "bolder");
	} else if (IS("font-style")) {
		s->italic = is(value, "italic") || is(value, "oblique");
	} else if (IS("font-family")) {
		s->mono = strstr(value, "mono") != NULL ||
		    strstr(value, "Courier") != NULL;
	} else if (IS("text-anchor")) {
		s->anchor = is(value, "middle") ? 'm' : is(value, "end") ?
		    'e' : 's';
	} else if (IS("dominant-baseline") || IS("alignment-baseline")) {
		s->baseline = is(value, "middle") || is(value, "central") ?
		    0.35 : is(value, "hanging") ||
		    is(value, "text-before-edge") ? 0.75 : 0;
	} else if (IS("stop-color")) {
		if (is(value, "currentcolor"))
			s->stop_color = s->color;
		else
			(void) read_color(value, &s->stop_color);
	} else if (IS("stop-opacity")) {
		s->stop_opacity = read_opacity(value, 1);
	}
#undef IS
}

/** Use properties divided by semicolons. */
static void apply_body(style_t *s, const char *body)
{
	while (*body != '\0') {
		const char *name, *value;
		size_t size;

		while (isspace(*body) || *body == ';')
			body++;
		name = body;
		while (*body != '\0' && *body != ':' && *body != ';')
			body++;
		if (*body != ':')
			continue;
		size = body - name;
		while (size > 0 && isspace(name[size - 1]))
			size--;
		value = body + 1;
		apply(s, name, size, value);
		while (*body != '\0' && *body != ';')
			body++;
	}
}

static bool has_word(const char *list, const char *word, size_t size)
{
	while (list != NULL && *list != '\0') {
		size_t n = 0;

		while (isspace(*list))
			list++;
		while (list[n] != '\0' && !isspace(list[n]))
			n++;
		if (n == size && strncmp(list, word, n) == 0)
			return true;
		list += n;
	}
	return false;
}

static bool matches(const node_t *n, const char *selector)
{
	while (*selector != '\0') {
		char kind = *selector;
		size_t size = 0;

		if (kind == '.' || kind == '#')
			selector++;
		else if (kind == ':' || kind == '[')
			return false;
		while (selector[size] != '\0' && selector[size] != '.' &&
		    selector[size] != '#' && selector[size] != ':' &&
		    selector[size] != '[')
			size++;
		if (kind == '.') {
			if (!has_word(get(n, "class"), selector, size))
				return false;
		} else if (kind == '#') {
			const char *id = get(n, "id");

			if (id == NULL || strlen(id) != size ||
			    strncmp(id, selector, size) != 0)
				return false;
		} else if (*selector != '*' && (strlen(n->name) != size ||
		    str_lcasecmp(n->name, selector, size) != 0)) {
			return false;
		}
		selector += size;
	}
	return true;
}

/** Get the style of an element from the one around it. */
static style_t get_style(const svg_t *svg, const node_t *n,
    const style_t *around)
{
	style_t s = *around;
	const char *text;

	s.clip = NULL;
	s.none = false;
	s.stop_color = 0xff000000;
	s.stop_opacity = 1;
	s.fixed_width = false;
	for (int i = 0; i < n->nattrs; i++)
		apply(&s, n->attrs[i].name, strlen(n->attrs[i].name),
		    n->attrs[i].value);
	for (int i = 0; i < svg->nrules; i++) {
		if (matches(n, svg->rules[i].selector))
			apply_body(&s, svg->rules[i].body);
	}
	text = get(n, "style");
	if (text != NULL)
		apply_body(&s, text);
	return s;
}

/*
 * Transformations
 */

static const matrix_t identity = { 1, 0, 0, 1, 0, 0 };

/** The second one is used first. */
static matrix_t multiply(const matrix_t *m, const matrix_t *n)
{
	return (matrix_t) {
		m->a * n->a + m->c * n->b, m->b * n->a + m->d * n->b,
		m->a * n->c + m->c * n->d, m->b * n->c + m->d * n->d,
		m->a * n->e + m->c * n->f + m->e,
		m->b * n->e + m->d * n->f + m->f
	};
}

static double size_of(const matrix_t *m)
{
	return sqrt(fabs(m->a * m->d - m->b * m->c));
}

static matrix_t read_transform(const char *text)
{
	matrix_t all = identity;

	while (text != NULL && *text != '\0') {
		const char *name;
		double v[6] = { 0 };
		matrix_t m = identity;
		int n = 0;

		while (isspace(*text) || *text == ',')
			text++;
		name = text;
		text = strchr(text, '(');
		if (text == NULL)
			break;
		text++;
		while (n < 6 && number(&text, &v[n])) {
			n++;
			while (isalpha(*text))
				text++;
		}
		text = strchr(text, ')');
		if (text != NULL)
			text++;
		if (strncmp(name, "matrix", 6) == 0 && n == 6) {
			m = (matrix_t) { v[0], v[1], v[2], v[3], v[4], v[5] };
		} else if (strncmp(name, "translate", 9) == 0) {
			m.e = v[0];
			m.f = v[1];
		} else if (strncmp(name, "scale", 5) == 0) {
			m.a = v[0];
			m.d = n > 1 ? v[1] : v[0];
		} else if (strncmp(name, "rotate", 6) == 0) {
			double c = cos(v[0] * M_PI / 180);
			double s = sin(v[0] * M_PI / 180);

			m = (matrix_t) { c, s, -s, c,
				v[1] - c * v[1] + s * v[2],
				v[2] - s * v[1] - c * v[2] };
		} else if (strncmp(name, "skewX", 5) == 0) {
			m.c = tan(v[0] * M_PI / 180);
		} else if (strncmp(name, "skewY", 5) == 0) {
			m.b = tan(v[0] * M_PI / 180);
		}
		all = multiply(&all, &m);
	}
	return all;
}

/** Find how a view box fits into an area which starts at 0. */
static matrix_t fit(const node_t *n, double *w, double *h)
{
	const char *box = get(n, "viewBox");
	const char *how = get(n, "preserveAspectRatio");
	matrix_t m = identity;
	double v[4];

	for (int i = 0; i < 4; i++) {
		if (box == NULL || !number(&box, &v[i]))
			return m;
	}
	if (v[2] <= 0 || v[3] <= 0)
		return m;
	m.a = *w / v[2];
	m.d = *h / v[3];
	if (how == NULL || strstr(how, "none") == NULL) {
		bool slice = how != NULL && strstr(how, "slice") != NULL;
		double scale = slice ? max(m.a, m.d) : min(m.a, m.d);
		double x = *w - v[2] * scale;
		double y = *h - v[3] * scale;

		m.a = m.d = scale;
		if (how == NULL || strstr(how, "xMid") != NULL ||
		    strstr(how, "xM") == NULL)
			m.e = x / 2;
		else if (strstr(how, "xMax") != NULL)
			m.e = x;
		if (how == NULL || strstr(how, "YMid") != NULL ||
		    strstr(how, "YM") == NULL)
			m.f = y / 2;
		else if (strstr(how, "YMax") != NULL)
			m.f = y;
	}
	m.e -= v[0] * m.a;
	m.f -= v[1] * m.d;
	*w = v[2];
	*h = v[3];
	return m;
}

/*
 * Paths
 */

static vgfx_fix_t to_fix(double v)
{
	return (vgfx_fix_t) (max(min(v, 30000), -30000) * vgfx_fix_one);
}

static void point(shape_t *s, double x, double y, vgfx_fix_t *rx,
    vgfx_fix_t *ry)
{
	s->x0 = min(s->x0, x);
	s->y0 = min(s->y0, y);
	s->x1 = max(s->x1, x);
	s->y1 = max(s->y1, y);
	*rx = to_fix(s->m.a * x + s->m.c * y + s->m.e);
	*ry = to_fix(s->m.b * x + s->m.d * y + s->m.f);
}

static void move(shape_t *s, double x, double y)
{
	vgfx_fix_t px, py;

	point(s, x, y, &px, &py);
	(void) vgfx_path_move_to(s->path, px, py);
}

static void line(shape_t *s, double x, double y)
{
	vgfx_fix_t px, py;

	point(s, x, y, &px, &py);
	(void) vgfx_path_line_to(s->path, px, py);
}

static void curve(shape_t *s, double x1, double y1, double x2, double y2,
    double x, double y)
{
	vgfx_fix_t p[6];

	point(s, x1, y1, &p[0], &p[1]);
	point(s, x2, y2, &p[2], &p[3]);
	point(s, x, y, &p[4], &p[5]);
	(void) vgfx_path_curve_to(s->path, p[0], p[1], p[2], p[3], p[4], p[5]);
}

/** Draw a part of an ellipse between two points. */
static void arc(shape_t *s, double x0, double y0, double rx, double ry,
    double turn, bool large, bool sweep, double x, double y)
{
	double c = cos(turn * M_PI / 180);
	double n = sin(turn * M_PI / 180);
	double dx = (x0 - x) / 2;
	double dy = (y0 - y) / 2;
	double px = c * dx + n * dy;
	double py = c * dy - n * dx;
	double k, cx, cy, start, angle;
	int parts;

	rx = fabs(rx);
	ry = fabs(ry);
	if (rx == 0 || ry == 0 || (x0 == x && y0 == y)) {
		line(s, x, y);
		return;
	}
	/* Radii which are too small grow */
	k = px * px / (rx * rx) + py * py / (ry * ry);
	if (k > 1) {
		rx *= sqrt(k);
		ry *= sqrt(k);
	}
	k = (rx * rx * ry * ry - rx * rx * py * py - ry * ry * px * px) /
	    (rx * rx * py * py + ry * ry * px * px);
	k = sqrt(max(k, 0)) * (large == sweep ? -1 : 1);
	cx = k * rx * py / ry;
	cy = -k * ry * px / rx;
	start = atan2((py - cy) / ry, (px - cx) / rx);
	angle = atan2((-py - cy) / ry, (-px - cx) / rx) - start;
	if (sweep && angle < 0)
		angle += 2 * M_PI;
	else if (!sweep && angle > 0)
		angle -= 2 * M_PI;
	parts = max((int) ceil(fabs(angle) / (M_PI / 2) - 0.001), 1);
	k = 4.0 / 3 * tan(angle / parts / 4);
	dx = (x0 + x) / 2 + c * cx - n * cy;
	dy = (y0 + y) / 2 + n * cx + c * cy;
	for (int i = 0; i < parts; i++) {
		double t0 = start + angle * i / parts;
		double t1 = start + angle * (i + 1) / parts;
		double ax = rx * (cos(t0) - k * sin(t0));
		double ay = ry * (sin(t0) + k * cos(t0));
		double bx = rx * (cos(t1) + k * sin(t1));
		double by = ry * (sin(t1) - k * cos(t1));
		double ex = rx * cos(t1);
		double ey = ry * sin(t1);

		if (i == parts - 1) {
			curve(s, dx + c * ax - n * ay, dy + n * ax + c * ay,
			    dx + c * bx - n * by, dy + n * bx + c * by, x, y);
		} else {
			curve(s, dx + c * ax - n * ay, dy + n * ax + c * ay,
			    dx + c * bx - n * by, dy + n * bx + c * by,
			    dx + c * ex - n * ey, dy + n * ex + c * ey);
		}
	}
}

/** Read a flag, there can be nothing after it. */
static bool flag(const char **text, double *value)
{
	const char *p = *text;

	while (isspace(*p) || *p == ',')
		p++;
	if (*p != '0' && *p != '1')
		return false;
	*value = *p - '0';
	*text = p + 1;
	return true;
}

static void add_path(shape_t *s, const char *d)
{
	/* Current point, start of the part and the last control point */
	double x = 0, y = 0, sx = 0, sy = 0, cx = 0, cy = 0;
	char command = 0;
	char last = 0;

	while (d != NULL && *d != '\0') {
		static const char counts[] = "M2L2H1V1C6S4Q4T2A7Z0";
		const char *count;
		double v[7] = { 0 };
		double ox, oy;
		bool ok = true;
		char c;

		while (isspace(*d) || *d == ',')
			d++;
		if (isalpha(*d))
			command = *d++;
		else if (*d == '\0' || command == 0 || (command | 32) == 'z')
			return;
		c = toupper(command);
		count = strchr(counts, c);
		if (count == NULL)
			return;
		for (int i = 0; i < count[1] - '0' && ok; i++) {
			ok = c == 'A' && (i == 3 || i == 4) ?
			    flag(&d, &v[i]) : number(&d, &v[i]);
		}
		if (!ok)
			return;
		ox = command != c ? x : 0;
		oy = command != c ? y : 0;
		if (last == 'Z' && c != 'M' && c != 'Z')
			move(s, x, y);
		switch (c) {
		case 'M':
			sx = x = ox + v[0];
			sy = y = oy + v[1];
			move(s, x, y);
			/* Next numbers are lines */
			command = command == 'M' ? 'L' : 'l';
			break;
		case 'L':
			x = ox + v[0];
			y = oy + v[1];
			line(s, x, y);
			break;
		case 'H':
			x = ox + v[0];
			line(s, x, y);
			break;
		case 'V':
			y = oy + v[0];
			line(s, x, y);
			break;
		case 'C':
			curve(s, ox + v[0], oy + v[1], ox + v[2], oy + v[3],
			    ox + v[4], oy + v[5]);
			cx = ox + v[2];
			cy = oy + v[3];
			x = ox + v[4];
			y = oy + v[5];
			break;
		case 'S':
			cx = last == 'C' || last == 'S' ? 2 * x - cx : x;
			cy = last == 'C' || last == 'S' ? 2 * y - cy : y;
			curve(s, cx, cy, ox + v[0], oy + v[1], ox + v[2],
			    oy + v[3]);
			cx = ox + v[0];
			cy = oy + v[1];
			x = ox + v[2];
			y = oy + v[3];
			break;
		case 'Q':
		case 'T':
			if (c == 'Q') {
				cx = ox + v[0];
				cy = oy + v[1];
				v[0] = v[2];
				v[1] = v[3];
			} else {
				bool after = last == 'Q' || last == 'T';

				cx = after ? 2 * x - cx : x;
				cy = after ? 2 * y - cy : y;
			}
			v[0] += ox;
			v[1] += oy;
			curve(s, x + (cx - x) * 2 / 3, y + (cy - y) * 2 / 3,
			    v[0] + (cx - v[0]) * 2 / 3,
			    v[1] + (cy - v[1]) * 2 / 3, v[0], v[1]);
			x = v[0];
			y = v[1];
			break;
		case 'A':
			arc(s, x, y, v[0], v[1], v[2], v[3] != 0, v[4] != 0,
			    ox + v[5], oy + v[6]);
			x = ox + v[5];
			y = oy + v[6];
			break;
		default:
			(void) vgfx_path_close(s->path);
			x = sx;
			y = sy;
			break;
		}
		last = c;
	}
}

static void add_ellipse(shape_t *s, double x, double y, double rx, double ry)
{
	if (rx <= 0 || ry <= 0)
		return;
	move(s, x + rx, y);
	arc(s, x + rx, y, rx, ry, 0, false, true, x - rx, y);
	arc(s, x - rx, y, rx, ry, 0, false, true, x + rx, y);
	(void) vgfx_path_close(s->path);
}

static void add_rect(shape_t *s, double x, double y, double w, double h,
    double rx, double ry)
{
	if (w <= 0 || h <= 0)
		return;
	if (rx < 0)
		rx = max(ry, 0);
	if (ry < 0)
		ry = rx;
	rx = min(rx, w / 2);
	ry = min(ry, h / 2);
	move(s, x + rx, y);
	line(s, x + w - rx, y);
	if (rx > 0 && ry > 0)
		arc(s, x + w - rx, y, rx, ry, 0, false, true, x + w, y + ry);
	line(s, x + w, y + h - ry);
	if (rx > 0 && ry > 0)
		arc(s, x + w, y + h - ry, rx, ry, 0, false, true, x + w - rx,
		    y + h);
	line(s, x + rx, y + h);
	if (rx > 0 && ry > 0)
		arc(s, x + rx, y + h, rx, ry, 0, false, true, x, y + h - ry);
	line(s, x, y + ry);
	if (rx > 0 && ry > 0)
		arc(s, x, y + ry, rx, ry, 0, false, true, x + rx, y);
	(void) vgfx_path_close(s->path);
}

/** Add the path of a basic shape, false if the element is not one. */
static bool add_shape(const draw_t *d, const node_t *n, const style_t *style,
    shape_t *s)
{
	double em = style->font_size;

	if (same(n->name, "path")) {
		add_path(s, get(n, "d"));
	} else if (same(n->name, "rect")) {
		add_rect(s, get_length(n, "x", d->w, em, 0),
		    get_length(n, "y", d->h, em, 0),
		    get_length(n, "width", d->w, em, 0),
		    get_length(n, "height", d->h, em, 0),
		    get_length(n, "rx", d->w, em, -1),
		    get_length(n, "ry", d->h, em, -1));
	} else if (same(n->name, "circle") || same(n->name, "ellipse")) {
		double r = get_length(n, "r", sqrt((d->w * d->w + d->h *
		    d->h) / 2), em, 0);
		bool circle = same(n->name, "circle");

		add_ellipse(s, get_length(n, "cx", d->w, em, 0),
		    get_length(n, "cy", d->h, em, 0),
		    circle ? r : get_length(n, "rx", d->w, em, 0),
		    circle ? r : get_length(n, "ry", d->h, em, 0));
	} else if (same(n->name, "line")) {
		move(s, get_length(n, "x1", d->w, em, 0),
		    get_length(n, "y1", d->h, em, 0));
		line(s, get_length(n, "x2", d->w, em, 0),
		    get_length(n, "y2", d->h, em, 0));
	} else if (same(n->name, "polyline") || same(n->name, "polygon")) {
		const char *points = get(n, "points");
		bool first = true;
		double x, y;

		while (points != NULL && number(&points, &x) &&
		    number(&points, &y)) {
			if (first)
				move(s, x, y);
			else
				line(s, x, y);
			first = false;
		}
		if (!first && same(n->name, "polygon"))
			(void) vgfx_path_close(s->path);
	} else {
		return false;
	}
	return true;
}

static bool shape_init(shape_t *s, const matrix_t *m)
{
	s->m = *m;
	s->x0 = s->y0 = 1e30;
	s->x1 = s->y1 = -1e30;
	return vgfx_path_create(&s->path) == EOK;
}

/*
 * Drawing
 */

static const node_t *find(const svg_t *svg, const char *id)
{
	const node_t *n = svg->root;
	size_t size;

	if (id == NULL)
		return NULL;
	size = strcspn(id, ")\"' ");
	while (n != NULL) {
		const char *name = get(n, "id");

		if (name != NULL && strlen(name) == size &&
		    strncmp(name, id, size) == 0)
			return n;
		if (n->first != NULL) {
			n = n->first;
			continue;
		}
		while (n != NULL && n->next == NULL)
			n = n->parent;
		if (n != NULL)
			n = n->next;
	}
	return NULL;
}

static const node_t *find_href(const svg_t *svg, const node_t *n)
{
	const char *href = get(n, "href");

	if (href == NULL)
		href = get(n, "xlink:href");
	return href != NULL && *href == '#' ? find(svg, href + 1) : NULL;
}

/** Get an attribute of a gradient or of the one which it extends. */
static const char *inherited(const svg_t *svg, const node_t *n,
    const char *name)
{
	for (int i = 0; i < 8 && n != NULL; i++) {
		const char *value = get(n, name);

		if (value != NULL)
			return value;
		n = find_href(svg, n);
	}
	return NULL;
}

static uint32_t with_alpha(uint32_t color, double opacity)
{
	return (color & 0xffffff) |
	    (uint32_t) ((color >> 24) * opacity + 0.5) << 24;
}

/** Prepare colors of a gradient, false if there is none. */
static bool make_gradient(const draw_t *d, const node_t *n, const shape_t *s,
    const style_t *style, double opacity, vgfx_paint_t *paint)
{
	const char *text = inherited(d->svg, n, "gradientUnits");
	const node_t *from = n;
	bool box = text == NULL || !is(text, "userSpaceOnUse");
	bool radial = same(n->name, "radialGradient");
	matrix_t m = s->m;
	matrix_t t;
	double w = box ? 1 : d->w;
	double h = box ? 1 : d->h;
	double v[4], last = 0;
	vgfx_color_t color = 0;

	if (!radial && !same(n->name, "linearGradient"))
		return false;
	if (box) {
		t = (matrix_t) { max(s->x1 - s->x0, 0.001), 0, 0,
			max(s->y1 - s->y0, 0.001), s->x0, s->y0 };
		m = multiply(&m, &t);
	}
	t = read_transform(inherited(d->svg, n, "gradientTransform"));
	m = multiply(&m, &t);

#define VALUE(i, name, whole, other) \
	if (!length(inherited(d->svg, n, name), whole, 16, &v[i])) \
		v[i] = (other)
	if (radial) {
		VALUE(0, "cx", w, w / 2);
		VALUE(1, "cy", h, h / 2);
		VALUE(2, "r", sqrt((w * w + h * h) / 2),
		    sqrt((w * w + h * h) / 2) / 2);
		vgfx_paint_radial_init(paint,
		    to_fix(m.a * v[0] + m.c * v[1] + m.e),
		    to_fix(m.b * v[0] + m.d * v[1] + m.f),
		    to_fix(max(v[2] * size_of(&m), 0.01)));
	} else {
		VALUE(0, "x1", w, 0);
		VALUE(1, "y1", h, 0);
		VALUE(2, "x2", w, w);
		VALUE(3, "y2", h, 0);
		vgfx_paint_linear_init(paint,
		    to_fix(m.a * v[0] + m.c * v[1] + m.e),
		    to_fix(m.b * v[0] + m.d * v[1] + m.f),
		    to_fix(m.a * v[2] + m.c * v[3] + m.e),
		    to_fix(m.b * v[2] + m.d * v[3] + m.f));
	}
#undef VALUE

	/* Colors can be in another one */
	for (int i = 0; i < 8 && from != NULL && from->first == NULL; i++)
		from = find_href(d->svg, from);
	if (from == NULL)
		return false;
	for (const node_t *c = from->first; c != NULL; c = c->next) {
		style_t stop;
		double at = 0;

		if (!same(c->name, "stop"))
			continue;
		stop = get_style(d->svg, c, style);
		(void) length(get(c, "offset"), 1, 16, &at);
		at = max(min(at, 1), last);
		last = at;
		color = with_alpha(stop.stop_color, stop.stop_opacity *
		    opacity);
		if (vgfx_paint_add_stop(paint, at * vgfx_fix_one, color) !=
		    EOK)
			break;
	}
	if (paint->nstops == 0)
		return false;
	if (paint->nstops == 1)
		vgfx_paint_solid_init(paint, color);
	return true;
}

static bool make_paint(const draw_t *d, const paint_t *p, const shape_t *s,
    const style_t *style, double opacity, vgfx_paint_t *paint)
{
	uint32_t color = p->current ? style->color : p->color;
	const node_t *n;

	if (p->kind == paint_none || opacity <= 0)
		return false;
	if (p->kind == paint_link) {
		n = find(d->svg, p->link);
		if (n != NULL && make_gradient(d, n, s, style, opacity, paint))
			return true;
		color = p->color;
	}
	color = with_alpha(color, opacity);
	vgfx_paint_solid_init(paint, color);
	return color >> 24 != 0;
}

/** Fill and stroke a path. */
static void draw_shape(const draw_t *d, const shape_t *s, const style_t *style)
{
	vgfx_paint_t paint;

	if (style->hidden || vgfx_path_is_empty(s->path))
		return;
	if (make_paint(d, &style->fill, s, style, style->fill_opacity *
	    style->opacity, &paint) &&
	    vgfx_set_fill_paint(d->context, &paint) == EOK) {
		(void) vgfx_fill(d->context, s->path, style->even_odd ?
		    vgfx_fill_even_odd : vgfx_fill_nonzero);
	}
	if (style->width > 0 && make_paint(d, &style->stroke, s, style,
	    style->stroke_opacity * style->opacity, &paint) &&
	    vgfx_set_stroke_paint(d->context, &paint) == EOK) {
		double scale = style->fixed_width ? 1 : size_of(&s->m);
		vgfx_stroke_style_t stroke = {
			.width = max(to_fix(style->width * scale), 1),
			.cap = style->cap,
			.join = style->join,
			.miter_limit = to_fix(style->miter),
			.ndash = style->ndash,
			.dash_phase = to_fix(style->dash_start * scale)
		};

		for (int i = 0; i < style->ndash; i++)
			stroke.dash[i] = to_fix(style->dash[i] * scale);
		if (vgfx_set_stroke_style(d->context, &stroke) == EOK)
			(void) vgfx_stroke(d->context, s->path);
	}
}

/** Text with one style */
typedef struct {
	const char *text;
	style_t style;
	/** It starts at a new position */
	bool has_x;
	bool has_y;
	double x, y;
	/** It is moved */
	double dx, dy;
	double width;
} run_t;

typedef struct {
	run_t run[max_runs];
	int count;
} text_t;

static vgfx_font_t *get_font(const style_t *style)
{
	return plot_font(style->bold, style->mono);
}

/** Get next visible letter. Spaces next to each other are one. */
static bool next_letter(const char *text, size_t *pos, bool *space,
    char32_t *c)
{
	while ((*c = str_decode(text, pos, STR_NO_LIMIT)) != 0) {
		if (*c == '\n' || *c == '\t' || *c == '\r')
			*c = ' ';
		if (*c == ' ' && *space)
			continue;
		*space = *c == ' ';
		return true;
	}
	return false;
}

/** Collect parts of a text. */
static void add_runs(draw_t *d, const node_t *n, const style_t *style,
    text_t *t)
{
	double x, y;
	bool has_x = length(get(n, "x"), d->w, style->font_size, &x);
	bool has_y = length(get(n, "y"), d->h, style->font_size, &y);
	double dx = get_length(n, "dx", d->w, style->font_size, 0);
	double dy = get_length(n, "dy", d->h, style->font_size, 0);

	if (d->depth >= max_depth)
		return;
	d->depth++;
	for (const node_t *c = n->first; c != NULL; c = c->next) {
		int first = t->count;

		if (c->text != NULL) {
			run_t *run = &t->run[t->count];

			if (t->count == max_runs)
				break;
			t->count++;
			memset(run, 0, sizeof(run_t));
			run->text = c->text;
			run->style = *style;
		} else if (same(c->name, "tspan") || same(c->name, "a")) {
			style_t inner = get_style(d->svg, c, style);

			if (!inner.none)
				add_runs(d, c, &inner, t);
		}
		if (t->count > first) {
			run_t *run = &t->run[first];

			if (has_x && !run->has_x) {
				run->has_x = true;
				run->x = x;
			}
			if (has_y && !run->has_y) {
				run->has_y = true;
				run->y = y;
			}
			run->dx += dx;
			run->dy += dy;
			has_x = has_y = false;
			dx = dy = 0;
		}
	}
	d->depth--;
}

static void draw_text(draw_t *d, const node_t *n, const style_t *style,
    const matrix_t *m)
{
	text_t *t = calloc(1, sizeof(text_t));
	double x = 0, y = 0;
	bool space = true;

	if (t == NULL)
		return;
	add_runs(d, n, style, t);
	/* Spaces at the end are not a part of the text */
	for (int i = 0; i < t->count; i++) {
		run_t *run = &t->run[i];
		vgfx_font_t *font = get_font(&run->style);
		size_t pos = 0;
		double end = 0;
		char32_t c;

		space |= run->has_x;
		while (font != NULL && next_letter(run->text, &pos, &space,
		    &c)) {
			vgfx_glyph_t glyph;

			if (vgfx_font_map(font, c, &glyph) == EOK)
				run->width += glyph.width *
				    run->style.font_size / 1000;
			if (c != ' ')
				end = run->width;
		}
		if (i == t->count - 1 || t->run[i + 1].has_x)
			run->width = end;
	}
	space = true;
	for (int i = 0; i < t->count; i++) {
		run_t *run = &t->run[i];
		vgfx_font_t *font = get_font(&run->style);
		double size = run->style.font_size;
		size_t pos = 0;
		shape_t s;
		char32_t c;

		if (run->has_x)
			x = run->x;
		if (run->has_y)
			y = run->y;
		x += run->dx;
		y += run->dy;
		if (run->has_x || i == 0) {
			double all = run->width;

			for (int j = i + 1; j < t->count && !t->run[j].has_x;
			    j++)
				all += t->run[j].width + t->run[j].dx;
			if (run->style.anchor != 's')
				x -= run->style.anchor == 'm' ? all / 2 : all;
			space = true;
		}
		if (font == NULL || size <= 0 || !shape_init(&s, m))
			continue;
		s.x0 = x;
		s.x1 = x + run->width;
		s.y0 = y - size;
		s.y1 = y;
		while (next_letter(run->text, &pos, &space, &c)) {
			double k = size / vgfx_font_em;
			double at_y = y + run->style.baseline * size;
			const vgfx_path_t *outline;
			vgfx_glyph_t glyph;
			vgfx_matrix_t place;

			if (vgfx_font_map(font, c, &glyph) != EOK)
				continue;
			place.a = to_fix(m->a * k);
			place.b = to_fix(m->b * k);
			place.c = to_fix(m->c * k);
			place.d = to_fix(m->d * k);
			place.e = to_fix(m->a * x + m->c * at_y + m->e);
			place.f = to_fix(m->b * x + m->d * at_y + m->f);
			if (run->style.italic) {
				place.c -= place.a / 5;
				place.d -= place.b / 5;
			}
			if (vgfx_font_outline(font, glyph.glyph, &outline) ==
			    EOK)
				(void) vgfx_path_append(s.path, outline,
				    &place);
			x += glyph.width * size / 1000;
		}
		run->style.even_odd = false;
		draw_shape(d, &s, &run->style);
		vgfx_path_destroy(s.path);
	}
	free(t);
}

/** Limit drawing to shapes in an element clipPath. */
static bool set_clip(draw_t *d, const node_t *n, const style_t *style,
    const matrix_t *m)
{
	const node_t *clip = find(d->svg, style->clip);
	style_t inner;
	matrix_t own;
	bool even_odd = false;
	bool ok;
	shape_t s;

	(void) n;
	if (clip == NULL || !same(clip->name, "clipPath"))
		return true;
	inner = get_style(d->svg, clip, style);
	own = read_transform(get(clip, "transform"));
	own = multiply(m, &own);
	if (!shape_init(&s, &own))
		return false;
	for (const node_t *c = clip->first; c != NULL; c = c->next) {
		const node_t *shape = same(c->name, "use") ?
		    find_href(d->svg, c) : c;
		matrix_t moved = own;
		matrix_t t;
		style_t of;

		if (shape == NULL)
			continue;
		if (shape != c) {
			t = identity;
			t.e = get_length(c, "x", d->w, 16, 0);
			t.f = get_length(c, "y", d->h, 16, 0);
			moved = multiply(&moved, &t);
		}
		t = read_transform(get(shape, "transform"));
		s.m = multiply(&moved, &t);
		of = get_style(d->svg, shape, &inner);
		even_odd |= of.clip_even_odd;
		(void) add_shape(d, shape, &of, &s);
	}
	/* Nothing is visible through an empty one */
	ok = !vgfx_path_is_empty(s.path) && vgfx_clip(d->context, s.path,
	    even_odd ? vgfx_fill_even_odd : vgfx_fill_nonzero) == EOK;
	vgfx_path_destroy(s.path);
	return ok;
}

static void draw_node(draw_t *, const node_t *, const style_t *,
    const matrix_t *);

static void draw_children(draw_t *d, const node_t *n, const style_t *style,
    const matrix_t *m)
{
	for (const node_t *c = n->first; c != NULL; c = c->next) {
		if (c->text == NULL)
			draw_node(d, c, style, m);
	}
}

/** Draw an element with its own area. */
static void draw_area(draw_t *d, const node_t *n, const style_t *style,
    const matrix_t *m, double w, double h)
{
	double old_w = d->w;
	double old_h = d->h;
	matrix_t inner;

	if (w <= 0 || h <= 0)
		return;
	inner = fit(n, &w, &h);
	inner = multiply(m, &inner);
	d->w = w;
	d->h = h;
	draw_children(d, n, style, &inner);
	d->w = old_w;
	d->h = old_h;
}

static void draw_node(draw_t *d, const node_t *n, const style_t *around,
    const matrix_t *m)
{
	static const char *const invisible[] = {
		"defs", "symbol", "clipPath", "linearGradient",
		"radialGradient", "mask", "pattern", "marker", "filter",
		"style", "script", "title", "desc", "metadata", "stop",
		"foreignObject"
	};
	style_t style;
	matrix_t own;
	shape_t s;
	bool clipped;

	for (size_t i = 0; i < ARRAY_SIZE(invisible); i++) {
		if (same(n->name, invisible[i]))
			return;
	}
	if (d->depth >= max_depth)
		return;
	style = get_style(d->svg, n, around);
	if (style.none || style.opacity <= 0)
		return;
	own = read_transform(get(n, "transform"));
	own = multiply(m, &own);
	clipped = style.clip != NULL && vgfx_save(d->context) == EOK;
	d->depth++;
	if (clipped && !set_clip(d, n, &style, &own)) {
		/* Nothing is left */
	} else if (same(n->name, "text")) {
		draw_text(d, n, &style, &own);
	} else if (same(n->name, "use")) {
		const node_t *to = find_href(d->svg, n);
		matrix_t t = identity;

		t.e = get_length(n, "x", d->w, style.font_size, 0);
		t.f = get_length(n, "y", d->h, style.font_size, 0);
		own = multiply(&own, &t);
		if (to != NULL && (same(to->name, "symbol") ||
		    same(to->name, "svg"))) {
			style_t inner = get_style(d->svg, to, &style);

			draw_area(d, to, &inner, &own,
			    get_length(n, "width", d->w, 16, d->w),
			    get_length(n, "height", d->h, 16, d->h));
		} else if (to != NULL) {
			draw_node(d, to, &style, &own);
		}
	} else if (same(n->name, "svg")) {
		matrix_t t = identity;

		t.e = get_length(n, "x", d->w, style.font_size, 0);
		t.f = get_length(n, "y", d->h, style.font_size, 0);
		own = multiply(&own, &t);
		draw_area(d, n, &style, &own,
		    get_length(n, "width", d->w, style.font_size, d->w),
		    get_length(n, "height", d->h, style.font_size, d->h));
	} else if (shape_init(&s, &own)) {
		if (add_shape(d, n, &style, &s))
			draw_shape(d, &s, &style);
		else
			draw_children(d, n, &style, &own);
		vgfx_path_destroy(s.path);
	}
	d->depth--;
	if (clipped)
		(void) vgfx_restore(d->context);
}

void svg_size(const svg_t *svg, int *rw, int *rh)
{
	const char *box = get(svg->root, "viewBox");
	double v[4] = { 0 };
	double w = 0, h = 0;

	for (int i = 0; i < 4 && box != NULL; i++) {
		if (!number(&box, &v[i]))
			v[2] = v[3] = 0;
	}
	if (!length(get(svg->root, "width"), 0, 16, &w))
		w = 0;
	if (!length(get(svg->root, "height"), 0, 16, &h))
		h = 0;
	if (v[2] > 0 && v[3] > 0) {
		if (w <= 0 && h <= 0) {
			w = v[2];
			h = v[3];
		} else if (w <= 0) {
			w = h * v[2] / v[3];
		} else if (h <= 0) {
			h = w * v[3] / v[2];
		}
	}
	*rw = max((int) (min(w > 0 ? w : 300, 16384) + 0.5), 1);
	*rh = max((int) (min(h > 0 ? h : 150, 16384) + 0.5), 1);
}

errno_t svg_render(svg_t *svg, int *width, int *height, uint32_t **rpixels)
{
	style_t style = {
		.fill = { .kind = paint_color, .color = 0xff000000 },
		.stroke = { .kind = paint_none },
		.fill_opacity = 1,
		.stroke_opacity = 1,
		.opacity = 1,
		.width = 1,
		.miter = 4,
		.color = 0xff000000,
		.font_size = 16,
		.anchor = 's'
	};
	vgfx_surface_t surface;
	draw_t d = { .svg = svg };
	matrix_t m = identity;
	errno_t rc;

	*width = min(max(*width, 1), max_side);
	*height = min(max(*height, 1), max_side);
	surface.width = surface.stride = *width;
	surface.height = *height;
	surface.pixels = calloc((size_t) *width * *height, sizeof(uint32_t));
	if (surface.pixels == NULL)
		return ENOMEM;
	rc = vgfx_bitmap_context_create(&surface, NULL, &d.context);
	if (rc != EOK) {
		free(surface.pixels);
		return rc;
	}
	d.w = *width;
	d.h = *height;
	if (get(svg->root, "viewBox") == NULL) {
		int w, h;

		/* A larger page has everything larger */
		svg_size(svg, &w, &h);
		if (abs(w * *height - h * *width) <= max(w, h) * 2) {
			m.a = m.d = (double) *width / w;
			d.w = w;
			d.h = h;
		}
	}
	style = get_style(svg, svg->root, &style);
	/* It was used by the page already */
	style.none = false;
	style.opacity = 1;
	draw_area(&d, svg->root, &style, &m, d.w, d.h);
	vgfx_context_destroy(d.context);
	*rpixels = surface.pixels;
	return EOK;
}

/** @}
 */
