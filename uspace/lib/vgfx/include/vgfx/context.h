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
 * @file Graphics context
 */

#ifndef _VGFX_CONTEXT_H
#define _VGFX_CONTEXT_H

#include <errno.h>
#include <types/vgfx/context.h>

extern errno_t vgfx_context_create(const vgfx_backend_ops_t *, void *,
    const vgfx_matrix_t *, vgfx_context_t **);
extern void vgfx_context_destroy(vgfx_context_t *);

extern errno_t vgfx_save(vgfx_context_t *);
extern errno_t vgfx_restore(vgfx_context_t *);

extern void vgfx_translate(vgfx_context_t *, vgfx_fix_t, vgfx_fix_t);
extern void vgfx_scale(vgfx_context_t *, vgfx_fix_t, vgfx_fix_t);
extern void vgfx_rotate(vgfx_context_t *, vgfx_fix_t);
extern void vgfx_transform(vgfx_context_t *, const vgfx_matrix_t *);
extern void vgfx_get_ctm(vgfx_context_t *, vgfx_matrix_t *);

extern void vgfx_set_fill_color(vgfx_context_t *, vgfx_color_t);
extern void vgfx_set_stroke_color(vgfx_context_t *, vgfx_color_t);
extern errno_t vgfx_set_fill_paint(vgfx_context_t *, const vgfx_paint_t *);
extern errno_t vgfx_set_stroke_paint(vgfx_context_t *, const vgfx_paint_t *);
extern errno_t vgfx_set_stroke_style(vgfx_context_t *,
    const vgfx_stroke_style_t *);
extern errno_t vgfx_set_line_width(vgfx_context_t *, vgfx_fix_t);
extern errno_t vgfx_set_alpha(vgfx_context_t *, vgfx_fix_t);
extern errno_t vgfx_set_op(vgfx_context_t *, vgfx_op_t);

extern errno_t vgfx_clip(vgfx_context_t *, const vgfx_path_t *,
    vgfx_fill_rule_t);
extern errno_t vgfx_fill(vgfx_context_t *, const vgfx_path_t *,
    vgfx_fill_rule_t);
extern errno_t vgfx_stroke(vgfx_context_t *, const vgfx_path_t *);
extern errno_t vgfx_draw_image(vgfx_context_t *, const vgfx_image_t *,
    vgfx_fix_t, vgfx_fix_t, vgfx_fix_t, vgfx_fix_t);

extern void vgfx_paint_solid_init(vgfx_paint_t *, vgfx_color_t);
extern void vgfx_paint_linear_init(vgfx_paint_t *, vgfx_fix_t, vgfx_fix_t,
    vgfx_fix_t, vgfx_fix_t);
extern void vgfx_paint_radial_init(vgfx_paint_t *, vgfx_fix_t, vgfx_fix_t,
    vgfx_fix_t);
extern errno_t vgfx_paint_add_stop(vgfx_paint_t *, vgfx_fix_t, vgfx_color_t);

#endif

/** @}
 */
