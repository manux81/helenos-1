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
 * @file Document divided to pages
 *
 * Pages keep drawing operations of libvgfx. The preview, PDF and printers get
 * the same operations, therefore the results cannot differ in layout.
 * All sizes are in points (1/72 inch), the origin is the top left corner.
 */

#ifndef _DOC_DOC_H
#define _DOC_DOC_H

#include <errno.h>
#include <stddef.h>
#include <stdio.h>
#include <types/doc/doc.h>
#include <types/vgfx/context.h>
#include <types/vgfx/font.h>

extern errno_t doc_create(const char *, doc_t **);
extern doc_t *doc_ref(doc_t *);
extern void doc_destroy(doc_t *);
extern const char *doc_title(const doc_t *);
extern errno_t doc_begin_page(doc_t *, vgfx_fix_t, vgfx_fix_t,
    vgfx_context_t **);
extern vgfx_context_t *doc_page_context(doc_t *, size_t);
extern size_t doc_page_count(const doc_t *);
extern void doc_page_size(const doc_t *, size_t, vgfx_fix_t *, vgfx_fix_t *);
extern errno_t doc_draw_page(const doc_t *, size_t, vgfx_context_t *,
    const vgfx_rect_t *);

extern errno_t doc_make_sheets(const doc_t *, const doc_setup_t *, doc_t **);
extern errno_t doc_save(const doc_t *, size_t, size_t, FILE *);
extern errno_t doc_load(FILE *, doc_t **);
extern errno_t doc_write_pdf(const doc_t *, size_t, size_t, FILE *);
extern errno_t doc_export_pdf(const doc_t *, size_t, size_t, const char *);

extern void doc_setup_init(doc_setup_t *);
extern errno_t doc_setup_size(const doc_setup_t *, vgfx_fix_t *,
    vgfx_fix_t *);
extern errno_t doc_setup_check(const doc_setup_t *);
extern const char *doc_paper_name(vgfx_paper_t);
extern errno_t doc_paper_by_name(const char *, vgfx_paper_t *);

extern errno_t doc_font_get(doc_font_t, vgfx_font_t **);
extern errno_t doc_font_find(void *, const char *, vgfx_font_t **);

#endif

/** @}
 */
