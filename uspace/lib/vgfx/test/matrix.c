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
 * @file Tests of matrix
 */

#include <errno.h>
#include <pcut/pcut.h>
#include <stdint.h>
#include <vgfx/fix.h>
#include <vgfx/matrix.h>

PCUT_INIT;

PCUT_TEST_SUITE(matrix);

/** Transformations are applied in the order in which they are multiplied */
PCUT_TEST(multiply)
{
	vgfx_matrix_t a, b, m;
	vgfx_point_t p = { VGFX_FIX(1), VGFX_FIX(2) };

	vgfx_matrix_scaling(VGFX_FIX(2), VGFX_FIX(3), &a);
	vgfx_matrix_translation(VGFX_FIX(10), VGFX_FIX(20), &b);
	vgfx_matrix_multiply(&a, &b, &m);
	vgfx_matrix_transform(&m, &p, &p);
	PCUT_ASSERT_INT_EQUALS(VGFX_FIX(12), p.x);
	PCUT_ASSERT_INT_EQUALS(VGFX_FIX(26), p.y);
}

/** Inverse returns point to where it was */
PCUT_TEST(invert)
{
	vgfx_matrix_t a, b, m;
	vgfx_point_t p = { VGFX_FIX(7), VGFX_FIX(-3) };

	vgfx_matrix_rotation(VGFX_FIX(90), &a);
	vgfx_matrix_translation(VGFX_FIX(5), VGFX_FIX(6), &b);
	vgfx_matrix_multiply(&a, &b, &m);
	PCUT_ASSERT_ERRNO_VAL(EOK, vgfx_matrix_invert(&m, &b));
	vgfx_matrix_transform(&m, &p, &p);
	vgfx_matrix_transform(&b, &p, &p);
	PCUT_ASSERT_INT_EQUALS(VGFX_FIX(7), p.x);
	PCUT_ASSERT_INT_EQUALS(VGFX_FIX(-3), p.y);
}

/** Matrix that reduces everything to a line has no inverse */
PCUT_TEST(invert_singular)
{
	vgfx_matrix_t m;

	vgfx_matrix_scaling(VGFX_FIX(2), 0, &m);
	PCUT_ASSERT_ERRNO_VAL(EDOM, vgfx_matrix_invert(&m, &m));
}

PCUT_EXPORT(matrix);

/** @}
 */
