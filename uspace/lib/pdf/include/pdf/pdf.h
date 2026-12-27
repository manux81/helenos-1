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
 * @file Reading of PDF documents
 *
 * Documents come from any program and from the Internet. A damaged part is
 * skipped, functions fail only if nothing can be read.
 */

#ifndef _PDF_PDF_H
#define _PDF_PDF_H

#include <errno.h>
#include <stddef.h>
#include <stdio.h>
#include <types/pdf/pdf.h>
#include <types/vgfx/context.h>

extern errno_t pdf_open(const char *, const char *, pdf_doc_t **);
extern errno_t pdf_open_data(void *, size_t, const char *, pdf_doc_t **);
extern void pdf_close(pdf_doc_t *);

extern size_t pdf_page_count(const pdf_doc_t *);
extern errno_t pdf_page_size(pdf_doc_t *, size_t, vgfx_fix_t *, vgfx_fix_t *);
extern errno_t pdf_draw_page(pdf_doc_t *, size_t, vgfx_context_t *,
    pdf_draw_t *);

extern errno_t pdf_page_text(pdf_doc_t *, size_t, pdf_text_t *);
extern void pdf_text_fini(pdf_text_t *);
extern char *pdf_text_str(const pdf_text_t *, size_t, size_t);
extern bool pdf_text_find(const pdf_text_t *, const char *, size_t, size_t *,
    size_t *);

extern char *pdf_info(pdf_doc_t *, const char *);
extern const char *pdf_version(const pdf_doc_t *);
extern bool pdf_encrypted(const pdf_doc_t *);
extern errno_t pdf_outline(pdf_doc_t *, pdf_outline_t **, size_t *);
extern void pdf_outline_free(pdf_outline_t *, size_t);
extern errno_t pdf_links(pdf_doc_t *, size_t, pdf_link_t **, size_t *);
extern void pdf_links_free(pdf_link_t *, size_t);

extern errno_t pdf_draw_notes(vgfx_context_t *, const pdf_note_t *, size_t);
extern errno_t pdf_write_pages(const pdf_page_ref_t *, size_t, FILE *);

#endif

/** @}
 */
