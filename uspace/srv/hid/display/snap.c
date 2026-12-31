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

/** @addtogroup display
 * @{
 */
/**
 * @file Placing of windows to parts of the display
 *
 * Windows are placed by shortcuts, or by dragging them to an edge or a corner.
 * While a window is dragged, the place where it would go is shown.
 */

#include <gfx/bitmap.h>
#include <gfx/coord.h>
#include <io/keycode.h>
#include <display.h>
#include <macros.h>
#include <stdlib.h>
#include "client.h"
#include "display.h"
#include "snap.h"
#include "window.h"

/** Distance from an edge of the display where windows are placed */
static const gfx_coord_t edge_size = 8;
/** The same for corners, along both edges */
static const gfx_coord_t corner_size = 48;
/** By how much windows are made larger and smaller, on each side */
static const gfx_coord_t step_size = 30;
/** How far a placed window has to be dragged to get its size back */
static const gfx_coord_t drag_min = 12;
/** Width of the frame of the shown place */
static const gfx_coord_t frame_width = 2;
/** Nothing is shown when the window is dropped */
static const display_snap_t no_place = display_snap_limit;

/* Colors with premultiplied alpha */
static const uint32_t preview_color = 0x402c3640;
static const uint32_t preview_frame = 0xc0b0b8c0;

/** Windows which can be placed */
static bool can_place(const ds_window_t *wnd)
{
	return (wnd->flags & (wndf_popup | wndf_nofocus | wndf_topmost |
	    wndf_minimized | wndf_system | wndf_avoid | wndf_bottom)) == 0;
}

/** Initialize placing of windows. */
void ds_snap_init(ds_display_t *display)
{
	display_snap_defaults(&display->snap);
	display->snap_place = no_place;
}

static void forget_preview(ds_display_t *display)
{
	if (display->snap_bitmap != NULL)
		gfx_bitmap_destroy(display->snap_bitmap);
	display->snap_bitmap = NULL;
}

void ds_snap_fini(ds_display_t *display)
{
	forget_preview(display);
}

/** Get a part of a length divided to equal parts with gaps between them.
 *
 * @param from Start, changed to the start of the part
 * @param to End, changed to the end of the part
 * @param first The first part
 * @param last The part after the last one
 * @param parts Number of all parts
 */
static void divide(gfx_coord_t *from, gfx_coord_t *to, gfx_coord_t gap,
    int first, int last, int parts)
{
	gfx_coord_t start = *from;
	gfx_coord_t size = *to - *from + gap;

	*from = start + size * first / parts;
	*to = start + size * last / parts - gap;
}

/** Get place for a window.
 *
 * @param area Part of the display for windows
 * @param gap Space between windows
 * @param where Which part it is
 * @param step How many times it was repeated, halves become two thirds and
 *             one third
 * @param rect Place to store the rectangle
 */
void ds_snap_get_rect(const gfx_rect_t *area, gfx_coord_t gap,
    display_snap_t where, unsigned step, gfx_rect_t *rect)
{
	static const int sizes[] = { 1, 2, 1 };
	static const int parts[] = { 2, 3, 3 };
	int size = sizes[step % 3];
	int all = parts[step % 3];
	gfx_coord_t w = area->p1.x - area->p0.x;
	gfx_coord_t h = area->p1.y - area->p0.y;

	*rect = *area;
	if (where == display_snap_maximize)
		return;
	if (where == display_snap_almost_maximize) {
		rect->p0.x += w / 20;
		rect->p0.y += h / 20;
		rect->p1.x -= w / 20;
		rect->p1.y -= h / 20;
		return;
	}

	rect->p0.x += gap;
	rect->p0.y += gap;
	rect->p1.x -= gap;
	rect->p1.y -= gap;

	switch (where) {
	case display_snap_left:
	case display_snap_top_left:
	case display_snap_bottom_left:
		divide(&rect->p0.x, &rect->p1.x, gap, 0, size, all);
		break;
	case display_snap_right:
	case display_snap_top_right:
	case display_snap_bottom_right:
		divide(&rect->p0.x, &rect->p1.x, gap, all - size, all, all);
		break;
	case display_snap_top:
		divide(&rect->p0.y, &rect->p1.y, gap, 0, size, all);
		break;
	case display_snap_bottom:
		divide(&rect->p0.y, &rect->p1.y, gap, all - size, all, all);
		break;
	case display_snap_first_third:
		divide(&rect->p0.x, &rect->p1.x, gap, 0, 1, 3);
		break;
	case display_snap_center_third:
		divide(&rect->p0.x, &rect->p1.x, gap, 1, 2, 3);
		break;
	case display_snap_last_third:
		divide(&rect->p0.x, &rect->p1.x, gap, 2, 3, 3);
		break;
	case display_snap_first_two_thirds:
		divide(&rect->p0.x, &rect->p1.x, gap, 0, 2, 3);
		break;
	case display_snap_last_two_thirds:
		divide(&rect->p0.x, &rect->p1.x, gap, 1, 3, 3);
		break;
	default:
		break;
	}

	if (where == display_snap_top_left || where == display_snap_top_right)
		divide(&rect->p0.y, &rect->p1.y, gap, 0, 1, 2);
	if (where == display_snap_bottom_left ||
	    where == display_snap_bottom_right)
		divide(&rect->p0.y, &rect->p1.y, gap, 1, 2, 2);
}

/** Get place for a window which depends on where it is now. */
static void get_relative(const gfx_rect_t *area, gfx_coord_t gap,
    display_snap_t where, gfx_rect_t *rect)
{
	gfx_coord_t w = rect->p1.x - rect->p0.x;
	gfx_coord_t h = rect->p1.y - rect->p0.y;
	int change = where == display_snap_larger ? step_size : -step_size;

	if (where == display_snap_center) {
		rect->p0.x = (area->p0.x + area->p1.x - w) / 2;
		rect->p0.y = (area->p0.y + area->p1.y - h) / 2;
		rect->p1.x = rect->p0.x + w;
		rect->p1.y = rect->p0.y + h;
	} else if (where == display_snap_maximize_height) {
		rect->p0.y = area->p0.y + gap;
		rect->p1.y = area->p1.y - gap;
	} else {
		rect->p0.x = max(rect->p0.x - change, area->p0.x);
		rect->p0.y = max(rect->p0.y - change, area->p0.y);
		rect->p1.x = min(rect->p1.x + change, area->p1.x);
		rect->p1.y = min(rect->p1.y + change, area->p1.y);
	}
}

/** Place a window to a part of the display.
 *
 * @param wnd Window
 * @param where Which part, or what else should be done
 * @return EOK on success, ENOENT if it is not possible now or an error code
 */
errno_t ds_snap_window(ds_window_t *wnd, display_snap_t where)
{
	ds_display_t *display = wnd->display;
	const gfx_rect_t *area = &display->max_rect;
	gfx_rect_t rect;

	if (!can_place(wnd) || wnd->state != dsw_idle)
		return ENOENT;

	if (where == display_snap_restore) {
		if (!wnd->snapped)
			return ENOENT;
		wnd->snapped = false;
		rect = wnd->free_rect;
		return ds_window_place(wnd, &rect);
	}

	/* Remember where it was before */
	if (!wnd->snapped) {
		if ((wnd->flags & wndf_maximized) != 0)
			gfx_rect_translate(&wnd->normal_dpos,
			    &wnd->normal_rect, &wnd->free_rect);
		else
			gfx_rect_translate(&wnd->dpos, &wnd->rect,
			    &wnd->free_rect);
		wnd->snap_step = 0;
	} else if (wnd->snap_where == where && display->snap.cycle) {
		wnd->snap_step++;
	} else {
		wnd->snap_step = 0;
	}

	switch (where) {
	case display_snap_larger:
	case display_snap_smaller:
	case display_snap_center:
	case display_snap_maximize_height:
		gfx_rect_translate(&wnd->dpos, &wnd->rect, &rect);
		get_relative(area, display->snap.gap, where, &rect);
		break;
	default:
		ds_snap_get_rect(area, display->snap.gap, where,
		    wnd->snap_step, &rect);
		break;
	}
	wnd->snapped = true;
	wnd->snap_where = where;
	return ds_window_place(wnd, &rect);
}

/** Use a shortcut.
 *
 * @param display Display
 * @param wnd Window with the focus or @c NULL
 * @param event Event of the keyboard
 * @return @c true if programs should not get the event
 */
bool ds_snap_key(ds_display_t *display, ds_window_t *wnd,
    const kbd_event_t *event)
{
	unsigned mods =
	    ((event->mods & KM_CTRL) != 0 ? display_snap_ctrl : 0) |
	    ((event->mods & KM_ALT) != 0 ? display_snap_alt : 0) |
	    ((event->mods & KM_SHIFT) != 0 ? display_snap_shift : 0);

	/* The window did not see that the key was pressed */
	if (event->type == KEY_RELEASE) {
		if (display->snap_pressed == 0 ||
		    display->snap_pressed != event->key)
			return false;
		display->snap_pressed = 0;
		return true;
	}

	if (!display->snap.shortcuts || mods == 0)
		return false;
	for (unsigned i = 0; i < display_snap_limit; i++) {
		const display_snap_key_t *key = &display->snap.keys[i];

		if (key->key == 0 || key->key != event->key ||
		    key->mods != mods)
			continue;
		if (wnd != NULL)
			(void) ds_snap_window(wnd, i);
		display->snap_pressed = event->key;
		return true;
	}
	return false;
}

/** Find where a window dragged by the pointer should go. */
static display_snap_t find_place(const ds_display_t *display,
    const gfx_coord2_t *pos)
{
	const gfx_rect_t *all = &display->rect;
	bool left = pos->x < all->p0.x + edge_size;
	bool right = pos->x >= all->p1.x - edge_size;
	bool top = pos->y < all->p0.y + edge_size;
	bool bottom = pos->y >= all->p1.y - edge_size;
	bool near_left = pos->x < all->p0.x + corner_size;
	bool near_right = pos->x >= all->p1.x - corner_size;
	bool near_top = pos->y < all->p0.y + corner_size;
	bool near_bottom = pos->y >= all->p1.y - corner_size;
	gfx_coord_t third = (all->p1.x - all->p0.x) / 3;

	if ((left && near_top) || (top && near_left))
		return display_snap_top_left;
	if ((right && near_top) || (top && near_right))
		return display_snap_top_right;
	if ((left && near_bottom) || (bottom && near_left))
		return display_snap_bottom_left;
	if ((right && near_bottom) || (bottom && near_right))
		return display_snap_bottom_right;
	if (left)
		return display_snap_left;
	if (right)
		return display_snap_right;
	if (top)
		return display_snap_maximize;
	if (bottom)
		return pos->x < all->p0.x + third ? display_snap_first_third :
		    pos->x < all->p0.x + 2 * third ? display_snap_center_third :
		    display_snap_last_third;
	return no_place;
}

/** Make the picture which shows where the window would go. */
static void make_preview(ds_display_t *display)
{
	gfx_context_t *gc = ds_display_get_gc(display);
	gfx_bitmap_params_t params;
	gfx_bitmap_alloc_t alloc;
	gfx_coord2_t size;

	/* It can only be drawn over windows if there is a buffer */
	if (gc == NULL || (display->flags & df_disp_double_buf) == 0)
		return;

	gfx_rect_dims(&display->snap_rect, &size);
	gfx_bitmap_params_init(&params);
	params.rect = display->snap_rect;
	params.flags = bmpf_alpha;
	if (gfx_bitmap_create(gc, &params, NULL, &display->snap_bitmap) !=
	    EOK) {
		display->snap_bitmap = NULL;
		return;
	}
	if (gfx_bitmap_get_alloc(display->snap_bitmap, &alloc) != EOK) {
		forget_preview(display);
		return;
	}
	for (gfx_coord_t y = 0; y < size.y; y++) {
		uint32_t *line = (uint32_t *) ((uint8_t *) alloc.pixels +
		    y * alloc.pitch);

		for (gfx_coord_t x = 0; x < size.x; x++) {
			bool frame = x < frame_width || y < frame_width ||
			    x >= size.x - frame_width ||
			    y >= size.y - frame_width;

			line[x] = frame ? preview_frame : preview_color;
		}
	}
}

/** Show another place or nothing. */
static void set_place(ds_display_t *display, display_snap_t where)
{
	gfx_rect_t old = display->snap_rect;
	bool shown = display->snap_bitmap != NULL;

	if (display->snap_place == where)
		return;
	display->snap_place = where;
	forget_preview(display);
	if (where != no_place) {
		ds_snap_get_rect(&display->max_rect, display->snap.gap, where,
		    0, &display->snap_rect);
		make_preview(display);
	}
	if (shown)
		(void) ds_display_paint(display, &old);
	if (display->snap_bitmap != NULL)
		(void) ds_display_paint(display, &display->snap_rect);
}

/** The user starts to drag a window. */
void ds_snap_drag_start(ds_window_t *wnd)
{
	wnd->drag_from = wnd->dpos;
}

/** Give a placed window the size which it had before.
 *
 * The same part of its title stays under the pointer.
 */
static void drag_out(ds_window_t *wnd, const gfx_coord2_t *pos)
{
	gfx_coord2_t size;
	gfx_coord2_t old;
	gfx_rect_t rect;

	gfx_rect_dims(&wnd->rect, &size);
	gfx_rect_dims(&wnd->free_rect, &old);
	wnd->snapped = false;
	if (size.x <= 0 || (wnd->flags & wndf_fixed_size) != 0 ||
	    (size.x == old.x && size.y == old.y))
		return;
	rect.p0.x = pos->x - (gfx_coord_t) ((int64_t) (pos->x - wnd->dpos.x) *
	    old.x / size.x) - wnd->dpos.x;
	rect.p0.y = 0;
	rect.p1.x = rect.p0.x + old.x;
	rect.p1.y = rect.p0.y + old.y;
	(void) ds_client_post_resize_event(wnd->client, wnd, &rect);
}

/** The user drags a window.
 *
 * @param wnd Window
 * @param pos Position of the pointer
 */
void ds_snap_drag(ds_window_t *wnd, const gfx_coord2_t *pos)
{
	ds_display_t *display = wnd->display;

	if (!display->snap.drag || !can_place(wnd))
		return;
	if (wnd->snapped && (abs(wnd->dpos.x - wnd->drag_from.x) > drag_min ||
	    abs(wnd->dpos.y - wnd->drag_from.y) > drag_min))
		drag_out(wnd, pos);
	set_place(display, find_place(display, pos));
}

/** The user drops a window.
 *
 * @param wnd Window which is not moving any more
 * @return @c true if it was placed
 */
bool ds_snap_drop(ds_window_t *wnd)
{
	ds_display_t *display = wnd->display;
	display_snap_t where = display->snap_place;
	gfx_coord2_t size;

	set_place(display, no_place);
	if (where == no_place)
		return false;
	wnd->snapped = false;
	(void) ds_snap_window(wnd, where);
	/* It goes back where it was before it was dragged */
	gfx_rect_dims(&wnd->free_rect, &size);
	wnd->free_rect.p0 = wnd->drag_from;
	gfx_coord2_add(&wnd->drag_from, &size, &wnd->free_rect.p1);
	return true;
}

/** The window does not exist any more. */
void ds_snap_cancel(ds_window_t *wnd)
{
	if (wnd->state == dsw_moving)
		set_place(wnd->display, no_place);
}

/** Paint the place where a window would go.
 *
 * @param display Display
 * @param rect Clipping rectangle or @c NULL
 */
errno_t ds_snap_paint(ds_display_t *display, gfx_rect_t *rect)
{
	gfx_rect_t common;

	if (display->snap_bitmap == NULL)
		return EOK;
	if (rect != NULL)
		gfx_rect_clip(rect, &display->snap_rect, &common);
	else
		common = display->snap_rect;
	if (gfx_rect_is_empty(&common))
		return EOK;
	return gfx_bitmap_render(display->snap_bitmap, &common, NULL);
}

/** @}
 */
