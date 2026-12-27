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

/** @addtogroup preview
 * @{
 */
/**
 * @file Reading of one document
 */

#ifndef PREVIEW_SERVER_H
#define PREVIEW_SERVER_H

#include <errno.h>
#include <gfximage/image.h>
#include <ipc/preview.h>
#include <pdf/pdf.h>
#include <preview/document.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/** Data that grow */
typedef struct {
	uint8_t *data;
	size_t size;
	size_t alloc;
	bool failed;
} buffer_t;

/** Annotations of a page that are not in the file */
typedef struct {
	pdf_note_t *notes;
	size_t count;
} notes_t;

/** Visible part of a picture */
typedef struct {
	int x0;
	int y0;
	int x1;
	int y1;
} crop_t;

typedef struct {
	preview_kind_t kind;
	char *path;
	/** Contents of the file, it belongs to @c pdf if there is one */
	uint8_t *data;
	size_t size;
	size_t npages;
	/** Annotations or parts of all pages, only one of them is used */
	notes_t *notes;
	crop_t *crops;
	pdf_doc_t *pdf;
	/** The last used picture of the file */
	gfximage_t image;
	gfximage_info_t info;
	size_t frame;
} document_t;

extern void buffer_add(buffer_t *, const void *, size_t);
extern void buffer_fini(buffer_t *);
extern void add_item(buffer_t *, const char *, const char *, unsigned, size_t,
    const vgfx_rect_t *);

extern errno_t pdf_start(document_t *, const char *);
extern errno_t pdf_sizes(document_t *, buffer_t *);
extern errno_t pdf_render(document_t *, const preview_render_t *,
    preview_shared_t *, vgfx_context_t *);
extern errno_t pdf_items(document_t *, preview_items_t, size_t, buffer_t *);
extern errno_t pdf_set_notes(document_t *, size_t, const uint8_t *, size_t);

extern errno_t picture_start(document_t *);
extern errno_t picture_sizes(document_t *, buffer_t *);
extern errno_t picture_size(document_t *, size_t, preview_page_t *);
extern errno_t picture_render(document_t *, const preview_render_t *,
    vgfx_context_t *);
extern errno_t picture_items(document_t *, preview_items_t, buffer_t *);
extern errno_t picture_set_crop(document_t *, size_t, const double *);
extern errno_t picture_get(document_t *, size_t, int, gfximage_t *);

extern errno_t render(document_t *, const preview_render_t *,
    preview_shared_t *, uint32_t *);
extern errno_t write_file(document_t *, const preview_write_t *,
    const preview_page_data_t *, size_t, const char *);
extern errno_t write_record(document_t *, const preview_page_data_t *, size_t,
    const char *);

#endif

/** @}
 */
