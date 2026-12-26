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
 * @file Tests of path
 */

#include <errno.h>
#include <pcut/pcut.h>
#include <stdint.h>
#include <vgfx/fix.h>
#include <vgfx/path.h>

PCUT_INIT;

PCUT_TEST_SUITE(path);

static vgfx_path_t *path;

PCUT_TEST_BEFORE
{
	PCUT_ASSERT_ERRNO_VAL(EOK, vgfx_path_create(&path));
}

PCUT_TEST_AFTER
{
	vgfx_path_destroy(path);
}

/** Segments are returned in the order in which they were added */
PCUT_TEST(iterate)
{
	vgfx_path_iter_t it;
	vgfx_verb_t verb;
	const vgfx_point_t *p;

	PCUT_ASSERT_TRUE(vgfx_path_is_empty(path));
	PCUT_ASSERT_ERRNO_VAL(EOK, vgfx_path_move_to(path, 1, 2));
	PCUT_ASSERT_ERRNO_VAL(EOK, vgfx_path_curve_to(path, 3, 4, 5, 6, 7, 8));
	PCUT_ASSERT_ERRNO_VAL(EOK, vgfx_path_close(path));

	vgfx_path_first(path, &it);
	PCUT_ASSERT_TRUE(vgfx_path_next(&it, &verb, &p));
	PCUT_ASSERT_INT_EQUALS(vgfx_move_to, verb);
	PCUT_ASSERT_INT_EQUALS(2, p[0].y);
	PCUT_ASSERT_TRUE(vgfx_path_next(&it, &verb, &p));
	PCUT_ASSERT_INT_EQUALS(vgfx_curve_to, verb);
	PCUT_ASSERT_INT_EQUALS(7, p[2].x);
	PCUT_ASSERT_TRUE(vgfx_path_next(&it, &verb, &p));
	PCUT_ASSERT_INT_EQUALS(vgfx_close, verb);
	PCUT_ASSERT_FALSE(vgfx_path_next(&it, &verb, &p));
}

/** Line needs a point where it starts */
PCUT_TEST(no_current_point)
{
	PCUT_ASSERT_ERRNO_VAL(EINVAL, vgfx_path_line_to(path, 1, 1));
	PCUT_ASSERT_TRUE(vgfx_path_is_empty(path));
}

/** Coordinates that are too large are refused */
PCUT_TEST(range)
{
	PCUT_ASSERT_ERRNO_VAL(EOK, vgfx_path_move_to(path, 0, 0));
	PCUT_ASSERT_ERRNO_VAL(ERANGE, vgfx_path_line_to(path, INT32_MIN, 0));
	PCUT_ASSERT_ERRNO_VAL(ERANGE, vgfx_path_line_to(path, 0, INT32_MAX));
}

/** Bounds of a shape */
PCUT_TEST(bounds)
{
	vgfx_rect_t r;

	PCUT_ASSERT_ERRNO_VAL(EOK, vgfx_path_ellipse(path, VGFX_FIX(10),
	    VGFX_FIX(20), VGFX_FIX(5), VGFX_FIX(6)));
	vgfx_path_get_bounds(path, &r);
	PCUT_ASSERT_INT_EQUALS(VGFX_FIX(5), r.p0.x);
	PCUT_ASSERT_INT_EQUALS(VGFX_FIX(14), r.p0.y);
	PCUT_ASSERT_INT_EQUALS(VGFX_FIX(15), r.p1.x);
	PCUT_ASSERT_INT_EQUALS(VGFX_FIX(26), r.p1.y);
}

PCUT_EXPORT(path);

/** @}
 */
