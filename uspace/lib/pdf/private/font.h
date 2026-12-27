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
 * @file Fonts, colors and drawing
 */

#ifndef _PDF_PRIVATE_FONT_H
#define _PDF_PRIVATE_FONT_H

#include <errno.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <types/vgfx/font.h>
#include <types/vgfx/path.h>
#include "object.h"

/** Affine transformation as in PDF */
typedef struct {
	double a, b, c, d, e, f;
} mat_t;

static inline mat_t mat_mul(const mat_t *m, const mat_t *n)
{
	/* First m, then n */
	return (mat_t) {
		m->a * n->a + m->b * n->c, m->a * n->b + m->b * n->d,
		m->c * n->a + m->d * n->c, m->c * n->b + m->d * n->d,
		m->e * n->a + m->f * n->c + n->e,
		m->e * n->b + m->f * n->d + n->f
	};
}

/** Convert coordinate to a fixed point number. */
static inline vgfx_fix_t fix(double v)
{
	if (!(v > -30000))
		v = -30000;
	if (v > 30000)
		v = 30000;
	return (vgfx_fix_t) (v * vgfx_fix_one + (v < 0 ? -0.5 : 0.5));
}

/** Outlines are in units of 1/64 em */
enum {
	glyph_em = 64
};

/** Font file */
typedef struct outline outline_t;

typedef struct {
	/** Append outline of a glyph, Y goes up */
	errno_t (*glyph)(outline_t *, unsigned, vgfx_path_t *);
	/** Get width of a glyph in 1/1000 em or negative number */
	double (*width)(outline_t *, unsigned);
	/** Find glyph by its name, returns zero if there is none */
	unsigned (*by_name)(outline_t *, const char *);
	/** Find glyph for a code by the encoding of the font */
	unsigned (*by_code)(outline_t *, unsigned);
	/** Find glyph for a character identifier */
	unsigned (*by_cid)(outline_t *, unsigned);
	void (*destroy)(outline_t *);
} outline_ops_t;

struct outline {
	const outline_ops_t *ops;
	uint8_t *data;
	size_t size;
	unsigned nglyphs;
};

extern errno_t truetype_open(uint8_t *, size_t, outline_t **);
extern unsigned truetype_map(outline_t *, uint32_t, bool *);
extern bool truetype_has_symbol(outline_t *);
extern errno_t cff_open(uint8_t *, size_t, outline_t **);
extern bool cff_is_cid(outline_t *);
extern errno_t type1_open(uint8_t *, size_t, outline_t **);

/** Writer of outlines in units of a font */
typedef struct {
	vgfx_path_t *path;
	mat_t mat;
	double x;
	double y;
	bool open;
} pen_t;

extern void pen_move(pen_t *, double, double);
extern void pen_line(pen_t *, double, double);
extern void pen_curve(pen_t *, double, double, double, double, double, double);
extern void pen_close(pen_t *);

/** Conversion of codes to characters or identifiers */
typedef struct cmap cmap_t;

extern cmap_t *cmap_load(pdf_doc_t *, const obj_t *);
extern void cmap_destroy(cmap_t *);
extern unsigned cmap_next(const cmap_t *, const uint8_t *, size_t, uint32_t *);
extern bool cmap_cid(const cmap_t *, uint32_t, unsigned, uint32_t *);
extern size_t cmap_unicode(const cmap_t *, uint32_t, uint32_t *, size_t);
extern bool cmap_vertical(const cmap_t *);

extern uint32_t glyph_unicode(const char *);
extern const char *standard_name(unsigned);
extern const char *encoding_name(const char *, unsigned);
extern const char *cff_string(unsigned);

/** Glyph that was already used */
typedef struct {
	bool valid;
	vgfx_path_t *path;
} glyph_t;

typedef enum {
	font_simple,
	font_type3,
	/** Codes have more bytes */
	font_cid
} font_kind_t;

typedef struct font {
	struct font *next;
	const obj_t *dict;
	font_kind_t kind;
	outline_t *outline;
	/** Font of the system instead of one that is not in the file */
	vgfx_font_t *system;
	bool missing;
	/** Slope of a system font that should be in italics */
	double slant;
	bool vertical;
	/** Identifiers of characters are glyphs */
	bool cid_is_glyph;
	const uint8_t *cid_map;
	size_t cid_map_size;
	cmap_t *encoding;
	cmap_t *to_unicode;
	/** Properties of codes of simple fonts */
	double widths[256];
	uint32_t unicodes[256];
	uint16_t codes[256];
	obj_t *procs[256];
	mat_t matrix;
	/** Widths of characters in fonts with more bytes */
	const obj_t *cid_widths;
	double default_width;
	double ascent;
	double descent;
	glyph_t *glyphs;
	size_t nglyphs;
	/** Type 3 font is being drawn */
	bool busy;
} font_t;

extern font_t *font_get(pdf_doc_t *, const obj_t *);
extern void fonts_destroy(pdf_doc_t *);
extern unsigned font_glyph(font_t *, uint32_t);
extern int text_code(uint32_t);
extern double font_width(pdf_doc_t *, font_t *, uint32_t);
extern const vgfx_path_t *font_path(font_t *, unsigned);
extern size_t font_unicode(font_t *, uint32_t, uint32_t, uint32_t *, size_t);

/** Function of PDF */
typedef struct func func_t;

enum {
	max_comps = 32
};

extern func_t *func_load(pdf_doc_t *, const obj_t *, pool_t *);
extern size_t func_outputs(const func_t *);
extern void func_eval(const func_t *, const double *, size_t, double *);

typedef enum {
	space_gray,
	space_rgb,
	space_cmyk,
	space_lab,
	space_indexed,
	/** Separation and DeviceN */
	space_tint,
	space_pattern
} space_kind_t;

typedef struct space {
	space_kind_t kind;
	unsigned comps;
	struct space *base;
	/** Colors of an indexed space */
	uint8_t *table;
	size_t table_size;
	int high;
	func_t *tint;
	/** The space without any color, like the names All and None */
	bool none;
	double range[4];
	double white[3];
} space_t;

extern space_t *space_load(pdf_doc_t *, const obj_t *, const obj_t *,
    pool_t *);
extern space_t *space_device(unsigned);
extern uint32_t space_color(const space_t *, const double *);
extern void space_initial(const space_t *, double *);
extern uint32_t cmyk_color(double, double, double, double);

#endif

/** @}
 */
