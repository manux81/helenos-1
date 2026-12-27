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

/** @addtogroup libpdf
 * @{
 */
/**
 * @file Outlines of Type 1 fonts
 */

#include <mem.h>
#include <stdlib.h>
#include <str.h>
#include <vgfx/path.h>
#include "../private/font.h"

enum {
	max_stack = 48,
	max_calls = 10,
	max_steps = 100000,
	max_glyphs = 65535
};

typedef struct {
	/** Name, a zero follows it */
	char *name;
	const uint8_t *code;
	size_t size;
} item_t;

typedef struct {
	outline_t outline;
	/** Decrypted private part */
	uint8_t *priv;
	item_t *subrs;
	unsigned nsubrs;
	item_t *chars;
	unsigned lenIV;
	char *encoding[256];
	mat_t matrix;
} type1_t;

/** Decrypt data in place. */
static void decrypt(uint8_t *data, size_t size, uint16_t key)
{
	for (size_t i = 0; i < size; i++) {
		uint8_t c = data[i];

		data[i] = c ^ key >> 8;
		key = (c + key) * 52845u + 22719;
	}
}

static bool is_space(int c)
{
	return c == ' ' || c == '\n' || c == '\r' || c == '\t' || c == '\0';
}

/** Find a word in data. */
static size_t find(const uint8_t *data, size_t size, size_t pos,
    const char *word)
{
	size_t len = str_size(word);

	for (; pos + len <= size; pos++) {
		if (data[pos] == word[0] && memcmp(data + pos, word, len) == 0)
			return pos;
	}
	return SIZE_MAX;
}

/** Read a number, skipping spaces before it. */
static int read_int(const uint8_t *data, size_t size, size_t *pos)
{
	int v = 0;

	while (*pos < size && is_space(data[*pos]))
		++*pos;
	while (*pos < size && data[*pos] >= '0' && data[*pos] <= '9' &&
	    v < 10000000)
		v = v * 10 + data[(*pos)++] - '0';
	return v;
}

/** Copy name that starts at a position. */
static char *read_name(const uint8_t *data, size_t size, size_t *pos)
{
	size_t start = *pos;
	char *name;

	while (*pos < size && !is_space(data[*pos]) && data[*pos] != '/' &&
	    data[*pos] != '[' && data[*pos] != '{' && data[*pos] != '(')
		++*pos;
	name = malloc(*pos - start + 1);
	if (name != NULL) {
		memcpy(name, data + start, *pos - start);
		name[*pos - start] = '\0';
	}
	return name;
}

/** Read program "length RD data", the position is before the length. */
static bool read_code(type1_t *font, size_t size, size_t *pos, item_t *item)
{
	uint8_t *d = font->priv;
	int len = read_int(d, size, pos);

	while (*pos < size && is_space(d[*pos]))
		++*pos;
	/* RD or -| */
	while (*pos < size && !is_space(d[*pos]))
		++*pos;
	++*pos;
	if (*pos > size || (size_t) len > size - *pos)
		return false;
	decrypt(d + *pos, len, 4330);
	item->code = d + *pos + font->lenIV;
	item->size = (unsigned) len > font->lenIV ? len - font->lenIV : 0;
	*pos += len;
	return true;
}

static errno_t read_private(type1_t *font, size_t size)
{
	uint8_t *d = font->priv;
	size_t pos = find(d, size, 0, "/lenIV");
	size_t chars = find(d, size, 0, "/CharStrings");
	int count;

	font->lenIV = 4;
	if (pos != SIZE_MAX) {
		pos += 6;
		font->lenIV = read_int(d, size, &pos);
	}
	pos = find(d, size, 0, "/Subrs");
	if (pos != SIZE_MAX) {
		size_t first = pos;

		pos += 6;
		count = read_int(d, size, &pos);
		if (count > max_glyphs)
			return EINVAL;
		font->subrs = calloc(count + 1, sizeof(item_t));
		if (font->subrs == NULL)
			return ENOMEM;
		font->nsubrs = count;
		for (int i = 0; i < count; i++) {
			int index;

			pos = find(d, size, pos, "dup");
			if (pos == SIZE_MAX || (first < chars && pos > chars &&
			    chars != SIZE_MAX))
				break;
			pos += 3;
			index = read_int(d, size, &pos);
			if (index < 0 || index >= count ||
			    !read_code(font, size, &pos, &font->subrs[index]))
				break;
		}
		if (pos != SIZE_MAX)
			chars = find(d, size, pos, "/CharStrings");
		if (chars == SIZE_MAX)
			chars = find(d, size, 0, "/CharStrings");
	}
	if (chars == SIZE_MAX)
		return EINVAL;
	pos = chars + 12;
	count = read_int(d, size, &pos);
	if (count <= 0 || count > max_glyphs)
		return EINVAL;
	font->chars = calloc(count + 1, sizeof(item_t));
	if (font->chars == NULL)
		return ENOMEM;
	/* Glyph zero means that there is none */
	font->outline.nglyphs = 1;
	while (font->outline.nglyphs <= (unsigned) count) {
		item_t *item = &font->chars[font->outline.nglyphs];

		while (pos < size && d[pos] != '/') {
			if (size - pos > 3 && memcmp(d + pos, "end", 3) == 0 &&
			    font->outline.nglyphs > 1)
				return EOK;
			++pos;
		}
		if (pos >= size)
			break;
		++pos;
		item->name = read_name(d, size, &pos);
		if (item->name == NULL)
			return ENOMEM;
		font->outline.nglyphs++;
		if (!read_code(font, size, &pos, item))
			break;
	}
	return EOK;
}

/** Read encoding and matrix from the part that is not encrypted. */
static void read_public(type1_t *font, const uint8_t *d, size_t size)
{
	size_t pos = find(d, size, 0, "/FontMatrix");
	size_t end;

	font->matrix = (mat_t) { 0.001, 0, 0, 0.001, 0, 0 };
	if (pos != SIZE_MAX) {
		pool_t pool = { NULL };
		lexer_t lex = { .data = d, .size = size, .pos = pos + 11,
		    .pool = &pool };
		obj_t *obj = obj_parse(&lex);

		if (obj != NULL && obj->type == obj_array && obj->count >= 6 &&
		    obj_num(obj->items[0]) != 0) {
			font->matrix.a = obj_num(obj->items[0]);
			font->matrix.b = obj_num(obj->items[1]);
			font->matrix.c = obj_num(obj->items[2]);
			font->matrix.d = obj_num(obj->items[3]);
			font->matrix.e = obj_num(obj->items[4]);
			font->matrix.f = obj_num(obj->items[5]);
		}
		pool_clear(&pool);
	}

	pos = find(d, size, 0, "/Encoding");
	if (pos == SIZE_MAX)
		return;
	pos += 9;
	end = find(d, size, pos, "def");
	if (find(d, size, pos, "StandardEncoding") < end) {
		for (unsigned i = 0; i < 256; i++) {
			const char *name = standard_name(i);

			if (name != NULL)
				font->encoding[i] = str_dup(name);
		}
		return;
	}
	end = find(d, size, pos, "readonly");
	if (end == SIZE_MAX)
		end = size;
	while (true) {
		int code;

		pos = find(d, size, pos, "dup");
		if (pos == SIZE_MAX || pos > end)
			break;
		pos += 3;
		code = read_int(d, size, &pos);
		while (pos < size && is_space(d[pos]))
			++pos;
		if (pos >= size || d[pos] != '/' || code < 0 || code > 255)
			continue;
		++pos;
		free(font->encoding[code]);
		font->encoding[code] = read_name(d, size, &pos);
	}
}

/** State of a program for one glyph */
typedef struct {
	type1_t *font;
	pen_t pen;
	double stack[max_stack];
	int n;
	/** Values passed through PostScript */
	double ps[max_stack];
	int nps;
	double x;
	double y;
	double width;
	bool flex;
	double points[14];
	int npoints;
	int steps;
	bool done;
} run_t;

static void move(run_t *run, double dx, double dy)
{
	run->x += dx;
	run->y += dy;
	if (run->flex) {
		if (run->npoints + 2 <= 14) {
			run->points[run->npoints++] = run->x;
			run->points[run->npoints++] = run->y;
		}
		return;
	}
	pen_close(&run->pen);
	pen_move(&run->pen, run->x, run->y);
}

static void line(run_t *run, double dx, double dy)
{
	run->x += dx;
	run->y += dy;
	pen_line(&run->pen, run->x, run->y);
}

static void curve(run_t *run, double dx1, double dy1, double dx2, double dy2,
    double dx3, double dy3)
{
	double x1 = run->x + dx1;
	double y1 = run->y + dy1;
	double x2 = x1 + dx2;
	double y2 = y1 + dy2;

	run->x = x2 + dx3;
	run->y = y2 + dy3;
	pen_curve(&run->pen, x1, y1, x2, y2, run->x, run->y);
}

static errno_t execute(run_t *run, const uint8_t *p, size_t size, int level);

static void call_other(run_t *run, int which, int count)
{
	double *s = run->stack;

	if (count > run->n)
		count = run->n;
	run->nps = 0;
	switch (which) {
	case 0:
		if (run->npoints == 14) {
			const double *q = run->points;

			/* The first point is only a reference */
			pen_curve(&run->pen, q[2], q[3], q[4], q[5], q[6],
			    q[7]);
			pen_curve(&run->pen, q[8], q[9], q[10], q[11], q[12],
			    q[13]);
			run->x = q[12];
			run->y = q[13];
		}
		run->flex = false;
		run->ps[run->nps++] = run->y;
		run->ps[run->nps++] = run->x;
		break;
	case 1:
		run->flex = true;
		run->npoints = 0;
		break;
	case 2:
		break;
	case 3:
		/* Hints are not used, but a program follows */
		run->ps[run->nps++] = 3;
		break;
	default:
		for (int i = 0; i < count; i++)
			run->ps[run->nps++] = s[run->n - 1 - i];
	}
	run->n -= count;
}

static errno_t execute(run_t *run, const uint8_t *p, size_t size, int level)
{
	const uint8_t *end = p + size;
	type1_t *font = run->font;
	double *s = run->stack;

	if (p == NULL || level > max_calls)
		return EINVAL;
	while (p < end && !run->done) {
		int b = *p++;
		int n = run->n;
		int i;

		if (++run->steps > max_steps)
			return ELIMIT;
		if (b >= 32) {
			double v;

			if (b <= 246) {
				v = b - 139;
			} else if (b == 255) {
				if (end - p < 4)
					return EINVAL;
				v = (int32_t) ((uint32_t) p[0] << 24 |
				    p[1] << 16 | p[2] << 8 | p[3]);
				p += 4;
			} else {
				if (p >= end)
					return EINVAL;
				v = b <= 250 ? (b - 247) * 256 + *p + 108 :
				    -(b - 251) * 256 - *p - 108;
				++p;
			}
			if (run->n < max_stack)
				s[run->n++] = v;
			continue;
		}
		switch (b) {
		case 10:	/* callsubr */
			if (n < 1)
				return EINVAL;
			i = s[--run->n];
			if (i < 0 || (unsigned) i >= font->nsubrs)
				return EINVAL;
			if (execute(run, font->subrs[i].code,
			    font->subrs[i].size, level + 1) != EOK)
				return EINVAL;
			continue;
		case 11:	/* return */
			return EOK;
		case 13:	/* hsbw */
			if (n >= 2) {
				run->x = s[0];
				run->y = 0;
				run->width = s[1];
			}
			break;
		case 14:	/* endchar */
			pen_close(&run->pen);
			run->done = true;
			break;
		case 9:		/* closepath */
			pen_close(&run->pen);
			break;
		case 21:	/* rmoveto */
			if (n >= 2)
				move(run, s[n - 2], s[n - 1]);
			break;
		case 22:	/* hmoveto */
			if (n >= 1)
				move(run, s[n - 1], 0);
			break;
		case 4:		/* vmoveto */
			if (n >= 1)
				move(run, 0, s[n - 1]);
			break;
		case 5:		/* rlineto */
			if (n >= 2)
				line(run, s[0], s[1]);
			break;
		case 6:		/* hlineto */
			if (n >= 1)
				line(run, s[0], 0);
			break;
		case 7:		/* vlineto */
			if (n >= 1)
				line(run, 0, s[0]);
			break;
		case 8:		/* rrcurveto */
			if (n >= 6)
				curve(run, s[0], s[1], s[2], s[3], s[4], s[5]);
			break;
		case 30:	/* vhcurveto */
			if (n >= 4)
				curve(run, 0, s[0], s[1], s[2], s[3], 0);
			break;
		case 31:	/* hvcurveto */
			if (n >= 4)
				curve(run, s[0], 0, s[1], s[2], 0, s[3]);
			break;
		case 12:
			if (p >= end)
				return EINVAL;
			b = *p++;
			if (b == 12) {		/* div */
				if (n >= 2) {
					s[n - 2] = s[n - 1] != 0 ?
					    s[n - 2] / s[n - 1] : 0;
					--run->n;
				}
				continue;
			}
			if (b == 16) {		/* callothersubr */
				if (n < 2)
					return EINVAL;
				run->n -= 2;
				call_other(run, s[n - 1], s[n - 2] < 0 ? 0 :
				    s[n - 2]);
				continue;
			}
			if (b == 17) {		/* pop */
				if (run->n < max_stack)
					s[run->n++] = run->nps > 0 ?
					    run->ps[--run->nps] : 0;
				continue;
			}
			if (b == 33 && n >= 2) {	/* setcurrentpoint */
				run->x = s[0];
				run->y = s[1];
			} else if (b == 7 && n >= 4) {	/* sbw */
				run->x = s[0];
				run->y = s[1];
				run->width = s[2];
			} else if (b == 6 && n >= 5) {	/* seac */
				outline_t *out = &font->outline;
				double width = run->width;
				double ax = s[1] - s[0] + run->x;
				double ay = s[2];
				const char *base = standard_name(s[3]);
				const char *accent = standard_name(s[4]);
				unsigned g[2] = { 0, 0 };
				mat_t mat = run->pen.mat;
				mat_t shift = { 1, 0, 0, 1, ax, ay };

				if (base != NULL && accent != NULL) {
					g[0] = out->ops->by_name(out, base);
					g[1] = out->ops->by_name(out, accent);
				}
				for (i = 0; i < 2; i++) {
					run->n = 0;
					run->done = false;
					if (i == 1)
						run->pen.mat = mat_mul(&shift,
						    &mat);
					(void) execute(run,
					    font->chars[g[i]].code,
					    font->chars[g[i]].size, level + 1);
				}
				run->pen.mat = mat;
				run->width = width;
				run->done = true;
			}
			break;
		default:
			break;
		}
		run->n = 0;
	}
	return EOK;
}

static errno_t type1_glyph(outline_t *outline, unsigned glyph,
    vgfx_path_t *path)
{
	type1_t *font = (type1_t *) outline;
	run_t run = { .font = font };

	if (glyph == 0 || glyph >= outline->nglyphs)
		return EOK;
	run.pen.path = path;
	run.pen.mat = font->matrix;
	(void) execute(&run, font->chars[glyph].code, font->chars[glyph].size,
	    0);
	pen_close(&run.pen);
	return EOK;
}

static double type1_width(outline_t *outline, unsigned glyph)
{
	type1_t *font = (type1_t *) outline;
	run_t run = { .font = font };

	if (glyph == 0 || glyph >= outline->nglyphs)
		return -1;
	(void) execute(&run, font->chars[glyph].code, font->chars[glyph].size,
	    0);
	return run.width * font->matrix.a * 1000 / glyph_em;
}

static unsigned type1_by_name(outline_t *outline, const char *name)
{
	type1_t *font = (type1_t *) outline;

	for (unsigned i = 1; i < outline->nglyphs; i++) {
		if (str_cmp(font->chars[i].name, name) == 0)
			return i;
	}
	return 0;
}

static unsigned type1_by_code(outline_t *outline, unsigned code)
{
	type1_t *font = (type1_t *) outline;

	if (code > 255 || font->encoding[code] == NULL)
		return 0;
	return type1_by_name(outline, font->encoding[code]);
}

static unsigned type1_by_cid(outline_t *outline, unsigned cid)
{
	(void) outline;
	return cid;
}

static void type1_destroy(outline_t *outline)
{
	type1_t *font = (type1_t *) outline;

	for (unsigned i = 0; font->chars != NULL && i < outline->nglyphs; i++)
		free(font->chars[i].name);
	for (int i = 0; i < 256; i++)
		free(font->encoding[i]);
	free(font->chars);
	free(font->subrs);
	free(font->priv);
	free(outline->data);
	free(font);
}

static const outline_ops_t type1_ops = {
	.glyph = type1_glyph,
	.width = type1_width,
	.by_name = type1_by_name,
	.by_code = type1_by_code,
	.by_cid = type1_by_cid,
	.destroy = type1_destroy
};

/** Remove headers of parts in the PFB format. */
static size_t remove_headers(uint8_t *data, size_t size)
{
	size_t in = 0;
	size_t out = 0;

	while (size - in >= 6 && data[in] == 128 && data[in + 1] < 3) {
		size_t len = data[in + 2] | data[in + 3] << 8 |
		    data[in + 4] << 16 | (size_t) data[in + 5] << 24;

		in += 6;
		if (len > size - in)
			len = size - in;
		memmove(data + out, data + in, len);
		in += len;
		out += len;
	}
	return out;
}

/** Open font.
 *
 * @param data File in memory from malloc(), it belongs to the font on success
 */
errno_t type1_open(uint8_t *data, size_t size, outline_t **routline)
{
	type1_t *font;
	size_t pos, n;
	bool hex = true;
	errno_t rc;

	if (size > 6 && data[0] == 128)
		size = remove_headers(data, size);
	pos = find(data, size, 0, "eexec");
	if (pos == SIZE_MAX)
		return EINVAL;
	font = calloc(1, sizeof(type1_t));
	if (font == NULL)
		return ENOMEM;
	font->outline.ops = &type1_ops;
	read_public(font, data, pos);
	pos += 5;
	while (pos < size && is_space(data[pos]))
		++pos;
	font->priv = malloc(size - pos + 1);
	if (font->priv == NULL) {
		type1_destroy(&font->outline);
		return ENOMEM;
	}

	/* The encrypted part can be written as hexadecimal numbers */
	for (size_t i = 0; i < 4 && pos + i < size; i++) {
		int c = data[pos + i];

		if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') ||
		    (c >= 'A' && c <= 'F')))
			hex = false;
	}
	n = 0;
	if (hex) {
		int digits = 0;
		int value = 0;

		for (; pos < size; pos++) {
			int c = data[pos];
			int d = c >= '0' && c <= '9' ? c - '0' :
			    c >= 'a' && c <= 'f' ? c - 'a' + 10 :
			    c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;

			if (d < 0)
				continue;
			value = value << 4 | d;
			if (++digits % 2 == 0)
				font->priv[n++] = value;
		}
	} else {
		n = size - pos;
		memcpy(font->priv, data + pos, n);
	}
	decrypt(font->priv, n, 55665);
	rc = read_private(font, n);
	if (rc != EOK || font->outline.nglyphs < 2) {
		type1_destroy(&font->outline);
		return rc != EOK ? rc : EINVAL;
	}
	font->matrix.a *= glyph_em;
	font->matrix.b *= glyph_em;
	font->matrix.c *= glyph_em;
	font->matrix.d *= glyph_em;
	font->matrix.e *= glyph_em;
	font->matrix.f *= glyph_em;
	font->outline.data = data;
	font->outline.size = size;
	*routline = &font->outline;
	return EOK;
}

/** @}
 */
