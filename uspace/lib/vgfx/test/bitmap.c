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
 * @file Tests of bitmap
 */

#include <errno.h>
#include <pcut/pcut.h>
#include <stdint.h>
#include <vgfx/bitmap.h>
#include <vgfx/context.h>
#include <vgfx/fix.h>
#include <vgfx/path.h>

PCUT_INIT;

PCUT_TEST_SUITE(bitmap);

enum {
	size = 16
};

static uint32_t pixels[size * size];
static vgfx_context_t *ctx;
static vgfx_path_t *path;

PCUT_TEST_BEFORE
{
	vgfx_surface_t surface = { pixels, size, size, size };

	for (int i = 0; i < size * size; i++)
		pixels[i] = 0xff000000;
	PCUT_ASSERT_ERRNO_VAL(EOK, vgfx_bitmap_context_create(&surface, NULL,
	    &ctx));
	PCUT_ASSERT_ERRNO_VAL(EOK, vgfx_path_create(&path));
	vgfx_set_fill_color(ctx, 0xffffffff);
	vgfx_set_stroke_color(ctx, 0xffffffff);
}

PCUT_TEST_AFTER
{
	vgfx_path_destroy(path);
	vgfx_context_destroy(ctx);
}

static int blue(int x, int y)
{
	return pixels[y * size + x] & 0xff;
}

static void rect(int x, int y, int w, int h)
{
	PCUT_ASSERT_ERRNO_VAL(EOK, vgfx_path_rect(path, VGFX_FIX(x),
	    VGFX_FIX(y), VGFX_FIX(w), VGFX_FIX(h)));
}

/** Rectangle aligned to pixels has sharp edges */
PCUT_TEST(sharp)
{
	rect(2, 3, 4, 5);
	PCUT_ASSERT_ERRNO_VAL(EOK, vgfx_fill(ctx, path, vgfx_fill_nonzero));
	for (int y = 0; y < size; y++) {
		for (int x = 0; x < size; x++) {
			PCUT_ASSERT_INT_EQUALS(x >= 2 && x < 6 && y >= 3 &&
			    y < 8 ? 255 : 0, blue(x, y));
		}
	}
}

/** Pixel that is covered partially gets proportional color */
PCUT_TEST(coverage)
{
	PCUT_ASSERT_ERRNO_VAL(EOK, vgfx_path_rect(path, vgfx_fix_half,
	    vgfx_fix_half, VGFX_FIX(2), VGFX_FIX(2)));
	PCUT_ASSERT_ERRNO_VAL(EOK, vgfx_fill(ctx, path, vgfx_fill_nonzero));
	PCUT_ASSERT_TRUE(blue(0, 0) >= 63 && blue(0, 0) <= 65);
	PCUT_ASSERT_TRUE(blue(1, 0) >= 127 && blue(1, 0) <= 128);
	PCUT_ASSERT_INT_EQUALS(255, blue(1, 1));
}

/** Hole appears only with the even-odd rule */
PCUT_TEST(fill_rules)
{
	rect(0, 0, 9, 9);
	rect(3, 3, 3, 3);
	PCUT_ASSERT_ERRNO_VAL(EOK, vgfx_fill(ctx, path, vgfx_fill_even_odd));
	PCUT_ASSERT_INT_EQUALS(0, blue(4, 4));
	PCUT_ASSERT_INT_EQUALS(255, blue(1, 1));
	PCUT_ASSERT_ERRNO_VAL(EOK, vgfx_fill(ctx, path, vgfx_fill_nonzero));
	PCUT_ASSERT_INT_EQUALS(255, blue(4, 4));
}

/** Clipping paths are intersected and restored */
PCUT_TEST(clip)
{
	PCUT_ASSERT_ERRNO_VAL(EOK, vgfx_save(ctx));
	rect(0, 0, 8, 16);
	PCUT_ASSERT_ERRNO_VAL(EOK, vgfx_clip(ctx, path, vgfx_fill_nonzero));
	vgfx_path_clear(path);
	rect(4, 0, 12, 16);
	PCUT_ASSERT_ERRNO_VAL(EOK, vgfx_clip(ctx, path, vgfx_fill_nonzero));
	vgfx_path_clear(path);
	rect(0, 0, 16, 16);
	PCUT_ASSERT_ERRNO_VAL(EOK, vgfx_fill(ctx, path, vgfx_fill_nonzero));
	PCUT_ASSERT_INT_EQUALS(0, blue(3, 5));
	PCUT_ASSERT_INT_EQUALS(255, blue(4, 5));
	PCUT_ASSERT_INT_EQUALS(255, blue(7, 5));
	PCUT_ASSERT_INT_EQUALS(0, blue(8, 5));

	PCUT_ASSERT_ERRNO_VAL(EOK, vgfx_restore(ctx));
	PCUT_ASSERT_ERRNO_VAL(EOK, vgfx_fill(ctx, path, vgfx_fill_nonzero));
	PCUT_ASSERT_INT_EQUALS(255, blue(15, 5));
}

/** Transparency and operators */
PCUT_TEST(operators)
{
	rect(0, 0, 1, 1);
	vgfx_set_fill_color(ctx, 0x800000ff);
	PCUT_ASSERT_ERRNO_VAL(EOK, vgfx_fill(ctx, path, vgfx_fill_nonzero));
	PCUT_ASSERT_INT_EQUALS(128, blue(0, 0));
	PCUT_ASSERT_INT_EQUALS(255, pixels[0] >> 24);

	PCUT_ASSERT_ERRNO_VAL(EOK, vgfx_set_op(ctx, vgfx_op_add));
	PCUT_ASSERT_ERRNO_VAL(EOK, vgfx_fill(ctx, path, vgfx_fill_nonzero));
	PCUT_ASSERT_INT_EQUALS(255, blue(0, 0));

	PCUT_ASSERT_ERRNO_VAL(EOK, vgfx_set_op(ctx, vgfx_op_source));
	PCUT_ASSERT_ERRNO_VAL(EOK, vgfx_fill(ctx, path, vgfx_fill_nonzero));
	PCUT_ASSERT_INT_EQUALS(128, pixels[0] >> 24);

	PCUT_ASSERT_ERRNO_VAL(EOK, vgfx_set_op(ctx, vgfx_op_clear));
	PCUT_ASSERT_ERRNO_VAL(EOK, vgfx_fill(ctx, path, vgfx_fill_nonzero));
	PCUT_ASSERT_INT_EQUALS(0, pixels[0]);
	PCUT_ASSERT_INT_EQUALS(0, blue(1, 0));
}

/** Gradient goes from one color to the other */
PCUT_TEST(linear)
{
	vgfx_paint_t paint;

	vgfx_paint_linear_init(&paint, 0, 0, VGFX_FIX(size), 0);
	PCUT_ASSERT_ERRNO_VAL(EOK, vgfx_paint_add_stop(&paint, 0,
	    0xff000000));
	PCUT_ASSERT_ERRNO_VAL(EOK, vgfx_paint_add_stop(&paint, vgfx_fix_one,
	    0xff0000ff));
	PCUT_ASSERT_ERRNO_VAL(EOK, vgfx_set_fill_paint(ctx, &paint));
	rect(0, 0, size, size);
	PCUT_ASSERT_ERRNO_VAL(EOK, vgfx_fill(ctx, path, vgfx_fill_nonzero));

	for (int x = 0; x < size; x++) {
		/* Color in the center of the pixel */
		int expected = 255 * (2 * x + 1) / (2 * size);

		PCUT_ASSERT_TRUE(blue(x, 3) >= expected - 1 &&
		    blue(x, 3) <= expected + 1);
	}
}

/** Gradient does not overflow at the limits of coordinates */
PCUT_TEST(linear_huge)
{
	vgfx_paint_t paint;

	vgfx_paint_linear_init(&paint, VGFX_FIX(-32000), VGFX_FIX(-32000),
	    VGFX_FIX(32000), VGFX_FIX(32000));
	PCUT_ASSERT_ERRNO_VAL(EOK, vgfx_paint_add_stop(&paint, 0,
	    0xff000000));
	PCUT_ASSERT_ERRNO_VAL(EOK, vgfx_paint_add_stop(&paint, vgfx_fix_one,
	    0xff0000ff));
	PCUT_ASSERT_ERRNO_VAL(EOK, vgfx_set_fill_paint(ctx, &paint));
	rect(0, 0, size, size);
	PCUT_ASSERT_ERRNO_VAL(EOK, vgfx_fill(ctx, path, vgfx_fill_nonzero));
	PCUT_ASSERT_TRUE(blue(8, 8) >= 126 && blue(8, 8) <= 129);
}

/** Image drawn in its size is not changed */
PCUT_TEST(image)
{
	uint32_t data[4] = { 0xff000001, 0xff000002, 0xff000003, 0xff000004 };
	vgfx_image_t image = { data, 2, 2, 2 };

	PCUT_ASSERT_ERRNO_VAL(EOK, vgfx_draw_image(ctx, &image, VGFX_FIX(3),
	    VGFX_FIX(4), VGFX_FIX(2), VGFX_FIX(2)));
	PCUT_ASSERT_INT_EQUALS(1, blue(3, 4));
	PCUT_ASSERT_INT_EQUALS(2, blue(4, 4));
	PCUT_ASSERT_INT_EQUALS(3, blue(3, 5));
	PCUT_ASSERT_INT_EQUALS(4, blue(4, 5));
	PCUT_ASSERT_INT_EQUALS(0, blue(5, 5));

	image.stride = 1;
	PCUT_ASSERT_ERRNO_VAL(EINVAL, vgfx_draw_image(ctx, &image, 0, 0,
	    VGFX_FIX(2), VGFX_FIX(2)));
}

/** Shape far larger than the bitmap */
PCUT_TEST(huge)
{
	const vgfx_point_t corners[4] = {
		{ VGFX_FIX(-32000), VGFX_FIX(-32000) },
		{ VGFX_FIX(32000), VGFX_FIX(-32000) },
		{ VGFX_FIX(32000), VGFX_FIX(32000) },
		{ VGFX_FIX(-32000), VGFX_FIX(32000) }
	};

	PCUT_ASSERT_ERRNO_VAL(EOK, vgfx_path_polygon(path, corners, 4));
	PCUT_ASSERT_ERRNO_VAL(EOK, vgfx_fill(ctx, path, vgfx_fill_nonzero));
	for (int i = 0; i < size * size; i++)
		PCUT_ASSERT_INT_EQUALS(255, pixels[i] & 0xff);
}

/** The result is the same on all architectures */
PCUT_TEST(reference)
{
	uint32_t hash = 2166136261U;

	PCUT_ASSERT_ERRNO_VAL(EOK, vgfx_set_line_width(ctx, VGFX_FIX(2)));
	vgfx_rotate(ctx, VGFX_FIX(17));
	PCUT_ASSERT_ERRNO_VAL(EOK, vgfx_path_ellipse(path, VGFX_FIX(10),
	    VGFX_FIX(5), VGFX_FIX(5), VGFX_FIX(3)));
	PCUT_ASSERT_ERRNO_VAL(EOK, vgfx_stroke(ctx, path));
	for (int i = 0; i < size * size; i++)
		hash = (hash ^ (pixels[i] & 0xff)) * 16777619U;
	PCUT_ASSERT_TRUE(hash == 3186523191U);
}

/** Invalid dimensions are refused */
PCUT_TEST(bad_surface)
{
	vgfx_surface_t surface = { pixels, size, 0, size };
	vgfx_context_t *c;

	PCUT_ASSERT_ERRNO_VAL(EINVAL, vgfx_bitmap_context_create(&surface,
	    NULL, &c));
	surface.height = size;
	surface.stride = size - 1;
	PCUT_ASSERT_ERRNO_VAL(EINVAL, vgfx_bitmap_context_create(&surface,
	    NULL, &c));
}

PCUT_EXPORT(bitmap);

/** @}
 */
