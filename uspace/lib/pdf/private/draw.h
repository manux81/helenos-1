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
 * @file Drawing of pages
 */

#ifndef _PDF_PRIVATE_DRAW_H
#define _PDF_PRIVATE_DRAW_H

#include <pdf/pdf.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <vgfx/bitmap.h>
#include "font.h"
#include "object.h"

/** Rectangle on a page */
typedef struct {
	double x0;
	double y0;
	double x1;
	double y1;
} box_t;

/** Opacity of all pixels of a page */
typedef struct {
	unsigned refcnt;
	uint8_t *values;
	/** What it was made of */
	const obj_t *dict;
	mat_t ctm;
} mask_t;

typedef struct {
	const space_t *space;
	double comps[max_comps];
	uint32_t color;
	/** Pattern or @c NULL */
	const obj_t *pattern;
} color_t;

/** Graphics state */
typedef struct {
	mat_t ctm;
	color_t fill;
	color_t stroke;
	double fill_alpha;
	double stroke_alpha;
	vgfx_op_t op;
	double width;
	vgfx_cap_t cap;
	vgfx_join_t join;
	double miter;
	double dash[vgfx_dash_max];
	size_t ndash;
	double phase;
	/** Rectangle that contains everything visible. Rectangular clipping
	 * paths are only here.
	 */
	box_t clip;
	mask_t *mask;
	font_t *font;
	double size;
	double char_space;
	double word_space;
	double stretch;
	double leading;
	double rise;
	int render;
} gstate_t;

/** Text being collected */
typedef struct {
	pdf_text_t *text;
	size_t alloc;
	bool failed;
} sink_t;

typedef struct {
	pdf_doc_t *doc;
	pdf_draw_t *draw;
	/** Output or @c NULL if only text is needed */
	vgfx_context_t *ctx;
	sink_t *sink;
	/** Temporary objects of an operator and of a whole page */
	pool_t temp;
	pool_t pool;
	gstate_t gs;
	gstate_t *stack;
	size_t depth;
	size_t astack;
	/** Size of the page in points */
	double width;
	double height;
	/** Transformation at the start of the page */
	mat_t base;
	int forms;
	/** Colors cannot be changed */
	bool no_color;
	/** Parts that are not visible */
	int hidden;
	unsigned long steps;
	bool stop;
	/** The mask is being made */
	bool in_mask;
} interp_t;

/** Drawing to memory instead of the output */
typedef struct {
	vgfx_context_t *saved;
	vgfx_surface_t surface;
	/** Position in pixels */
	int x;
	int y;
	box_t box;
} layer_t;

extern bool cancelled(interp_t *);
extern bool layer_begin(interp_t *, const box_t *, layer_t *);
extern void layer_end(interp_t *, layer_t *, double, vgfx_op_t);
extern void box_transform(const mat_t *, const double *, box_t *);
extern bool box_intersect(box_t *, const box_t *);
extern bool mat_invert(const mat_t *, mat_t *);

/** Picture being drawn, data can be @c NULL if they are in a stream */
extern void image_draw(interp_t *, const obj_t *, const obj_t *, uint8_t *,
    size_t);
extern void shading_draw(interp_t *, const obj_t *, const obj_t *,
    const mat_t *, bool);

#endif

/** @}
 */
