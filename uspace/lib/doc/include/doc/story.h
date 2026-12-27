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
 *
 * It can be divided again when size of paper or margins change.
 */

#ifndef _DOC_STORY_H
#define _DOC_STORY_H

#include <errno.h>
#include <stddef.h>
#include <types/doc/doc.h>
#include <types/doc/story.h>
#include <types/vgfx/context.h>
#include <types/vgfx/record.h>

extern errno_t doc_story_create(const char *, doc_story_t **);
extern void doc_story_destroy(doc_story_t *);
extern const char *doc_story_title(const doc_story_t *);
extern errno_t doc_story_set_header(doc_story_t *, const char *, const char *,
    const char *);
extern errno_t doc_story_set_footer(doc_story_t *, const char *, const char *,
    const char *);

extern void doc_style_init(doc_style_t *);
extern void doc_style_heading(doc_style_t *, int);
extern errno_t doc_story_add_text(doc_story_t *, const doc_style_t *,
    const doc_span_t *, size_t);
extern errno_t doc_story_add_paragraph(doc_story_t *, const char *);
extern errno_t doc_story_add_heading(doc_story_t *, int, const char *);
extern errno_t doc_story_add_item(doc_story_t *, const char *, const char *);
extern errno_t doc_story_add_exact(doc_story_t *, const char *, vgfx_fix_t);
extern errno_t doc_story_add_table(doc_story_t *, const doc_table_t *);
extern errno_t doc_story_add_chart(doc_story_t *, const doc_chart_t *);
extern errno_t doc_story_add_image(doc_story_t *, const vgfx_image_t *,
    vgfx_fix_t, doc_align_t, const char *);
extern errno_t doc_story_add_drawing(doc_story_t *, vgfx_record_t *,
    vgfx_fix_t, vgfx_fix_t);
extern errno_t doc_story_add_space(doc_story_t *, vgfx_fix_t);
extern errno_t doc_story_add_line(doc_story_t *);
extern errno_t doc_story_add_break(doc_story_t *);

extern errno_t doc_story_layout(const doc_story_t *, const doc_setup_t *,
    doc_t **);

#endif

/** @}
 */
