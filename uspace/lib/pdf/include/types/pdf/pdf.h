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
 * @file PDF document types
 */

#ifndef _TYPES_PDF_PDF_H
#define _TYPES_PDF_PDF_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <types/vgfx/context.h>
#include <types/vgfx/fix.h>

struct pdf_doc;
typedef struct pdf_doc pdf_doc_t;

/** Parameters of drawing */
typedef struct {
	/** Pixels per point. Parts that have to be composed in memory use this
	 * resolution.
	 */
	double scale;
	/** Return @c true to stop drawing, can be @c NULL */
	bool (*cancel)(void *);
	void *arg;
	/** What could not be drawn, see pdf_missing_* */
	unsigned missing;
} pdf_draw_t;

/** Features which a page needs, but they are not supported */
enum {
	/** Picture in the JPEG 2000 format */
	pdf_missing_jpx = 1,
	/** Picture in the JBIG2 format */
	pdf_missing_jbig2 = 2,
	/** Font that is not in the file and there is no similar one */
	pdf_missing_font = 4,
	/** Something else */
	pdf_missing_other = 8
};

/** Character of a page */
typedef struct {
	/** Character or zero if it is not known */
	uint32_t unicode;
	/** Corners of its area from the start of the baseline: bottom start,
	 * bottom end, top end, top start. The origin is the top left corner of
	 * the page.
	 */
	vgfx_point_t quad[4];
} pdf_char_t;

/** Text of a page in the order in which it is read.
 *
 * Spaces and ends of lines that are not in the file have an empty area.
 */
typedef struct {
	pdf_char_t *chars;
	size_t count;
} pdf_text_t;

/** Item of the outline (bookmark) */
typedef struct {
	char *title;
	/** Depth from zero */
	unsigned level;
	/** Number of the page from zero or @c SIZE_MAX */
	size_t page;
} pdf_outline_t;

/** Area with a link */
typedef struct {
	vgfx_rect_t rect;
	/** Number of the page from zero or @c SIZE_MAX */
	size_t page;
	/** Address or @c NULL */
	char *uri;
} pdf_link_t;

/** Kind of a new annotation */
typedef enum {
	/** Colored background of a text */
	pdf_note_highlight,
	pdf_note_underline,
	pdf_note_strikeout,
	/** Text in a box */
	pdf_note_text,
	/** Rectangle */
	pdf_note_box,
	/** Drawing by hand */
	pdf_note_ink
} pdf_note_kind_t;

/** New annotation, coordinates are on the page as it is displayed */
typedef struct {
	pdf_note_kind_t kind;
	vgfx_color_t color;
	/** Highlight, underline and strikeout: two corners of every line.
	 * Text and rectangle: two corners. Ink: points of the line.
	 */
	vgfx_point_t *points;
	size_t npoints;
	/** Text in UTF-8 or @c NULL */
	char *text;
	/** Size of text in points or width of lines */
	vgfx_fix_t size;
} pdf_note_t;

/** Page of a new document */
typedef struct {
	/** Document with the page */
	pdf_doc_t *doc;
	/** Number of the page in it */
	size_t page;
	/** How it is turned in addition to the original, clockwise in degrees
	 */
	int rotate;
	const pdf_note_t *notes;
	size_t nnotes;
} pdf_page_ref_t;

#endif

/** @}
 */
