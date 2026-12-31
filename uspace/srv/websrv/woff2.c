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
 * @file Fonts in the format WOFF 2
 *
 * All tables are compressed together. Outlines and widths of glyphs can also be
 * divided to streams of similar numbers, they are put together here.
 */

#include <align.h>
#include <brotli/decode.h>
#include <mem.h>
#include <stdlib.h>
#include "webfont.h"

enum {
	header_size = 48,
	tables_max = 64,
	/** Index of tables glyf, loca and hmtx in the list of known ones */
	tag_hmtx = 3,
	tag_glyf = 10,
	tag_loca = 11,
	/** The tag is written after the byte */
	tag_other = 63,
	/** Length of the header of a transformed table glyf */
	glyf_header = 36,

	/* Flags of composite glyphs */
	args_are_words = 1,
	have_scale = 8,
	more_components = 0x20,
	have_two_scales = 0x40,
	have_matrix = 0x80,
	have_instructions = 0x100
};

typedef struct {
	const uint8_t *data;
	size_t size;
	size_t pos;
	/** Something was read after the end */
	bool failed;
} stream_t;

typedef struct {
	uint8_t *data;
	size_t size;
	size_t allocated;
	bool failed;
} output_t;

typedef struct {
	char tag[4];
	unsigned known;
	bool transformed;
	/** Sizes in the font and in this file */
	uint32_t size;
	uint32_t packed;
	const uint8_t *data;
} table_t;

/** Font which is being made */
typedef struct {
	table_t tables[tables_max];
	size_t count;
	output_t glyf;
	output_t loca;
	output_t hmtx;
	/** The lowest coordinate of every glyph */
	int16_t *x_min;
	size_t glyphs;
} font_t;

static const char known_tags[] =
    "cmapheadhheahmtxmaxpnameOS/2postcvt fpgmglyflocaprepCFF VORGEBDT"
    "EBLCgasphdmxkernLTSHPCLTVDMXvheavmtxBASEGDEFGPOSGSUBEBSCJSTFMATH"
    "CBDTCBLCCOLRCPALSVG sbixacntavarbdatblocbslncvarfdscfeatfmtxfvar"
    "gvarhstyjustlcarmortmorxopbdproptrakZapfSilfGlatGlocFeatSill";

static const uint8_t *skip(stream_t *s, size_t size)
{
	const uint8_t *p = s->data + s->pos;

	if (s->failed || size > s->size - s->pos) {
		s->failed = true;
		return NULL;
	}
	s->pos += size;
	return p;
}

static uint8_t read8(stream_t *s)
{
	const uint8_t *p = skip(s, 1);

	return p != NULL ? *p : 0;
}

static uint16_t read16(stream_t *s)
{
	const uint8_t *p = skip(s, 2);

	return p != NULL ? get16(p) : 0;
}

static uint32_t read32(stream_t *s)
{
	const uint8_t *p = skip(s, 4);

	return p != NULL ? get32(p) : 0;
}

/** Read a number with 7 bits in every byte. */
static uint32_t read_base128(stream_t *s)
{
	uint32_t value = 0;

	for (int i = 0; i < 5; i++) {
		uint8_t b = read8(s);

		if ((i == 0 && b == 0x80) || (value & 0xfe000000) != 0)
			break;
		value = value << 7 | (b & 0x7f);
		if ((b & 0x80) == 0)
			return value;
	}
	s->failed = true;
	return 0;
}

/** Read a number which is usually less than 253. */
static uint16_t read_short(stream_t *s)
{
	uint8_t b = read8(s);

	return b == 253 ? read16(s) : b == 255 ? read8(s) + 253 : b == 254 ?
	    read8(s) + 506 : b;
}

/** Get place for more data, it is not cleared. */
static uint8_t *add(output_t *o, size_t size)
{
	if (o->failed || o->size + size > WEBFONT_SIZE_MAX) {
		o->failed = true;
		return NULL;
	}
	if (o->size + size > o->allocated) {
		size_t allocated = o->allocated * 2 + size + 1024;
		uint8_t *data = realloc(o->data, allocated);

		if (data == NULL) {
			o->failed = true;
			return NULL;
		}
		o->data = data;
		o->allocated = allocated;
	}
	o->size += size;
	return o->data + o->size - size;
}

static void add_data(output_t *o, const uint8_t *data, size_t size)
{
	uint8_t *p = data != NULL ? add(o, size) : NULL;

	if (p != NULL)
		memcpy(p, data, size);
	else if (size > 0)
		o->failed = true;
}

static void add16(output_t *o, uint32_t value)
{
	uint8_t *p = add(o, 2);

	if (p != NULL)
		put16(p, value);
}

/** Streams of the table glyf */
typedef struct {
	stream_t contours;
	stream_t points;
	stream_t flags;
	stream_t coords;
	stream_t composites;
	stream_t boxes;
	stream_t instructions;
	const uint8_t *has_box;
} glyf_t;

static int with_sign(int flag, int value)
{
	return (flag & 1) != 0 ? value : -value;
}

/** Read how far the next point is. */
static void read_point(stream_t *s, int flag, int *dx, int *dy)
{
	int a = read8(s);

	if (flag < 10) {
		*dx = 0;
		*dy = with_sign(flag, ((flag & 14) << 7) + a);
	} else if (flag < 20) {
		*dx = with_sign(flag, (((flag - 10) & 14) << 7) + a);
		*dy = 0;
	} else if (flag < 84) {
		int b = flag - 20;

		*dx = with_sign(flag, 1 + (b & 0x30) + (a >> 4));
		*dy = with_sign(flag >> 1, 1 + ((b & 0x0c) << 2) + (a & 15));
	} else if (flag < 120) {
		int b = flag - 84;

		*dx = with_sign(flag, 1 + ((b / 12) << 8) + a);
		*dy = with_sign(flag >> 1, 1 + (((b % 12) >> 2) << 8) +
		    read8(s));
	} else if (flag < 124) {
		int b = read8(s);

		*dx = with_sign(flag, (a << 4) + (b >> 4));
		*dy = with_sign(flag >> 1, ((b & 15) << 8) + read8(s));
	} else {
		*dx = with_sign(flag, (a << 8) + read8(s));
		*dy = with_sign(flag >> 1, read16(s));
	}
}

static void add_instructions(glyf_t *g, output_t *o)
{
	uint16_t size = read_short(&g->coords);

	add16(o, size);
	add_data(o, skip(&g->instructions, size), size);
}

/** Add a glyph with its own outline. */
static void add_simple(glyf_t *g, output_t *o, int contours, bool has_box)
{
	static const uint8_t unknown[8];
	size_t start = o->size;
	size_t points = 0;
	stream_t flags_ahead = g->flags;
	stream_t coords;
	int x = 0, y = 0, x0 = 0, y0 = 0, x1 = 0, y1 = 0;
	uint8_t *p;
	size_t flags, xs, ys;

	add16(o, contours);
	add_data(o, has_box ? skip(&g->boxes, 8) : unknown, 8);
	for (int i = 0; i < contours; i++) {
		points += read_short(&g->points);
		add16(o, points - 1);
	}
	if (points == 0 || points > 65535)
		o->failed = true;

	/* Instructions are before points in the font, but after them here */
	coords = g->coords;
	for (size_t i = 0; i < points && !flags_ahead.failed; i++) {
		int flag = read8(&flags_ahead) & 0x7f;

		(void) skip(&g->coords, flag < 84 ? 1 : flag < 120 ? 2 :
		    flag < 124 ? 3 : 4);
	}
	add_instructions(g, o);

	/* Coordinates are always 16 bits, it is simple and good enough */
	flags = o->size;
	xs = flags + points;
	ys = xs + 2 * points;
	if (add(o, 5 * points) == NULL)
		return;
	p = o->data;
	for (size_t i = 0; i < points && !coords.failed; i++) {
		int flag = read8(&g->flags);
		int dx, dy;

		read_point(&coords, flag & 0x7f, &dx, &dy);
		p[flags + i] = (flag & 0x80) == 0 ? 1 : 0;
		put16(p + xs + 2 * i, dx);
		put16(p + ys + 2 * i, dy);
		x += dx;
		y += dy;
		x0 = i == 0 || x < x0 ? x : x0;
		x1 = i == 0 || x > x1 ? x : x1;
		y0 = i == 0 || y < y0 ? y : y0;
		y1 = i == 0 || y > y1 ? y : y1;
	}
	if (!has_box) {
		put16(p + start + 2, x0);
		put16(p + start + 4, y0);
		put16(p + start + 6, x1);
		put16(p + start + 8, y1);
	}
}

/** Add a glyph made from others. */
static void add_composite(glyf_t *g, output_t *o)
{
	bool instructions = false;
	uint16_t flags;

	add16(o, 0xffff);
	add_data(o, skip(&g->boxes, 8), 8);
	do {
		size_t size;

		flags = read16(&g->composites);
		size = 2 + ((flags & args_are_words) != 0 ? 4 : 2);
		if ((flags & have_scale) != 0)
			size += 2;
		else if ((flags & have_two_scales) != 0)
			size += 4;
		else if ((flags & have_matrix) != 0)
			size += 8;
		instructions |= (flags & have_instructions) != 0;
		add16(o, flags);
		add_data(o, skip(&g->composites, size), size);
	} while ((flags & more_components) != 0 && !o->failed);
	if (instructions)
		add_instructions(g, o);
}

static stream_t part(stream_t *s, uint32_t size)
{
	const uint8_t *data = skip(s, size);

	return (stream_t) { data, data != NULL ? size : 0, 0, data == NULL };
}

/** Make tables glyf and loca. */
static bool make_glyphs(font_t *font, const table_t *table)
{
	stream_t head = { table->data, table->packed, 0, false };
	stream_t body = head;
	stream_t *streams[7];
	glyf_t g;

	(void) read32(&head);
	font->glyphs = read16(&head);
	(void) read16(&head);
	(void) skip(&body, glyf_header);
	streams[0] = &g.contours;
	streams[1] = &g.points;
	streams[2] = &g.flags;
	streams[3] = &g.coords;
	streams[4] = &g.composites;
	streams[5] = &g.boxes;
	streams[6] = &g.instructions;
	for (int i = 0; i < 7; i++)
		*streams[i] = part(&body, read32(&head));
	g.has_box = skip(&g.boxes, (font->glyphs + 31) / 32 * 4);
	font->x_min = calloc(font->glyphs + 1, sizeof(int16_t));
	if (head.failed || body.failed || g.has_box == NULL ||
	    font->x_min == NULL)
		return false;

	for (size_t i = 0; i <= font->glyphs; i++) {
		size_t start = font->glyf.size;
		uint8_t *p = add(&font->loca, 4);
		bool has_box;
		int contours;

		if (p == NULL)
			return false;
		put32(p, start);
		if (i == font->glyphs)
			break;
		contours = (int16_t) read16(&g.contours);
		has_box = (g.has_box[i / 8] & (0x80 >> (i % 8))) != 0;
		if (contours > 0)
			add_simple(&g, &font->glyf, contours, has_box);
		else if (contours == -1 && has_box)
			add_composite(&g, &font->glyf);
		else if (contours != 0)
			return false;
		if (font->glyf.size > start)
			font->x_min[i] = get16(font->glyf.data + start + 2);
		while (font->glyf.size % 4 != 0 && (p = add(&font->glyf, 1)) !=
		    NULL)
			*p = 0;
		if (font->glyf.failed || g.contours.failed ||
		    g.points.failed || g.flags.failed || g.coords.failed)
			return false;
	}
	return true;
}

static const table_t *find_table(const font_t *font, const char *tag)
{
	for (size_t i = 0; i < font->count; i++) {
		if (memcmp(font->tables[i].tag, tag, 4) == 0)
			return &font->tables[i];
	}
	return NULL;
}

/** Make the table with widths, some positions are the same as in glyphs. */
static bool make_widths(font_t *font, const table_t *table)
{
	const table_t *hhea = find_table(font, "hhea");
	stream_t s = { table->data, table->packed, 0, false };
	uint8_t flags = read8(&s);
	stream_t widths;
	size_t count;

	if (hhea == NULL || hhea->size < 36 || font->x_min == NULL)
		return false;
	count = get16(hhea->data + 34);
	if (count > font->glyphs)
		return false;
	widths = part(&s, 2 * count);
	for (size_t i = 0; i < font->glyphs; i++) {
		bool omitted = (flags & (i < count ? 1 : 2)) != 0;

		if (i < count)
			add16(&font->hmtx, read16(&widths));
		add16(&font->hmtx, omitted ? font->x_min[i] : read16(&s));
	}
	return !s.failed && !widths.failed && !font->hmtx.failed;
}

/** Read the list of tables.
 *
 * @return Size of all of them, 0 if it is not valid
 */
static size_t read_tables(font_t *font, stream_t *s)
{
	size_t total = 0;

	for (size_t i = 0; i < font->count; i++) {
		table_t *t = &font->tables[i];
		uint8_t flags = read8(s);
		unsigned version = flags >> 6;
		const uint8_t *tag;

		t->known = flags & 63;
		tag = t->known == tag_other ? skip(s, 4) :
		    (const uint8_t *) known_tags + 4 * t->known;
		if (tag == NULL)
			return 0;
		memcpy(t->tag, tag, 4);
		t->transformed = t->known == tag_glyf || t->known == tag_loca ?
		    version == 0 : version != 0;
		t->size = read_base128(s);
		t->packed = t->transformed ? read_base128(s) : t->size;
		if (s->failed || t->packed > WEBFONT_SIZE_MAX ||
		    t->size > WEBFONT_SIZE_MAX)
			return 0;
		total += t->packed;
	}
	return total <= WEBFONT_SIZE_MAX ? total : 0;
}

/** Make transformed tables again. */
static bool restore(font_t *font)
{
	for (size_t i = 0; i < font->count; i++) {
		table_t *t = &font->tables[i];

		if (t->known == tag_glyf && t->transformed &&
		    !make_glyphs(font, t))
			return false;
	}
	for (size_t i = 0; i < font->count; i++) {
		table_t *t = &font->tables[i];
		output_t *o = t->known == tag_glyf ? &font->glyf :
		    t->known == tag_loca ? &font->loca : &font->hmtx;

		if (!t->transformed)
			continue;
		if (t->known != tag_glyf && t->known != tag_loca &&
		    (t->known != tag_hmtx || !make_widths(font, t)))
			return false;
		if (o->failed || (o->data == NULL && t->known != tag_glyf))
			return false;
		t->data = o->data;
		t->size = o->size;
	}
	return true;
}

/** Put all tables to one file. */
static uint8_t *write_font(const font_t *font, uint32_t flavor, size_t *size)
{
	size_t pos = 12 + 16 * font->count;
	uint8_t *out;

	for (size_t i = 0; i < font->count; i++)
		pos += ALIGN_UP(font->tables[i].size, 4);
	*size = pos;
	out = calloc(1, pos);
	if (out == NULL)
		return NULL;
	put32(out, flavor);
	put16(out + 4, font->count);
	pos = 12 + 16 * font->count;
	for (size_t i = 0; i < font->count; i++) {
		const table_t *t = &font->tables[i];
		uint8_t *entry = out + 12 + 16 * i;

		memcpy(entry, t->tag, 4);
		put32(entry + 8, pos);
		put32(entry + 12, t->size);
		if (t->size > 0)
			memcpy(out + pos, t->data, t->size);
		/* Positions of glyphs have 32 bits now */
		if (memcmp(t->tag, "head", 4) == 0 && t->size >= 52 &&
		    font->loca.data != NULL)
			put16(out + pos + 50, 1);
		pos += ALIGN_UP(t->size, 4);
	}
	return out;
}

/** Expand a font in the format WOFF 2.
 *
 * @param data  File
 * @param size  Its size
 * @param rsize Place to store size of the font
 * @return The font, to be released by free(), or NULL
 */
uint8_t *woff2_expand(const uint8_t *data, size_t size, size_t *rsize)
{
	stream_t s = { data, size, header_size, size < header_size };
	font_t font = { 0 };
	uint8_t *tables = NULL;
	uint8_t *out = NULL;
	const uint8_t *packed;
	size_t total, packed_size, pos = 0;

	if (s.failed)
		return NULL;
	font.count = get16(data + 12);
	if (font.count == 0 || font.count > tables_max)
		return NULL;
	total = read_tables(&font, &s);
	packed_size = get32(data + 20);
	packed = skip(&s, packed_size);
	if (total == 0 || packed == NULL)
		return NULL;

	tables = malloc(total);
	*rsize = total;
	if (tables != NULL && BrotliDecoderDecompress(packed_size, packed,
	    rsize, tables) == BROTLI_DECODER_RESULT_SUCCESS &&
	    *rsize == total) {
		for (size_t i = 0; i < font.count; i++) {
			font.tables[i].data = tables + pos;
			pos += font.tables[i].packed;
		}
		if (restore(&font))
			out = write_font(&font, get32(data + 4), rsize);
	}
	free(tables);
	free(font.glyf.data);
	free(font.loca.data);
	free(font.hmtx.data);
	free(font.x_min);
	return out;
}

/** @}
 */
