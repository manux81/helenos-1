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
 * @file Drawing to a graphics context of libgfx
 */

#include <errno.h>
#include <gfx/bitmap.h>
#include <gfx/context.h>
#include <gfx/coord.h>
#include <gfx/render.h>
#include <stdlib.h>
#include <vgfx/bitmap.h>
#include <vgfx/canvas.h>
#include <vgfx/context.h>
#include <vgfx/fix.h>
#include <vgfx/matrix.h>

/*
 * Drawing takes place in the memory of the application. The display server
 * only receives a bitmap, the same way as from any other application.
 */

struct vgfx_canvas {
	/** Where the result is shown */
	gfx_context_t *gc;
	gfx_bitmap_t *bitmap;
	/** Position in @c gc */
	gfx_coord2_t pos;
	vgfx_context_t *ctx;
};

/** Create canvas.
 *
 * @param gc Graphics context in which the result is shown
 * @param rect Rectangle in @a gc
 * @param scale Pixels per logical unit
 * @param rcanvas Place to store pointer to new canvas
 * @return EOK on success, EINVAL if the size is not valid, ENOMEM if out of
 *         memory or error returned by @a gc
 */
errno_t vgfx_canvas_create(gfx_context_t *gc, gfx_rect_t *rect,
    vgfx_fix_t scale, vgfx_canvas_t **rcanvas)
{
	return vgfx_canvas_create_mem(gc, rect, scale, NULL, rcanvas);
}

/** Create canvas which uses existing memory.
 *
 * This is much faster for small pictures drawn to a memory GC, because
 * address space does not have to be allocated for each of them.
 *
 * @param gc Graphics context in which the result is shown. It must be able to
 *           access @a pixels.
 * @param rect Rectangle in @a gc
 * @param scale Pixels per logical unit
 * @param pixels Memory for all pixels, which must exist as long as the canvas,
 *               or @c NULL to allocate it
 * @param rcanvas Place to store pointer to new canvas
 * @return EOK on success, EINVAL if the size is not valid, ENOMEM if out of
 *         memory or error returned by @a gc
 */
errno_t vgfx_canvas_create_mem(gfx_context_t *gc, gfx_rect_t *rect,
    vgfx_fix_t scale, uint32_t *pixels, vgfx_canvas_t **rcanvas)
{
	vgfx_canvas_t *canvas;
	gfx_bitmap_params_t params;
	gfx_bitmap_alloc_t alloc;
	gfx_coord2_t dims;
	vgfx_surface_t surface;
	vgfx_matrix_t base;
	errno_t rc;

	gfx_rect_dims(rect, &dims);
	if (dims.x <= 0 || dims.y <= 0 || dims.x > INT16_MAX ||
	    dims.y > INT16_MAX || scale <= 0)
		return EINVAL;

	canvas = calloc(1, sizeof(vgfx_canvas_t));
	if (canvas == NULL)
		return ENOMEM;

	canvas->gc = gc;
	canvas->pos = rect->p0;

	gfx_bitmap_params_init(&params);
	params.rect.p1 = dims;
	alloc.pitch = dims.x * sizeof(uint32_t);
	alloc.off0 = 0;
	alloc.pixels = pixels;
	rc = gfx_bitmap_create(gc, &params, pixels != NULL ? &alloc : NULL,
	    &canvas->bitmap);
	if (rc != EOK)
		goto error;

	rc = gfx_bitmap_get_alloc(canvas->bitmap, &alloc);
	if (rc != EOK)
		goto error;

	surface.pixels = alloc.pixels;
	surface.width = dims.x;
	surface.height = dims.y;
	surface.stride = alloc.pitch / sizeof(uint32_t);

	vgfx_matrix_scaling(scale, scale, &base);
	rc = vgfx_bitmap_context_create(&surface, &base, &canvas->ctx);
	if (rc != EOK)
		goto error;

	*rcanvas = canvas;
	return EOK;
error:
	vgfx_canvas_destroy(canvas);
	return rc;
}

/** Destroy canvas.
 *
 * @param canvas Canvas or @c NULL
 */
void vgfx_canvas_destroy(vgfx_canvas_t *canvas)
{
	if (canvas == NULL)
		return;

	vgfx_context_destroy(canvas->ctx);
	if (canvas->bitmap != NULL)
		gfx_bitmap_destroy(canvas->bitmap);
	free(canvas);
}

/** Get graphics context that draws to the canvas. */
vgfx_context_t *vgfx_canvas_context(vgfx_canvas_t *canvas)
{
	return canvas->ctx;
}

/** Draw contents of the canvas to its graphics context.
 *
 * Use this for a part of a bigger picture. The caller is responsible for
 * calling gfx_update() after everything is drawn.
 *
 * @param canvas Canvas
 * @param rect Rectangle in pixels relative to the canvas or @c NULL to draw
 *             everything
 */
errno_t vgfx_canvas_render(vgfx_canvas_t *canvas, gfx_rect_t *rect)
{
	return gfx_bitmap_render(canvas->bitmap, rect, &canvas->pos);
}

/** Show contents of the canvas.
 *
 * @param canvas Canvas
 * @param rect Rectangle that changed, in pixels relative to the canvas, or
 *             @c NULL to show everything
 */
errno_t vgfx_canvas_present(vgfx_canvas_t *canvas, gfx_rect_t *rect)
{
	errno_t rc = vgfx_canvas_render(canvas, rect);

	if (rc != EOK)
		return rc;
	return gfx_update(canvas->gc);
}

/** @}
 */
