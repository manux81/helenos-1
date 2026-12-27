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
 * @file Fonts of documents
 */

#include <doc/doc.h>
#include <mem.h>
#include <stdlib.h>
#include <str.h>
#include <vgfx/font.h>
#include <vgfx/path.h>
#include "../private/font.h"
#include "../private/names.h"

enum {
	flag_fixed = 1,
	flag_serif = 2,
	flag_symbolic = 4,
	flag_italic = 64,
	flag_bold = 262144,
	max_glyphs = 65536
};

static void pen_point(const pen_t *pen, double x, double y, vgfx_fix_t *px,
    vgfx_fix_t *py)
{
	const mat_t *m = &pen->mat;

	*px = fix(m->a * x + m->c * y + m->e);
	*py = fix(m->b * x + m->d * y + m->f);
}

void pen_move(pen_t *pen, double x, double y)
{
	pen->x = x;
	pen->y = y;
	pen->open = false;
}

/** Start contour when something is really drawn. */
static void pen_start(pen_t *pen)
{
	vgfx_fix_t x, y;

	if (pen->open)
		return;
	pen_point(pen, pen->x, pen->y, &x, &y);
	(void) vgfx_path_move_to(pen->path, x, y);
	pen->open = true;
}

void pen_line(pen_t *pen, double x, double y)
{
	vgfx_fix_t px, py;

	/* Only the width of a glyph can be needed */
	if (pen->path == NULL)
		return;
	pen_start(pen);
	pen_point(pen, x, y, &px, &py);
	(void) vgfx_path_line_to(pen->path, px, py);
	pen->x = x;
	pen->y = y;
}

void pen_curve(pen_t *pen, double x1, double y1, double x2, double y2,
    double x3, double y3)
{
	vgfx_fix_t p[6];

	if (pen->path == NULL)
		return;
	pen_start(pen);
	pen_point(pen, x1, y1, &p[0], &p[1]);
	pen_point(pen, x2, y2, &p[2], &p[3]);
	pen_point(pen, x3, y3, &p[4], &p[5]);
	(void) vgfx_path_curve_to(pen->path, p[0], p[1], p[2], p[3], p[4],
	    p[5]);
	pen->x = x3;
	pen->y = y3;
}

void pen_close(pen_t *pen)
{
	if (pen->open)
		(void) vgfx_path_close(pen->path);
	pen->open = false;
}

/** Open font from the document, its format is found out from the content. */
static outline_t *load_file(pdf_doc_t *doc, const obj_t *desc)
{
	static const char *keys[] = { "FontFile2", "FontFile3", "FontFile" };
	outline_t *outline;

	for (int i = 0; i < 3; i++) {
		obj_t *stream = dict_get(doc, desc, keys[i]);
		uint8_t *data;
		size_t size;
		errno_t rc;

		if (stream->type != obj_stream ||
		    stream_data(doc, stream, &data, &size) != EOK)
			continue;
		if (size < 8)
			rc = EINVAL;
		else if (memcmp(data, "OTTO", 4) == 0 ||
		    memcmp(data, "true", 4) == 0 ||
		    memcmp(data, "ttcf", 4) == 0 ||
		    memcmp(data, "\0\1\0\0", 4) == 0)
			rc = truetype_open(data, size, &outline);
		else if (data[0] == 1 && data[1] <= 1)
			rc = cff_open(data, size, &outline);
		else
			rc = type1_open(data, size, &outline);
		if (rc == EOK)
			return outline;
		free(data);
	}
	return NULL;
}

static bool contains(const char *name, const char *word)
{
	size_t len = str_size(word);

	for (; *name != '\0'; name++) {
		if (str_lcasecmp(name, word, len) == 0)
			return true;
	}
	return false;
}

/** Choose font of the system for one that is not in the document.
 *
 * @return Column of standard widths or negative number for a fixed width
 */
static int load_system(font_t *font, const char *name, int flags)
{
	bool fixed = contains(name, "Courier") || contains(name, "Mono") ||
	    (flags & flag_fixed) != 0;
	bool bold = contains(name, "Bold") || contains(name, "Black") ||
	    (flags & flag_bold) != 0;
	bool italic = contains(name, "Italic") || contains(name, "Oblique") ||
	    (flags & flag_italic) != 0;
	bool serif = contains(name, "Times") || contains(name, "Serif") ||
	    (!contains(name, "Helvetica") && !contains(name, "Arial") &&
	    (flags & flag_serif) != 0);

	font->slant = italic ? 0.2 : 0;
	if (doc_font_get(fixed ? doc_font_mono : bold ? doc_font_bold :
	    doc_font_sans, &font->system) != EOK)
		font->system = NULL;
	else
		(void) vgfx_font_ref(font->system);
	if (fixed)
		return -1;
	if (!serif)
		return bold ? 1 : 0;
	return 2 + (bold ? 1 : 0) + (italic ? 2 : 0);
}

/** Find glyph of a simple font. */
static unsigned find_glyph(font_t *font, unsigned code, const char *name,
    bool truetype, bool symbolic)
{
	outline_t *out = font->outline;
	unsigned glyph = 0;
	bool known;

	if (!truetype) {
		if (name != NULL)
			glyph = out->ops->by_name(out, name);
		if (glyph == 0 && name == NULL)
			glyph = out->ops->by_code(out, code);
		return glyph;
	}

	if (symbolic || name == NULL) {
		glyph = out->ops->by_code(out, code);
		if (glyph != 0 || name == NULL)
			return glyph;
	}
	glyph = truetype_map(out, glyph_unicode(name), &known);
	if (glyph == 0) {
		/* The table for old computers has codes of their encoding */
		for (unsigned i = 0; i < 256 && glyph == 0; i++) {
			const char *mac = encoding_name("MacRomanEncoding", i);

			if (!known && mac != NULL && str_cmp(mac, name) == 0)
				glyph = out->ops->by_code(out, i);
		}
	}
	if (glyph == 0)
		glyph = out->ops->by_name(out, name);
	if (glyph == 0)
		glyph = out->ops->by_code(out, code);
	return glyph;
}

static void load_simple(pdf_doc_t *doc, font_t *font, const obj_t *desc)
{
	const obj_t *dict = font->dict;
	const obj_t *subtype = dict_get(doc, dict, "Subtype");
	const obj_t *base = dict_get(doc, dict, "BaseFont");
	const obj_t *encoding = dict_get(doc, dict, "Encoding");
	const obj_t *diffs = dict_get(doc, encoding, "Differences");
	const obj_t *procs = dict_get(doc, dict, "CharProcs");
	const obj_t *widths = dict_get(doc, dict, "Widths");
	const char *name = base->type == obj_name ? base->str : "";
	const char *names[256] = { NULL };
	const char *table = NULL;
	int flags = dict_int(doc, desc, "Flags", 0);
	int first = dict_int(doc, dict, "FirstChar", 0);
	double missing = dict_num(doc, desc, "MissingWidth", 0);
	bool truetype = false;
	bool symbolic;
	int column = 0;

	/* A subset has a prefix like ABCDEF+ */
	if (str_size(name) > 7 && name[6] == '+')
		name += 7;

	if (encoding->type == obj_name)
		table = encoding->str;
	else if (dict_get(doc, encoding, "BaseEncoding")->type == obj_name)
		table = dict_get(doc, encoding, "BaseEncoding")->str;
	if (font->kind != font_type3) {
		font->outline = load_file(doc, desc);
		if (font->outline == NULL) {
			column = load_system(font, name, flags);
			if (contains(name, "Symbol") && !contains(name,
			    "Segoe"))
				table = "Symbol";
			else if (contains(name, "Dingbats"))
				table = "ZapfDingbats";
			else if (table == NULL)
				table = is_name(subtype, "TrueType") ?
				    "WinAnsiEncoding" : "StandardEncoding";
		} else {
			truetype = font->outline->data[0] != 1 ||
			    font->outline->data[1] > 1;
			truetype = truetype && font->outline->size > 4 &&
			    (memcmp(font->outline->data, "\0\1\0\0", 4) == 0 ||
			    memcmp(font->outline->data, "true", 4) == 0 ||
			    memcmp(font->outline->data, "OTTO", 4) == 0 ||
			    memcmp(font->outline->data, "ttcf", 4) == 0);
			if (table == NULL && diffs->type == obj_array &&
			    (flags & flag_symbolic) == 0)
				table = "StandardEncoding";
		}
	}
	symbolic = (flags & flag_symbolic) != 0;
	if (truetype && symbolic && table != NULL &&
	    !truetype_has_symbol(font->outline))
		symbolic = false;

	for (unsigned i = 0; i < 256; i++)
		names[i] = table != NULL ? encoding_name(table, i) : NULL;
	if (diffs->type == obj_array) {
		int code = 0;

		for (size_t i = 0; i < diffs->count; i++) {
			const obj_t *obj = array_get(doc, diffs, i);

			if (is_num(obj)) {
				code = obj_num(obj);
			} else if (obj->type == obj_name) {
				if (code >= 0 && code < 256)
					names[code] = obj->str;
				++code;
			}
		}
	}

	for (int i = 0; i < 256; i++) {
		if (font->kind == font_type3 && names[i] != NULL)
			font->procs[i] = dict_get(doc, procs, names[i]);
		if (names[i] != NULL)
			font->unicodes[i] = glyph_unicode(names[i]);
		else if (truetype)
			font->unicodes[i] = i >= 32 && i < 127 ? i : 0;
		if (font->outline != NULL)
			font->codes[i] = find_glyph(font, i, names[i],
			    truetype, symbolic);
		else
			font->codes[i] = font->unicodes[i];

		font->widths[i] = missing;
		if (widths->type == obj_array) {
			if (i >= first && (size_t) (i - first) < widths->count)
				font->widths[i] = obj_num(array_get(doc,
				    widths, i - first));
		} else if (font->outline != NULL) {
			double w = font->outline->ops->width(font->outline,
			    font->codes[i]);

			if (w >= 0)
				font->widths[i] = w;
		} else if (column < 0) {
			font->widths[i] = 600;
		} else if (names[i] != NULL) {
			int w = standard_width(column, names[i]);

			font->widths[i] = w >= 0 ? w : 500;
		}
	}
}

static void load_cid(pdf_doc_t *doc, font_t *font)
{
	const obj_t *child = array_get(doc, dict_get(doc, font->dict,
	    "DescendantFonts"), 0);
	const obj_t *desc = dict_get(doc, child, "FontDescriptor");
	const obj_t *map = dict_get(doc, child, "CIDToGIDMap");
	const obj_t *base = dict_get(doc, child, "BaseFont");

	font->encoding = cmap_load(doc, dict_get(doc, font->dict, "Encoding"));
	font->vertical = cmap_vertical(font->encoding);
	font->cid_widths = dict_get(doc, child, "W");
	font->default_width = dict_num(doc, child, "DW", 1000);
	font->outline = load_file(doc, desc);
	if (font->outline == NULL) {
		(void) load_system(font, base->type == obj_name ? base->str :
		    "", dict_int(doc, desc, "Flags", 0));
	}
	if (map->type == obj_stream) {
		uint8_t *data;
		size_t size;

		if (stream_data(doc, map, &data, &size) == EOK) {
			font->cid_map = data;
			font->cid_map_size = size;
		}
	}
	font->cid_is_glyph = is_name(dict_get(doc, child, "Subtype"),
	    "CIDFontType2");
	font->ascent = dict_num(doc, desc, "Ascent", 0);
	font->descent = dict_num(doc, desc, "Descent", 0);
}

/** Get font for a dictionary.
 *
 * @return Font, which belongs to the document, or @c NULL if out of memory
 */
font_t *font_get(pdf_doc_t *doc, const obj_t *dict)
{
	font_t *font;
	const obj_t *subtype;
	const obj_t *desc;
	double m[6];

	for (font = doc->fonts; font != NULL; font = font->next) {
		if (font->dict == dict)
			return font;
	}
	font = calloc(1, sizeof(font_t));
	if (font == NULL)
		return NULL;
	font->dict = dict;
	font->next = doc->fonts;
	doc->fonts = font;

	subtype = dict_get(doc, dict, "Subtype");
	desc = dict_get(doc, dict, "FontDescriptor");
	font->to_unicode = cmap_load(doc, dict_get(doc, dict, "ToUnicode"));
	font->ascent = dict_num(doc, desc, "Ascent", 0);
	font->descent = dict_num(doc, desc, "Descent", 0);
	font->matrix = (mat_t) { 0.001, 0, 0, 0.001, 0, 0 };
	if (is_name(subtype, "Type0")) {
		font->kind = font_cid;
		load_cid(doc, font);
	} else {
		if (is_name(subtype, "Type3")) {
			font->kind = font_type3;
			if (get_nums(doc, dict_get(doc, dict, "FontMatrix"), m,
			    6) == 6)
				font->matrix = (mat_t) { m[0], m[1], m[2],
				    m[3], m[4], m[5] };
		}
		load_simple(doc, font, desc);
	}
	font->missing = font->outline == NULL && font->system == NULL &&
	    font->kind != font_type3;
	if (font->ascent > 0 && font->ascent < 10) {
		/* Some programs use units of em */
		font->ascent *= 1000;
		font->descent *= 1000;
	}
	if (font->ascent < 300 || font->ascent > 2000)
		font->ascent = 850;
	if (font->descent > 0)
		font->descent = -font->descent;
	if (font->descent == 0 || font->descent < -1000)
		font->descent = -220;
	return font;
}

void fonts_destroy(pdf_doc_t *doc)
{
	while (doc->fonts != NULL) {
		font_t *font = doc->fonts;

		doc->fonts = font->next;
		for (size_t i = 0; i < font->nglyphs; i++)
			vgfx_path_destroy(font->glyphs[i].path);
		free(font->glyphs);
		if (font->outline != NULL)
			font->outline->ops->destroy(font->outline);
		if (font->system != NULL)
			vgfx_font_unref(font->system);
		cmap_destroy(font->encoding);
		cmap_destroy(font->to_unicode);
		free((void *) font->cid_map);
		free(font);
	}
}

/** Find glyph for a code of a simple font or an identifier.
 *
 * Glyphs of system fonts are found by characters.
 */
unsigned font_glyph(font_t *font, uint32_t code)
{
	if (font->kind != font_cid)
		return font->codes[code & 255];
	if (font->outline == NULL)
		return code;
	if (font->cid_map != NULL)
		return code * 2 + 1 < font->cid_map_size ?
		    font->cid_map[code * 2] << 8 | font->cid_map[code * 2 + 1] :
		    0;
	if (font->cid_is_glyph && memcmp(font->outline->data, "OTTO", 4) != 0)
		return code;
	return font->outline->ops->by_cid(font->outline, code);
}

/** Get width of a code or an identifier in 1/1000 em. */
double font_width(pdf_doc_t *doc, font_t *font, uint32_t code)
{
	const obj_t *w = font->cid_widths;
	size_t i = 0;

	if (font->kind != font_cid)
		return font->widths[code & 255];
	while (w->type == obj_array && i + 1 < w->count) {
		double first = obj_num(array_get(doc, w, i));
		const obj_t *next = array_get(doc, w, i + 1);

		if (next->type == obj_array) {
			if (code >= first && code - first < next->count)
				return obj_num(array_get(doc, next, code -
				    (size_t) first));
			i += 2;
		} else {
			if (code >= first && code <= obj_num(next))
				return obj_num(array_get(doc, w, i + 2));
			i += 3;
		}
	}
	return font->default_width;
}

/** Get outline of a glyph in units of 1/64 em, Y goes up.
 *
 * @param glyph Glyph from font_glyph(), or a character of a system font
 * @return Path or @c NULL if there is none
 */
const vgfx_path_t *font_path(font_t *font, unsigned glyph)
{
	glyph_t *entry;
	vgfx_path_t *path;

	if (glyph >= max_glyphs)
		return NULL;
	if (glyph >= font->nglyphs) {
		size_t count = glyph < 256 ? 256 : glyph < 4096 ? 4096 :
		    max_glyphs;
		glyph_t *glyphs = realloc(font->glyphs, count *
		    sizeof(glyph_t));

		if (glyphs == NULL)
			return NULL;
		memset(glyphs + font->nglyphs, 0, (count - font->nglyphs) *
		    sizeof(glyph_t));
		font->glyphs = glyphs;
		font->nglyphs = count;
	}
	entry = &font->glyphs[glyph];
	if (entry->valid)
		return entry->path;
	entry->valid = true;
	if (vgfx_path_create(&path) != EOK)
		return NULL;
	entry->path = path;
	if (font->outline != NULL) {
		(void) font->outline->ops->glyph(font->outline, glyph, path);
	} else if (font->system != NULL) {
		const vgfx_matrix_t flip = { vgfx_fix_one, 0,
		    font->slant * vgfx_fix_one * -1, -vgfx_fix_one, 0, 0 };
		const vgfx_path_t *src;
		vgfx_glyph_t g;

		if (vgfx_font_map(font->system, glyph, &g) == EOK &&
		    vgfx_font_outline(font->system, g.glyph, &src) == EOK)
			(void) vgfx_path_append(path, src, &flip);
		else if (glyph > 32)
			font->missing = true;
	}
	return path;
}

/** Get characters for a code.
 *
 * @param code Code in the text
 * @param cid Identifier of the character in fonts with more bytes
 * @return Number of characters
 */
size_t font_unicode(font_t *font, uint32_t code, uint32_t cid,
    uint32_t *chars, size_t max)
{
	size_t n = cmap_unicode(font->to_unicode, code, chars, max);

	(void) cid;
	if (n > 0 && chars[0] != 0)
		return n;
	if (font->kind == font_cid)
		return cmap_unicode(font->encoding, code, chars, max);
	chars[0] = font->unicodes[code & 255];
	return chars[0] != 0 ? 1 : 0;
}

/** @}
 */
