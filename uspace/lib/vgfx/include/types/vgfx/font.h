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
 * @file Font
 */

#ifndef _TYPES_VGFX_FONT_H
#define _TYPES_VGFX_FONT_H

#include <errno.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <types/vgfx/fix.h>
#include <types/vgfx/path.h>

enum {
	/** Outlines of glyphs have this many units per em */
	vgfx_font_em = 64
};

/** Glyph of a font */
typedef struct {
	/** Character */
	uint32_t unicode;
	/** Index in the font */
	uint16_t glyph;
	/** Distance to the next glyph in 1/1000 em */
	uint16_t width;
} vgfx_glyph_t;

/** Properties of a font, metrics are in 1/1000 em */
typedef struct {
	/** Name by which the font can be found again, usually its file */
	const char *id;
	/** PostScript name, only ASCII letters, digits and hyphens */
	const char *name;
	int bbox[4];
	int ascent;
	/** Not positive */
	int descent;
	/** License allows to embed only the glyphs that are used */
	bool subset;
} vgfx_font_info_t;

/** Operations of the font engine */
typedef struct {
	/** Find glyph for a character, ENOENT if there is none */
	errno_t (*map)(void *, uint32_t, vgfx_glyph_t *);
	/** Append outline, Y goes down and the origin is on the baseline */
	errno_t (*outline)(void *, uint16_t, vgfx_path_t *);
	/** Open TrueType file, the caller closes it */
	errno_t (*open)(void *, FILE **);
	void (*destroy)(void *);
} vgfx_font_ops_t;

struct vgfx_font;
typedef struct vgfx_font vgfx_font_t;

/** Glyphs of one font on one line */
typedef struct {
	vgfx_font_t *font;
	/** Start of the baseline */
	vgfx_point_t pos;
	/** Size of em */
	vgfx_fix_t size;
	const vgfx_glyph_t *glyphs;
	size_t count;
} vgfx_run_t;

#endif

/** @}
 */
