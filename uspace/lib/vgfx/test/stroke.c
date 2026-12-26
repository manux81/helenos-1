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
 * @file Tests of stroke
 */

#include <errno.h>
#include <pcut/pcut.h>
#include <stdint.h>
#include <vgfx/fix.h>
#include <vgfx/path.h>
#include <vgfx/stroke.h>

PCUT_INIT;

PCUT_TEST_SUITE(stroke);

/** Get outline of horizontal line from 10 to 20 with width 4 */
static void outline(vgfx_stroke_style_t *style, vgfx_rect_t *r)
{
	vgfx_path_t *path, *out;

	style->width = VGFX_FIX(4);
	PCUT_ASSERT_ERRNO_VAL(EOK, vgfx_path_create(&path));
	PCUT_ASSERT_ERRNO_VAL(EOK, vgfx_path_create(&out));
	PCUT_ASSERT_ERRNO_VAL(EOK, vgfx_path_move_to(path, VGFX_FIX(10), 0));
	PCUT_ASSERT_ERRNO_VAL(EOK, vgfx_path_line_to(path, VGFX_FIX(20), 0));
	PCUT_ASSERT_ERRNO_VAL(EOK, vgfx_stroke_to_path(path, style,
	    vgfx_fix_one, out));
	vgfx_path_get_bounds(out, r);
	vgfx_path_destroy(out);
	vgfx_path_destroy(path);
}

/** Butt and square ends */
PCUT_TEST(caps)
{
	vgfx_stroke_style_t style;
	vgfx_rect_t r;

	vgfx_stroke_style_init(&style);
	outline(&style, &r);
	PCUT_ASSERT_INT_EQUALS(VGFX_FIX(10), r.p0.x);
	PCUT_ASSERT_INT_EQUALS(VGFX_FIX(20), r.p1.x);
	PCUT_ASSERT_INT_EQUALS(VGFX_FIX(-2), r.p0.y);
	PCUT_ASSERT_INT_EQUALS(VGFX_FIX(2), r.p1.y);

	style.cap = vgfx_cap_square;
	outline(&style, &r);
	PCUT_ASSERT_INT_EQUALS(VGFX_FIX(8), r.p0.x);
	PCUT_ASSERT_INT_EQUALS(VGFX_FIX(22), r.p1.x);
}

/** Style with negative or no dashes is refused */
PCUT_TEST(check)
{
	vgfx_stroke_style_t style;

	vgfx_stroke_style_init(&style);
	PCUT_ASSERT_ERRNO_VAL(EOK, vgfx_stroke_style_check(&style));
	style.ndash = 1;
	style.dash[0] = -1;
	PCUT_ASSERT_ERRNO_VAL(EINVAL, vgfx_stroke_style_check(&style));
	style.dash[0] = 0;
	PCUT_ASSERT_ERRNO_VAL(EINVAL, vgfx_stroke_style_check(&style));
	style.ndash = 1000;
	PCUT_ASSERT_ERRNO_VAL(EINVAL, vgfx_stroke_style_check(&style));
}

PCUT_EXPORT(stroke);

/** @}
 */
