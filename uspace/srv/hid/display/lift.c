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
 * @file Live pieces of windows
 *
 * While the user holds the key with a logo, everything gets darker except of
 * parts of windows, which can be taken out of them. A piece is a live copy: it
 * is painted from the bitmap of its window, so it works with every program and
 * programs do not know about it. Which parts there are is told by a client of
 * window management, which asks programs. Any other rectangle can be cut out.
 *
 * A piece lies above windows. It can be moved, clicked and removed.
 */

#include <errno.h>
#include <gfx/bitmap.h>
#include <gfx/color.h>
#include <gfx/coord.h>
#include <gfx/render.h>
#include <io/keycode.h>
#include <io/pixelmap.h>
#include <macros.h>
#include <stdlib.h>
#include "client.h"
#include "display.h"
#include "lift.h"
#include "window.h"
#include "wmclient.h"

/** How long the key has to be held, in microseconds */
static const usec_t hold_time = 300000;
/** Width of the frame of a piece */
static const gfx_coord_t border = 2;
/** Shorter moves are clicks */
static const gfx_coord_t click_dist = 5;
/** The smallest rectangle which can be cut */
static const gfx_coord_t cut_min = 12;
/** Size of the button which removes a piece */
static const gfx_coord_t cross_size = 20;

/* Colors with premultiplied alpha */
static const uint32_t shade_color = 0x90000000;
static const uint32_t part_line = 0xb0a87f3e;
static const uint32_t hover_line = 0xfff5c265;
static const uint32_t hover_fill = 0x24221b0e;
static const uint32_t cross_color = 0xe0303a48;
static const uint32_t cross_line = 0xffffffff;

/** Color of the frame of a piece, components from 0 to 0xffff */
typedef struct {
	uint16_t r, g, b;
} frame_color_t;

static const frame_color_t frame_usual = { 0x6000, 0x6c00, 0x7c00 };
static const frame_color_t frame_drag = { 0xf500, 0xc200, 0x6500 };
static const frame_color_t frame_alert = { 0xff00, 0x5000, 0x3c00 };

static void repaint(ds_display_t *display, gfx_rect_t *rect)
{
	gfx_rect_t common;

	gfx_rect_clip(rect, &display->rect, &common);
	if (!gfx_rect_is_empty(&common))
		(void) ds_display_paint(display, &common);
}

static void post_event(ds_display_t *display, wndmgt_ev_type_t type,
    sysarg_t id)
{
	ds_wmclient_t *client = ds_display_first_wmclient(display);

	while (client != NULL) {
		(void) ds_wmclient_post_event(client, type, id);
		client = ds_display_next_wmclient(client);
	}
}

/** Get rectangle of a part on the display. */
static void part_rect(ds_part_t *part, gfx_rect_t *rect)
{
	gfx_rect_translate(&part->wnd->dpos, &part->rect, rect);
}

/** Get rectangle of a piece on the display with its frame. */
static void piece_rect(ds_piece_t *piece, gfx_rect_t *rect)
{
	gfx_coord2_t size;

	gfx_rect_dims(&piece->rect, &size);
	rect->p0 = piece->pos;
	rect->p1.x = piece->pos.x + size.x + 2 * border;
	rect->p1.y = piece->pos.y + size.y + 2 * border;
}

/** Get rectangle of the button which removes a piece. */
static void cross_rect(ds_piece_t *piece, gfx_rect_t *rect)
{
	gfx_rect_t all;

	piece_rect(piece, &all);
	rect->p0.x = all.p1.x - cross_size / 2 - border;
	rect->p0.y = all.p0.y - cross_size / 2 + border;
	rect->p1.x = rect->p0.x + cross_size;
	rect->p1.y = rect->p0.y + cross_size;
}

/** Repaint a piece with its button. */
static void repaint_piece(ds_display_t *display, ds_piece_t *piece)
{
	gfx_rect_t rect;
	gfx_rect_t cross;
	gfx_rect_t env;

	piece_rect(piece, &rect);
	cross_rect(piece, &cross);
	gfx_rect_envelope(&rect, &cross, &env);
	repaint(display, &env);
}

/*
 * Parts which can be taken
 */

/** Fill a rectangle of the display in the shade. */
static void shade_fill(ds_display_t *display, gfx_rect_t *rect,
    uint32_t color)
{
	gfx_bitmap_alloc_t alloc;
	gfx_rect_t common;

	gfx_rect_clip(rect, &display->rect, &common);
	if (gfx_rect_is_empty(&common) || display->lift.shade == NULL ||
	    gfx_bitmap_get_alloc(display->lift.shade, &alloc) != EOK)
		return;
	for (gfx_coord_t y = common.p0.y; y < common.p1.y; y++) {
		uint32_t *line = (uint32_t *) ((uint8_t *) alloc.pixels +
		    (y - display->rect.p0.y) * alloc.pitch);

		for (gfx_coord_t x = common.p0.x; x < common.p1.x; x++)
			line[x - display->rect.p0.x] = color;
	}
}

/** Draw a part to the shade. */
static void shade_part(ds_display_t *display, ds_part_t *part)
{
	bool hover = part == display->lift.hover;
	gfx_rect_t rect;
	gfx_rect_t inside;

	part_rect(part, &rect);
	inside = rect;
	inside.p0.x += hover ? 2 : 1;
	inside.p0.y += hover ? 2 : 1;
	inside.p1.x -= hover ? 2 : 1;
	inside.p1.y -= hover ? 2 : 1;
	shade_fill(display, &rect, hover ? hover_line : part_line);
	if (inside.p0.x < inside.p1.x && inside.p0.y < inside.p1.y)
		shade_fill(display, &inside, hover ? hover_fill : 0);
}

/** Is the part not covered by another window? */
static bool part_visible(ds_display_t *display, ds_part_t *part)
{
	gfx_rect_t r;
	gfx_coord2_t points[5];

	part_rect(part, &r);
	points[0].x = (r.p0.x + r.p1.x) / 2;
	points[0].y = (r.p0.y + r.p1.y) / 2;
	points[1].x = points[3].x = r.p0.x + 1;
	points[2].x = points[4].x = r.p1.x - 2;
	points[1].y = points[2].y = r.p0.y + 1;
	points[3].y = points[4].y = r.p1.y - 2;
	for (size_t i = 0; i < ARRAY_SIZE(points); i++) {
		if (ds_display_window_by_pos(display, &points[i]) != part->wnd)
			return false;
	}
	return true;
}

static gfx_coord_t area_of(gfx_rect_t *rect)
{
	return (rect->p1.x - rect->p0.x) * (rect->p1.y - rect->p0.y);
}

/** Find the smallest part at a position. */
static ds_part_t *find_part(ds_display_t *display, gfx_coord2_t *pos)
{
	ds_part_t *best = NULL;

	list_foreach(display->lift.parts, lparts, ds_part_t, part) {
		gfx_rect_t rect;

		part_rect(part, &rect);
		if (gfx_pix_inside_rect(pos, &rect) &&
		    (best == NULL || area_of(&part->rect) <
		    area_of(&best->rect)))
			best = part;
	}
	return best;
}

static void set_hover(ds_display_t *display, ds_part_t *part)
{
	ds_part_t *old = display->lift.hover;
	gfx_rect_t rect;

	if (old == part)
		return;
	display->lift.hover = part;
	/* Smaller parts can lie in larger ones */
	list_foreach(display->lift.parts, lparts, ds_part_t, p) {
		if (p != part)
			shade_part(display, p);
	}
	if (part != NULL)
		shade_part(display, part);
	if (old != NULL) {
		part_rect(old, &rect);
		repaint(display, &rect);
	}
	if (part != NULL) {
		part_rect(part, &rect);
		repaint(display, &rect);
	}
}

static void forget_parts(ds_lift_t *lift, const ds_window_t *wnd)
{
	list_foreach_safe(lift->parts, cur, next) {
		ds_part_t *part = list_get_instance(cur, ds_part_t, lparts);

		if (wnd != NULL && part->wnd != wnd)
			continue;
		if (lift->hover == part)
			lift->hover = NULL;
		list_remove(&part->lparts);
		free(part);
	}
}

/** Start to show what can be taken. */
static void start(ds_display_t *display)
{
	ds_lift_t *lift = &display->lift;
	gfx_context_t *gc = ds_display_get_gc(display);
	gfx_bitmap_params_t params;

	/* It has to be painted without flicker */
	if (lift->active || gc == NULL ||
	    (display->flags & df_disp_double_buf) == 0)
		return;
	gfx_bitmap_params_init(&params);
	params.rect = display->rect;
	params.flags = bmpf_alpha;
	if (gfx_bitmap_create(gc, &params, NULL, &lift->shade) != EOK) {
		lift->shade = NULL;
		return;
	}
	lift->active = true;
	shade_fill(display, &display->rect, shade_color);
	repaint(display, &display->rect);
	post_event(display, wmev_lift, 0);
}

static void stop(ds_display_t *display)
{
	ds_lift_t *lift = &display->lift;

	if (!lift->active)
		return;
	lift->active = false;
	lift->stay = false;
	lift->cutting = false;
	forget_parts(lift, NULL);
	gfx_bitmap_destroy(lift->shade);
	lift->shade = NULL;
	repaint(display, &display->rect);
}

static void hold_timer(void *arg)
{
	ds_display_t *display = arg;

	ds_display_lock(display);
	if (display->lift.pressed)
		start(display);
	ds_display_unlock(display);
}

/** Handle a key.
 *
 * @param display Display
 * @param event Event of the keyboard
 * @return @c true if nobody else should get it
 */
bool ds_lift_key(ds_display_t *display, const kbd_event_t *event)
{
	ds_lift_t *lift = &display->lift;
	bool logo = event->key == KC_LGUI || event->key == KC_RGUI;
	bool press = event->type == KEY_PRESS;

	if (logo) {
		(void) fibril_timer_clear(lift->timer);
		lift->pressed = press && (event->mods & (KM_ALT |
		    KM_SHIFT)) == 0;
		if (lift->pressed && !lift->active) {
			fibril_timer_set(lift->timer, hold_time, hold_timer,
			    display);
		}
		/* The dragged piece stays with the pointer */
		if (!press && !lift->stay)
			stop(display);
		return false;
	}

	if (press && event->key == KC_SPACE && (event->mods & KM_ALT) != 0 &&
	    (event->mods & KM_CTRL) != 0) {
		if (lift->active) {
			stop(display);
		} else {
			start(display);
			lift->stay = lift->active;
		}
		return true;
	}
	if (lift->active && press && event->key == KC_ESCAPE) {
		stop(display);
		return true;
	}
	/* It is a shortcut */
	if (lift->pressed && press) {
		lift->pressed = false;
		(void) fibril_timer_clear(lift->timer);
		stop(display);
	}
	return false;
}

/** Tell which parts of a window can be taken.
 *
 * @param display Display
 * @param wnd_id Window
 * @param rects Rectangles in the window
 * @param count Number of them
 * @return EOK on success or an error code
 */
errno_t ds_lift_set_parts(ds_display_t *display, sysarg_t wnd_id,
    const gfx_rect_t *rects, size_t count)
{
	ds_lift_t *lift = &display->lift;
	ds_window_t *wnd = ds_display_find_window(display, wnd_id);
	gfx_rect_t rect;
	gfx_rect_t all;

	if (wnd == NULL)
		return ENOENT;
	/* The answer came too late */
	if (!lift->active)
		return EOK;
	forget_parts(lift, wnd);
	for (size_t i = 0; i < count; i++) {
		ds_part_t *part = calloc(1, sizeof(ds_part_t));

		if (part == NULL)
			return ENOMEM;
		part->wnd = wnd;
		rect = rects[i];
		gfx_rect_clip(&rect, &wnd->rect, &part->rect);
		if (part->rect.p1.x - part->rect.p0.x < cut_min ||
		    part->rect.p1.y - part->rect.p0.y < cut_min ||
		    !part_visible(display, part)) {
			free(part);
			continue;
		}
		list_append(&part->lparts, &lift->parts);
		shade_part(display, part);
	}
	gfx_rect_translate(&wnd->dpos, &wnd->rect, &all);
	repaint(display, &all);
	return EOK;
}

/*
 * Pieces
 */

static ds_piece_t *find_piece(ds_display_t *display, sysarg_t id)
{
	list_foreach(display->lift.pieces, lpieces, ds_piece_t, piece) {
		if (piece->id == id)
			return piece;
	}
	return NULL;
}

/** Find a piece at a position, its button is a part of it. */
static ds_piece_t *piece_at(ds_display_t *display, gfx_coord2_t *pos)
{
	ds_piece_t *found = NULL;

	list_foreach(display->lift.pieces, lpieces, ds_piece_t, piece) {
		gfx_rect_t rect;

		piece_rect(piece, &rect);
		if (gfx_pix_inside_rect(pos, &rect))
			found = piece;
		cross_rect(piece, &rect);
		if (piece == display->lift.over &&
		    gfx_pix_inside_rect(pos, &rect))
			found = piece;
	}
	return found;
}

static void piece_destroy(ds_display_t *display, ds_piece_t *piece)
{
	ds_lift_t *lift = &display->lift;

	list_remove(&piece->lpieces);
	if (lift->drag == piece)
		lift->drag = NULL;
	if (lift->over == piece)
		lift->over = NULL;
	repaint_piece(display, piece);
	if (piece->last != NULL)
		gfx_bitmap_destroy(piece->last);
	free(piece);
}

/** Take a piece out of a window.
 *
 * @param display Display
 * @param wnd Window
 * @param rect Rectangle in the window
 * @return New piece, which lies exactly above the window, or @c NULL
 */
static ds_piece_t *piece_create(ds_display_t *display, ds_window_t *wnd,
    gfx_rect_t *rect)
{
	ds_piece_t *piece = calloc(1, sizeof(ds_piece_t));

	if (piece == NULL)
		return NULL;
	piece->id = ++display->lift.last_id;
	piece->wnd = wnd;
	piece->task_id = wnd->client->task_id;
	piece->rect = *rect;
	piece->pos.x = wnd->dpos.x + rect->p0.x - border;
	piece->pos.y = wnd->dpos.y + rect->p0.y - border;
	list_append(&piece->lpieces, &display->lift.pieces);
	return piece;
}

static void grab(ds_lift_t *lift, ds_piece_t *piece, gfx_coord2_t *pos)
{
	/* The top one */
	list_remove(&piece->lpieces);
	list_append(&piece->lpieces, &lift->pieces);
	lift->drag = piece;
	lift->moved = false;
	lift->fresh = false;
	lift->from = *pos;
	gfx_coord2_subtract(pos, &piece->pos, &lift->grab);
}

static void set_over(ds_display_t *display, ds_piece_t *piece)
{
	ds_piece_t *old = display->lift.over;

	if (old == piece)
		return;
	display->lift.over = piece;
	if (old != NULL)
		repaint_piece(display, old);
	if (piece != NULL)
		repaint_piece(display, piece);
}

/** Do events of the pointer belong to pieces?
 *
 * @param display Display
 * @param pos Position of the pointer
 */
bool ds_lift_has_pointer(ds_display_t *display, gfx_coord2_t *pos)
{
	ds_lift_t *lift = &display->lift;
	ds_window_t *wnd;

	if (lift->active || lift->drag != NULL)
		return true;
	if (list_empty(&lift->pieces) || piece_at(display, pos) == NULL)
		return false;
	/* Menus and the panel are above pieces */
	wnd = ds_display_window_by_pos(display, pos);
	return wnd == NULL || (wnd->flags & (wndf_popup | wndf_topmost)) == 0;
}

/** The pointer is not above a piece any more. */
void ds_lift_leave(ds_display_t *display)
{
	set_over(display, NULL);
}

/** Remember the chosen rectangle and show it. */
static void set_cut(ds_display_t *display, gfx_coord2_t *pos)
{
	ds_lift_t *lift = &display->lift;
	gfx_rect_t old = lift->cut;
	gfx_rect_t env;

	lift->cut.p0.x = min(lift->cut_from.x, pos->x);
	lift->cut.p0.y = min(lift->cut_from.y, pos->y);
	lift->cut.p1.x = max(lift->cut_from.x, pos->x);
	lift->cut.p1.y = max(lift->cut_from.y, pos->y);
	shade_fill(display, &old, shade_color);
	list_foreach(lift->parts, lparts, ds_part_t, part)
		shade_part(display, part);
	shade_fill(display, &lift->cut, hover_line);
	env = lift->cut;
	env.p0.x += 2;
	env.p0.y += 2;
	env.p1.x -= 2;
	env.p1.y -= 2;
	if (env.p0.x < env.p1.x && env.p0.y < env.p1.y)
		shade_fill(display, &env, 0);
	gfx_rect_envelope(&old, &lift->cut, &env);
	repaint(display, &env);
}

/** Make a piece of the chosen rectangle. */
static void finish_cut(ds_display_t *display)
{
	ds_lift_t *lift = &display->lift;
	ds_window_t *wnd = ds_display_window_by_pos(display, &lift->cut_from);
	ds_piece_t *piece;
	gfx_rect_t rect;
	gfx_rect_t common;

	lift->cutting = false;
	if (wnd != NULL) {
		gfx_rect_rtranslate(&wnd->dpos, &lift->cut, &rect);
		gfx_rect_clip(&rect, &wnd->rect, &common);
		if (common.p1.x - common.p0.x >= cut_min &&
		    common.p1.y - common.p0.y >= cut_min) {
			piece = piece_create(display, wnd, &common);
			if (piece != NULL) {
				/* It has to be visible that it is outside */
				piece->pos.x += 14;
				piece->pos.y += 14;
				post_event(display, wmev_piece, piece->id);
			}
		}
	}
	stop(display);
}

static void press(ds_display_t *display, gfx_coord2_t *pos)
{
	ds_lift_t *lift = &display->lift;
	ds_piece_t *piece = piece_at(display, pos);
	ds_part_t *part;
	gfx_rect_t rect;

	if (piece != NULL) {
		cross_rect(piece, &rect);
		if (piece == lift->over &&
		    gfx_pix_inside_rect(pos, &rect)) {
			piece_destroy(display, piece);
			return;
		}
		grab(lift, piece, pos);
		repaint_piece(display, piece);
		return;
	}
	if (!lift->active)
		return;
	part = find_part(display, pos);
	if (part != NULL) {
		piece = piece_create(display, part->wnd, &part->rect);
		if (piece != NULL) {
			grab(lift, piece, pos);
			lift->fresh = true;
			repaint_piece(display, piece);
		}
		return;
	}
	lift->cutting = true;
	lift->cut_from = *pos;
	lift->cut.p0 = *pos;
	lift->cut.p1 = *pos;
}

static void move(ds_display_t *display, gfx_coord2_t *pos)
{
	ds_lift_t *lift = &display->lift;
	ds_piece_t *piece = lift->drag;
	gfx_rect_t old;
	gfx_rect_t new;
	gfx_rect_t env;

	if (lift->cutting) {
		set_cut(display, pos);
		return;
	}
	if (piece == NULL) {
		set_over(display, piece_at(display, pos));
		if (lift->active)
			set_hover(display, find_part(display, pos));
		return;
	}
	if (abs(pos->x - lift->from.x) > click_dist ||
	    abs(pos->y - lift->from.y) > click_dist)
		lift->moved = true;
	if (!lift->moved)
		return;
	piece_rect(piece, &old);
	gfx_coord2_subtract(pos, &lift->grab, &piece->pos);
	piece_rect(piece, &new);
	/* The button of the piece does not move with it */
	old.p0.y -= cross_size / 2;
	old.p1.x += cross_size / 2;
	gfx_rect_envelope(&old, &new, &env);
	repaint(display, &env);
}

static void release(ds_display_t *display)
{
	ds_lift_t *lift = &display->lift;
	ds_piece_t *piece = lift->drag;
	bool moved = lift->moved;
	bool fresh = lift->fresh;

	if (lift->cutting) {
		finish_cut(display);
		return;
	}
	if (piece == NULL)
		return;
	lift->drag = NULL;
	if (fresh && !moved) {
		/* It was only clicked, put it next to the original */
		repaint_piece(display, piece);
		piece->pos.x += 14;
		piece->pos.y += 14;
	}
	repaint_piece(display, piece);
	if (fresh || !moved)
		post_event(display, wmev_piece, piece->id);
	if (fresh)
		stop(display);
}

/** Handle an event of the pointer, see ds_lift_has_pointer(). */
void ds_lift_pos_event(ds_display_t *display, const pos_event_t *event)
{
	gfx_coord2_t pos = { .x = event->hpos, .y = event->vpos };

	/*
	 * Some computers send the other button if the key with a logo is
	 * pressed
	 */
	if (event->type == POS_UPDATE)
		move(display, &pos);
	else if (event->btn_num != 1 && event->btn_num != 2)
		return;
	else if (event->type == POS_PRESS)
		press(display, &pos);
	else if (event->type == POS_RELEASE)
		release(display);
}

/** Something was painted to a window.
 *
 * @param wnd Window, it can be minimized
 * @param rect What has changed
 */
void ds_lift_window_changed(ds_window_t *wnd, gfx_rect_t *rect)
{
	list_foreach(wnd->display->lift.pieces, lpieces, ds_piece_t, piece) {
		gfx_coord2_t offs;
		gfx_rect_t common;
		gfx_rect_t shown;

		if (piece->wnd != wnd)
			continue;
		gfx_rect_clip(rect, &piece->rect, &common);
		if (gfx_rect_is_empty(&common))
			continue;
		offs.x = piece->pos.x + border - piece->rect.p0.x;
		offs.y = piece->pos.y + border - piece->rect.p0.y;
		gfx_rect_translate(&offs, &common, &shown);
		repaint(wnd->display, &shown);
	}
}

/** Keep the last picture of a piece, without colors. */
static void keep_picture(ds_piece_t *piece)
{
	gfx_context_t *gc = ds_display_get_gc(piece->wnd->display);
	gfx_rect_t *wrect = &piece->wnd->rect;
	gfx_bitmap_params_t params;
	gfx_bitmap_alloc_t alloc;

	gfx_bitmap_params_init(&params);
	params.rect = piece->rect;
	if (gc == NULL || piece->wnd->bitmap == NULL ||
	    gfx_bitmap_create(gc, &params, NULL, &piece->last) != EOK) {
		piece->last = NULL;
		return;
	}
	if (gfx_bitmap_get_alloc(piece->last, &alloc) != EOK)
		return;
	for (gfx_coord_t y = piece->rect.p0.y; y < piece->rect.p1.y; y++) {
		uint32_t *line = (uint32_t *) ((uint8_t *) alloc.pixels +
		    (y - piece->rect.p0.y) * alloc.pitch);

		for (gfx_coord_t x = piece->rect.p0.x; x < piece->rect.p1.x;
		    x++) {
			pixel_t p = pixelmap_get_pixel(&piece->wnd->pixelmap,
			    x - wrect->p0.x, y - wrect->p0.y);
			unsigned v = (RED(p) * 77 + GREEN(p) * 151 +
			    BLUE(p) * 28) >> 9;

			line[x - piece->rect.p0.x] = PIXEL(255, v + 24, v + 26,
			    v + 30);
		}
	}
}

/** A window is going to be destroyed. */
void ds_lift_window_gone(ds_window_t *wnd)
{
	forget_parts(&wnd->display->lift, wnd);
	list_foreach(wnd->display->lift.pieces, lpieces, ds_piece_t, piece) {
		if (piece->wnd != wnd)
			continue;
		keep_picture(piece);
		piece->wnd = NULL;
		repaint_piece(wnd->display, piece);
	}
}

/** Get information about a piece. */
errno_t ds_lift_get_piece(ds_display_t *display, sysarg_t id,
    wndmgt_piece_t *info)
{
	ds_piece_t *piece = find_piece(display, id);

	if (piece == NULL)
		return ENOENT;
	info->wnd_id = piece->wnd != NULL ? piece->wnd->id : 0;
	info->task_id = piece->task_id;
	info->rect = piece->rect;
	piece_rect(piece, &info->place);
	return EOK;
}

/** Do something with a piece. */
errno_t ds_lift_piece_action(ds_display_t *display, sysarg_t id,
    wndmgt_piece_action_t action)
{
	ds_piece_t *piece = find_piece(display, id);

	if (piece == NULL)
		return ENOENT;
	if (action == wndmgt_piece_remove) {
		piece_destroy(display, piece);
		return EOK;
	}
	if (piece->alert != (action == wndmgt_piece_alert)) {
		piece->alert = !piece->alert;
		repaint_piece(display, piece);
	}
	return EOK;
}

/*
 * Painting
 */

static errno_t fill(gfx_context_t *gc, gfx_rect_t *clip,
    gfx_rect_t *rect, const frame_color_t *c)
{
	gfx_color_t *color;
	gfx_rect_t common = *rect;
	errno_t rc;

	if (clip != NULL)
		gfx_rect_clip(rect, clip, &common);
	if (gfx_rect_is_empty(&common))
		return EOK;
	rc = gfx_color_new_rgb_i16(c->r, c->g, c->b, &color);
	if (rc != EOK)
		return rc;
	rc = gfx_set_color(gc, color);
	if (rc == EOK)
		rc = gfx_fill_rect(gc, &common);
	gfx_color_delete(color);
	return rc;
}

/** Make the picture of the button which removes a piece. */
static void make_cross(ds_display_t *display)
{
	ds_lift_t *lift = &display->lift;
	gfx_bitmap_params_t params;
	gfx_bitmap_alloc_t alloc;
	const int r = cross_size / 2;

	gfx_bitmap_params_init(&params);
	params.rect.p1.x = cross_size;
	params.rect.p1.y = cross_size;
	params.flags = bmpf_alpha;
	if (gfx_bitmap_create(ds_display_get_gc(display), &params, NULL,
	    &lift->cross) != EOK) {
		lift->cross = NULL;
		return;
	}
	if (gfx_bitmap_get_alloc(lift->cross, &alloc) != EOK)
		return;
	for (int y = 0; y < cross_size; y++) {
		uint32_t *line = (uint32_t *) ((uint8_t *) alloc.pixels + y *
		    alloc.pitch);

		for (int x = 0; x < cross_size; x++) {
			/* Center of the pixel, in halves of a pixel */
			int dx = 2 * (x - r) + 1;
			int dy = 2 * (y - r) + 1;
			bool on = abs(dx) <= 7 && abs(abs(dx) - abs(dy)) <= 1;

			line[x] = dx * dx + dy * dy > 4 * r * r ? 0 :
			    on ? cross_line : cross_color;
		}
	}
}

static errno_t paint_piece(ds_display_t *display, gfx_context_t *gc,
    ds_piece_t *piece, gfx_rect_t *clip)
{
	ds_lift_t *lift = &display->lift;
	gfx_bitmap_t *bitmap = piece->last;
	gfx_coord2_t offs;
	gfx_rect_t rect;
	gfx_rect_t common;
	gfx_rect_t src;
	errno_t rc;

	piece_rect(piece, &rect);
	rc = fill(gc, clip, &rect, piece->alert ? &frame_alert :
	    piece == lift->drag ? &frame_drag : &frame_usual);
	if (rc != EOK)
		return rc;

	offs.x = rect.p0.x + border - piece->rect.p0.x;
	offs.y = rect.p0.y + border - piece->rect.p0.y;
	src = piece->rect;
	if (piece->wnd != NULL) {
		bitmap = piece->wnd->old_bitmap != NULL ?
		    piece->wnd->old_bitmap : piece->wnd->bitmap;
		/* The window can be smaller now */
		gfx_rect_clip(&piece->rect, piece->wnd->old_bitmap != NULL ?
		    &piece->wnd->old_rect : &piece->wnd->rect, &src);
	}
	if (clip != NULL) {
		gfx_rect_rtranslate(&offs, clip, &common);
		gfx_rect_clip(&common, &src, &rect);
		src = rect;
	}
	if (bitmap != NULL && !gfx_rect_is_empty(&src)) {
		rc = gfx_bitmap_render(bitmap, &src, &offs);
		if (rc != EOK)
			return rc;
	}

	if (piece != lift->over || piece == lift->drag)
		return EOK;
	if (lift->cross == NULL)
		make_cross(display);
	if (lift->cross == NULL)
		return EOK;
	cross_rect(piece, &rect);
	if (clip != NULL)
		gfx_rect_clip(&rect, clip, &common);
	else
		common = rect;
	if (gfx_rect_is_empty(&common))
		return EOK;
	gfx_rect_rtranslate(&rect.p0, &common, &src);
	return gfx_bitmap_render(lift->cross, &src, &rect.p0);
}

/** Paint pieces, they are above usual windows.
 *
 * @param display Display
 * @param clip Clipping rectangle or @c NULL
 */
errno_t ds_lift_paint_pieces(ds_display_t *display, gfx_rect_t *clip)
{
	gfx_context_t *gc = ds_display_get_gc(display);
	errno_t rc;

	if (gc == NULL)
		return EOK;
	list_foreach(display->lift.pieces, lpieces, ds_piece_t, piece) {
		if (piece == display->lift.drag)
			continue;
		rc = paint_piece(display, gc, piece, clip);
		if (rc != EOK)
			return rc;
	}
	return EOK;
}

/** Make everything darker except of parts which can be taken.
 *
 * The piece which is being moved is above it.
 *
 * @param display Display
 * @param clip Clipping rectangle or @c NULL
 */
errno_t ds_lift_paint_shade(ds_display_t *display, gfx_rect_t *clip)
{
	gfx_context_t *gc = ds_display_get_gc(display);
	gfx_rect_t common = display->rect;
	errno_t rc;

	if (display->lift.shade != NULL) {
		if (clip != NULL)
			gfx_rect_clip(clip, &display->rect, &common);
		if (!gfx_rect_is_empty(&common)) {
			rc = gfx_bitmap_render(display->lift.shade, &common,
			    NULL);
			if (rc != EOK)
				return rc;
		}
	}
	if (gc != NULL && display->lift.drag != NULL)
		return paint_piece(display, gc, display->lift.drag, clip);
	return EOK;
}

errno_t ds_lift_init(ds_display_t *display)
{
	list_initialize(&display->lift.parts);
	list_initialize(&display->lift.pieces);
	display->lift.timer = fibril_timer_create(NULL);
	return display->lift.timer != NULL ? EOK : ENOMEM;
}

void ds_lift_fini(ds_display_t *display)
{
	ds_lift_t *lift = &display->lift;

	if (lift->timer != NULL) {
		(void) fibril_timer_clear(lift->timer);
		fibril_timer_destroy(lift->timer);
	}
	forget_parts(lift, NULL);
	list_foreach_safe(lift->pieces, cur, next) {
		ds_piece_t *piece = list_get_instance(cur, ds_piece_t, lpieces);

		list_remove(&piece->lpieces);
		if (piece->last != NULL)
			gfx_bitmap_destroy(piece->last);
		free(piece);
	}
	if (lift->shade != NULL)
		gfx_bitmap_destroy(lift->shade);
	if (lift->cross != NULL)
		gfx_bitmap_destroy(lift->cross);
}

/** @}
 */
