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

/** @addtogroup libvgfx
 * @{
 */
/**
 * @file Subset of a TrueType font
 *
 * A complete font has hundreds of kilobytes and a page needs a few dozen of
 * its glyphs. The subset keeps numbers of glyphs, but only the used ones have
 * an outline, and it has only the tables that PDF needs.
 */

#include <errno.h>
#include <mem.h>
#include <stdbool.h>
#include <stdlib.h>
#include "../private/sfnt.h"

enum {
	/** Flags of a part of a composite glyph */
	part_words = 0x0001,
	part_scale = 0x0008,
	part_more = 0x0020,
	part_xy_scale = 0x0040,
	part_two_by_two = 0x0080
};

typedef struct {
	const uint8_t *data;
	size_t size;
} table_t;

static uint32_t get16(const uint8_t *p)
{
	return (p[0] << 8) | p[1];
}

static uint32_t get32(const uint8_t *p)
{
	return (get16(p) << 16) | get16(p + 2);
}

static void put16(uint8_t *p, uint32_t v)
{
	p[0] = v >> 8;
	p[1] = v;
}

static void put32(uint8_t *p, uint32_t v)
{
	put16(p, v >> 16);
	put16(p + 2, v);
}

/** Find table of a font. */
static bool find_table(const uint8_t *font, size_t size, const char *tag,
    size_t min, table_t *table)
{
	size_t count = get16(font + 4);

	for (size_t i = 0; i < count && 12 + 16 * (i + 1) <= size; i++) {
		const uint8_t *entry = font + 12 + 16 * i;
		size_t off = get32(entry + 8);
		size_t len = get32(entry + 12);

		if (memcmp(entry, tag, 4) != 0)
			continue;
		if (off > size || len > size - off || len < min)
			return false;
		table->data = font + off;
		table->size = len;
		return true;
	}

	return false;
}

/** Find outline of a glyph.
 *
 * @return @c false if it is not valid
 */
static bool find_glyph(const table_t *loca, const table_t *glyf, bool longs,
    size_t glyph, table_t *res)
{
	size_t start, end;

	if (longs) {
		start = get32(loca->data + 4 * glyph);
		end = get32(loca->data + 4 * glyph + 4);
	} else {
		start = 2 * get16(loca->data + 2 * glyph);
		end = 2 * get16(loca->data + 2 * glyph + 2);
	}

	if (start > end || end > glyf->size)
		return false;
	res->data = glyf->data + start;
	res->size = end - start;
	return true;
}

/** Mark glyphs of which a composite glyph consists.
 *
 * @return @c true if any of them was not marked yet
 */
static bool mark_parts(const table_t *glyph, size_t nglyphs, uint8_t *used)
{
	size_t pos = 10;
	uint32_t flags = part_more;
	bool changed = false;

	if (glyph->size < 10 || (int16_t) get16(glyph->data) >= 0)
		return false;

	while ((flags & part_more) != 0 && pos + 4 <= glyph->size) {
		size_t part = get16(glyph->data + pos + 2);

		flags = get16(glyph->data + pos);
		pos += (flags & part_words) != 0 ? 8 : 6;
		if ((flags & part_scale) != 0)
			pos += 2;
		else if ((flags & part_xy_scale) != 0)
			pos += 4;
		else if ((flags & part_two_by_two) != 0)
			pos += 8;

		if (part < nglyphs && used[part] == 0) {
			used[part] = 1;
			changed = true;
		}
	}

	return changed;
}

/** Create a font only with the used glyphs.
 *
 * @param font TrueType font
 * @param size Size of the font
 * @param used Array with 65536 items, those of used glyphs are not zero.
 *             Glyphs of which they consist are added.
 * @param rdata Place to store the new font, to be freed by the caller
 * @param rsize Place to store its size
 * @return EOK on success, ENOTSUP if the font is not valid or of a different
 *         kind, ENOMEM if out of memory
 */
errno_t vgfx_sfnt_subset(const uint8_t *font, size_t size, uint8_t *used,
    uint8_t **rdata, size_t *rsize)
{
	/* Tables have to be ordered by name */
	static const char *const tags[] = {
		"cvt ", "fpgm", "glyf", "head", "hhea", "hmtx", "loca", "maxp",
		"prep"
	};
	enum {
		ntags = sizeof(tags) / sizeof(tags[0]),
		tag_glyf = 2,
		tag_head = 3,
		tag_loca = 6,
		tag_maxp = 7
	};
	table_t tables[ntags];
	table_t glyph;
	size_t nglyphs, total, pos;
	unsigned count = 0;
	bool longs, again;
	uint8_t *data, *loca, *entry;

	if (size < 12 || get32(font) != 0x00010000)
		return ENOTSUP;

	for (size_t i = 0; i < ntags; i++) {
		tables[i] = (table_t) { NULL, 0 };
		if (find_table(font, size, tags[i], i == tag_head ? 54 : i ==
		    tag_maxp ? 6 : 1, &tables[i]))
			++count;
		else if (i >= tag_glyf && i <= tag_maxp)
			return ENOTSUP;
	}

	nglyphs = get16(tables[tag_maxp].data + 4);
	longs = get16(tables[tag_head].data + 50) != 0;
	if (tables[tag_loca].size < (nglyphs + 1) * (longs ? 4 : 2))
		return ENOTSUP;

	used[0] = 1;
	do {
		again = false;
		for (size_t i = 0; i < nglyphs; i++) {
			if (used[i] == 0)
				continue;
			if (!find_glyph(&tables[tag_loca], &tables[tag_glyf],
			    longs, i, &glyph))
				return ENOTSUP;
			again |= mark_parts(&glyph, nglyphs, used);
		}
	} while (again);

	total = 12 + 16 * count;
	for (size_t i = 0; i < ntags; i++) {
		if (i != tag_glyf && i != tag_loca)
			total += (tables[i].size + 3) & ~(size_t) 3;
	}
	total += (nglyphs + 1) * 4;
	for (size_t i = 0; i < nglyphs; i++) {
		if (used[i] != 0 && find_glyph(&tables[tag_loca],
		    &tables[tag_glyf], longs, i, &glyph))
			total += (glyph.size + 3) & ~(size_t) 3;
	}

	data = calloc(1, total);
	loca = calloc(nglyphs + 1, 4);
	if (data == NULL || loca == NULL) {
		free(data);
		free(loca);
		return ENOMEM;
	}

	put32(data, 0x00010000);
	put16(data + 4, count);
	/* Values for binary search */
	put16(data + 6, 128);
	put16(data + 8, 3);
	put16(data + 10, count * 16 - 128);

	pos = 12 + 16 * count;
	entry = data + 12;
	for (size_t i = 0; i < ntags; i++) {
		size_t start = pos;
		size_t len = tables[i].size;
		uint32_t sum = 0;

		if (tables[i].data == NULL)
			continue;

		if (i == tag_glyf) {
			for (size_t g = 0; g < nglyphs; g++) {
				put32(loca + 4 * g, pos - start);
				if (used[g] == 0 || !find_glyph(
				    &tables[tag_loca], &tables[tag_glyf], longs,
				    g, &glyph))
					continue;
				memcpy(data + pos, glyph.data, glyph.size);
				pos += (glyph.size + 3) & ~(size_t) 3;
			}
			put32(loca + 4 * nglyphs, pos - start);
			len = pos - start;
		} else if (i == tag_loca) {
			len = (nglyphs + 1) * 4;
			memcpy(data + pos, loca, len);
		} else {
			memcpy(data + pos, tables[i].data, len);
		}

		if (i == tag_head) {
			/* Check sum of the whole font is not used in PDF */
			put32(data + pos + 8, 0);
			put16(data + pos + 50, 1);
		}

		pos = start + ((len + 3) & ~(size_t) 3);
		for (size_t p = start; p < pos; p += 4)
			sum += get32(data + p);

		memcpy(entry, tags[i], 4);
		put32(entry + 4, sum);
		put32(entry + 8, start);
		put32(entry + 12, len);
		entry += 16;
	}

	free(loca);
	*rdata = data;
	*rsize = pos;
	return EOK;
}

/** @}
 */
