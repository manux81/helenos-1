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
 * @file Documents that are read by another process
 */

#ifndef _PREVIEW_DOCUMENT_H
#define _PREVIEW_DOCUMENT_H

#include <errno.h>
#include <types/doc/doc.h>
#include <types/preview/document.h>

extern errno_t preview_doc_open(const char *, const char *, preview_doc_t **);
extern void preview_doc_close(preview_doc_t *);
extern void preview_doc_cancel(preview_doc_t *);

extern preview_kind_t preview_doc_kind(const preview_doc_t *);
extern size_t preview_doc_page_count(const preview_doc_t *);
extern const preview_page_t *preview_doc_page(const preview_doc_t *, size_t);

extern errno_t preview_doc_render(preview_doc_t *, const preview_render_t *,
    uint32_t *, unsigned *);
extern errno_t preview_doc_text(preview_doc_t *, size_t, pdf_text_t *);
extern errno_t preview_doc_items(preview_doc_t *, preview_items_t, size_t,
    preview_item_t **, size_t *);
extern void preview_items_free(preview_item_t *, size_t);

extern errno_t preview_doc_set_notes(preview_doc_t *, size_t,
    const pdf_note_t *, size_t);
extern errno_t preview_doc_set_crop(preview_doc_t *, size_t,
    const double *);
extern errno_t preview_doc_write(preview_doc_t *, const preview_write_t *,
    const preview_write_page_t *, size_t, const char *);
extern errno_t preview_doc_record(preview_doc_t *,
    const preview_write_page_t *, size_t, doc_t **);

extern bool preview_supported(const char *);
extern preview_format_t preview_format_by_name(const char *);

extern void preview_rotate_point(const preview_page_t *, int, double, double,
    double *, double *);
extern void preview_unrotate_point(const preview_page_t *, int, double, double,
    double *, double *);

#endif

/** @}
 */
