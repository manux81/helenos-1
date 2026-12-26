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

/** @addtogroup libui
 * @{
 */
/**
 * @file Vector drawing for controls
 */

#include <errno.h>
#include <gfx/coord.h>
#include <ui/vector.h>
#include <vgfx/canvas.h>
#include <vgfx/context.h>
#include <vgfx/fix.h>
#include <vgfx/path.h>

/** Paint box with round corners.
 *
 * @param gc Graphics context
 * @param rect Rectangle, its corners get the background color
 * @param box Appearance
 * @return EOK on success or an error code
 */
errno_t ui_paint_round_box(gfx_context_t *gc, gfx_rect_t *rect,
    const ui_round_box_t *box)
{
	vgfx_canvas_t *canvas;
	vgfx_context_t *ctx;
	vgfx_path_t *path = NULL;
	vgfx_paint_t paint;
	gfx_coord2_t dims;
	errno_t rc;

	gfx_rect_dims(rect, &dims);
	rc = vgfx_canvas_create(gc, rect, vgfx_fix_one, &canvas);
	if (rc != EOK)
		return rc;

	ctx = vgfx_canvas_context(canvas);
	rc = vgfx_path_create(&path);
	if (rc != EOK)
		goto finish;

	rc = vgfx_path_rect(path, 0, 0, VGFX_FIX(dims.x), VGFX_FIX(dims.y));
	if (rc != EOK)
		goto finish;
	vgfx_set_fill_color(ctx, 0xff000000 | box->background);
	rc = vgfx_fill(ctx, path, vgfx_fill_nonzero);
	if (rc != EOK)
		goto finish;

	/* The border goes through centers of pixels */
	vgfx_path_clear(path);
	rc = vgfx_path_round_rect(path, vgfx_fix_half, vgfx_fix_half,
	    VGFX_FIX(dims.x - 1), VGFX_FIX(dims.y - 1),
	    VGFX_FIX(box->radius));
	if (rc != EOK)
		goto finish;

	vgfx_paint_linear_init(&paint, 0, 0, 0, VGFX_FIX(dims.y));
	(void) vgfx_paint_add_stop(&paint, 0, 0xff000000 | box->top);
	(void) vgfx_paint_add_stop(&paint, vgfx_fix_one,
	    0xff000000 | box->bottom);
	rc = vgfx_set_fill_paint(ctx, &paint);
	if (rc != EOK)
		goto finish;
	rc = vgfx_fill(ctx, path, vgfx_fill_nonzero);
	if (rc != EOK)
		goto finish;

	vgfx_set_stroke_color(ctx, 0xff000000 | box->border);
	rc = vgfx_stroke(ctx, path);
	if (rc != EOK)
		goto finish;

	rc = vgfx_canvas_present(canvas, NULL);
finish:
	vgfx_path_destroy(path);
	vgfx_canvas_destroy(canvas);
	return rc;
}

/** Paint scrollbar without buttons and with a round thumb.
 *
 * @param gc Graphics context
 * @param rect Rectangle of the scrollbar
 * @param thumb Rectangle of the thumb
 * @param held The thumb is being dragged
 * @return EOK on success or an error code
 */
errno_t ui_paint_thin_sbar(gfx_context_t *gc, gfx_rect_t *rect,
    gfx_rect_t *thumb, bool held)
{
	/* The thumb gets wider while it is held */
	const gfx_coord_t pad = held ? 3 : 4;
	vgfx_canvas_t *canvas;
	vgfx_context_t *ctx;
	vgfx_path_t *path = NULL;
	gfx_coord2_t dims;
	gfx_rect_t t;
	errno_t rc;

	gfx_rect_dims(rect, &dims);
	rc = vgfx_canvas_create(gc, rect, vgfx_fix_one, &canvas);
	if (rc != EOK)
		return rc;

	ctx = vgfx_canvas_context(canvas);
	rc = vgfx_path_create(&path);
	if (rc != EOK)
		goto finish;

	rc = vgfx_path_rect(path, 0, 0, VGFX_FIX(dims.x), VGFX_FIX(dims.y));
	if (rc != EOK)
		goto finish;
	vgfx_set_fill_color(ctx, 0xfff4f4f7);
	rc = vgfx_fill(ctx, path, vgfx_fill_nonzero);
	if (rc != EOK)
		goto finish;

	gfx_rect_rtranslate(&rect->p0, thumb, &t);
	if (dims.y >= dims.x) {
		t.p0.x = pad;
		t.p1.x = dims.x - pad;
		t.p0.y += 2;
		t.p1.y -= 2;
	} else {
		t.p0.y = pad;
		t.p1.y = dims.y - pad;
		t.p0.x += 2;
		t.p1.x -= 2;
	}

	if (t.p1.x > t.p0.x && t.p1.y > t.p0.y) {
		vgfx_path_clear(path);
		gfx_rect_dims(&t, &dims);
		rc = vgfx_path_round_rect(path, VGFX_FIX(t.p0.x),
		    VGFX_FIX(t.p0.y), VGFX_FIX(dims.x), VGFX_FIX(dims.y),
		    VGFX_FIX(dims.x < dims.y ? dims.x : dims.y) / 2);
		if (rc != EOK)
			goto finish;
		vgfx_set_fill_color(ctx, held ? 0xff7a808b : 0xffb0b4bd);
		rc = vgfx_fill(ctx, path, vgfx_fill_nonzero);
		if (rc != EOK)
			goto finish;
	}

	rc = vgfx_canvas_present(canvas, NULL);
finish:
	vgfx_path_destroy(path);
	vgfx_canvas_destroy(canvas);
	return rc;
}

/** @}
 */
