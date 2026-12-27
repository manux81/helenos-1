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

/** @addtogroup libpreview
 * @{
 */
/**
 * @file Types for documents that are read by another process
 */

#ifndef _TYPES_PREVIEW_DOCUMENT_H
#define _TYPES_PREVIEW_DOCUMENT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <types/pdf/pdf.h>

struct preview_doc;
typedef struct preview_doc preview_doc_t;

typedef enum {
	/** Pages with text */
	preview_kind_pdf,
	/** One or more pictures */
	preview_kind_picture
} preview_kind_t;

/** Page of a document.
 *
 * All coordinates that are not in pixels are in units of the document: points
 * of a PDF file or pixels of a picture. The origin is the top left corner.
 */
typedef struct {
	double width;
	double height;
} preview_page_t;

/** What is drawn */
typedef struct {
	size_t page;
	/** How the page is turned, clockwise in degrees */
	int rotate;
	/** Pixels per unit */
	double scale;
	/** Part of the turned and scaled page in pixels */
	int x;
	int y;
	int width;
	int height;
	/** Show transparent parts of pictures as a pattern */
	bool pattern;
} preview_render_t;

typedef enum {
	/** The same format as the original has */
	preview_format_same,
	preview_format_pdf,
	preview_format_png,
	preview_format_jpeg,
	preview_format_bmp,
	preview_format_tiff
} preview_format_t;

/** One page of a new file */
typedef struct {
	size_t page;
	int rotate;
} preview_write_page_t;

typedef struct {
	preview_format_t format;
	/** Resolution of pictures of pages in pixels per inch */
	unsigned dpi;
	/** Quality of JPEG from 1 to 100 */
	unsigned quality;
} preview_write_t;

typedef struct {
	/** Name or text */
	char *title;
	/** Value or an address, can be @c NULL */
	char *value;
	/** Depth of a chapter */
	unsigned level;
	/** Number of the page or @c SIZE_MAX */
	size_t page;
	/** Area of a link */
	double x0;
	double y0;
	double x1;
	double y1;
} preview_item_t;

typedef enum {
	/** Title, author, number of pages and so on */
	preview_items_info,
	/** Chapters */
	preview_items_outline,
	/** Links of one page */
	preview_items_links
} preview_items_t;

#endif

/** @}
 */
