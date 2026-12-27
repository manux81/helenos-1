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
 * @file Tests of recorded drawing
 */

#include <errno.h>
#include <pcut/pcut.h>
#include <stdint.h>
#include <stdio.h>
#include <vfs/vfs.h>
#include <vgfx/bitmap.h>
#include <vgfx/context.h>
#include <vgfx/fix.h>
#include <vgfx/path.h>
#include <vgfx/record.h>

PCUT_INIT;

PCUT_TEST_SUITE(record);

enum {
	size = 24
};

static const uint32_t red = 0xffff0000;

/** Draw something that needs all parts of the state. */
static errno_t draw(vgfx_context_t *ctx)
{
	const uint32_t dots[4] = { 0xff00ff00, 0xff0000ff, 0xff0000ff, red };
	const vgfx_image_t image = {
		.pixels = dots, .width = 2, .height = 2, .stride = 2
	};
	vgfx_paint_t paint;
	vgfx_path_t *path;
	errno_t rc = vgfx_path_create(&path);

	if (rc != EOK)
		return rc;
	(void) vgfx_path_ellipse(path, VGFX_FIX(12), VGFX_FIX(12), VGFX_FIX(9),
	    VGFX_FIX(9));
	rc = vgfx_save(ctx);
	if (rc == EOK)
		rc = vgfx_clip(ctx, path, vgfx_fill_nonzero);
	vgfx_path_clear(path);
	(void) vgfx_path_rect(path, 0, 0, VGFX_FIX(20), VGFX_FIX(20));
	vgfx_paint_linear_init(&paint, 0, 0, VGFX_FIX(20), 0);
	(void) vgfx_paint_add_stop(&paint, 0, 0xff102030);
	(void) vgfx_paint_add_stop(&paint, vgfx_fix_one, 0xffe0a010);
	if (rc == EOK)
		rc = vgfx_set_fill_paint(ctx, &paint);
	vgfx_translate(ctx, VGFX_FIX(2), VGFX_FIX(1));
	if (rc == EOK)
		rc = vgfx_fill(ctx, path, vgfx_fill_even_odd);
	if (rc == EOK)
		rc = vgfx_draw_image(ctx, &image, VGFX_FIX(8), VGFX_FIX(8),
		    VGFX_FIX(8), VGFX_FIX(8));
	if (rc == EOK)
		rc = vgfx_restore(ctx);
	if (rc == EOK)
		rc = vgfx_set_line_width(ctx, VGFX_FIX(3));
	if (rc == EOK)
		rc = vgfx_set_alpha(ctx, vgfx_fix_half);
	vgfx_set_stroke_color(ctx, red);
	if (rc == EOK)
		rc = vgfx_stroke(ctx, path);
	vgfx_path_destroy(path);
	return rc;
}

static errno_t render(const vgfx_record_t *rec, uint32_t *pixels)
{
	const vgfx_surface_t surface = {
		.pixels = pixels, .width = size, .height = size, .stride = size
	};
	vgfx_context_t *ctx;
	errno_t rc = vgfx_bitmap_context_create(&surface, NULL, &ctx);

	if (rc != EOK)
		return rc;
	rc = rec != NULL ? vgfx_record_replay(rec, ctx, NULL) : draw(ctx);
	vgfx_context_destroy(ctx);
	return rc;
}

static bool same(const uint32_t *a, const uint32_t *b)
{
	for (int i = 0; i < size * size; i++) {
		if (a[i] != b[i])
			return false;
	}
	return true;
}

static errno_t no_font(void *arg, const char *id, vgfx_font_t **font)
{
	(void) arg;
	(void) id;
	(void) font;
	return ENOENT;
}

/** Replay gives the same pixels as direct drawing */
PCUT_TEST(replay)
{
	uint32_t direct[size * size] = { 0 };
	uint32_t replayed[size * size] = { 0 };
	vgfx_record_t *rec;

	PCUT_ASSERT_ERRNO_VAL(EOK, vgfx_record_create(&rec));
	PCUT_ASSERT_ERRNO_VAL(EOK, draw(vgfx_record_context(rec)));
	PCUT_ASSERT_INT_EQUALS(3, vgfx_record_count(rec));
	PCUT_ASSERT_ERRNO_VAL(EOK, render(NULL, direct));
	PCUT_ASSERT_ERRNO_VAL(EOK, render(rec, replayed));
	PCUT_ASSERT_TRUE(same(direct, replayed));
	PCUT_ASSERT_TRUE(direct[size * size / 2 + size / 2] != 0);
	vgfx_record_destroy(rec);
}

/** Saved record can be loaded, a shorter file is refused */
PCUT_TEST(save_load)
{
	uint32_t before[size * size] = { 0 };
	uint32_t after[size * size] = { 0 };
	char name[L_tmpnam];
	vgfx_record_t *rec;
	vgfx_record_t *copy = NULL;
	uint8_t data[4096];
	size_t len;
	FILE *f;

	PCUT_ASSERT_ERRNO_VAL(EOK, vgfx_record_create(&rec));
	PCUT_ASSERT_ERRNO_VAL(EOK, draw(vgfx_record_context(rec)));
	PCUT_ASSERT_ERRNO_VAL(EOK, render(rec, before));

	PCUT_ASSERT_NOT_NULL(tmpnam(name));
	f = fopen(name, "wb");
	PCUT_ASSERT_NOT_NULL(f);
	PCUT_ASSERT_ERRNO_VAL(EOK, vgfx_record_save(rec, f));
	PCUT_ASSERT_INT_EQUALS(0, fclose(f));
	vgfx_record_destroy(rec);

	f = fopen(name, "rb");
	PCUT_ASSERT_NOT_NULL(f);
	PCUT_ASSERT_ERRNO_VAL(EOK, vgfx_record_load(f, no_font, NULL, &copy));
	PCUT_ASSERT_ERRNO_VAL(EOK, render(copy, after));
	PCUT_ASSERT_TRUE(same(before, after));
	vgfx_record_destroy(copy);

	(void) fseek(f, 0, SEEK_SET);
	len = fread(data, 1, sizeof(data), f);
	(void) fclose(f);
	PCUT_ASSERT_TRUE(len > 100 && len < sizeof(data));

	f = fopen(name, "wb");
	PCUT_ASSERT_NOT_NULL(f);
	PCUT_ASSERT_INT_EQUALS(len - 10, fwrite(data, 1, len - 10, f));
	(void) fclose(f);
	f = fopen(name, "rb");
	PCUT_ASSERT_NOT_NULL(f);
	PCUT_ASSERT_ERRNO_VAL(EIO, vgfx_record_load(f, no_font, NULL, &copy));
	(void) fclose(f);
	(void) vfs_unlink_path(name);
}

/** Operations outside of the visible part are skipped */
PCUT_TEST(visible)
{
	const vgfx_rect_t part = {
		{ VGFX_FIX(100), VGFX_FIX(100) },
		{ VGFX_FIX(120), VGFX_FIX(120) }
	};
	vgfx_record_t *rec;
	vgfx_record_t *copy;

	PCUT_ASSERT_ERRNO_VAL(EOK, vgfx_record_create(&rec));
	PCUT_ASSERT_ERRNO_VAL(EOK, vgfx_record_create(&copy));
	PCUT_ASSERT_ERRNO_VAL(EOK, draw(vgfx_record_context(rec)));
	PCUT_ASSERT_ERRNO_VAL(EOK, vgfx_record_replay(rec,
	    vgfx_record_context(copy), &part));
	PCUT_ASSERT_INT_EQUALS(0, vgfx_record_count(copy));
	PCUT_ASSERT_ERRNO_VAL(EOK, vgfx_record_replay(rec,
	    vgfx_record_context(copy), NULL));
	PCUT_ASSERT_INT_EQUALS(3, vgfx_record_count(copy));
	vgfx_record_destroy(rec);
	vgfx_record_destroy(copy);
}

PCUT_EXPORT(record);

/** @}
 */
