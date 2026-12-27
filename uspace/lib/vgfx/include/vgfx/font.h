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

/** @addtogroup libvgfx
 * @{
 */
/**
 * @file Font
 */

#ifndef _VGFX_FONT_H
#define _VGFX_FONT_H

#include <errno.h>
#include <stddef.h>
#include <types/vgfx/context.h>
#include <types/vgfx/font.h>

extern errno_t vgfx_font_create(const vgfx_font_ops_t *, void *,
    const vgfx_font_info_t *, vgfx_font_t **);
extern vgfx_font_t *vgfx_font_ref(vgfx_font_t *);
extern void vgfx_font_unref(vgfx_font_t *);
extern const vgfx_font_info_t *vgfx_font_get_info(vgfx_font_t *);
extern errno_t vgfx_font_open(vgfx_font_t *, FILE **);
extern errno_t vgfx_font_map(vgfx_font_t *, uint32_t, vgfx_glyph_t *);
extern errno_t vgfx_font_outline(vgfx_font_t *, uint16_t,
    const vgfx_path_t **);
extern errno_t vgfx_font_map_str(vgfx_font_t *, const char *, size_t,
    vgfx_glyph_t **, size_t *);
extern vgfx_fix_t vgfx_glyphs_width(const vgfx_glyph_t *, size_t, vgfx_fix_t);

extern errno_t vgfx_draw_glyphs(vgfx_context_t *, const vgfx_run_t *);
extern errno_t vgfx_draw_text(vgfx_context_t *, vgfx_font_t *, vgfx_fix_t,
    vgfx_fix_t, vgfx_fix_t, const char *);

#endif

/** @}
 */
