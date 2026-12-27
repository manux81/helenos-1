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
 * @file Communication with the process that reads a document
 */

#ifndef _IPC_PREVIEW_H
#define _IPC_PREVIEW_H

#include <ipc/common.h>
#include <stdbool.h>
#include <stdint.h>

/** Start of names of services, the rest is given by the client */
#define SERVICE_NAME_PREVIEW_DOC  "preview/doc-"
/** Service of the application */
#define SERVICE_NAME_PREVIEW      "preview/window"

enum {
	preview_max_input = 64 * 1024 * 1024
};

/** Requests to the process of a document.
 *
 * Longer data are sent in parts before the request and results are read
 * in parts after it.
 */
typedef enum {
	/** Share memory for pictures: size */
	PREVIEW_DOC_SHARE = IPC_FIRST_USER_METHOD,
	/** Add data to the input: total size, only with the first part */
	PREVIEW_DOC_INPUT,
	/** Read a part of the result: position */
	PREVIEW_DOC_RESULT,
	/** Open file. Input: path and password that end by zero. Returns kind
	 * and number of pages, the result has sizes of pages.
	 */
	PREVIEW_DOC_OPEN,
	/** Draw what is in the shared memory */
	PREVIEW_DOC_RENDER,
	/** Get text: page */
	PREVIEW_DOC_TEXT,
	/** Get items: kind, page */
	PREVIEW_DOC_ITEMS,
	/** Set annotations of a page: page. Input: annotations. */
	PREVIEW_DOC_NOTES,
	/** Set which part of a picture is visible: page. Input: rectangle or
	 * nothing.
	 */
	PREVIEW_DOC_CROP,
	/** Write file: format, resolution, quality, number of pages. Input:
	 * pages and path.
	 */
	PREVIEW_DOC_WRITE,
	/** Write recorded drawing of pages: number of pages. Input: pages and
	 * path.
	 */
	PREVIEW_DOC_RECORD
} preview_doc_request_t;

/** Start of the shared memory, pixels follow */
typedef struct {
	/** The client does not need the result any more */
	volatile uint32_t cancel;
	/** What could not be drawn */
	uint32_t missing;
	uint64_t page;
	int32_t rotate;
	int32_t x;
	int32_t y;
	int32_t width;
	int32_t height;
	int32_t pattern;
	double scale;
	uint32_t pixels[];
} preview_shared_t;

/** Page in the input */
typedef struct {
	uint64_t page;
	int32_t rotate;
	int32_t unused;
} preview_page_data_t;

/** Annotation in the input, points and text with zero follow */
typedef struct {
	uint32_t kind;
	uint32_t color;
	int32_t size;
	uint32_t npoints;
	uint32_t text_size;
} preview_note_data_t;

/** Item in the result, title and value with zeros follow */
typedef struct {
	uint64_t page;
	uint32_t level;
	uint32_t title_size;
	uint32_t value_size;
	uint32_t unused;
	double rect[4];
} preview_item_data_t;

/** Requests to the application */
typedef enum {
	/** Show documents: page or @c SIZE_MAX, flags. Data: paths that end
	 * by zero.
	 */
	PREVIEW_OPEN = IPC_FIRST_USER_METHOD,
	/** Go to page */
	PREVIEW_GO,
	/** Find text: from the start or next. Data: text. Returns page or
	 * @c SIZE_MAX.
	 */
	PREVIEW_FIND,
	/** Show print dialog */
	PREVIEW_PRINT,
	/** Get text that describes what is open */
	PREVIEW_STATE
} preview_request_t;

#endif

/** @}
 */
