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
 * @file Ligatures of fonts
 *
 * Fonts with icons draw a picture instead of its name, for example "search".
 */

#include <mem.h>
#include <stdlib.h>
#include <str.h>
#include <vgfx/font.h>
#include "webfont.h"

enum {
	ligatures_max = 20000,
	/** Glyphs in one ligature */
	parts_max = 64,
	lookup_ligature = 4,
	lookup_extension = 7
};

typedef struct {
	uint16_t first;
	uint16_t glyph;
	/** Glyphs after the first one */
	uint16_t count;
	uint32_t rest;
	/** Order in the font, the first one which fits is used */
	uint32_t number;
} ligature_t;

struct ligatures {
	ligature_t *items;
	size_t count;
	/** Copy of glyphs of all ligatures */
	uint16_t *parts;
	size_t nparts;
	/** Widths of glyphs in 1/1000 of the size of the font */
	uint16_t *widths;
	size_t nwidths;
	/** How much lower the text has to be, in 1/1000 of its size */
	int shift;
};

/** Part of the font, nothing outside of it is read */
typedef struct {
	const uint8_t *data;
	size_t size;
} area_t;

static uint32_t at16(area_t a, size_t pos)
{
	return pos + 2 <= a.size ? get16(a.data + pos) : 0;
}

static area_t inside(area_t a, size_t pos)
{
	return pos < a.size ? (area_t) { a.data + pos, a.size - pos } :
	    (area_t) { a.data, 0 };
}

static area_t find_table(const uint8_t *data, size_t size, const char *tag)
{
	size_t count = get16(data + 4);

	for (size_t i = 0; i < count && 28 + 16 * i <= size; i++) {
		const uint8_t *entry = data + 12 + 16 * i;
		size_t pos = get32(entry + 8);
		size_t length = get32(entry + 12);

		if (memcmp(entry, tag, 4) == 0 && pos <= size &&
		    length <= size - pos)
			return (area_t) { data + pos, length };
	}
	return (area_t) { data, 0 };
}

/** Add ligatures which begin with one glyph. */
static bool add_set(ligatures_t *l, area_t set, uint16_t first)
{
	size_t count = at16(set, 0);

	for (size_t i = 0; i < count && l->count < ligatures_max; i++) {
		area_t a = inside(set, at16(set, 2 + 2 * i));
		size_t parts = at16(a, 2);
		ligature_t *items;
		uint16_t *more;

		if (parts < 2 || parts > parts_max || 2 + 2 * parts > a.size)
			continue;
		items = realloc(l->items, (l->count + 1) * sizeof(ligature_t));
		if (items == NULL)
			return false;
		l->items = items;
		more = realloc(l->parts, (l->nparts + parts) *
		    sizeof(uint16_t));
		if (more == NULL)
			return false;
		l->parts = more;
		l->items[l->count] = (ligature_t) {
			.first = first,
			.glyph = at16(a, 0),
			.count = parts - 1,
			.rest = l->nparts,
			.number = l->count
		};
		l->count++;
		for (size_t j = 0; j + 1 < parts; j++)
			l->parts[l->nparts++] = at16(a, 4 + 2 * j);
	}
	return true;
}

/** Add a table of ligatures, its first glyphs are in the coverage. */
static bool add_subtable(ligatures_t *l, area_t a)
{
	area_t cover = inside(a, at16(a, 2));
	size_t sets = at16(a, 4);
	size_t count = at16(cover, 2);
	size_t n = 0;

	if (at16(a, 0) != 1)
		return true;
	for (size_t i = 0; i < count && n < sets; i++) {
		uint32_t from, to;

		if (at16(cover, 0) == 1) {
			from = to = at16(cover, 4 + 2 * i);
		} else {
			from = at16(cover, 4 + 6 * i);
			to = at16(cover, 6 + 6 * i);
		}
		for (uint32_t g = from; g <= to && n < sets; g++, n++) {
			if (!add_set(l, inside(a, at16(a, 6 + 2 * n)), g))
				return false;
		}
	}
	return true;
}

static bool add_lookup(ligatures_t *l, area_t lookup)
{
	size_t count = at16(lookup, 4);

	for (size_t i = 0; i < count; i++) {
		area_t a = inside(lookup, at16(lookup, 6 + 2 * i));
		uint32_t type = at16(lookup, 0);

		if (type == lookup_extension && a.size >= 8) {
			type = at16(a, 2);
			a = inside(a, get32(a.data + 4));
		}
		if (type == lookup_ligature && !add_subtable(l, a))
			return false;
	}
	return true;
}

static int compare(const void *pa, const void *pb)
{
	const ligature_t *a = pa;
	const ligature_t *b = pb;

	if (a->first != b->first)
		return a->first < b->first ? -1 : 1;
	return a->number < b->number ? -1 : a->number > b->number;
}

static bool read_widths(ligatures_t *l, const uint8_t *data, size_t size)
{
	area_t head = find_table(data, size, "head");
	area_t hhea = find_table(data, size, "hhea");
	area_t hmtx = find_table(data, size, "hmtx");
	uint32_t em = at16(head, 18);
	size_t count = at16(hhea, 34);

	if (em == 0 || count == 0 || 4 * count > hmtx.size)
		return false;
	l->widths = malloc(count * sizeof(uint16_t));
	if (l->widths == NULL)
		return false;
	for (size_t i = 0; i < count; i++)
		l->widths[i] = at16(hmtx, 4 * i) * 1000 / em;
	l->nwidths = count;
	/* NetSurf expects a quarter of a line below letters, but pictures
	 * can take the whole line
	 */
	if (at16(hhea, 6) == 0)
		l->shift = 250;
	return true;
}

static void ligatures_free(ligatures_t *l)
{
	free(l->items);
	free(l->parts);
	free(l->widths);
	free(l);
}

/** Read ligatures of a font which should be used always.
 *
 * @return @c NULL if there are none
 */
ligatures_t *ligatures_read(const uint8_t *data, size_t size)
{
	area_t gsub = find_table(data, size, "GSUB");
	area_t features = inside(gsub, at16(gsub, 6));
	area_t lookups = inside(gsub, at16(gsub, 8));
	size_t nlookups = at16(lookups, 0);
	size_t nfeatures = at16(features, 0);
	bool *used = calloc(nlookups + 1, sizeof(bool));
	ligatures_t *l = calloc(1, sizeof(ligatures_t));
	bool good = used != NULL && l != NULL && gsub.size >= 10;

	/* The same feature is there for every language */
	for (size_t i = 0; good && i < nfeatures &&
	    8 + 6 * i <= features.size; i++) {
		area_t f = inside(features, at16(features, 6 + 6 * i));
		size_t count = at16(f, 2);

		if (memcmp(features.data + 2 + 6 * i, "liga", 4) != 0 &&
		    memcmp(features.data + 2 + 6 * i, "rlig", 4) != 0)
			continue;
		for (size_t j = 0; j < count; j++) {
			size_t n = at16(f, 4 + 2 * j);

			if (n < nlookups)
				used[n] = true;
		}
	}
	for (size_t i = 0; good && i < nlookups; i++) {
		if (used[i])
			good = add_lookup(l, inside(lookups, at16(lookups,
			    2 + 2 * i)));
	}
	free(used);
	if (good && l->count > 0 && read_widths(l, data, size)) {
		qsort(l->items, l->count, sizeof(ligature_t), compare);
		return l;
	}
	if (l != NULL)
		ligatures_free(l);
	return NULL;
}

/** Find how much lower the text has to be, in 1/1000 of its size. */
int ligatures_shift(const ligatures_t *l)
{
	return l->shift;
}

/** Find a ligature at the start of a text.
 *
 * @param pos   Position after the first letter, moved after the ligature
 * @param glyph The first glyph, changed to the ligature
 */
void ligatures_apply(const ligatures_t *l, vgfx_font_t *font, const char *text,
    size_t size, size_t *pos, vgfx_glyph_t *glyph)
{
	uint16_t next[parts_max];
	size_t ends[parts_max];
	size_t known = 0;
	size_t from = 0, to = l->count;

	while (from < to) {
		size_t middle = (from + to) / 2;

		if (l->items[middle].first < glyph->glyph)
			from = middle + 1;
		else
			to = middle;
	}
	for (; from < l->count && l->items[from].first == glyph->glyph;
	    from++) {
		const ligature_t *item = &l->items[from];
		const uint16_t *rest = l->parts + item->rest;
		size_t n = 0;

		for (; n < item->count; n++) {
			if (n == known) {
				size_t end = known > 0 ? ends[known - 1] : *pos;
				vgfx_glyph_t g;

				if (end >= size || vgfx_font_map(font,
				    str_decode(text, &end, size), &g) != EOK)
					break;
				next[known] = g.glyph;
				ends[known++] = end;
			}
			if (next[n] != rest[n])
				break;
		}
		if (n < item->count)
			continue;
		*pos = ends[n - 1];
		glyph->glyph = item->glyph;
		glyph->width = l->widths[item->glyph < l->nwidths ?
		    item->glyph : l->nwidths - 1];
		return;
	}
}

/** @}
 */
