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
 */

#ifndef _TYPES_DOC_DOC_H
#define _TYPES_DOC_DOC_H

#include <stdbool.h>
#include <types/vgfx/fix.h>
#include <vgfx/pdf.h>

struct doc;
typedef struct doc doc_t;

/** Fonts that are always available */
typedef enum {
	doc_font_sans,
	doc_font_bold,
	doc_font_mono,
	doc_font_count
} doc_font_t;

enum {
	doc_scale_min = 25,
	doc_scale_max = 200
};

/** How a document is put on paper */
typedef struct {
	vgfx_paper_t paper;
	bool landscape;
	/** Margins in points */
	vgfx_fix_t left;
	vgfx_fix_t top;
	vgfx_fix_t right;
	vgfx_fix_t bottom;
	/** Size of the contents in percent */
	int scale;
} doc_setup_t;

#endif

/** @}
 */
