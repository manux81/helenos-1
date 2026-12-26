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
 * @file Affine transformation
 */

#ifndef _VGFX_MATRIX_H
#define _VGFX_MATRIX_H

#include <errno.h>
#include <types/vgfx/matrix.h>

extern void vgfx_matrix_identity(vgfx_matrix_t *);
extern void vgfx_matrix_translation(vgfx_fix_t, vgfx_fix_t, vgfx_matrix_t *);
extern void vgfx_matrix_scaling(vgfx_fix_t, vgfx_fix_t, vgfx_matrix_t *);
extern void vgfx_matrix_rotation(vgfx_fix_t, vgfx_matrix_t *);
extern void vgfx_matrix_multiply(const vgfx_matrix_t *, const vgfx_matrix_t *,
    vgfx_matrix_t *);
extern errno_t vgfx_matrix_invert(const vgfx_matrix_t *, vgfx_matrix_t *);
extern void vgfx_matrix_transform(const vgfx_matrix_t *, const vgfx_point_t *,
    vgfx_point_t *);
extern vgfx_fix_t vgfx_matrix_max_scale(const vgfx_matrix_t *);

#endif

/** @}
 */
