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

#include <vgfx/fix.h>

/** Limit value to the range of fixed point numbers. */
vgfx_fix_t vgfx_fix_sat(int64_t v)
{
	if (v > INT32_MAX)
		return INT32_MAX;
	/* The range is symmetric, so that it is always possible to negate */
	if (v < -INT32_MAX)
		return -INT32_MAX;
	return (vgfx_fix_t) v;
}

/** Multiply fixed point numbers. */
vgfx_fix_t vgfx_fix_mul(vgfx_fix_t a, vgfx_fix_t b)
{
	return vgfx_fix_sat(((int64_t) a * b + vgfx_fix_half) >>
	    vgfx_fix_shift);
}

/** Divide fixed point numbers.
 *
 * Division by zero gives the greatest number with the sign of the dividend.
 */
vgfx_fix_t vgfx_fix_div(vgfx_fix_t a, vgfx_fix_t b)
{
	if (b == 0)
		return a < 0 ? -INT32_MAX : INT32_MAX;
	return vgfx_fix_sat((int64_t) a * vgfx_fix_one / b);
}

/** Integer square root rounded down. */
uint32_t vgfx_isqrt(uint64_t v)
{
	uint64_t res = 0;
	uint64_t bit = (uint64_t) 1 << 62;

	while (bit > v)
		bit >>= 2;

	while (bit != 0) {
		if (v >= res + bit) {
			v -= res + bit;
			res = (res >> 1) + bit;
		} else {
			res >>= 1;
		}
		bit >>= 2;
	}

	return (uint32_t) res;
}

/** Length of a vector.
 *
 * The arguments are differences of fixed point numbers, which may need one
 * bit more than the numbers themselves.
 */
vgfx_fix_t vgfx_fix_hypot(int64_t x, int64_t y)
{
	uint64_t ux = x < 0 ? -x : x;
	uint64_t uy = y < 0 ? -y : y;
	unsigned shift = 0;

	while (((ux | uy) >> 31) != 0) {
		ux >>= 1;
		uy >>= 1;
		++shift;
	}

	return vgfx_fix_sat((int64_t) vgfx_isqrt(ux * ux + uy * uy) << shift);
}

/** Sine and cosine of angle from 0 to 45 degrees.
 *
 * @param a Angle in degrees
 * @param s Place to store sine with 30 fractional bits
 * @param c Place to store cosine with 30 fractional bits
 */
static void sincos_octant(vgfx_fix_t a, int64_t *s, int64_t *c)
{
	const int64_t one = (int64_t) 1 << 30;
	/* Pi / 180 with 30 fractional bits */
	const int64_t deg = 18740330;
	int64_t x = (a * deg) >> 16;
	int64_t x2 = (x * x) >> 30;
	int64_t t;

	/* Taylor series, the error is below the resolution of the result */
	t = one - x2 / 72;
	t = one - ((x2 * t) >> 30) / 42;
	t = one - ((x2 * t) >> 30) / 20;
	t = one - ((x2 * t) >> 30) / 6;
	*s = (x * t) >> 30;

	t = one - x2 / 90;
	t = one - ((x2 * t) >> 30) / 56;
	t = one - ((x2 * t) >> 30) / 30;
	t = one - ((x2 * t) >> 30) / 12;
	*c = one - ((x2 * t) >> 30) / 2;
}

/** Compute sine and cosine.
 *
 * @param angle Angle in degrees
 * @param rsin Place to store sine
 * @param rcos Place to store cosine
 */
void vgfx_sincos(vgfx_fix_t angle, vgfx_fix_t *rsin, vgfx_fix_t *rcos)
{
	const vgfx_fix_t full = VGFX_FIX(360);
	const vgfx_fix_t right = VGFX_FIX(90);
	vgfx_fix_t a = angle % full;
	int64_t s, c, t;
	int quadrant;

	if (a < 0)
		a += full;

	quadrant = a / right;
	a %= right;

	if (a <= right / 2) {
		sincos_octant(a, &s, &c);
	} else {
		sincos_octant(right - a, &c, &s);
	}

	while (quadrant-- > 0) {
		t = s;
		s = c;
		c = -t;
	}

	*rsin = (vgfx_fix_t) ((s + (1 << 13)) >> 14);
	*rcos = (vgfx_fix_t) ((c + (1 << 13)) >> 14);
}

/** Determine whether a number can be used as a coordinate.
 *
 * The limit guarantees that computations with 64-bit integers do not
 * overflow.
 */
bool vgfx_coord_valid(vgfx_fix_t v)
{
	return v >= -vgfx_coord_max && v <= vgfx_coord_max;
}

/** @}
 */
