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
 * @file Outlines of TrueType fonts
 *
 * Fonts in documents are often incomplete, only tables needed for outlines are
 * required.
 */

#include <mem.h>
#include <stdlib.h>
#include <str.h>
#include <vgfx/path.h>
#include "../private/font.h"

enum {
	max_points = 20000,
	max_parts = 8
};

typedef struct {
	const uint8_t *data;
	size_t size;
} table_t;

typedef struct {
	outline_t outline;
	table_t head;
	table_t loca;
	table_t glyf;
	table_t hmtx;
	table_t post;
	/** Subtables of cmap or empty */
	table_t unicode;
	table_t symbol;
	table_t mac;
	bool long_loca;
	unsigned units;
	unsigned nmetrics;
	/** Contents of a font in the OpenType format with CFF */
	outline_t *cff;
} truetype_t;

typedef struct {
	double x;
	double y;
	bool on;
	bool last;
} point_t;

static unsigned get16(const table_t *t, size_t pos)
{
	return pos + 2 <= t->size ? t->data[pos] << 8 | t->data[pos + 1] : 0;
}

static int get16s(const table_t *t, size_t pos)
{
	return (int16_t) get16(t, pos);
}

static uint32_t get32(const table_t *t, size_t pos)
{
	return (uint32_t) get16(t, pos) << 16 | get16(t, pos + 2);
}

static table_t sub_table(const table_t *t, size_t pos)
{
	table_t sub = { NULL, 0 };

	if (pos < t->size) {
		sub.data = t->data + pos;
		sub.size = t->size - pos;
	}
	return sub;
}

/** Find data of a glyph. */
static table_t find_glyph(const truetype_t *tt, unsigned glyph)
{
	table_t data = { NULL, 0 };
	size_t start, end;

	if (glyph >= tt->outline.nglyphs)
		return data;
	if (tt->long_loca) {
		start = get32(&tt->loca, glyph * 4);
		end = get32(&tt->loca, glyph * 4 + 4);
	} else {
		start = get16(&tt->loca, glyph * 2) * 2;
		end = get16(&tt->loca, glyph * 2 + 2) * 2;
	}
	if (start < end && start < tt->glyf.size) {
		data.data = tt->glyf.data + start;
		data.size = (end < tt->glyf.size ? end : tt->glyf.size) - start;
	}
	return data;
}

/** Add contour of points, some of them are outside of the curve. */
static void add_contour(pen_t *pen, const point_t *p, int n)
{
	double cx = 0, cy = 0;
	double x, y, sx, sy;
	bool control = false;
	int start = 0;

	if (n < 2)
		return;
	while (start < n && !p[start].on)
		++start;
	if (start < n) {
		sx = p[start].x;
		sy = p[start].y;
	} else {
		start = 0;
		sx = (p[0].x + p[n - 1].x) / 2;
		sy = (p[0].y + p[n - 1].y) / 2;
		/* The first point is a control point too */
		start = -1;
	}
	pen_move(pen, sx, sy);
	x = sx;
	y = sy;
	for (int i = 1; i <= n; i++) {
		const point_t *q = &p[(start + i) % n];
		bool on = q->on;
		double nx = q->x;
		double ny = q->y;

		if (i == n && start >= 0) {
			on = true;
			nx = sx;
			ny = sy;
		}
		if (control) {
			double ex = on ? nx : (cx + nx) / 2;
			double ey = on ? ny : (cy + ny) / 2;

			pen_curve(pen, x + (cx - x) * 2 / 3,
			    y + (cy - y) * 2 / 3, ex + (cx - ex) * 2 / 3,
			    ey + (cy - ey) * 2 / 3, ex, ey);
			x = ex;
			y = ey;
		} else if (on) {
			pen_line(pen, nx, ny);
			x = nx;
			y = ny;
		}
		control = !on;
		cx = nx;
		cy = ny;
	}
	if (control) {
		pen_curve(pen, x + (cx - x) * 2 / 3, y + (cy - y) * 2 / 3,
		    sx + (cx - sx) * 2 / 3, sy + (cy - sy) * 2 / 3, sx, sy);
	}
	pen_close(pen);
}

static errno_t load_simple(const table_t *g, int contours, pen_t *pen)
{
	size_t pos = 10 + contours * 2;
	int count = get16(g, pos - 2) + 1;
	point_t *points;
	uint8_t *flags;
	int first = 0;
	int v = 0;

	if (count <= 0 || count > max_points)
		return EINVAL;
	points = calloc(count, sizeof(point_t) + 1);
	if (points == NULL)
		return ENOMEM;
	flags = (uint8_t *) (points + count);
	pos += 2 + get16(g, pos);
	for (int i = 0; i < count && pos < g->size; i++) {
		flags[i] = g->data[pos++];
		if ((flags[i] & 8) != 0 && pos < g->size) {
			for (int n = g->data[pos++]; n > 0 && i + 1 < count;
			    n--, i++)
				flags[i + 1] = flags[i];
		}
	}
	for (int axis = 0; axis < 2; axis++) {
		const int is_short = axis == 0 ? 2 : 4;
		const int same = axis == 0 ? 16 : 32;

		v = 0;
		for (int i = 0; i < count; i++) {
			if ((flags[i] & is_short) != 0) {
				int d = pos < g->size ? g->data[pos++] : 0;

				v += (flags[i] & same) != 0 ? d : -d;
			} else if ((flags[i] & same) == 0) {
				v += get16s(g, pos);
				pos += 2;
			}
			if (axis == 0)
				points[i].x = v;
			else
				points[i].y = v;
			points[i].on = (flags[i] & 1) != 0;
		}
	}
	for (int i = 0; i < contours; i++) {
		int end = get16(g, 10 + i * 2);

		if (end >= count || end < first)
			break;
		add_contour(pen, points + first, end - first + 1);
		first = end + 1;
	}
	free(points);
	return EOK;
}

static errno_t load_glyph(const truetype_t *tt, unsigned glyph, pen_t *pen,
    int level)
{
	table_t g = find_glyph(tt, glyph);
	int contours = get16s(&g, 0);
	size_t pos = 10;
	unsigned flags = 32;

	if (g.size < 10 || contours == 0)
		return EOK;
	if (contours > 0)
		return load_simple(&g, contours, pen);
	if (level >= max_parts)
		return EINVAL;

	/* Glyph made of other ones */
	while ((flags & 32) != 0 && pos + 6 <= g.size) {
		mat_t old = pen->mat;
		mat_t m = { 1, 0, 0, 1, 0, 0 };
		unsigned part;

		flags = get16(&g, pos);
		part = get16(&g, pos + 2);
		pos += 4;
		if ((flags & 1) != 0) {
			m.e = get16s(&g, pos);
			m.f = get16s(&g, pos + 2);
			pos += 4;
		} else {
			m.e = (int8_t) (get16(&g, pos) >> 8);
			m.f = (int8_t) (get16(&g, pos) & 255);
			pos += 2;
		}
		if ((flags & 2) == 0) {
			/* Matching of points is not supported */
			m.e = 0;
			m.f = 0;
		}
		if ((flags & 8) != 0) {
			m.a = get16s(&g, pos) / 16384.0;
			m.d = m.a;
			pos += 2;
		} else if ((flags & 64) != 0) {
			m.a = get16s(&g, pos) / 16384.0;
			m.d = get16s(&g, pos + 2) / 16384.0;
			pos += 4;
		} else if ((flags & 128) != 0) {
			m.a = get16s(&g, pos) / 16384.0;
			m.b = get16s(&g, pos + 2) / 16384.0;
			m.c = get16s(&g, pos + 4) / 16384.0;
			m.d = get16s(&g, pos + 6) / 16384.0;
			pos += 8;
		}
		pen->mat = mat_mul(&m, &old);
		(void) load_glyph(tt, part, pen, level + 1);
		pen->mat = old;
	}
	return EOK;
}

static errno_t tt_glyph(outline_t *outline, unsigned glyph, vgfx_path_t *path)
{
	truetype_t *tt = (truetype_t *) outline;
	double scale = (double) glyph_em / tt->units;
	pen_t pen = { .path = path, .mat = { scale, 0, 0, scale, 0, 0 } };

	if (tt->cff != NULL)
		return tt->cff->ops->glyph(tt->cff, glyph, path);
	return load_glyph(tt, glyph, &pen, 0);
}

static double tt_width(outline_t *outline, unsigned glyph)
{
	truetype_t *tt = (truetype_t *) outline;

	if (tt->nmetrics == 0)
		return -1;
	if (glyph >= tt->nmetrics)
		glyph = tt->nmetrics - 1;
	return get16(&tt->hmtx, glyph * 4) * 1000.0 / tt->units;
}

/** Find glyph in a subtable of cmap. */
static unsigned map_code(const table_t *t, uint32_t code)
{
	unsigned count;

	switch (get16(t, 0)) {
	case 0:
		return code < 256 && 6 + code < t->size ? t->data[6 + code] :
		    0;
	case 4:
		count = get16(t, 6) / 2;
		for (unsigned i = 0; i < count && code <= 0xffff; i++) {
			unsigned start, delta, range;

			if (get16(t, 14 + i * 2) < code)
				continue;
			start = get16(t, 16 + count * 2 + i * 2);
			if (start > code)
				return 0;
			delta = get16(t, 16 + count * 4 + i * 2);
			range = get16(t, 16 + count * 6 + i * 2);
			if (range != 0) {
				unsigned glyph = get16(t, 16 + count * 6 +
				    i * 2 + range + (code - start) * 2);

				return glyph != 0 ? (glyph + delta) & 0xffff :
				    0;
			}
			return (code + delta) & 0xffff;
		}
		return 0;
	case 6:
		if (code >= get16(t, 6) && code - get16(t, 6) < get16(t, 8))
			return get16(t, 10 + (code - get16(t, 6)) * 2);
		return 0;
	case 12:
		for (uint32_t i = 0; i < get32(t, 12) && 16 + i * 12 <
		    t->size; i++) {
			uint32_t start = get32(t, 16 + i * 12);

			if (code >= start && code <= get32(t, 20 + i * 12))
				return get32(t, 24 + i * 12) + code - start;
		}
		return 0;
	default:
		return 0;
	}
}

/** Find glyph for a character.
 *
 * @param known Place to store @c false if the font has no such table
 */
unsigned truetype_map(outline_t *outline, uint32_t unicode, bool *known)
{
	truetype_t *tt = (truetype_t *) outline;

	*known = tt->unicode.data != NULL;
	return *known ? map_code(&tt->unicode, unicode) : 0;
}

bool truetype_has_symbol(outline_t *outline)
{
	return ((truetype_t *) outline)->symbol.data != NULL;
}

/** Find glyph for a code of a font with symbols. */
static unsigned tt_by_code(outline_t *outline, unsigned code)
{
	truetype_t *tt = (truetype_t *) outline;
	unsigned glyph = 0;

	if (tt->symbol.data != NULL) {
		static const unsigned bases[] = { 0xf000, 0, 0xf100, 0xf200 };

		for (int i = 0; i < 4 && glyph == 0; i++)
			glyph = map_code(&tt->symbol, bases[i] + code);
	}
	if (glyph == 0 && tt->mac.data != NULL)
		glyph = map_code(&tt->mac, code);
	if (glyph == 0 && tt->unicode.data != NULL)
		glyph = map_code(&tt->unicode, code);
	if (glyph == 0 && tt->symbol.data == NULL && tt->mac.data == NULL &&
	    tt->unicode.data == NULL && tt->cff != NULL)
		glyph = tt->cff->ops->by_code(tt->cff, code);
	return glyph;
}

/** Find glyph by its name. */
static unsigned tt_by_name(outline_t *outline, const char *name)
{
	truetype_t *tt = (truetype_t *) outline;
	const table_t *t = &tt->post;
	size_t len = str_size(name);
	unsigned count;
	size_t pos;

	if (tt->cff != NULL)
		return tt->cff->ops->by_name(tt->cff, name);
	if (get32(t, 0) != 0x20000)
		return 0;
	count = get16(t, 32);
	pos = 34 + count * 2;
	for (unsigned i = 0; pos < t->size; i++) {
		size_t n = t->data[pos++];

		if (n > t->size - pos)
			break;
		if (n == len && memcmp(t->data + pos, name, n) == 0) {
			for (unsigned g = 0; g < count; g++) {
				if (get16(t, 34 + g * 2) == 258 + i)
					return g;
			}
			return 0;
		}
		pos += n;
	}
	return 0;
}

static unsigned tt_by_cid(outline_t *outline, unsigned cid)
{
	truetype_t *tt = (truetype_t *) outline;

	return tt->cff != NULL ? tt->cff->ops->by_cid(tt->cff, cid) : cid;
}

static void tt_destroy(outline_t *outline)
{
	truetype_t *tt = (truetype_t *) outline;

	if (tt->cff != NULL)
		tt->cff->ops->destroy(tt->cff);
	free(outline->data);
	free(tt);
}

static const outline_ops_t truetype_ops = {
	.glyph = tt_glyph,
	.width = tt_width,
	.by_name = tt_by_name,
	.by_code = tt_by_code,
	.by_cid = tt_by_cid,
	.destroy = tt_destroy
};

/** Open font.
 *
 * @param data File in memory from malloc(), it belongs to the font on success
 */
errno_t truetype_open(uint8_t *data, size_t size, outline_t **routline)
{
	truetype_t *tt = calloc(1, sizeof(truetype_t));
	table_t file = { data, size };
	table_t maxp = { NULL, 0 };
	table_t hhea = { NULL, 0 };
	table_t cmap = { NULL, 0 };
	table_t cff = { NULL, 0 };
	size_t start = 0;
	unsigned count;

	if (tt == NULL)
		return ENOMEM;
	if (size >= 16 && memcmp(data, "ttcf", 4) == 0)
		start = get32(&file, 12);
	count = get16(&file, start + 4);
	for (unsigned i = 0; i < count; i++) {
		const size_t entry = start + 12 + i * 16;
		static const char *names[] = {
			"head", "loca", "glyf", "hmtx", "post", "maxp", "hhea",
			"cmap", "CFF "
		};
		table_t *tables[] = {
			&tt->head, &tt->loca, &tt->glyf, &tt->hmtx, &tt->post,
			&maxp, &hhea, &cmap, &cff
		};
		size_t pos, len;

		if (entry + 16 > size)
			break;
		pos = get32(&file, entry + 8);
		len = get32(&file, entry + 12);
		if (pos >= size)
			continue;
		for (int j = 0; j < 9; j++) {
			if (memcmp(data + entry, names[j], 4) == 0) {
				tables[j]->data = data + pos;
				tables[j]->size = len < size - pos ? len :
				    size - pos;
			}
		}
	}
	tt->units = get16(&tt->head, 18);
	if (tt->units == 0)
		tt->units = 1000;
	tt->long_loca = get16(&tt->head, 50) != 0;
	tt->nmetrics = get16(&hhea, 34);
	if (tt->hmtx.data == NULL)
		tt->nmetrics = 0;
	tt->outline.nglyphs = get16(&maxp, 4);
	if (tt->outline.nglyphs == 0) {
		tt->outline.nglyphs = tt->loca.size / (tt->long_loca ? 4 : 2);
		if (tt->outline.nglyphs > 0)
			tt->outline.nglyphs--;
	}

	count = get16(&cmap, 2);
	for (unsigned i = 0; i < count; i++) {
		unsigned platform = get16(&cmap, 4 + i * 8);
		unsigned encoding = get16(&cmap, 6 + i * 8);
		table_t sub = sub_table(&cmap, get32(&cmap, 8 + i * 8));

		if (platform == 3 && encoding == 0)
			tt->symbol = sub;
		else if (platform == 3 && (encoding == 1 || encoding == 10))
			tt->unicode = sub;
		else if (platform == 0 && tt->unicode.data == NULL &&
		    get16(&sub, 0) != 14)
			tt->unicode = sub;
		else if (platform == 1)
			tt->mac = sub;
	}

	if (tt->glyf.data == NULL && cff.data != NULL) {
		uint8_t *copy = malloc(cff.size);

		if (copy != NULL) {
			memcpy(copy, cff.data, cff.size);
			if (cff_open(copy, cff.size, &tt->cff) != EOK)
				free(copy);
			else
				tt->outline.nglyphs = tt->cff->nglyphs;
		}
	}
	if (tt->cff == NULL && (tt->glyf.data == NULL ||
	    tt->loca.data == NULL)) {
		free(tt);
		return EINVAL;
	}
	tt->outline.ops = &truetype_ops;
	tt->outline.data = data;
	tt->outline.size = size;
	*routline = &tt->outline;
	return EOK;
}

/** @}
 */
