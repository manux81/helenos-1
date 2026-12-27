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
 * @file Outlines of fonts in the Compact Font Format
 */

#include <mem.h>
#include <stdlib.h>
#include <str.h>
#include <vgfx/path.h>
#include "../private/font.h"

enum {
	max_stack = 48,
	max_calls = 10,
	/** Operators executed for one glyph */
	max_steps = 100000,
	std_strings = 391
};

/** Array of data with different sizes */
typedef struct {
	unsigned count;
	const uint8_t *offsets;
	unsigned off_size;
	/** Data start one byte after this */
	const uint8_t *data;
} index_t;

typedef struct {
	index_t subrs;
	double default_width;
	double nominal_width;
} private_t;

typedef struct {
	outline_t outline;
	const uint8_t *end;
	index_t strings;
	index_t gsubrs;
	index_t chars;
	private_t *privates;
	unsigned nprivates;
	/** Parts of a font with more parts */
	const uint8_t *fdselect;
	/** Name or identifier of every glyph */
	uint16_t *charset;
	/** Glyph for every code */
	uint8_t encoding[256];
	bool cid;
	mat_t matrix;
} cff_t;

static unsigned get16(const uint8_t *p)
{
	return p[0] << 8 | p[1];
}

static size_t get_offset(const index_t *index, unsigned i)
{
	const uint8_t *p = index->offsets + i * index->off_size;
	size_t v = 0;

	for (unsigned j = 0; j < index->off_size; j++)
		v = v << 8 | p[j];
	return v;
}

/** Read index.
 *
 * @return Position after it or @c NULL if it is not valid
 */
static const uint8_t *read_index(const uint8_t *p, const uint8_t *end,
    index_t *index)
{
	size_t last;

	index->count = 0;
	if (p == NULL || end - p < 2)
		return NULL;
	index->count = get16(p);
	if (index->count == 0)
		return p + 2;
	if (end - p < 4 || p[2] < 1 || p[2] > 4 ||
	    (size_t) (end - p) < 3 + (index->count + 1) * (size_t) p[2]) {
		index->count = 0;
		return NULL;
	}
	index->off_size = p[2];
	index->offsets = p + 3;
	index->data = p + 3 + (index->count + 1) * index->off_size - 1;
	last = get_offset(index, index->count);
	if (last < 1 || last > (size_t) (end - index->data)) {
		index->count = 0;
		return NULL;
	}
	return index->data + last;
}

static const uint8_t *get_item(const index_t *index, unsigned i, size_t *size)
{
	size_t start, end;

	*size = 0;
	if (i >= index->count)
		return NULL;
	start = get_offset(index, i);
	end = get_offset(index, i + 1);
	if (start < 1 || end < start || end > get_offset(index, index->count))
		return NULL;
	*size = end - start;
	return index->data + start;
}

/** Find values of an operator in a dictionary.
 *
 * @param op Operator, the ones with two bytes are 0xc00 + the second byte
 * @return Number of values or zero
 */
static unsigned dict_find(const uint8_t *p, size_t size, unsigned op,
    double *values, unsigned max)
{
	const uint8_t *end = p + size;
	double v[max_stack];
	unsigned n = 0;

	while (p != NULL && p < end) {
		int b = *p++;

		if (b <= 21) {
			unsigned found = b;

			if (b == 12 && p < end)
				found = 0xc00 | *p++;
			if (found == op) {
				n = n < max ? n : max;
				memcpy(values, v, n * sizeof(double));
				return n;
			}
			n = 0;
			continue;
		}
		if (n == max_stack)
			n = 0;
		if (b == 28 && end - p >= 2) {
			v[n++] = (int16_t) get16(p);
			p += 2;
		} else if (b == 29 && end - p >= 4) {
			v[n++] = (int32_t) ((uint32_t) get16(p) << 16 |
			    get16(p + 2));
			p += 4;
		} else if (b == 30) {
			char text[32];
			size_t len = 0;
			bool done = false;
			double value = 0, unit = 1;
			int exp = 0, esign = 1;
			bool minus = false, frac = false, isexp = false;

			while (p < end && !done) {
				int byte = *p++;

				for (int s = 4; s >= 0 && !done; s -= 4) {
					int d = byte >> s & 15;

					if (d == 15)
						done = true;
					else if (len < sizeof(text))
						text[len++] = d;
				}
			}
			for (size_t i = 0; i < len; i++) {
				int d = text[i];

				if (d == 14) {
					minus = true;
				} else if (d == 10) {
					frac = true;
				} else if (d == 11 || d == 12) {
					isexp = true;
					esign = d == 12 ? -1 : 1;
				} else if (d < 10 && isexp) {
					exp = exp < 100 ? exp * 10 + d : exp;
				} else if (d < 10 && frac) {
					unit /= 10;
					value += d * unit;
				} else if (d < 10) {
					value = value * 10 + d;
				}
			}
			for (; exp > 0; exp--)
				value = esign > 0 ? value * 10 : value / 10;
			v[n++] = minus ? -value : value;
		} else if (b >= 32 && b <= 246) {
			v[n++] = b - 139;
		} else if (b >= 247 && b <= 250 && p < end) {
			v[n++] = (b - 247) * 256 + *p++ + 108;
		} else if (b >= 251 && b <= 254 && p < end) {
			v[n++] = -(b - 251) * 256 - *p++ - 108;
		}
	}
	return 0;
}

static void read_private(cff_t *cff, const uint8_t *dict, size_t size,
    private_t *priv)
{
	double v[2];
	const uint8_t *p;
	size_t len;

	if (dict_find(dict, size, 18, v, 2) < 2 || v[0] < 0 || v[1] < 0 ||
	    v[1] >= cff->outline.size ||
	    v[0] > cff->outline.size - v[1])
		return;
	p = cff->outline.data + (size_t) v[1];
	len = v[0];
	if (dict_find(p, len, 20, v, 1) == 1)
		priv->default_width = v[0];
	if (dict_find(p, len, 21, v, 1) == 1)
		priv->nominal_width = v[0];
	if (dict_find(p, len, 19, v, 1) == 1 && v[0] > 0 &&
	    v[0] < cff->end - p)
		(void) read_index(p + (size_t) v[0], cff->end, &priv->subrs);
}

/** Get part of the font to which a glyph belongs. */
static const private_t *get_private(const cff_t *cff, unsigned glyph)
{
	const uint8_t *p = cff->fdselect;
	unsigned fd = 0;

	if (p != NULL && p < cff->end) {
		if (p[0] == 0) {
			if (glyph + 1 < (size_t) (cff->end - p))
				fd = p[1 + glyph];
		} else if (p[0] == 3 && cff->end - p >= 5) {
			unsigned count = get16(p + 1);

			for (unsigned i = 0; i < count &&
			    cff->end - p >= 8 + i * 3; i++) {
				if (glyph >= get16(p + 3 + i * 3) &&
				    glyph < get16(p + 6 + i * 3)) {
					fd = p[5 + i * 3];
					break;
				}
			}
		}
	}
	return &cff->privates[fd < cff->nprivates ? fd : 0];
}

/** State of a program for one glyph */
typedef struct {
	const cff_t *cff;
	const private_t *priv;
	pen_t pen;
	double stack[max_stack];
	int n;
	double x;
	double y;
	int hints;
	bool have_width;
	double width;
	int steps;
	/** Program ended */
	bool done;
} run_t;

static void move(run_t *run, double dx, double dy)
{
	run->x += dx;
	run->y += dy;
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

/** The first operator can be preceded by the width. */
static int take_width(run_t *run, bool present)
{
	if (run->have_width)
		return 0;
	run->have_width = true;
	if (present && run->n > 0) {
		run->width = run->priv->nominal_width + run->stack[0];
		return 1;
	}
	run->width = run->priv->default_width;
	return 0;
}

static errno_t load_chars(run_t *run, unsigned glyph, int level);

static errno_t execute(run_t *run, const uint8_t *p, size_t size, int level)
{
	const uint8_t *end = p + size;
	double *s = run->stack;

	if (p == NULL || level > max_calls)
		return EINVAL;
	while (p < end && !run->done) {
		int b = *p++;
		const index_t *subrs;
		const uint8_t *sub;
		size_t len;
		int i, n;
		double d;
		bool flag;

		if (++run->steps > max_steps)
			return ELIMIT;
		if (b >= 32 || b == 28) {
			double v;

			if (b == 28) {
				if (end - p < 2)
					return EINVAL;
				v = (int16_t) get16(p);
				p += 2;
			} else if (b <= 246) {
				v = b - 139;
			} else if (b == 255) {
				if (end - p < 4)
					return EINVAL;
				v = (int32_t) ((uint32_t) get16(p) << 16 |
				    get16(p + 2)) / 65536.0;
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

		n = run->n;
		run->n = 0;
		switch (b) {
		case 1:		/* hstem */
		case 3:		/* vstem */
		case 18:	/* hstemhm */
		case 23:	/* vstemhm */
			run->n = n;
			(void) take_width(run, n % 2 != 0);
			run->n = 0;
			run->hints += n / 2;
			break;
		case 19:	/* hintmask */
		case 20:	/* cntrmask */
			run->n = n;
			(void) take_width(run, n % 2 != 0);
			run->n = 0;
			run->hints += n / 2;
			p += (run->hints + 7) / 8;
			break;
		case 21:	/* rmoveto */
			run->n = n;
			(void) take_width(run, n > 2);
			run->n = 0;
			if (n >= 2)
				move(run, s[n - 2], s[n - 1]);
			break;
		case 22:	/* hmoveto */
			run->n = n;
			(void) take_width(run, n > 1);
			run->n = 0;
			if (n >= 1)
				move(run, s[n - 1], 0);
			break;
		case 4:		/* vmoveto */
			run->n = n;
			(void) take_width(run, n > 1);
			run->n = 0;
			if (n >= 1)
				move(run, 0, s[n - 1]);
			break;
		case 5:		/* rlineto */
			for (i = 0; i + 1 < n; i += 2)
				line(run, s[i], s[i + 1]);
			break;
		case 6:		/* hlineto */
		case 7:		/* vlineto */
			flag = b == 6;
			for (i = 0; i < n; i++, flag = !flag)
				line(run, flag ? s[i] : 0, flag ? 0 : s[i]);
			break;
		case 8:		/* rrcurveto */
			for (i = 0; i + 5 < n; i += 6)
				curve(run, s[i], s[i + 1], s[i + 2], s[i + 3],
				    s[i + 4], s[i + 5]);
			break;
		case 24:	/* rcurveline */
			for (i = 0; i + 7 < n; i += 6)
				curve(run, s[i], s[i + 1], s[i + 2], s[i + 3],
				    s[i + 4], s[i + 5]);
			if (i + 1 < n)
				line(run, s[i], s[i + 1]);
			break;
		case 25:	/* rlinecurve */
			for (i = 0; i + 7 < n; i += 2)
				line(run, s[i], s[i + 1]);
			if (i + 5 < n)
				curve(run, s[i], s[i + 1], s[i + 2], s[i + 3],
				    s[i + 4], s[i + 5]);
			break;
		case 26:	/* vvcurveto */
			i = n % 4 != 0 ? 1 : 0;
			d = i != 0 ? s[0] : 0;
			for (; i + 3 < n; i += 4, d = 0)
				curve(run, d, s[i], s[i + 1], s[i + 2], 0,
				    s[i + 3]);
			break;
		case 27:	/* hhcurveto */
			i = n % 4 != 0 ? 1 : 0;
			d = i != 0 ? s[0] : 0;
			for (; i + 3 < n; i += 4, d = 0)
				curve(run, s[i], d, s[i + 1], s[i + 2],
				    s[i + 3], 0);
			break;
		case 30:	/* vhcurveto */
		case 31:	/* hvcurveto */
			flag = b == 31;
			for (i = 0; i + 3 < n; i += 4, flag = !flag) {
				d = n - i == 5 ? s[i + 4] : 0;
				if (flag)
					curve(run, s[i], 0, s[i + 1], s[i + 2],
					    d, s[i + 3]);
				else
					curve(run, 0, s[i], s[i + 1], s[i + 2],
					    s[i + 3], d);
			}
			break;
		case 10:	/* callsubr */
		case 29:	/* callgsubr */
			if (n < 1)
				return EINVAL;
			run->n = n - 1;
			subrs = b == 10 ? &run->priv->subrs :
			    &run->cff->gsubrs;
			i = s[n - 1] + (subrs->count < 1240 ? 107 :
			    subrs->count < 33900 ? 1131 : 32768);
			if (i < 0)
				return EINVAL;
			sub = get_item(subrs, i, &len);
			if (sub == NULL ||
			    execute(run, sub, len, level + 1) != EOK)
				return EINVAL;
			break;
		case 11:	/* return */
			run->n = n;
			return EOK;
		case 14:	/* endchar */
			run->n = n;
			i = take_width(run, n == 1 || n == 5);
			run->n = 0;
			pen_close(&run->pen);
			if (n - i >= 4) {
				/* Letter with an accent */
				double ax = s[i];
				double ay = s[i + 1];
				const char *base = standard_name(s[i + 2]);
				const char *accent = standard_name(s[i + 3]);
				outline_t *out = (outline_t *) run->cff;

				if (base != NULL && accent != NULL) {
					run->x = 0;
					run->y = 0;
					(void) load_chars(run, out->ops->
					    by_name(out, base), level + 1);
					run->done = false;
					run->n = 0;
					run->x = ax;
					run->y = ay;
					(void) load_chars(run, out->ops->
					    by_name(out, accent), level + 1);
				}
			}
			run->done = true;
			return EOK;
		case 12:
			if (p >= end)
				return EINVAL;
			b = *p++;
			if (b == 34 && n >= 7) {	/* hflex */
				curve(run, s[0], 0, s[1], s[2], s[3], 0);
				curve(run, s[4], 0, s[5], -s[2], s[6], 0);
			} else if (b == 35 && n >= 12) {	/* flex */
				curve(run, s[0], s[1], s[2], s[3], s[4], s[5]);
				curve(run, s[6], s[7], s[8], s[9], s[10],
				    s[11]);
			} else if (b == 36 && n >= 9) {	/* hflex1 */
				curve(run, s[0], s[1], s[2], s[3], s[4], 0);
				curve(run, s[5], 0, s[6], s[7], s[8],
				    -(s[1] + s[3] + s[7]));
			} else if (b == 37 && n >= 11) {	/* flex1 */
				double dx = s[0] + s[2] + s[4] + s[6] + s[8];
				double dy = s[1] + s[3] + s[5] + s[7] + s[9];
				bool horiz = dx * dx > dy * dy;

				curve(run, s[0], s[1], s[2], s[3], s[4], s[5]);
				curve(run, s[6], s[7], s[8], s[9],
				    horiz ? s[10] : -dx,
				    horiz ? -dy : s[10]);
			}
			break;
		default:
			break;
		}
	}
	return EOK;
}

static errno_t load_chars(run_t *run, unsigned glyph, int level)
{
	size_t size;
	const uint8_t *p = get_item(&run->cff->chars, glyph, &size);

	return execute(run, p, size, level);
}

static errno_t cff_glyph(outline_t *outline, unsigned glyph, vgfx_path_t *path)
{
	cff_t *cff = (cff_t *) outline;
	run_t run = { .cff = cff, .priv = get_private(cff, glyph) };

	run.pen.path = path;
	run.pen.mat = cff->matrix;
	(void) load_chars(&run, glyph, 0);
	pen_close(&run.pen);
	return EOK;
}

static double cff_width(outline_t *outline, unsigned glyph)
{
	cff_t *cff = (cff_t *) outline;
	run_t run = { .cff = cff, .priv = get_private(cff, glyph) };

	run.width = -1;
	(void) load_chars(&run, glyph, 0);
	return run.width * cff->matrix.a * 1000 / glyph_em;
}

/** Compare name of a glyph. */
static bool is_string(const cff_t *cff, unsigned sid, const char *name)
{
	const uint8_t *p;
	size_t size;

	if (sid < std_strings)
		return str_cmp(cff_string(sid), name) == 0;
	p = get_item(&cff->strings, sid - std_strings, &size);
	return p != NULL && size == str_size(name) &&
	    memcmp(p, name, size) == 0;
}

static unsigned cff_by_name(outline_t *outline, const char *name)
{
	cff_t *cff = (cff_t *) outline;

	if (cff->cid)
		return 0;
	for (unsigned i = 1; i < outline->nglyphs; i++) {
		if (is_string(cff, cff->charset[i], name))
			return i;
	}
	return 0;
}

static unsigned cff_by_code(outline_t *outline, unsigned code)
{
	return code < 256 ? ((cff_t *) outline)->encoding[code] : 0;
}

static unsigned cff_by_cid(outline_t *outline, unsigned cid)
{
	cff_t *cff = (cff_t *) outline;

	if (!cff->cid)
		return cid;
	for (unsigned i = 0; i < outline->nglyphs; i++) {
		if (cff->charset[i] == cid)
			return i;
	}
	return 0;
}

bool cff_is_cid(outline_t *outline)
{
	return ((cff_t *) outline)->cid;
}

static void cff_destroy(outline_t *outline)
{
	cff_t *cff = (cff_t *) outline;

	free(cff->charset);
	free(cff->privates);
	free(outline->data);
	free(cff);
}

static const outline_ops_t cff_ops = {
	.glyph = cff_glyph,
	.width = cff_width,
	.by_name = cff_by_name,
	.by_code = cff_by_code,
	.by_cid = cff_by_cid,
	.destroy = cff_destroy
};

static void read_charset(cff_t *cff, size_t offset)
{
	const uint8_t *p = cff->outline.data + offset;
	unsigned count = cff->outline.nglyphs;
	unsigned i = 1;
	int format;

	if (offset <= 2 || offset >= cff->outline.size) {
		/* Predefined, the first one has names in the usual order */
		for (; i < count; i++)
			cff->charset[i] = i;
		return;
	}
	format = *p++;
	while (i < count) {
		unsigned first, left;

		if (cff->end - p < (format == 0 ? 2 : format == 1 ? 3 : 4))
			break;
		first = get16(p);
		p += 2;
		left = format == 0 ? 0 : format == 1 ? p[0] : get16(p);
		p += format == 0 ? 0 : format == 1 ? 1 : 2;
		for (unsigned j = 0; j <= left && i < count; j++)
			cff->charset[i++] = first + j;
	}
}

static void read_encoding(cff_t *cff, size_t offset)
{
	const uint8_t *p = cff->outline.data + offset;
	int format, count;
	unsigned glyph = 1;

	if (offset <= 1 || offset >= cff->outline.size) {
		for (unsigned i = 0; i < 256; i++) {
			const char *name = standard_name(i);

			if (name != NULL)
				cff->encoding[i] = cff_by_name(&cff->outline,
				    name);
		}
		return;
	}
	if (cff->end - p < 2)
		return;
	format = *p++;
	count = *p++;
	for (int i = 0; i < count; i++) {
		if ((format & 127) == 0) {
			if (p >= cff->end)
				return;
			cff->encoding[*p++] = glyph++;
		} else {
			if (cff->end - p < 2)
				return;
			for (int j = 0; j <= p[1]; j++)
				cff->encoding[(p[0] + j) & 255] = glyph++;
			p += 2;
		}
	}
	if ((format & 128) != 0 && p < cff->end) {
		count = *p++;
		for (int i = 0; i < count && cff->end - p >= 3; i++, p += 3) {
			for (unsigned g = 1; g < cff->outline.nglyphs; g++) {
				if (cff->charset[g] == get16(p + 1))
					cff->encoding[p[0]] = g;
			}
		}
	}
}

/** Open font.
 *
 * @param data File in memory from malloc(), it belongs to the font on success
 */
errno_t cff_open(uint8_t *data, size_t size, outline_t **routline)
{
	cff_t *cff = calloc(1, sizeof(cff_t));
	const uint8_t *p;
	const uint8_t *top;
	size_t top_size;
	index_t names, tops;
	double v[6];

	if (cff == NULL)
		return ENOMEM;
	cff->outline.ops = &cff_ops;
	cff->outline.data = data;
	cff->outline.size = size;
	cff->end = data + size;
	if (size < 8 || data[0] != 1 || data[2] >= size)
		goto invalid;
	p = read_index(data + data[2], cff->end, &names);
	p = read_index(p, cff->end, &tops);
	p = read_index(p, cff->end, &cff->strings);
	(void) read_index(p, cff->end, &cff->gsubrs);
	top = get_item(&tops, 0, &top_size);
	if (top == NULL || dict_find(top, top_size, 17, v, 1) != 1 ||
	    v[0] < 0 || v[0] >= size)
		goto invalid;
	(void) read_index(data + (size_t) v[0], cff->end, &cff->chars);
	cff->outline.nglyphs = cff->chars.count;
	if (cff->chars.count == 0)
		goto invalid;

	cff->matrix = (mat_t) { 0.001, 0, 0, 0.001, 0, 0 };
	if (dict_find(top, top_size, 0xc07, v, 6) == 6 && v[0] != 0)
		cff->matrix = (mat_t) { v[0], v[1], v[2], v[3], v[4], v[5] };

	cff->charset = calloc(cff->outline.nglyphs, sizeof(uint16_t));
	if (cff->charset == NULL)
		goto no_memory;
	cff->cid = dict_find(top, top_size, 0xc1e, v, 3) == 3;
	read_charset(cff, dict_find(top, top_size, 15, v, 1) == 1 &&
	    v[0] > 0 ? v[0] : 0);

	if (cff->cid) {
		index_t fds;

		fds.count = 0;
		if (dict_find(top, top_size, 0xc24, v, 1) == 1 && v[0] > 0 &&
		    v[0] < size)
			(void) read_index(data + (size_t) v[0], cff->end,
			    &fds);
		if (dict_find(top, top_size, 0xc25, v, 1) == 1 && v[0] > 0 &&
		    v[0] < size)
			cff->fdselect = data + (size_t) v[0];
		cff->nprivates = fds.count > 0 ? fds.count : 1;
		cff->privates = calloc(cff->nprivates, sizeof(private_t));
		if (cff->privates == NULL)
			goto no_memory;
		for (unsigned i = 0; i < fds.count; i++) {
			size_t len;
			const uint8_t *fd = get_item(&fds, i, &len);

			read_private(cff, fd, len, &cff->privates[i]);
			/* The scale can be only in the parts */
			if (i == 0 && dict_find(top, top_size, 0xc07, v, 6) !=
			    6 && dict_find(fd, len, 0xc07, v, 6) == 6 &&
			    v[0] != 0)
				cff->matrix = (mat_t) { v[0], v[1], v[2], v[3],
				    v[4], v[5] };
		}
	} else {
		cff->nprivates = 1;
		cff->privates = calloc(1, sizeof(private_t));
		if (cff->privates == NULL)
			goto no_memory;
		read_private(cff, top, top_size, cff->privates);
		read_encoding(cff, dict_find(top, top_size, 16, v, 1) == 1 &&
		    v[0] > 0 ? v[0] : 0);
	}
	cff->matrix.a *= glyph_em;
	cff->matrix.b *= glyph_em;
	cff->matrix.c *= glyph_em;
	cff->matrix.d *= glyph_em;
	cff->matrix.e *= glyph_em;
	cff->matrix.f *= glyph_em;
	*routline = &cff->outline;
	return EOK;
invalid:
	free(cff);
	return EINVAL;
no_memory:
	free(cff->charset);
	free(cff->privates);
	free(cff);
	return ENOMEM;
}

/** @}
 */
