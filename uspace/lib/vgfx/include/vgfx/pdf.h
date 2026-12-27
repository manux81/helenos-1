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

/* Native PDF output backend for libvgfx. */
#ifndef _VGFX_PDF_H
#define _VGFX_PDF_H

#include <errno.h>
#include <stdbool.h>
#include <stdio.h>
#include <types/vgfx/context.h>

/** A PDF document owns its page context, but not the output stream. */
typedef struct vgfx_pdf vgfx_pdf_t;
typedef struct vgfx_pdf_font vgfx_pdf_font_t;

/** Metrics in 1/1000 em, supplied by the existing font engine. */
typedef struct {
	const char *name; /* PostScript name, ASCII letters/digits/hyphens */
	int bbox[4];
	int ascent, descent;
} vgfx_pdf_font_info_t;

/** A mapped glyph from the existing font engine, not a second font parser. */
typedef struct {
	uint32_t unicode;
	uint16_t glyph;
	uint16_t width; /* advance in 1/1000 em */
} vgfx_pdf_glyph_t;

/** Embed a complete, licensed TrueType font from a readable stream. */
extern errno_t vgfx_pdf_embed_font(vgfx_pdf_t *, FILE *,
    const vgfx_pdf_font_info_t *, vgfx_pdf_font_t **);
/** Draw a mapped run at its baseline with the current page fill and CTM. */
extern errno_t vgfx_pdf_draw_glyphs(vgfx_pdf_t *, vgfx_pdf_font_t *,
    vgfx_fix_t, vgfx_fix_t, vgfx_fix_t, const vgfx_pdf_glyph_t *, size_t);

typedef enum {
	vgfx_paper_a4,
	vgfx_paper_a3,
	vgfx_paper_letter
} vgfx_paper_t;

/** Physical dimensions in 1/72-inch points. */
extern errno_t vgfx_pdf_paper_size(vgfx_paper_t, bool, vgfx_fix_t *,
    vgfx_fix_t *);
/** Output must be a writable, empty binary stream. */
extern errno_t vgfx_pdf_create(FILE *, const char *, vgfx_pdf_t **);
/** The returned context is borrowed until end_page or destroy. Origin top left. */
extern errno_t vgfx_pdf_begin_page(vgfx_pdf_t *, vgfx_fix_t, vgfx_fix_t,
    vgfx_context_t **);
extern errno_t vgfx_pdf_end_page(vgfx_pdf_t *);
/** Finalize cross-reference table and flush. Does not close the stream. */
extern errno_t vgfx_pdf_finish(vgfx_pdf_t *);
/** Discard the document, including any unfinished page. */
extern void vgfx_pdf_destroy(vgfx_pdf_t *);

#endif
