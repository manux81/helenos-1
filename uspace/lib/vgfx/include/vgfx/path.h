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
 * @file Path
 */

#ifndef _VGFX_PATH_H
#define _VGFX_PATH_H

#include <errno.h>
#include <stdbool.h>
#include <stddef.h>
#include <types/vgfx/matrix.h>
#include <types/vgfx/path.h>

extern errno_t vgfx_path_create(vgfx_path_t **);
extern void vgfx_path_destroy(vgfx_path_t *);
extern void vgfx_path_clear(vgfx_path_t *);
extern errno_t vgfx_path_move_to(vgfx_path_t *, vgfx_fix_t, vgfx_fix_t);
extern errno_t vgfx_path_line_to(vgfx_path_t *, vgfx_fix_t, vgfx_fix_t);
extern errno_t vgfx_path_quad_to(vgfx_path_t *, vgfx_fix_t, vgfx_fix_t,
    vgfx_fix_t, vgfx_fix_t);
extern errno_t vgfx_path_curve_to(vgfx_path_t *, vgfx_fix_t, vgfx_fix_t,
    vgfx_fix_t, vgfx_fix_t, vgfx_fix_t, vgfx_fix_t);
extern errno_t vgfx_path_close(vgfx_path_t *);
extern errno_t vgfx_path_rect(vgfx_path_t *, vgfx_fix_t, vgfx_fix_t,
    vgfx_fix_t, vgfx_fix_t);
extern errno_t vgfx_path_round_rect(vgfx_path_t *, vgfx_fix_t, vgfx_fix_t,
    vgfx_fix_t, vgfx_fix_t, vgfx_fix_t);
extern errno_t vgfx_path_ellipse(vgfx_path_t *, vgfx_fix_t, vgfx_fix_t,
    vgfx_fix_t, vgfx_fix_t);
extern errno_t vgfx_path_polygon(vgfx_path_t *, const vgfx_point_t *, size_t);
extern errno_t vgfx_path_append(vgfx_path_t *, const vgfx_path_t *,
    const vgfx_matrix_t *);
extern bool vgfx_path_is_empty(const vgfx_path_t *);
extern bool vgfx_path_get_current(const vgfx_path_t *, vgfx_point_t *);
extern void vgfx_path_get_bounds(const vgfx_path_t *, vgfx_rect_t *);
extern void vgfx_path_first(const vgfx_path_t *, vgfx_path_iter_t *);
extern bool vgfx_path_next(vgfx_path_iter_t *, vgfx_verb_t *,
    const vgfx_point_t **);

#endif

/** @}
 */
