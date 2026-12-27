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

/** @addtogroup libdoc
 * @{
 */
/**
 * @file Private interfaces of the library
 */

#ifndef _DOC_PRIVATE_DOC_H
#define _DOC_PRIVATE_DOC_H

#include <errno.h>
#include <types/doc/doc.h>
#include <types/doc/story.h>
#include <types/vgfx/context.h>
#include <types/vgfx/font.h>
#include <types/vgfx/record.h>

/** Colors of documents */
#define DOC_INK     0xff202327
#define DOC_DIM     0xff6a727c
#define DOC_ACCENT  0xff1f5f99
#define DOC_LINE    0xffc9ced6
#define DOC_SHADE   0xfff3f5f8

typedef enum {
	el_text,
	el_table,
	el_chart,
	el_image,
	el_drawing,
	el_space,
	el_line,
	el_break
} element_kind_t;

/** Element of a story */
typedef struct element {
	struct element *next;
	element_kind_t kind;
	doc_style_t style;
	doc_span_t *spans;
	size_t nspans;
	doc_table_t table;
	doc_chart_t chart;
	vgfx_image_t image;
	char *caption;
	vgfx_record_t *record;
	vgfx_fix_t width;
	vgfx_fix_t height;
} element_t;

struct doc_story {
	char *title;
	char *header[3];
	char *footer[3];
	element_t *first;
	element_t **last;
};

/** Line of a text */
typedef struct {
	size_t start;
	/** Number of glyphs without spaces at the end */
	size_t count;
	vgfx_fix_t width;
	/** The paragraph does not continue on the next line */
	bool last;
} line_t;

/** Text divided to lines */
typedef struct {
	vgfx_fix_t size;
	/** Distance of lines */
	vgfx_fix_t height;
	vgfx_glyph_t *glyphs;
	/** Index of the span for each glyph */
	uint16_t *owner;
	size_t count;
	size_t alloc;
	vgfx_font_t **fonts;
	vgfx_color_t *colors;
	line_t *lines;
	size_t nlines;
	size_t alines;
} text_t;

extern void doc_set_scale(doc_t *, int);

extern errno_t text_create(const doc_span_t *, size_t, vgfx_fix_t, int,
    vgfx_fix_t, bool, text_t **);
extern void text_destroy(text_t *);
extern errno_t text_draw_line(vgfx_context_t *, const text_t *, size_t,
    vgfx_fix_t, vgfx_fix_t, vgfx_fix_t, doc_align_t);
extern errno_t text_simple(vgfx_context_t *, const char *, doc_font_t,
    vgfx_fix_t, vgfx_color_t, vgfx_fix_t, vgfx_fix_t, vgfx_fix_t, doc_align_t,
    vgfx_fix_t *);

extern errno_t chart_draw(vgfx_context_t *, const doc_chart_t *, vgfx_fix_t,
    vgfx_fix_t, vgfx_fix_t, vgfx_fix_t);

#endif

/** @}
 */
