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

/* Bridge between the existing Toaru TrueType engine and libvgfx PDF output. */
#ifndef _TOARU_PDF_H
#define _TOARU_PDF_H

#include <vgfx/pdf.h>

typedef struct tt_pdf_font tt_pdf_font_t;

/** Open a trusted, embeddable TrueType file with the existing parser. Name
 * is its PostScript name. The PDF document owns the embedded resource. */
extern errno_t tt_pdf_font_open(vgfx_pdf_t *, const char *, const char *,
    tt_pdf_font_t **);
extern void tt_pdf_font_close(tt_pdf_font_t *);
/** Draw a single UTF-8 line at the baseline, using the active page context. */
extern errno_t tt_pdf_text(tt_pdf_font_t *, vgfx_fix_t, vgfx_fix_t,
    vgfx_fix_t, const char *);

#endif
