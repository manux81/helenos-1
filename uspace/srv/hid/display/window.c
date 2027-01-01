/*
 * Copyright (c) 2024 Jiri Svoboda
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

/** @addtogroup display
 * @{
 */
/**
 * @file Display server window
 */

#include <assert.h>
#include <gfx/bitmap.h>
#include <gfx/color.h>
#include <gfx/coord.h>
#include <gfx/context.h>
#include <gfx/render.h>
#include <io/log.h>
#include <io/pixelmap.h>
#include <macros.h>
#include <mem.h>
#include <memgfx/memgc.h>
#include <stdlib.h>
#include <str.h>
#include <wndmgt.h>
#include "client.h"
#include "display.h"
#include "lift.h"
#include "seat.h"
#include "snap.h"
#include "window.h"
#include "wmclient.h"

static void ds_window_invalidate_cb(void *, gfx_rect_t *);
static void ds_window_update_cb(void *);
static void ds_window_get_preview_rect(ds_window_t *, gfx_rect_t *);
static void ds_window_get_shown_rect(ds_window_t *, gfx_rect_t *);

static mem_gc_cb_t ds_window_mem_gc_cb = {
	.invalidate = ds_window_invalidate_cb,
	.update = ds_window_update_cb
};

/** Create window.
 *
 * Create graphics context for rendering into a window.
 *
 * @param client Client owning the window
 * @param params Window parameters
 * @param rwnd Place to store pointer to new window.
 *
 * @return EOK on success or an error code
 */
errno_t ds_window_create(ds_client_t *client, display_wnd_params_t *params,
    ds_window_t **rwnd)
{
	ds_window_t *wnd = NULL;
	ds_seat_t *seat;
	gfx_context_t *dgc;
	gfx_coord2_t dims;
	gfx_bitmap_params_t bparams;
	gfx_bitmap_alloc_t alloc;
	errno_t rc;

	wnd = calloc(1, sizeof(ds_window_t));
	if (wnd == NULL) {
		rc = ENOMEM;
		goto error;
	}

	/* Caption */
	wnd->caption = str_dup(params->caption);
	if (wnd->caption == NULL) {
		rc = ENOMEM;
		goto error;
	}

	wnd->flags = params->flags;

	ds_client_add_window(client, wnd);
	ds_display_add_window(client->display, wnd);

	gfx_bitmap_params_init(&bparams);
	bparams.rect = params->rect;

	/* Alpha blending is performed when painting to the back buffer */
	if ((params->flags & wndf_alpha) != 0 &&
	    (client->display->flags & df_disp_double_buf) != 0)
		bparams.flags |= bmpf_alpha;
	if ((params->flags & wndf_alpha_frame) != 0 &&
	    (client->display->flags & df_disp_double_buf) != 0)
		bparams.flags |= bmpf_alpha_frame;

	/* Allocate window bitmap */

	dgc = ds_display_get_gc(wnd->display);
	if (dgc != NULL) {
		rc = gfx_bitmap_create(dgc, &bparams, NULL, &wnd->bitmap);
		if (rc != EOK)
			goto error;

		rc = gfx_bitmap_get_alloc(wnd->bitmap, &alloc);
		if (rc != EOK)
			goto error;

		gfx_rect_dims(&params->rect, &dims);
		wnd->pixelmap.width = dims.x;
		wnd->pixelmap.height = dims.y;
		wnd->pixelmap.data = alloc.pixels;
	} else {
		/* This is just for unit tests */
		gfx_rect_dims(&params->rect, &dims);
		alloc.pitch = dims.x * sizeof(uint32_t);
		alloc.off0 = 0;
		alloc.pixels = calloc(1, alloc.pitch * dims.y);
	}

	rc = mem_gc_create(&params->rect, &alloc, &ds_window_mem_gc_cb,
	    (void *)wnd, &wnd->mgc);
	if (rc != EOK)
		goto error;

	wnd->rect = params->rect;
	wnd->min_size = params->min_size;
	wnd->gc = mem_gc_get_ctx(wnd->mgc);
	wnd->cursor = wnd->display->cursor[dcurs_arrow];

	if ((params->flags & wndf_setpos) != 0) {
		/* Specific window position */
		wnd->dpos = params->pos;
		ds_window_limit_pos(wnd, &wnd->dpos);
	} else {
		/* Automatic window placement */
		wnd->dpos.x = ((wnd->id - 1) & 1) * 400;
		wnd->dpos.y = ((wnd->id - 1) & 2) / 2 * 300;

		/* Do not place windows under a panel or outside of the screen */
		gfx_rect_t *mrect = &wnd->display->max_rect;

		gfx_rect_dims(&params->rect, &dims);
		wnd->dpos.x += mrect->p0.x;
		wnd->dpos.y += mrect->p0.y;
		if (wnd->dpos.x + dims.x > mrect->p1.x)
			wnd->dpos.x = max(mrect->p1.x - dims.x, mrect->p0.x);
		if (wnd->dpos.y + dims.y > mrect->p1.y)
			wnd->dpos.y = max(mrect->p1.y - dims.y, mrect->p0.y);
	}

	/* Determine which seat should own the window */
	if (params->idev_id != 0)
		seat = ds_display_seat_by_idev(wnd->display, params->idev_id);
	else
		seat = ds_display_default_seat(wnd->display);

	/* Is this a popup window? */
	if ((params->flags & wndf_popup) != 0) {
		ds_seat_set_popup(seat, wnd);
	} else {
		if ((params->flags & wndf_nofocus) == 0)
			ds_seat_set_focus(seat, wnd);
	}

	/* Is this window a panel? */
	if ((params->flags & wndf_avoid) != 0)
		ds_display_update_max_rect(wnd->display);

	/*
	 * The bitmap does not contain anything meaningful yet. The window is
	 * going to be shown when the client presents the first picture.
	 */

	*rwnd = wnd;
	return EOK;
error:
	if (wnd != NULL) {
		ds_client_remove_window(wnd);
		ds_display_remove_window(wnd);
		if (wnd->mgc != NULL)
			mem_gc_delete(wnd->mgc);
		if (wnd->bitmap != NULL)
			gfx_bitmap_destroy(wnd->bitmap);
		if (wnd->caption != NULL)
			free(wnd->caption);
		free(wnd);
	}

	return rc;
}

/** Free a destroyed window which nobody draws to.
 *
 * @param wnd Window
 */
static void ds_window_free(ds_window_t *wnd)
{
	mem_gc_delete(wnd->mgc);

	if (wnd->bitmap != NULL)
		gfx_bitmap_destroy(wnd->bitmap);
	if (wnd->old_bitmap != NULL)
		gfx_bitmap_destroy(wnd->old_bitmap);

	free(wnd->caption);
	free(wnd->drop);
	free(wnd->menu);
	free(wnd);
}

/** Start a connection which draws to a window.
 *
 * The display must be locked. The window's GC exists until
 * ds_window_gc_disconnect() is called, even if the window is destroyed.
 *
 * @param wnd Window
 */
void ds_window_gc_connect(ds_window_t *wnd)
{
	wnd->gc_conns++;
}

/** End a connection which draws to a window.
 *
 * The display must be locked.
 *
 * @param wnd Window, it can cease to exist
 */
void ds_window_gc_disconnect(ds_window_t *wnd)
{
	assert(wnd->gc_conns > 0);
	wnd->gc_conns--;
	if (wnd->destroyed && wnd->gc_conns == 0)
		ds_window_free(wnd);
}

/** Destroy window.
 *
 * @param wnd Window
 */
void ds_window_destroy(ds_window_t *wnd)
{
	ds_display_t *disp;
	gfx_rect_t rect;

	disp = wnd->display;
	ds_window_get_shown_rect(wnd, &rect);

	ds_snap_cancel(wnd);
	ds_lift_window_gone(wnd);
	ds_window_unfocus(wnd);

	ds_client_remove_window(wnd);
	ds_display_remove_window(wnd);

	if ((wnd->flags & wndf_avoid) != 0)
		ds_display_update_max_rect(disp);

	/* Bitmaps of a connection need the GC until the connection ends */
	wnd->destroyed = true;
	if (wnd->gc_conns == 0)
		ds_window_free(wnd);

	if (!gfx_rect_is_empty(&rect))
		(void) ds_display_paint(disp, &rect);
}

/** Bring window to top.
 *
 * @param wnd Window
 */
void ds_window_bring_to_top(ds_window_t *wnd)
{
	gfx_rect_t rect;

	ds_display_window_to_top(wnd);
	ds_window_get_shown_rect(wnd, &rect);
	if (!gfx_rect_is_empty(&rect))
		(void) ds_display_paint(wnd->display, &rect);
}

/** Get generic graphic context from window.
 *
 * @param wnd Window
 * @return Graphic context
 */
gfx_context_t *ds_window_get_ctx(ds_window_t *wnd)
{
	return wnd->gc;
}

/** Determine if window is visible.
 *
 * @param wnd Window
 * @return @c true iff window is visible
 */
bool ds_window_is_visible(ds_window_t *wnd)
{
	if ((wnd->flags & wndf_minimized) != 0)
		return false;

	/* There is no bitmap in unit tests without display device */
	return wnd->presented || wnd->bitmap == NULL;
}

/** Get rectangle on the display where the window is shown.
 *
 * @param wnd Window
 * @param rect Place to store rectangle, it is empty if the window is not
 *             visible
 */
static void ds_window_get_shown_rect(ds_window_t *wnd, gfx_rect_t *rect)
{
	if (!ds_window_is_visible(wnd)) {
		rect->p0.x = 0;
		rect->p0.y = 0;
		rect->p1.x = 0;
		rect->p1.y = 0;
	} else if (wnd->old_bitmap != NULL) {
		gfx_rect_translate(&wnd->old_dpos, &wnd->old_rect, rect);
	} else {
		gfx_rect_translate(&wnd->dpos, &wnd->rect, rect);
	}
}

/** Repaint display after the place where the window is shown changed.
 *
 * @param wnd Window
 * @param before Where the window was shown before
 * @return EOK on success or an error code
 */
static errno_t ds_window_repaint_change(ds_window_t *wnd, gfx_rect_t *before)
{
	gfx_rect_t after;
	gfx_rect_t env;

	ds_window_get_shown_rect(wnd, &after);
	gfx_rect_envelope(before, &after, &env);
	if (gfx_rect_is_empty(&env))
		return EOK;

	return ds_display_paint(wnd->display, &env);
}

/** Show what the client has drawn.
 *
 * The first picture makes a new window visible. The first picture after the
 * window was resized replaces the last picture of the old size, together with
 * the position of the window.
 *
 * @param wnd Window
 * @param rect Rectangle that changed
 */
static void ds_window_present(ds_window_t *wnd, gfx_rect_t *rect)
{
	gfx_rect_t before;
	gfx_rect_t drect;

	if (wnd->presented && wnd->old_bitmap == NULL) {
		if (ds_window_is_visible(wnd)) {
			gfx_rect_translate(&wnd->dpos, rect, &drect);
			(void) ds_display_paint(wnd->display, &drect);
		}
		ds_lift_window_changed(wnd, rect);
		return;
	}

	ds_window_get_shown_rect(wnd, &before);
	wnd->presented = true;
	if (wnd->old_bitmap != NULL) {
		gfx_bitmap_destroy(wnd->old_bitmap);
		wnd->old_bitmap = NULL;
	}

	(void) ds_window_repaint_change(wnd, &before);
	ds_lift_window_changed(wnd, &wnd->rect);
}

/** Determine if window is fully transparent at a position.
 *
 * @param wnd Window
 * @param pos Position on the display (inside the window's rectangle)
 * @return @c true iff pointer events should pass through
 */
bool ds_window_is_transparent(ds_window_t *wnd, gfx_coord2_t *pos)
{
	gfx_coord_t x = pos->x - wnd->dpos.x - wnd->rect.p0.x;
	gfx_coord_t y = pos->y - wnd->dpos.y - wnd->rect.p0.y;

	/* With wndf_alpha_frame the shadow is used for resizing the window */
	if ((wnd->flags & wndf_alpha) == 0 || wnd->bitmap == NULL)
		return false;

	/* There is nothing in the bitmap of the new size yet */
	if (wnd->old_bitmap != NULL)
		return false;

	return (pixelmap_get_pixel(&wnd->pixelmap, x, y) >> 24) == 0;
}

/** Paint a window using its backing bitmap.
 *
 * @param wnd Window to paint
 * @param rect Display rectangle to paint to
 * @return EOK on success or an error code
 */
errno_t ds_window_paint(ds_window_t *wnd, gfx_rect_t *rect)
{
	gfx_bitmap_t *bitmap = wnd->bitmap;
	gfx_coord2_t *dpos = &wnd->dpos;
	gfx_rect_t *wrect = &wnd->rect;
	gfx_rect_t srect;
	gfx_rect_t *brect;
	gfx_rect_t crect;

	log_msg(LOG_DEFAULT, LVL_DEBUG2, "ds_window_paint");

	/* Is there no picture of the new size yet? */
	if (wnd->old_bitmap != NULL) {
		bitmap = wnd->old_bitmap;
		dpos = &wnd->old_dpos;
		wrect = &wnd->old_rect;
	}

	/* Skip painting the window if not visible */
	if (!ds_window_is_visible(wnd))
		return EOK;

	if (rect != NULL) {
		gfx_rect_rtranslate(dpos, rect, &srect);

		/* Determine if we have anything to do */
		gfx_rect_clip(&srect, wrect, &crect);
		if (gfx_rect_is_empty(&crect))
			return EOK;

		brect = &srect;
	} else {
		brect = NULL;
	}

	/* This can happen in unit tests */
	if (bitmap == NULL)
		return EOK;

	return gfx_bitmap_render(bitmap, brect, dpos);
}

/** Get the preview rectangle for a window.
 *
 * Get the preview rectangle if the window is being resized or moved.
 * If the window is not being resized or moved, return an empty rectangle.
 *
 * @param wnd Window
 * @param rect Place to store preview rectangle
 */
static void ds_window_get_preview_rect(ds_window_t *wnd, gfx_rect_t *rect)
{
	switch (wnd->state) {
	case dsw_idle:
		break;
	case dsw_moving:
		/* No preview needed if the window itself is being moved */
		if (wnd->bitmap != NULL &&
		    (wnd->display->flags & df_disp_double_buf) != 0)
			break;
		gfx_rect_translate(&wnd->preview_pos, &wnd->rect, rect);
		return;
	case dsw_resizing:
		gfx_rect_translate(&wnd->dpos, &wnd->preview_rect, rect);
		return;
	}

	rect->p0.x = 0;
	rect->p0.y = 0;
	rect->p1.x = 0;
	rect->p1.y = 0;
}

/** Paint window preview if the window is being moved or resized.
 *
 * If the window is not being resized or moved, take no action and return
 * success.
 *
 * @param wnd Window for which to paint preview
 * @param rect Clipping rectangle
 * @return EOK on success or an error code
 */
errno_t ds_window_paint_preview(ds_window_t *wnd, gfx_rect_t *rect)
{
	errno_t rc;
	gfx_color_t *color;
	gfx_rect_t prect;
	gfx_rect_t dr;
	gfx_rect_t pr;
	gfx_context_t *gc;

	/*
	 * Get preview rectangle. If the window is not being resized/moved,
	 * we should get an empty rectangle.
	 */
	ds_window_get_preview_rect(wnd, &prect);
	if (gfx_rect_is_empty(&prect)) {
		/* There is nothing to paint */
		return EOK;
	}

	rc = gfx_color_new_rgb_i16(0xffff, 0xffff, 0xffff, &color);
	if (rc != EOK)
		return rc;

	gc = ds_display_get_gc(wnd->display);
	if (gc != NULL) {
		gfx_set_color(gc, color);

		/*
		 * TODO: Ideally we'd want XOR operation to make the preview
		 * frame visible on any background. If we wanted to get really
		 * fancy, we'd fill it with a pattern
		 */

		pr.p0.x = prect.p0.x;
		pr.p0.y = prect.p0.y;
		pr.p1.x = prect.p1.x;
		pr.p1.y = prect.p0.y + 1;
		gfx_rect_clip(&pr, rect, &dr);
		gfx_fill_rect(gc, &dr);

		pr.p0.x = prect.p0.x;
		pr.p0.y = prect.p1.y - 1;
		pr.p1.x = prect.p1.x;
		pr.p1.y = prect.p1.y;
		gfx_rect_clip(&pr, rect, &dr);
		gfx_fill_rect(gc, &dr);

		pr.p0.x = prect.p0.x;
		pr.p0.y = prect.p0.y;
		pr.p1.x = prect.p0.x + 1;
		pr.p1.y = prect.p1.y;
		gfx_rect_clip(&pr, rect, &dr);
		gfx_fill_rect(gc, &dr);

		pr.p0.x = prect.p1.x - 1;
		pr.p0.y = prect.p0.y;
		pr.p1.x = prect.p1.x;
		pr.p1.y = prect.p1.y;
		gfx_rect_clip(&pr, rect, &dr);
		gfx_fill_rect(gc, &dr);

	}

	gfx_color_delete(color);
	return EOK;
}

/** Repaint window preview when resizing or moving.
 *
 * Repaint the window preview wich was previously at rectangle @a old_rect.
 * The current preview rectangle is determined from window state. If
 * the window did not previously have a preview, @a old_rect should point
 * to an empty rectangle or be NULL. When window has finished
 * moving or resizing, the preview will be cleared.
 *
 * @param wnd Window for which to paint preview
 * @param rect Clipping rectangle
 * @return EOK on success or an error code
 */
static errno_t ds_window_repaint_preview(ds_window_t *wnd, gfx_rect_t *old_rect)
{
	errno_t rc;
	gfx_rect_t prect;
	gfx_rect_t envelope;
	bool oldr;
	bool newr;

	log_msg(LOG_DEFAULT, LVL_DEBUG2, "ds_window_repaint_preview");

	/*
	 * Get current preview rectangle. If the window is not being resized/moved,
	 * we should get an empty rectangle.
	 */
	ds_window_get_preview_rect(wnd, &prect);

	oldr = (old_rect != NULL) && !gfx_rect_is_empty(old_rect);
	newr = !gfx_rect_is_empty(&prect);

	if (oldr && newr && gfx_rect_is_incident(old_rect, &prect)) {
		/*
		 * As an optimization, repaint both rectangles in a single
		 * operation.
		 */

		gfx_rect_envelope(old_rect, &prect, &envelope);

		rc = ds_display_paint(wnd->display, &envelope);
		if (rc != EOK)
			return rc;
	} else {
		/* Repaint each rectangle separately */
		if (oldr) {
			rc = ds_display_paint(wnd->display, old_rect);
			if (rc != EOK)
				return rc;
		}

		if (newr) {
			rc = ds_display_paint(wnd->display, &prect);
			if (rc != EOK)
				return rc;
		}
	}

	return EOK;
}

/** Keep a window below the panel at the top of the display.
 *
 * Otherwise its title bar could not be reached any more.
 *
 * @param wnd Window
 * @param pos Position which the window should have, it is changed
 */
void ds_window_limit_pos(ds_window_t *wnd, gfx_coord2_t *pos)
{
	const unsigned special = wndf_popup | wndf_nofocus | wndf_topmost |
	    wndf_system | wndf_avoid | wndf_bottom;
	gfx_coord_t top = wnd->display->max_rect.p0.y;

	/* Without a panel windows can be moved anywhere */
	if ((wnd->flags & special) != 0 || top <= wnd->display->rect.p0.y)
		return;
	if (pos->y + wnd->rect.p0.y < top)
		pos->y = top - wnd->rect.p0.y;
}

/** Start moving a window by mouse drag.
 *
 * @param wnd Window
 * @param pos Position where mouse button was pressed
 * @param pos_id Positioning device ID
 */
static void ds_window_start_move(ds_window_t *wnd, gfx_coord2_t *pos,
    sysarg_t pos_id)
{
	log_msg(LOG_DEFAULT, LVL_DEBUG, "ds_window_start_move (%d, %d)",
	    (int) pos->x, (int) pos->y);

	if (wnd->state != dsw_idle)
		return;

	wnd->orig_pos = *pos;
	wnd->orig_pos_id = pos_id;
	wnd->state = dsw_moving;
	wnd->preview_pos = wnd->dpos;
	ds_snap_drag_start(wnd);

	(void) ds_window_repaint_preview(wnd, NULL);
}

/** Finish moving a window by mouse drag.
 *
 * @param wnd Window
 * @param pos Position where mouse button was released
 */
static void ds_window_finish_move(ds_window_t *wnd, gfx_coord2_t *pos)
{
	gfx_coord2_t dmove;
	gfx_coord2_t nwpos;
	gfx_rect_t old_rect;

	log_msg(LOG_DEFAULT, LVL_DEBUG, "ds_window_finish_move (%d, %d)",
	    (int) pos->x, (int) pos->y);

	assert(wnd->state == dsw_moving);

	gfx_coord2_subtract(pos, &wnd->orig_pos, &dmove);
	gfx_coord2_add(&wnd->dpos, &dmove, &nwpos);
	ds_window_limit_pos(wnd, &nwpos);

	ds_window_get_preview_rect(wnd, &old_rect);

	wnd->state = dsw_idle;
	wnd->orig_pos_id = 0;

	ds_window_move(wnd, &nwpos);
	if (!gfx_rect_is_empty(&old_rect))
		(void) ds_display_paint(wnd->display, &old_rect);
	(void) ds_snap_drop(wnd);
}

/** Update window position when moving by mouse drag.
 *
 * @param wnd Window
 * @param pos Current mouse position
 */
static void ds_window_update_move(ds_window_t *wnd, gfx_coord2_t *pos)
{
	gfx_coord2_t dmove;
	gfx_coord2_t nwpos;
	gfx_rect_t old_rect;

	log_msg(LOG_DEFAULT, LVL_DEBUG2, "ds_window_update_move (%d, %d)",
	    (int) pos->x, (int) pos->y);

	assert(wnd->state == dsw_moving);

	gfx_coord2_subtract(pos, &wnd->orig_pos, &dmove);
	gfx_coord2_add(&wnd->dpos, &dmove, &nwpos);
	ds_window_limit_pos(wnd, &nwpos);

	if (wnd->bitmap != NULL &&
	    (wnd->display->flags & df_disp_double_buf) != 0) {
		/* Painting is flicker-free, move the window itself */
		/* The same place of the window stays under the pointer */
		gfx_coord2_subtract(&nwpos, &wnd->dpos, &dmove);
		gfx_coord2_add(&wnd->orig_pos, &dmove, &wnd->orig_pos);
		wnd->preview_pos = nwpos;
		ds_window_move(wnd, &nwpos);
		ds_snap_drag(wnd, pos);
		return;
	}

	ds_window_get_preview_rect(wnd, &old_rect);
	wnd->preview_pos = nwpos;

	(void) ds_window_repaint_preview(wnd, &old_rect);
}

/** Start resizing a window by mouse drag.
 *
 * @param wnd Window
 * @param rsztype Resize type (which part of window is being dragged)
 * @param pos Position where mouse button was pressed
 * @param pos_id Positioning device ID
 */
static void ds_window_start_resize(ds_window_t *wnd,
    display_wnd_rsztype_t rsztype, gfx_coord2_t *pos, sysarg_t pos_id)
{
	ds_seat_t *seat;
	display_stock_cursor_t ctype;

	log_msg(LOG_DEFAULT, LVL_DEBUG, "ds_window_start_resize (%d, %d)",
	    (int) pos->x, (int) pos->y);

	if (wnd->state != dsw_idle)
		return;

	/* Determine which seat started the resize */
	seat = ds_display_seat_by_idev(wnd->display, pos_id);
	if (seat == NULL)
		return;

	wnd->orig_pos = *pos;
	wnd->orig_pos_id = pos_id;
	wnd->state = dsw_resizing;
	wnd->rsztype = rsztype;
	wnd->snapped = false;
	wnd->preview_rect = wnd->rect;

	ctype = display_cursor_from_wrsz(rsztype);
	ds_seat_set_wm_cursor(seat, wnd->display->cursor[ctype]);

	(void) ds_window_repaint_preview(wnd, NULL);
}

/** Finish resizing a window by mouse drag.
 *
 * @param wnd Window
 * @param pos Position where mouse button was released
 */
static void ds_window_finish_resize(ds_window_t *wnd, gfx_coord2_t *pos)
{
	gfx_coord2_t dresize;
	gfx_rect_t nrect;
	gfx_rect_t old_rect;
	ds_seat_t *seat;

	log_msg(LOG_DEFAULT, LVL_DEBUG, "ds_window_finish_resize (%d, %d)",
	    (int) pos->x, (int) pos->y);

	assert(wnd->state == dsw_resizing);
	gfx_coord2_subtract(pos, &wnd->orig_pos, &dresize);

	/* Compute new rectangle */
	ds_window_calc_resize(wnd, &dresize, &nrect);

	ds_window_get_preview_rect(wnd, &old_rect);
	wnd->state = dsw_idle;
	ds_client_post_resize_event(wnd->client, wnd, &nrect);

	/* Determine which seat started the resize */
	seat = ds_display_seat_by_idev(wnd->display, wnd->orig_pos_id);
	if (seat != NULL)
		ds_seat_set_wm_cursor(seat, NULL);

	wnd->orig_pos_id = 0;

	/* Remove the preview */
	(void) ds_window_repaint_preview(wnd, &old_rect);
}

/** Update window position when resizing by mouse drag.
 *
 * @param wnd Window
 * @param pos Current mouse position
 */
static void ds_window_update_resize(ds_window_t *wnd, gfx_coord2_t *pos)
{
	gfx_coord2_t dresize;
	gfx_rect_t nrect;
	gfx_rect_t old_rect;

	log_msg(LOG_DEFAULT, LVL_DEBUG2, "ds_window_update_resize (%d, %d)",
	    (int) pos->x, (int) pos->y);

	assert(wnd->state == dsw_resizing);

	gfx_coord2_subtract(pos, &wnd->orig_pos, &dresize);
	ds_window_calc_resize(wnd, &dresize, &nrect);

	ds_window_get_preview_rect(wnd, &old_rect);
	wnd->preview_rect = nrect;
	(void) ds_window_repaint_preview(wnd, &old_rect);
}

/** Post keyboard event to window.
 *
 * @param wnd Window
 * @param event Event
 *
 * @return EOK on success or an error code
 */
errno_t ds_window_post_kbd_event(ds_window_t *wnd, kbd_event_t *event)
{
	bool alt_or_shift;

	alt_or_shift = event->mods & (KM_SHIFT | KM_ALT);

	if (event->type == KEY_PRESS && alt_or_shift && event->key == KC_F4) {
		/* On Alt-F4 or Shift-F4 send close event to the window */
		ds_client_post_close_event(wnd->client, wnd);
		return EOK;
	}

	return ds_client_post_kbd_event(wnd->client, wnd, event);
}

/** Post position event to window.
 *
 * @param wnd Window
 * @param event Position event
 *
 * @return EOK on success or an error code
 */
errno_t ds_window_post_pos_event(ds_window_t *wnd, pos_event_t *event)
{
	pos_event_t tevent;
	gfx_coord2_t pos;
	sysarg_t pos_id;
	gfx_rect_t drect;
	bool inside;

	log_msg(LOG_DEFAULT, LVL_DEBUG2,
	    "ds_window_post_pos_event type=%d pos=%d,%d", event->type,
	    (int) event->hpos, (int) event->vpos);

	pos.x = event->hpos;
	pos.y = event->vpos;
	pos_id = event->pos_id;
	gfx_rect_translate(&wnd->dpos, &wnd->rect, &drect);
	inside = gfx_pix_inside_rect(&pos, &drect);

	if (event->type == POS_PRESS && event->btn_num == 2 && inside &&
	    (wnd->flags & (wndf_maximized | wndf_alpha | wndf_bottom)) == 0) {
		ds_window_start_move(wnd, &pos, pos_id);
		return EOK;
	}

	if (event->type == POS_RELEASE) {
		/* Finish move/resize if they were started by the same seat */
		if (wnd->state == dsw_moving &&
		    ds_window_orig_seat(wnd, pos_id)) {
			ds_window_finish_move(wnd, &pos);
			return EOK;
		}

		if (wnd->state == dsw_resizing &&
		    ds_window_orig_seat(wnd, pos_id)) {
			ds_window_finish_resize(wnd, &pos);
			return EOK;
		}
	}

	if (event->type == POS_UPDATE) {
		/* Update move/resize if they were started by the same seat */
		if (wnd->state == dsw_moving &&
		    ds_window_orig_seat(wnd, pos_id)) {
			ds_window_update_move(wnd, &pos);
			return EOK;
		}

		if (wnd->state == dsw_resizing &&
		    ds_window_orig_seat(wnd, pos_id)) {
			ds_window_update_resize(wnd, &pos);
			return EOK;
		}
	}

	/* Transform event coordinates to window-local */
	tevent = *event;
	tevent.hpos -= wnd->dpos.x;
	tevent.vpos -= wnd->dpos.y;

	return ds_client_post_pos_event(wnd->client, wnd, &tevent);
}

/** Post focus event to window.
 *
 * @param wnd Window
 * @return EOK on success or an error code
 */
errno_t ds_window_post_focus_event(ds_window_t *wnd)
{
	display_wnd_focus_ev_t efocus;
	errno_t rc;
	ds_wmclient_t *wmclient;

	log_msg(LOG_DEFAULT, LVL_DEBUG, "ds_window_post_focus_event");

	/* Increase focus counter */
	++wnd->nfocus;
	efocus.nfocus = wnd->nfocus;

	rc = ds_client_post_focus_event(wnd->client, wnd, &efocus);
	if (rc != EOK)
		return rc;

	/* Notify window managers about window information change */
	wmclient = ds_display_first_wmclient(wnd->display);
	while (wmclient != NULL) {
		ds_wmclient_post_wnd_changed_event(wmclient, wnd->id);
		wmclient = ds_display_next_wmclient(wmclient);
	}

	return EOK;
}

/** Post unfocus event to window.
 *
 * @param wnd Window
 * @return EOK on success or an error code
 */
errno_t ds_window_post_unfocus_event(ds_window_t *wnd)
{
	display_wnd_unfocus_ev_t eunfocus;
	errno_t rc;
	ds_wmclient_t *wmclient;

	log_msg(LOG_DEFAULT, LVL_DEBUG, "ds_window_post_unfocus_event");

	/* Decrease focus counter */
	--wnd->nfocus;
	eunfocus.nfocus = wnd->nfocus;

	rc = ds_client_post_unfocus_event(wnd->client, wnd, &eunfocus);
	if (rc != EOK)
		return rc;

	/* Notify window managers about window information change */
	wmclient = ds_display_first_wmclient(wnd->display);
	while (wmclient != NULL) {
		ds_wmclient_post_wnd_changed_event(wmclient, wnd->id);
		wmclient = ds_display_next_wmclient(wmclient);
	}

	return EOK;
}

/** Start moving a window, detected by client.
 *
 * @param wnd Window
 * @param pos Position where the pointer was when the move started
 *            relative to the window
 * @param pos_id Positioning device ID
 * @param event Button press event
 */
void ds_window_move_req(ds_window_t *wnd, gfx_coord2_t *pos, sysarg_t pos_id)
{
	ds_seat_t *seat;
	gfx_coord2_t orig_pos;

	log_msg(LOG_DEFAULT, LVL_DEBUG, "ds_window_move_req (%d, %d)",
	    (int) pos->x, (int) pos->y);

	/*
	 * The button may have been released before the request arrived.
	 * Without this check the window would stick to the pointer.
	 */
	seat = ds_display_seat_by_idev(wnd->display, pos_id);
	if (seat != NULL && seat->btn_released)
		return;

	gfx_coord2_add(&wnd->dpos, pos, &orig_pos);
	ds_window_start_move(wnd, &orig_pos, pos_id);
}

/** Move window.
 *
 * @param wnd Window
 */
void ds_window_move(ds_window_t *wnd, gfx_coord2_t *dpos)
{
	gfx_rect_t before;
	gfx_coord2_t delta;

	ds_window_get_shown_rect(wnd, &before);

	/* The last picture of the old size has to move too */
	gfx_coord2_subtract(dpos, &wnd->dpos, &delta);
	gfx_coord2_add(&wnd->old_dpos, &delta, &wnd->old_dpos);
	wnd->dpos = *dpos;

	(void) ds_window_repaint_change(wnd, &before);
}

/** Get window position.
 *
 * @param wnd Window
 */
void ds_window_get_pos(ds_window_t *wnd, gfx_coord2_t *dpos)
{
	*dpos = wnd->dpos;
}

/** Get maximized window rectangle.
 *
 * @param wnd Window
 */
void ds_window_get_max_rect(ds_window_t *wnd, gfx_rect_t *rect)
{
	*rect = wnd->display->max_rect;
}

/** Start resizing a window, detected by client.
 *
 * @param wnd Window
 * @param rsztype Resize type (which part of window is being dragged)
 * @param pos Position where the pointer was when the resize started
 *            relative to the window
 * @param pos_id Positioning device ID
 * @param event Button press event
 */
void ds_window_resize_req(ds_window_t *wnd, display_wnd_rsztype_t rsztype,
    gfx_coord2_t *pos, sysarg_t pos_id)
{
	ds_seat_t *seat;
	gfx_coord2_t orig_pos;

	log_msg(LOG_DEFAULT, LVL_DEBUG, "ds_window_resize_req (%d, %d, %d, %d)",
	    (int)rsztype, (int)pos->x, (int)pos->y, (int)pos_id);

	/*
	 * The button may have been released before the request arrived.
	 * Without this check the window would stick to the pointer.
	 */
	seat = ds_display_seat_by_idev(wnd->display, pos_id);
	if (seat != NULL && seat->btn_released)
		return;

	gfx_coord2_add(&wnd->dpos, pos, &orig_pos);
	ds_window_start_resize(wnd, rsztype, &orig_pos, pos_id);
}

/** Resize window.
 *
 * @param wnd Window
 * @return EOK on success or an error code
 */
errno_t ds_window_resize(ds_window_t *wnd, gfx_coord2_t *offs,
    gfx_rect_t *nrect)
{
	gfx_context_t *dgc;
	gfx_bitmap_params_t bparams;
	gfx_bitmap_t *nbitmap;
	pixelmap_t npixelmap;
	gfx_coord2_t dims;
	gfx_bitmap_alloc_t alloc;
	gfx_coord2_t ndpos;
	errno_t rc;

	dgc = ds_display_get_gc(wnd->display);
	if (dgc != NULL) {
		gfx_bitmap_params_init(&bparams);
		bparams.rect = *nrect;
		if ((wnd->flags & wndf_alpha) != 0 &&
		    (wnd->display->flags & df_disp_double_buf) != 0)
			bparams.flags |= bmpf_alpha;
		if ((wnd->flags & wndf_alpha_frame) != 0 &&
		    (wnd->display->flags & df_disp_double_buf) != 0)
			bparams.flags |= bmpf_alpha_frame;

		rc = gfx_bitmap_create(dgc, &bparams, NULL, &nbitmap);
		if (rc != EOK)
			return ENOMEM;

		rc = gfx_bitmap_get_alloc(nbitmap, &alloc);
		if (rc != EOK) {
			gfx_bitmap_destroy(nbitmap);
			return ENOMEM;
		}

		gfx_rect_dims(nrect, &dims);
		npixelmap.width = dims.x;
		npixelmap.height = dims.y;
		npixelmap.data = alloc.pixels;

		/*
		 * The new bitmap does not contain anything meaningful yet.
		 * Show the last picture until the client presents a new one.
		 * There can already be an older one if the client has not
		 * drawn anything since the last time.
		 */
		if (wnd->bitmap != NULL && wnd->presented &&
		    wnd->old_bitmap == NULL) {
			wnd->old_bitmap = wnd->bitmap;
			wnd->old_rect = wnd->rect;
			wnd->old_dpos = wnd->dpos;
		} else if (wnd->bitmap != NULL) {
			gfx_bitmap_destroy(wnd->bitmap);
		}

		/* Rectangles in the old bitmap have no meaning in the new one */
		wnd->dirty_rect.p1 = wnd->dirty_rect.p0;

		wnd->bitmap = nbitmap;
		wnd->pixelmap = npixelmap;

		/* Point memory GC to the new bitmap */
		mem_gc_retarget(wnd->mgc, nrect, &alloc);
	}

	gfx_coord2_add(&wnd->dpos, offs, &ndpos);

	wnd->dpos = ndpos;
	wnd->rect = *nrect;

	if ((wnd->flags & wndf_avoid) != 0)
		ds_display_update_max_rect(wnd->display);

	return EOK;
}

/** Minimize window.
 *
 * @param wnd Window
 * @return EOK on success or an error code
 */
errno_t ds_window_minimize(ds_window_t *wnd)
{
	gfx_rect_t before;

	/* If already minimized, do nothing and return success. */
	if ((wnd->flags & wndf_minimized) != 0)
		return EOK;

	ds_window_unfocus(wnd);

	ds_window_get_shown_rect(wnd, &before);
	wnd->flags |= wndf_minimized;
	(void) ds_window_repaint_change(wnd, &before);
	return EOK;
}

/** Unminimize window.
 *
 * @param wnd Window
 * @return EOK on success or an error code
 */
errno_t ds_window_unminimize(ds_window_t *wnd)
{
	gfx_rect_t before;

	/* If not minimized, do nothing and return success. */
	if ((wnd->flags & wndf_minimized) == 0)
		return EOK;

	ds_window_get_shown_rect(wnd, &before);
	wnd->flags &= ~wndf_minimized;
	(void) ds_window_repaint_change(wnd, &before);
	return EOK;
}

/** Place window to a part of the display.
 *
 * Its client is asked to resize it. A window which cannot be so small or whose
 * size cannot be changed is moved to the middle of the area.
 *
 * @param wnd Window
 * @param area Part of the display
 * @return EOK on success or an error code
 */
errno_t ds_window_place(ds_window_t *wnd, gfx_rect_t *area)
{
	gfx_coord2_t size;
	gfx_coord2_t asize;
	gfx_coord2_t off;
	gfx_coord2_t pos;
	gfx_rect_t nrect;

	gfx_rect_dims(area, &asize);

	if ((wnd->flags & wndf_fixed_size) != 0 ||
	    asize.x < wnd->min_size.x || asize.y < wnd->min_size.y) {
		gfx_rect_dims(&wnd->rect, &size);
		pos.x = area->p0.x + max((asize.x - size.x) / 2, 0) -
		    wnd->rect.p0.x;
		pos.y = area->p0.y + max((asize.y - size.y) / 2, 0) -
		    wnd->rect.p0.y;
		ds_window_move(wnd, &pos);
		return EOK;
	}

	wnd->flags &= ~wndf_maximized;

	/* Rectangle relative to the current position of the window */
	off.x = -wnd->dpos.x;
	off.y = -wnd->dpos.y;
	gfx_rect_translate(&off, area, &nrect);
	return ds_client_post_resize_event(wnd->client, wnd, &nrect);
}

/** Maximize window.
 *
 * @param wnd Window
 * @return EOK on success or an error code
 */
errno_t ds_window_maximize(ds_window_t *wnd)
{
	gfx_coord2_t old_dpos;
	gfx_rect_t old_rect;
	gfx_coord2_t offs;
	gfx_rect_t max_rect;
	gfx_rect_t nrect;
	errno_t rc;

	/* If already maximized, do nothing and return success. */
	if ((wnd->flags & wndf_maximized) != 0)
		return EOK;

	/* Remember the old window rectangle and display position */
	old_rect = wnd->rect;
	old_dpos = wnd->dpos;

	ds_window_get_max_rect(wnd, &max_rect);

	/* Keep window contents on the same position on the screen */
	offs.x = max_rect.p0.x - wnd->dpos.x;
	offs.y = max_rect.p0.y - wnd->dpos.y;

	/* Maximized window's coordinates will start at 0,0 */
	gfx_rect_rtranslate(&max_rect.p0, &max_rect, &nrect);

	rc = ds_window_resize(wnd, &offs, &nrect);
	if (rc != EOK)
		return rc;

	/* Set window flags, remember normal rectangle */
	wnd->flags |= wndf_maximized;
	wnd->normal_rect = old_rect;
	wnd->normal_dpos = old_dpos;

	return EOK;
}

/** Unmaximize window.
 *
 * @param wnd Window
 * @return EOK on success or an error code
 */
errno_t ds_window_unmaximize(ds_window_t *wnd)
{
	gfx_coord2_t offs;
	errno_t rc;

	/* If not maximized, do nothing and return success. */
	if ((wnd->flags & wndf_maximized) == 0)
		return EOK;

	/* Keep window contents on the same position on the screen */
	offs.x = wnd->normal_dpos.x - wnd->dpos.x;
	offs.y = wnd->normal_dpos.y - wnd->dpos.y;

	rc = ds_window_resize(wnd, &offs, &wnd->normal_rect);
	if (rc != EOK)
		return rc;

	/* Clear maximized flag */
	wnd->flags &= ~wndf_maximized;

	return EOK;
}

/** Compute new window rectangle after resize operation.
 *
 * @param wnd Window which is being resized (in dsw_resizing state and thus
 *            has rsztype set)
 * @param dresize Amount by which to resize
 * @param nrect Place to store new rectangle
 */
void ds_window_calc_resize(ds_window_t *wnd, gfx_coord2_t *dresize,
    gfx_rect_t *nrect)
{
	gfx_coord2_t pos;

	if ((wnd->rsztype & display_wr_top) != 0) {
		/* Do not go under the panel */
		pos.x = wnd->dpos.x;
		pos.y = wnd->dpos.y + dresize->y;
		ds_window_limit_pos(wnd, &pos);
		nrect->p0.y = min(wnd->rect.p0.y + pos.y - wnd->dpos.y,
		    wnd->rect.p1.y - wnd->min_size.y);
	} else {
		nrect->p0.y = wnd->rect.p0.y;
	}

	if ((wnd->rsztype & display_wr_left) != 0) {
		nrect->p0.x = min(wnd->rect.p0.x + dresize->x,
		    wnd->rect.p1.x - wnd->min_size.x);
	} else {
		nrect->p0.x = wnd->rect.p0.x;
	}

	if ((wnd->rsztype & display_wr_bottom) != 0) {
		nrect->p1.y = max(wnd->rect.p1.y + dresize->y,
		    wnd->rect.p0.y + wnd->min_size.y);
	} else {
		nrect->p1.y = wnd->rect.p1.y;
	}

	if ((wnd->rsztype & display_wr_right) != 0) {
		nrect->p1.x = max(wnd->rect.p1.x + dresize->x,
		    wnd->rect.p0.x + wnd->min_size.x);
	} else {
		nrect->p1.x = wnd->rect.p1.x;
	}
}

/** Set window cursor.
 *
 * @param wnd Window
 * @param cursor New cursor
 * @return EOK on success, EINVAL if @a cursor is invalid
 */
errno_t ds_window_set_cursor(ds_window_t *wnd, display_stock_cursor_t cursor)
{
	if (cursor >= dcurs_arrow &&
	    cursor < (display_stock_cursor_t) dcurs_limit) {
		wnd->cursor = wnd->display->cursor[cursor];
		return EOK;
	} else {
		return EINVAL;
	}
}

/** Duplicate text with more lines, str_dup() replaces control characters.
 *
 * @param text Text
 * @return New string or @c NULL if out of memory
 */
char *ds_text_dup(const char *text)
{
	size_t size = str_size(text) + 1;
	char *dtext = malloc(size);

	if (dtext != NULL)
		memcpy(dtext, text, size);
	return dtext;
}

/** Notify window managers about window information change.
 *
 * @param wnd Window
 */
static void ds_window_info_changed(ds_window_t *wnd)
{
	ds_wmclient_t *wmclient;

	wmclient = ds_display_first_wmclient(wnd->display);
	while (wmclient != NULL) {
		ds_wmclient_post_wnd_changed_event(wmclient, wnd->id);
		wmclient = ds_display_next_wmclient(wmclient);
	}
}

/** Set window caption.
 *
 * @param wnd Window
 * @param caption New caption
 *
 * @return EOK on success, EINVAL if @a cursor is invalid
 */
errno_t ds_window_set_caption(ds_window_t *wnd, const char *caption)
{
	char *dcaption;

	dcaption = str_dup(caption);
	if (dcaption == NULL)
		return ENOMEM;

	free(wnd->caption);
	wnd->caption = dcaption;
	ds_window_info_changed(wnd);
	return EOK;
}

/** Set window menu.
 *
 * @param wnd Window
 * @param menu New menu, see display_window_set_menu()
 *
 * @return EOK on success, ENOMEM if out of memory
 */
errno_t ds_window_set_menu(ds_window_t *wnd, const char *menu)
{
	char *dmenu;

	dmenu = ds_text_dup(menu);
	if (dmenu == NULL)
		return ENOMEM;

	free(wnd->menu);
	wnd->menu = dmenu;
	ds_window_info_changed(wnd);
	return EOK;
}

/** Drop text to the window at a position.
 *
 * @param wnd Window from which the text was dragged
 * @param pos Position relative to @a wnd
 * @param text Text
 *
 * @return EOK on success, ENOENT if there is not any other window, ENOMEM if
 *         out of memory
 */
errno_t ds_window_drop(ds_window_t *wnd, gfx_coord2_t *pos, const char *text)
{
	ds_window_t *target;
	gfx_coord2_t dpos;
	gfx_coord2_t tpos;
	char *dtext;
	size_t size;
	errno_t rc;

	gfx_coord2_add(&wnd->dpos, pos, &dpos);
	target = ds_display_window_by_pos(wnd->display, &dpos);
	if (target == NULL || target == wnd)
		return ENOENT;

	/* The text has more lines, str_dup() would change them */
	size = str_size(text) + 1;
	dtext = malloc(size);
	if (dtext == NULL)
		return ENOMEM;
	memcpy(dtext, text, size);

	gfx_coord2_subtract(&dpos, &target->dpos, &tpos);
	rc = ds_client_post_drop_event(target->client, target, &tpos);
	if (rc != EOK) {
		free(dtext);
		return rc;
	}

	/* The last text wins if the client did not have time to get it */
	free(target->drop);
	target->drop = dtext;
	return EOK;
}

/** Get text that was dropped to a window.
 *
 * @param wnd Window
 * @return Text or @c NULL, the caller frees it
 */
char *ds_window_get_drop(ds_window_t *wnd)
{
	char *text = wnd->drop;

	wnd->drop = NULL;
	return text;
}

/** Find alternate window with the allowed flags.
 *
 * An alternate window is a *different* window that is preferably previous
 * in the display order and only has the @a allowed flags.
 *
 * @param wnd Window
 * @param allowed_flags Bitmask of flags that the window is allowed to have
 *
 * @return Alternate window matching the criteria or @c NULL if there is none
 */
ds_window_t *ds_window_find_prev(ds_window_t *wnd,
    display_wnd_flags_t allowed_flags)
{
	ds_window_t *nwnd;

	/* Try preceding windows in display order */
	nwnd = ds_display_next_window(wnd);
	while (nwnd != NULL && (nwnd->flags & ~allowed_flags) != 0) {
		nwnd = ds_display_next_window(nwnd);
	}

	/* Do we already have a matching window? */
	if (nwnd != NULL && (nwnd->flags & ~allowed_flags) == 0) {
		return nwnd;
	}

	/* Try succeeding windows in display order */
	nwnd = ds_display_first_window(wnd->display);
	while (nwnd != NULL && nwnd != wnd &&
	    (nwnd->flags & ~allowed_flags) != 0) {
		nwnd = ds_display_next_window(nwnd);
	}

	if (nwnd == wnd)
		return NULL;

	return nwnd;
}

/** Find alternate window with the allowed flags.
 *
 * An alternate window is a *different* window that is preferably previous
 * in the display order and only has the @a allowed flags.
 *
 * @param wnd Window
 * @param allowed_flags Bitmask of flags that the window is allowed to have
 *
 * @return Alternate window matching the criteria or @c NULL if there is none
 */
ds_window_t *ds_window_find_next(ds_window_t *wnd,
    display_wnd_flags_t allowed_flags)
{
	ds_window_t *nwnd;

	/* Try preceding windows in display order */
	nwnd = ds_display_prev_window(wnd);
	while (nwnd != NULL && (nwnd->flags & ~allowed_flags) != 0) {
		nwnd = ds_display_prev_window(nwnd);
	}

	/* Do we already have a matching window? */
	if (nwnd != NULL && (nwnd->flags & ~allowed_flags) == 0) {
		return nwnd;
	}

	/* Try succeeding windows in display order */
	nwnd = ds_display_last_window(wnd->display);
	while (nwnd != NULL && nwnd != wnd &&
	    (nwnd->flags & ~allowed_flags) != 0) {
		nwnd = ds_display_prev_window(nwnd);
	}

	if (nwnd == wnd)
		return NULL;

	return nwnd;
}

/** Remove focus from window.
 *
 * Used to switch focus to another window when closing or minimizing window.
 *
 * @param wnd Window
 */
void ds_window_unfocus(ds_window_t *wnd)
{
	ds_seat_t *seat;

	/* Make sure window is no longer focused in any seat */
	seat = ds_display_first_seat(wnd->display);
	while (seat != NULL) {
		ds_seat_unfocus_wnd(seat, wnd);
		seat = ds_display_next_seat(seat);
	}
}

/** Determine if input device belongs to the same seat as the original device.
 *
 * Compare the seat ownning @a idev_id with the seat owning @a wnd->orig_pos_id
 * (the device that started the window move or resize).
 *
 * This is used to make sure that, when two seats focus the same window,
 * only devices owned by the seat that started the resize or move can
 * affect it. Otherwise moving the other pointer(s) would disrupt the
 * resize or move operation.
 *
 * @param wnd Window (that is currently being resized or moved)
 * @param idev_id Input device ID
 * @return @c true iff idev_id is owned by the same seat as the input
 *         device that started the resize or move
 */
bool ds_window_orig_seat(ds_window_t *wnd, sysarg_t idev_id)
{
	ds_seat_t *orig_seat;
	ds_seat_t *seat;

	/* Window must be in state such that wnd->orig_pos_id is valid */
	assert(wnd->state == dsw_moving || wnd->state == dsw_resizing);

	orig_seat = ds_display_seat_by_idev(wnd->display, wnd->orig_pos_id);
	seat = ds_display_seat_by_idev(wnd->display, idev_id);

	return seat == orig_seat;
}

/** Window memory GC invalidate callback.
 *
 * This is called by the window's memory GC when a rectangle is modified.
 */
static void ds_window_invalidate_cb(void *arg, gfx_rect_t *rect)
{
	ds_window_t *wnd = (ds_window_t *)arg;
	gfx_rect_t env;

	if (wnd->destroyed)
		return;

	ds_display_lock(wnd->display);

	if ((wnd->flags & wndf_explicit_update) != 0) {
		/* Wait until the picture is complete */
		gfx_rect_envelope(&wnd->dirty_rect, rect, &env);
		wnd->dirty_rect = env;
	} else {
		ds_window_present(wnd, rect);
	}

	ds_display_unlock(wnd->display);
}

/** Window memory GC update callback.
 *
 * This is called by the window's memory GC when it is to be updated.
 */
static void ds_window_update_cb(void *arg)
{
	ds_window_t *wnd = (ds_window_t *)arg;
	gfx_rect_t rect;

	/* Otherwise everything was already presented */
	if (wnd->destroyed || (wnd->flags & wndf_explicit_update) == 0)
		return;

	ds_display_lock(wnd->display);

	rect = wnd->dirty_rect;
	wnd->dirty_rect.p1 = wnd->dirty_rect.p0;
	if (!gfx_rect_is_empty(&rect))
		ds_window_present(wnd, &rect);

	ds_display_unlock(wnd->display);
}

/** @}
 */
