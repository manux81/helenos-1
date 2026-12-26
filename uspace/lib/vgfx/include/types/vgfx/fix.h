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
 * @file Fixed point numbers
 */

#ifndef _TYPES_VGFX_FIX_H
#define _TYPES_VGFX_FIX_H

#include <stdint.h>

/** Fixed point number with 16 fractional bits.
 *
 * Integers give the same results on all architectures, including the ones
 * without a floating point unit.
 */
typedef int32_t vgfx_fix_t;

enum {
	vgfx_fix_shift = 16,
	vgfx_fix_one = 1 << vgfx_fix_shift,
	vgfx_fix_half = vgfx_fix_one / 2,
	/** Greatest magnitude of a coordinate */
	vgfx_coord_max = 0x7fff0000
};

typedef struct {
	vgfx_fix_t x;
	vgfx_fix_t y;
} vgfx_point_t;

/** Rectangle, @c p0 is included, @c p1 is not */
typedef struct {
	vgfx_point_t p0;
	vgfx_point_t p1;
} vgfx_rect_t;

#endif

/** @}
 */
