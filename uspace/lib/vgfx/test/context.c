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
 * @file Tests of context
 */

#include <errno.h>
#include <pcut/pcut.h>
#include <stdint.h>
#include <vgfx/context.h>
#include <vgfx/fix.h>
#include <vgfx/matrix.h>
#include <vgfx/path.h>

PCUT_INIT;

PCUT_TEST_SUITE(context);

typedef struct {
	unsigned fills;
	unsigned destroyed;
	vgfx_state_t state;
} record_t;

static errno_t rec_fill(void *arg, const vgfx_state_t *state,
    const vgfx_path_t *path, vgfx_fill_rule_t rule)
{
	record_t *rec = (record_t *) arg;

	(void) path;
	(void) rule;
	++rec->fills;
	rec->state = *state;
	return EOK;
}

static errno_t rec_stroke(void *arg, const vgfx_state_t *state,
    const vgfx_path_t *path)
{
	(void) arg;
	(void) state;
	(void) path;
	return ENOTSUP;
}

static errno_t rec_image(void *arg, const vgfx_state_t *state,
    const vgfx_image_t *image, const vgfx_rect_t *rect)
{
	(void) arg;
	(void) state;
	(void) image;
	(void) rect;
	return ENOTSUP;
}

static void rec_destroy(void *arg)
{
	++((record_t *) arg)->destroyed;
}

static const vgfx_backend_ops_t rec_ops = {
	.fill = rec_fill,
	.stroke = rec_stroke,
	.image = rec_image,
	.destroy = rec_destroy
};

static record_t rec;
static vgfx_context_t *ctx;
static vgfx_path_t *path;

PCUT_TEST_BEFORE
{
	rec = (record_t) { 0 };
	PCUT_ASSERT_ERRNO_VAL(EOK, vgfx_context_create(&rec_ops, &rec, NULL,
	    &ctx));
	PCUT_ASSERT_ERRNO_VAL(EOK, vgfx_path_create(&path));
	PCUT_ASSERT_ERRNO_VAL(EOK, vgfx_path_rect(path, 0, 0, VGFX_FIX(1),
	    VGFX_FIX(1)));
}

PCUT_TEST_AFTER
{
	vgfx_path_destroy(path);
	vgfx_context_destroy(ctx);
}

/** Restoring returns all of the state */
PCUT_TEST(save_restore)
{
	vgfx_set_fill_color(ctx, 0xff112233);
	PCUT_ASSERT_ERRNO_VAL(EOK, vgfx_save(ctx));
	vgfx_translate(ctx, VGFX_FIX(5), 0);
	vgfx_set_fill_color(ctx, 0xffffffff);
	PCUT_ASSERT_ERRNO_VAL(EOK, vgfx_set_alpha(ctx, vgfx_fix_half));
	PCUT_ASSERT_ERRNO_VAL(EOK, vgfx_clip(ctx, path, vgfx_fill_nonzero));
	PCUT_ASSERT_ERRNO_VAL(EOK, vgfx_fill(ctx, path, vgfx_fill_nonzero));
	PCUT_ASSERT_NOT_NULL(rec.state.clip);
	PCUT_ASSERT_INT_EQUALS(vgfx_fix_half, rec.state.alpha);

	PCUT_ASSERT_ERRNO_VAL(EOK, vgfx_restore(ctx));
	PCUT_ASSERT_ERRNO_VAL(EOK, vgfx_fill(ctx, path, vgfx_fill_nonzero));
	PCUT_ASSERT_NULL(rec.state.clip);
	PCUT_ASSERT_INT_EQUALS(vgfx_fix_one, rec.state.alpha);
	PCUT_ASSERT_INT_EQUALS(0x112233, rec.state.fill.color & 0xffffff);
	PCUT_ASSERT_INT_EQUALS(2, rec.fills);

	PCUT_ASSERT_ERRNO_VAL(EINVAL, vgfx_restore(ctx));
}

/** Number of saved states is limited */
PCUT_TEST(save_limit)
{
	unsigned n = 0;

	while (vgfx_save(ctx) == EOK)
		++n;
	PCUT_ASSERT_INT_EQUALS(256, n);
	PCUT_ASSERT_ERRNO_VAL(ELIMIT, vgfx_save(ctx));
}

/** Last transformation is applied to points first */
PCUT_TEST(transform_order)
{
	vgfx_matrix_t m;
	vgfx_point_t p = { VGFX_FIX(1), VGFX_FIX(1) };

	vgfx_translate(ctx, VGFX_FIX(10), VGFX_FIX(10));
	vgfx_scale(ctx, VGFX_FIX(2), VGFX_FIX(2));
	vgfx_get_ctm(ctx, &m);
	vgfx_matrix_transform(&m, &p, &p);
	PCUT_ASSERT_INT_EQUALS(VGFX_FIX(12), p.x);
}

/** Gradients that make no sense are refused */
PCUT_TEST(bad_paint)
{
	vgfx_paint_t paint;

	vgfx_paint_linear_init(&paint, 0, 0, VGFX_FIX(1), 0);
	PCUT_ASSERT_ERRNO_VAL(EINVAL, vgfx_set_fill_paint(ctx, &paint));
	PCUT_ASSERT_ERRNO_VAL(EOK, vgfx_paint_add_stop(&paint, vgfx_fix_half,
	    0));
	PCUT_ASSERT_ERRNO_VAL(EOK, vgfx_set_fill_paint(ctx, &paint));
	PCUT_ASSERT_ERRNO_VAL(EINVAL, vgfx_paint_add_stop(&paint, 0, 0));
	paint.nstops = 1000;
	PCUT_ASSERT_ERRNO_VAL(EINVAL, vgfx_set_fill_paint(ctx, &paint));

	vgfx_paint_radial_init(&paint, 0, 0, 0);
	PCUT_ASSERT_ERRNO_VAL(EOK, vgfx_paint_add_stop(&paint, 0, 0));
	PCUT_ASSERT_ERRNO_VAL(EINVAL, vgfx_set_fill_paint(ctx, &paint));
}

PCUT_EXPORT(context);

/** @}
 */
