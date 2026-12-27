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
 * @file Contents of a document that is not divided to pages yet
 */

#ifndef _TYPES_DOC_STORY_H
#define _TYPES_DOC_STORY_H

#include <stdbool.h>
#include <stddef.h>
#include <types/doc/doc.h>
#include <types/vgfx/context.h>

struct doc_story;
typedef struct doc_story doc_story_t;

typedef enum {
	doc_left,
	doc_center,
	doc_right,
	doc_justify
} doc_align_t;

/** Style of a paragraph, sizes are in points */
typedef struct {
	doc_font_t font;
	vgfx_fix_t size;
	vgfx_color_t color;
	doc_align_t align;
	/** Distance of lines in percent of the size */
	int spacing;
	/** Space above and below */
	vgfx_fix_t before;
	vgfx_fix_t after;
	/** Distance from the left margin */
	vgfx_fix_t indent;
	/** Text to the left of the first line, for example a bullet, or
	 * @c NULL
	 */
	const char *marker;
	/** Keep spaces and lines as they are, long lines are broken anywhere */
	bool exact;
	/** Do not leave it at the end of a page */
	bool keep;
} doc_style_t;

/** Part of a paragraph */
typedef struct {
	const char *text;
	doc_font_t font;
	vgfx_color_t color;
} doc_span_t;

/** Table, strings are copied */
typedef struct {
	size_t columns;
	size_t rows;
	/** Cells row by row, @c NULL is an empty one */
	const char *const *cells;
	/** The first row is a header which is repeated on every page */
	bool header;
	/** Relative widths of columns or @c NULL to use the contents */
	const double *widths;
	/** Alignment of columns or @c NULL */
	const doc_align_t *align;
	/** Size of text or zero */
	vgfx_fix_t size;
} doc_table_t;

typedef enum {
	doc_chart_bar,
	doc_chart_line,
	doc_chart_pie
} doc_chart_kind_t;

/** Values of one color */
typedef struct {
	/** Name for the legend or @c NULL */
	const char *name;
	const double *values;
	/** Color or zero to choose it */
	vgfx_color_t color;
} doc_series_t;

/** Chart, everything is copied */
typedef struct {
	doc_chart_kind_t kind;
	const char *title;
	/** Names of values or @c NULL */
	const char *const *labels;
	/** Number of values in each series */
	size_t count;
	const doc_series_t *series;
	size_t nseries;
	/** Height or zero */
	vgfx_fix_t height;
} doc_chart_t;

#endif

/** @}
 */
