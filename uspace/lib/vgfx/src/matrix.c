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

#include <errno.h>
#include <vgfx/fix.h>
#include <vgfx/matrix.h>

/** Get transformation that does not change anything. */
void vgfx_matrix_identity(vgfx_matrix_t *m)
{
	m->a = vgfx_fix_one;
	m->b = 0;
	m->c = 0;
	m->d = vgfx_fix_one;
	m->e = 0;
	m->f = 0;
}

/** Get translation. */
void vgfx_matrix_translation(vgfx_fix_t x, vgfx_fix_t y, vgfx_matrix_t *m)
{
	vgfx_matrix_identity(m);
	m->e = x;
	m->f = y;
}

/** Get scaling. */
void vgfx_matrix_scaling(vgfx_fix_t x, vgfx_fix_t y, vgfx_matrix_t *m)
{
	vgfx_matrix_identity(m);
	m->a = x;
	m->d = y;
}

/** Get rotation.
 *
 * @param angle Angle in degrees. The rotation is clockwise if the Y axis
 *              points down.
 * @param m Place to store the transformation
 */
void vgfx_matrix_rotation(vgfx_fix_t angle, vgfx_matrix_t *m)
{
	vgfx_fix_t s, c;

	vgfx_sincos(angle, &s, &c);
	m->a = c;
	m->b = s;
	m->c = -s;
	m->d = c;
	m->e = 0;
	m->f = 0;
}

/** Compute p * q + r * s with a single rounding. */
static vgfx_fix_t mul_add(vgfx_fix_t p, vgfx_fix_t q, vgfx_fix_t r,
    vgfx_fix_t s)
{
	/* Halves of the products cannot overflow when they are added */
	int64_t sum = ((int64_t) p * q >> 1) + ((int64_t) r * s >> 1);

	return vgfx_fix_sat((sum + vgfx_fix_half / 2) >> (vgfx_fix_shift - 1));
}

/** Combine transformations.
 *
 * @param first Transformation that is applied first
 * @param second Transformation that is applied to the result of @a first
 * @param res Place to store result, can be the same as the arguments
 */
void vgfx_matrix_multiply(const vgfx_matrix_t *first,
    const vgfx_matrix_t *second, vgfx_matrix_t *res)
{
	vgfx_matrix_t r;

	r.a = mul_add(first->a, second->a, first->b, second->c);
	r.b = mul_add(first->a, second->b, first->b, second->d);
	r.c = mul_add(first->c, second->a, first->d, second->c);
	r.d = mul_add(first->c, second->b, first->d, second->d);
	r.e = vgfx_fix_sat((int64_t) mul_add(first->e, second->a, first->f,
	    second->c) + second->e);
	r.f = vgfx_fix_sat((int64_t) mul_add(first->e, second->b, first->f,
	    second->d) + second->f);
	*res = r;
}

/** Compute inverse transformation.
 *
 * @param m Transformation
 * @param res Place to store inverse, can be the same as @a m
 * @return EOK on success, EDOM if the transformation cannot be inverted
 */
errno_t vgfx_matrix_invert(const vgfx_matrix_t *m, vgfx_matrix_t *res)
{
	/* Determinant with 31 fractional bits */
	int64_t det = ((int64_t) m->a * m->d >> 1) -
	    ((int64_t) m->b * m->c >> 1);
	vgfx_matrix_t r;

	if (det == 0)
		return EDOM;

	r.a = vgfx_fix_sat((int64_t) m->d * ((int64_t) 1 << 31) / det);
	r.b = vgfx_fix_sat((int64_t) -m->b * ((int64_t) 1 << 31) / det);
	r.c = vgfx_fix_sat((int64_t) -m->c * ((int64_t) 1 << 31) / det);
	r.d = vgfx_fix_sat((int64_t) m->a * ((int64_t) 1 << 31) / det);
	r.e = -mul_add(m->e, r.a, m->f, r.c);
	r.f = -mul_add(m->e, r.b, m->f, r.d);
	*res = r;
	return EOK;
}

/** Transform point.
 *
 * @param m Transformation
 * @param p Point
 * @param res Place to store result, can be the same as @a p
 */
void vgfx_matrix_transform(const vgfx_matrix_t *m, const vgfx_point_t *p,
    vgfx_point_t *res)
{
	vgfx_point_t r;

	r.x = vgfx_fix_sat((int64_t) mul_add(m->a, p->x, m->c, p->y) + m->e);
	r.y = vgfx_fix_sat((int64_t) mul_add(m->b, p->x, m->d, p->y) + m->f);
	*res = r;
}

/** Get upper estimate of how much can the transformation enlarge things. */
vgfx_fix_t vgfx_matrix_max_scale(const vgfx_matrix_t *m)
{
	vgfx_fix_t x = vgfx_fix_hypot(m->a, m->b);
	vgfx_fix_t y = vgfx_fix_hypot(m->c, m->d);

	return x > y ? x : y;
}

/** @}
 */
