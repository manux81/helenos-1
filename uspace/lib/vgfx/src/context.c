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
 * @file Graphics context
 */

#include <errno.h>
#include <stdlib.h>
#include <vgfx/context.h>
#include <vgfx/fix.h>
#include <vgfx/matrix.h>
#include <vgfx/path.h>
#include <vgfx/stroke.h>
#include "../private/context.h"

enum {
	/** Greatest number of states that can be saved */
	saved_max = 256
};

typedef struct saved_state {
	struct saved_state *next;
	vgfx_state_t state;
} saved_state_t;

struct vgfx_context {
	const vgfx_backend_ops_t *ops;
	void *arg;
	vgfx_state_t state;
	saved_state_t *saved;
	unsigned nsaved;
};

/** Drop reference to a clipping path.
 *
 * @param clip Clipping path or @c NULL
 */
void vgfx_clip_release(vgfx_clip_t *clip)
{
	while (clip != NULL && --clip->refcnt == 0) {
		vgfx_clip_t *parent = clip->parent;

		vgfx_path_destroy(clip->path);
		free(clip);
		clip = parent;
	}
}

/** Create graphics context.
 *
 * @param ops Operations of the output backend
 * @param arg Argument to @a ops
 * @param base Transformation from logical units to units of the device or
 *             @c NULL if they are the same
 * @param rctx Place to store pointer to new context
 * @return EOK on success, ENOMEM if out of memory
 */
errno_t vgfx_context_create(const vgfx_backend_ops_t *ops, void *arg,
    const vgfx_matrix_t *base, vgfx_context_t **rctx)
{
	vgfx_context_t *ctx = calloc(1, sizeof(vgfx_context_t));

	if (ctx == NULL)
		return ENOMEM;

	ctx->ops = ops;
	ctx->arg = arg;
	if (base != NULL)
		ctx->state.ctm = *base;
	else
		vgfx_matrix_identity(&ctx->state.ctm);
	vgfx_paint_solid_init(&ctx->state.fill, 0xff000000);
	vgfx_paint_solid_init(&ctx->state.stroke, 0xff000000);
	vgfx_stroke_style_init(&ctx->state.style);
	ctx->state.alpha = vgfx_fix_one;
	ctx->state.op = vgfx_op_over;

	*rctx = ctx;
	return EOK;
}

/** Destroy graphics context including its backend.
 *
 * @param ctx Graphics context or @c NULL
 */
void vgfx_context_destroy(vgfx_context_t *ctx)
{
	if (ctx == NULL)
		return;

	while (ctx->saved != NULL)
		(void) vgfx_restore(ctx);
	vgfx_clip_release(ctx->state.clip);
	if (ctx->ops->destroy != NULL)
		ctx->ops->destroy(ctx->arg);
	free(ctx);
}

/** Save graphics state.
 *
 * @return EOK on success, ELIMIT if there are too many saved states, ENOMEM
 *         if out of memory
 */
errno_t vgfx_save(vgfx_context_t *ctx)
{
	saved_state_t *saved;

	if (ctx->nsaved >= saved_max)
		return ELIMIT;

	saved = malloc(sizeof(saved_state_t));
	if (saved == NULL)
		return ENOMEM;

	saved->state = ctx->state;
	if (saved->state.clip != NULL)
		++saved->state.clip->refcnt;
	saved->next = ctx->saved;
	ctx->saved = saved;
	++ctx->nsaved;
	return EOK;
}

/** Return to the last saved graphics state.
 *
 * @return EOK on success, EINVAL if there is no saved state
 */
errno_t vgfx_restore(vgfx_context_t *ctx)
{
	saved_state_t *saved = ctx->saved;

	if (saved == NULL)
		return EINVAL;

	vgfx_clip_release(ctx->state.clip);
	ctx->state = saved->state;
	ctx->saved = saved->next;
	--ctx->nsaved;
	free(saved);
	return EOK;
}

const vgfx_state_t *vgfx_context_get_state(vgfx_context_t *ctx)
{
	return &ctx->state;
}

/** Move the origin of user space. */
void vgfx_translate(vgfx_context_t *ctx, vgfx_fix_t x, vgfx_fix_t y)
{
	vgfx_matrix_t m;

	vgfx_matrix_translation(x, y, &m);
	vgfx_transform(ctx, &m);
}

/** Change units of user space. */
void vgfx_scale(vgfx_context_t *ctx, vgfx_fix_t x, vgfx_fix_t y)
{
	vgfx_matrix_t m;

	vgfx_matrix_scaling(x, y, &m);
	vgfx_transform(ctx, &m);
}

/** Rotate user space around its origin.
 *
 * @param angle Angle in degrees, clockwise
 */
void vgfx_rotate(vgfx_context_t *ctx, vgfx_fix_t angle)
{
	vgfx_matrix_t m;

	vgfx_matrix_rotation(angle, &m);
	vgfx_transform(ctx, &m);
}

/** Apply transformation to user space. */
void vgfx_transform(vgfx_context_t *ctx, const vgfx_matrix_t *m)
{
	vgfx_matrix_multiply(m, &ctx->state.ctm, &ctx->state.ctm);
}

/** Get current transformation. */
void vgfx_get_ctm(vgfx_context_t *ctx, vgfx_matrix_t *m)
{
	*m = ctx->state.ctm;
}

void vgfx_set_fill_color(vgfx_context_t *ctx, vgfx_color_t color)
{
	vgfx_paint_solid_init(&ctx->state.fill, color);
}

void vgfx_set_stroke_color(vgfx_context_t *ctx, vgfx_color_t color)
{
	vgfx_paint_solid_init(&ctx->state.stroke, color);
}

/** Determine whether paint is valid. */
static errno_t paint_check(const vgfx_paint_t *paint)
{
	if (paint->kind > vgfx_paint_radial)
		return EINVAL;
	if (paint->kind == vgfx_paint_solid)
		return EOK;
	if (paint->nstops < 1 || paint->nstops > vgfx_stops_max)
		return EINVAL;
	if (paint->kind == vgfx_paint_radial && paint->radius <= 0)
		return EINVAL;
	if (paint->kind == vgfx_paint_linear && paint->p0.x == paint->p1.x &&
	    paint->p0.y == paint->p1.y)
		return EINVAL;

	for (size_t i = 0; i < paint->nstops; i++) {
		if (paint->stops[i].offset < 0 ||
		    paint->stops[i].offset > vgfx_fix_one ||
		    (i > 0 && paint->stops[i].offset <
		    paint->stops[i - 1].offset))
			return EINVAL;
	}

	return EOK;
}

/** Set paint for filling.
 *
 * Gradients are in user space at the time of drawing.
 *
 * @return EOK on success, EINVAL if the paint is not valid
 */
errno_t vgfx_set_fill_paint(vgfx_context_t *ctx, const vgfx_paint_t *paint)
{
	errno_t rc = paint_check(paint);

	if (rc == EOK)
		ctx->state.fill = *paint;
	return rc;
}

/** Set paint for strokes. See @c vgfx_set_fill_paint. */
errno_t vgfx_set_stroke_paint(vgfx_context_t *ctx, const vgfx_paint_t *paint)
{
	errno_t rc = paint_check(paint);

	if (rc == EOK)
		ctx->state.stroke = *paint;
	return rc;
}

/** Set stroke style.
 *
 * @return EOK on success, EINVAL if the style is not valid
 */
errno_t vgfx_set_stroke_style(vgfx_context_t *ctx,
    const vgfx_stroke_style_t *style)
{
	errno_t rc = vgfx_stroke_style_check(style);

	if (rc == EOK)
		ctx->state.style = *style;
	return rc;
}

/** Set line width.
 *
 * @return EOK on success, EINVAL if the width is not valid
 */
errno_t vgfx_set_line_width(vgfx_context_t *ctx, vgfx_fix_t width)
{
	if (width < 0 || !vgfx_coord_valid(width))
		return EINVAL;

	ctx->state.style.width = width;
	return EOK;
}

/** Set opacity that applies to everything.
 *
 * @param alpha Opacity from 0 to 1
 * @return EOK on success, EINVAL if it is not in the range
 */
errno_t vgfx_set_alpha(vgfx_context_t *ctx, vgfx_fix_t alpha)
{
	if (alpha < 0 || alpha > vgfx_fix_one)
		return EINVAL;

	ctx->state.alpha = alpha;
	return EOK;
}

/** Set compositing operator. */
errno_t vgfx_set_op(vgfx_context_t *ctx, vgfx_op_t op)
{
	if (op > vgfx_op_exclusion)
		return EINVAL;

	ctx->state.op = op;
	return EOK;
}

/** Limit drawing to the inside of a path and of the current clipping path.
 *
 * It is only possible to return to a larger area using @c vgfx_restore.
 *
 * @return EOK on success, ERANGE if the path is too large, ENOMEM if out of
 *         memory. The state does not change on failure.
 */
errno_t vgfx_clip(vgfx_context_t *ctx, const vgfx_path_t *path,
    vgfx_fill_rule_t rule)
{
	vgfx_clip_t *clip = calloc(1, sizeof(vgfx_clip_t));
	errno_t rc;

	if (clip == NULL)
		return ENOMEM;

	rc = vgfx_path_create(&clip->path);
	if (rc == EOK)
		rc = vgfx_path_append(clip->path, path, &ctx->state.ctm);
	if (rc != EOK) {
		vgfx_path_destroy(clip->path);
		free(clip);
		return rc;
	}

	/* Reference to the parent is handed over */
	clip->refcnt = 1;
	clip->rule = rule;
	clip->parent = ctx->state.clip;
	ctx->state.clip = clip;
	return EOK;
}

/** Fill inside of a path. */
errno_t vgfx_fill(vgfx_context_t *ctx, const vgfx_path_t *path,
    vgfx_fill_rule_t rule)
{
	return ctx->ops->fill(ctx->arg, &ctx->state, path, rule);
}

/** Draw line along a path. */
errno_t vgfx_stroke(vgfx_context_t *ctx, const vgfx_path_t *path)
{
	return ctx->ops->stroke(ctx->arg, &ctx->state, path);
}

/** Draw image to a rectangle.
 *
 * @param image Image
 * @param x X coordinate of the rectangle
 * @param y Y coordinate of the rectangle
 * @param w Width, must be positive
 * @param h Height, must be positive
 */
errno_t vgfx_draw_image(vgfx_context_t *ctx, const vgfx_image_t *image,
    vgfx_fix_t x, vgfx_fix_t y, vgfx_fix_t w, vgfx_fix_t h)
{
	vgfx_rect_t rect;

	if (image->width <= 0 || image->height <= 0 ||
	    image->width > INT16_MAX || image->height > INT16_MAX ||
	    image->stride < image->width || w <= 0 || h <= 0)
		return EINVAL;

	rect.p0.x = x;
	rect.p0.y = y;
	rect.p1.x = vgfx_fix_sat((int64_t) x + w);
	rect.p1.y = vgfx_fix_sat((int64_t) y + h);
	return ctx->ops->image(ctx->arg, &ctx->state, image, &rect);
}

/** Pass glyphs to a backend which can use them. */
errno_t vgfx_context_glyphs(vgfx_context_t *ctx, const vgfx_run_t *run)
{
	if (ctx->ops->glyphs == NULL)
		return ENOTSUP;
	return ctx->ops->glyphs(ctx->arg, &ctx->state, run);
}

/** Initialize paint with a single color. */
void vgfx_paint_solid_init(vgfx_paint_t *paint, vgfx_color_t color)
{
	*paint = (vgfx_paint_t) { .kind = vgfx_paint_solid, .color = color };
}

/** Initialize gradient along a line. It has no colors yet. */
void vgfx_paint_linear_init(vgfx_paint_t *paint, vgfx_fix_t x0, vgfx_fix_t y0,
    vgfx_fix_t x1, vgfx_fix_t y1)
{
	*paint = (vgfx_paint_t) {
		.kind = vgfx_paint_linear,
		.p0 = { x0, y0 },
		.p1 = { x1, y1 }
	};
}

/** Initialize gradient around a point. It has no colors yet. */
void vgfx_paint_radial_init(vgfx_paint_t *paint, vgfx_fix_t x, vgfx_fix_t y,
    vgfx_fix_t radius)
{
	*paint = (vgfx_paint_t) {
		.kind = vgfx_paint_radial,
		.p0 = { x, y },
		.radius = radius
	};
}

/** Add color to a gradient. Offsets must not decrease.
 *
 * @return EOK on success, EINVAL if the offset is not valid, ELIMIT if there
 *         are too many colors
 */
errno_t vgfx_paint_add_stop(vgfx_paint_t *paint, vgfx_fix_t offset,
    vgfx_color_t color)
{
	if (offset < 0 || offset > vgfx_fix_one || (paint->nstops > 0 &&
	    offset < paint->stops[paint->nstops - 1].offset))
		return EINVAL;
	if (paint->nstops >= vgfx_stops_max)
		return ELIMIT;

	paint->stops[paint->nstops].offset = offset;
	paint->stops[paint->nstops].color = color;
	++paint->nstops;
	return EOK;
}

/** @}
 */
