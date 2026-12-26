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
 * @file Conversion of curves to lines
 */

#ifndef _VGFX_PRIVATE_FLATTEN_H
#define _VGFX_PRIVATE_FLATTEN_H

#include <errno.h>
#include <stdbool.h>
#include <types/vgfx/matrix.h>
#include <types/vgfx/path.h>

/** Receiver of lines */
typedef struct {
	/** Start new subpath */
	errno_t (*move_to)(void *, const vgfx_point_t *);
	/** Line from the previous point */
	errno_t (*line_to)(void *, const vgfx_point_t *);
	/** End subpath. The argument tells whether it was closed. */
	errno_t (*end)(void *, bool);
} vgfx_flatten_ops_t;

extern errno_t vgfx_flatten(const vgfx_path_t *, const vgfx_matrix_t *,
    vgfx_fix_t, const vgfx_flatten_ops_t *, void *);

#endif

/** @}
 */
