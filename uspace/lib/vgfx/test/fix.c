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
 * @file Tests of fix
 */

#include <errno.h>
#include <pcut/pcut.h>
#include <stdint.h>
#include <vgfx/fix.h>

PCUT_INIT;

PCUT_TEST_SUITE(fix);

/** Saturation at limits of the type */
PCUT_TEST(sat)
{
	PCUT_ASSERT_INT_EQUALS(INT32_MAX, vgfx_fix_sat(INT64_MAX));
	PCUT_ASSERT_INT_EQUALS(-INT32_MAX, vgfx_fix_sat(INT64_MIN));
	PCUT_ASSERT_INT_EQUALS(-5, vgfx_fix_sat(-5));
}

/** Multiplication and division */
PCUT_TEST(mul_div)
{
	PCUT_ASSERT_INT_EQUALS(VGFX_FIX(6), vgfx_fix_mul(VGFX_FIX(2),
	    VGFX_FIX(3)));
	PCUT_ASSERT_INT_EQUALS(VGFX_FIX(-1), vgfx_fix_mul(VGFX_FIX(-2),
	    vgfx_fix_half));
	PCUT_ASSERT_INT_EQUALS(vgfx_fix_half, vgfx_fix_div(VGFX_FIX(3),
	    VGFX_FIX(6)));
}

/** Square root and length of vector */
PCUT_TEST(sqrt)
{
	PCUT_ASSERT_INT_EQUALS(0, vgfx_isqrt(0));
	PCUT_ASSERT_INT_EQUALS(3, vgfx_isqrt(15));
	PCUT_ASSERT_INT_EQUALS(4, vgfx_isqrt(16));
	PCUT_ASSERT_TRUE(vgfx_isqrt(UINT64_MAX) == UINT32_MAX);
	PCUT_ASSERT_INT_EQUALS(VGFX_FIX(5), vgfx_fix_hypot(VGFX_FIX(3),
	    VGFX_FIX(-4)));
}

/** Sine and cosine of multiples of the right angle are exact */
PCUT_TEST(sincos)
{
	vgfx_fix_t s, c;

	vgfx_sincos(0, &s, &c);
	PCUT_ASSERT_INT_EQUALS(0, s);
	PCUT_ASSERT_INT_EQUALS(vgfx_fix_one, c);
	vgfx_sincos(VGFX_FIX(90), &s, &c);
	PCUT_ASSERT_INT_EQUALS(vgfx_fix_one, s);
	PCUT_ASSERT_INT_EQUALS(0, c);
	vgfx_sincos(VGFX_FIX(-180), &s, &c);
	PCUT_ASSERT_INT_EQUALS(0, s);
	PCUT_ASSERT_INT_EQUALS(-vgfx_fix_one, c);
}

PCUT_EXPORT(fix);

/** @}
 */
