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

/** @addtogroup libprint
 * @{
 */
/**
 * @file Preview of a page
 *
 * The page is drawn from the same document that is printed.
 */

#include <doc/doc.h>
#include <errno.h>
#include <gfx/bitmap.h>
#include <gfx/context.h>
#include <gfx/render.h>
#include <io/pos_event.h>
#include <stdint.h>
#include <stdlib.h>
#include <toaru/theme.h>
#include <ui/control.h>
#include <ui/window.h>
#include <vgfx/bitmap.h>
#include <vgfx/context.h>
#include <vgfx/fix.h>
#include <vgfx/path.h>
#include "../private/preview.h"

enum {
	/** Space around the page */
	border = 12,
	/** Pixels per inch at 100 % */
	screen_dpi = 96
};

/** Steps of zoom in percent, zero is the whole page */
static const int zooms[] = { 0, 50, 75, 100, 150, 200, 300, 400 };

struct preview {
	ui_control_t *control;
	ui_window_t *window;
	gfx_rect_t rect;
	/** Bitmap of the whole area */
	gfx_bitmap_t *bitmap;
	/** It does not have the current contents */
	bool dirty;
	const doc_t *doc;
	size_t page;
	bool mono;
	/** Index to @c zooms */
	size_t zoom;
	/** Position of the page in pixels if it is larger than the area */
	int x;
	int y;
	/** Size of the page in pixels */
	int width;
	int height;
	bool held;
	gfx_coord2_t held_pos;
};

static void preview_ctl_destroy(void *arg)
{
	preview_destroy((preview_t *) arg);
}

static errno_t preview_ctl_paint(void *arg)
{
	return preview_paint((preview_t *) arg);
}

static ui_evclaim_t preview_ctl_pos_event(void *, pos_event_t *);

static ui_control_ops_t preview_ops = {
	.destroy = preview_ctl_destroy,
	.paint = preview_ctl_paint,
	.pos_event = preview_ctl_pos_event
};

errno_t preview_create(ui_window_t *window, preview_t **rpreview)
{
	preview_t *preview = calloc(1, sizeof(preview_t));
	errno_t rc;

	if (preview == NULL)
		return ENOMEM;
	rc = ui_control_new(&preview_ops, preview, &preview->control);
	if (rc != EOK) {
		free(preview);
		return rc;
	}
	preview->window = window;
	preview->dirty = true;
	*rpreview = preview;
	return EOK;
}

void preview_destroy(preview_t *preview)
{
	if (preview == NULL)
		return;
	if (preview->bitmap != NULL)
		gfx_bitmap_destroy(preview->bitmap);
	ui_control_delete(preview->control);
	free(preview);
}

ui_control_t *preview_ctl(preview_t *preview)
{
	return preview->control;
}

void preview_set_rect(preview_t *preview, gfx_rect_t *rect)
{
	if (preview->bitmap != NULL)
		gfx_bitmap_destroy(preview->bitmap);
	preview->bitmap = NULL;
	preview->rect = *rect;
	preview->dirty = true;
}

/** Choose what is shown.
 *
 * @param preview Preview
 * @param doc Document, it must exist until it is replaced, or @c NULL
 * @param page Index of the page
 * @param keep Keep position in the page
 */
void preview_set_page(preview_t *preview, const doc_t *doc, size_t page,
    bool keep)
{
	preview->doc = doc;
	preview->page = page;
	if (!keep) {
		preview->x = 0;
		preview->y = 0;
	}
	preview->dirty = true;
}

/** Show colors as shades of gray. */
void preview_set_mono(preview_t *preview, bool mono)
{
	preview->dirty |= preview->mono != mono;
	preview->mono = mono;
}

/** Change zoom.
 *
 * @param dir Positive to enlarge, negative to reduce, zero to show the whole
 *            page
 */
void preview_zoom(preview_t *preview, int dir)
{
	size_t last = sizeof(zooms) / sizeof(zooms[0]) - 1;

	if (dir == 0)
		preview->zoom = 0;
	else if (dir < 0 && preview->zoom > 0)
		--preview->zoom;
	else if (dir > 0 && preview->zoom < last)
		++preview->zoom;
	preview->dirty = true;
}

/** Get zoom in percent, zero if the whole page is shown. */
int preview_get_zoom(preview_t *preview)
{
	return zooms[preview->zoom];
}

static void fill(uint32_t *pixels, int pitch, int x0, int y0, int x1, int y1,
    uint32_t color)
{
	for (int y = y0; y < y1; y++) {
		for (int x = x0; x < x1; x++)
			pixels[y * pitch + x] = color;
	}
}

static int limit(int v, int min, int max)
{
	return v < min ? min : v > max ? max : v;
}

/** Draw page to the bitmap. */
static errno_t render(preview_t *preview, uint32_t *pixels, int pitch, int w,
    int h)
{
	vgfx_fix_t pw, ph, scale;
	vgfx_rect_t visible;
	vgfx_surface_t surface;
	vgfx_matrix_t base;
	vgfx_context_t *ctx;
	int x0, y0, x1, y1, x, y;
	errno_t rc;

	fill(pixels, pitch, 0, 0, w, h, THEME_OPAQUE(THEME_PAPER));
	if (preview->doc == NULL)
		return EOK;

	doc_page_size(preview->doc, preview->page, &pw, &ph);
	if (preview->zoom == 0) {
		vgfx_fix_t sx = (int64_t) (w - 2 * border) * vgfx_fix_one *
		    vgfx_fix_one / pw;
		vgfx_fix_t sy = (int64_t) (h - 2 * border) * vgfx_fix_one *
		    vgfx_fix_one / ph;

		scale = sx < sy ? sx : sy;
	} else {
		scale = VGFX_FRAC(zooms[preview->zoom] * screen_dpi, 7200);
	}

	preview->width = vgfx_fix_mul(pw, scale) >> vgfx_fix_shift;
	preview->height = vgfx_fix_mul(ph, scale) >> vgfx_fix_shift;

	/* Limit scrolling and center what is smaller than the area */
	x = w - preview->width - 2 * border;
	y = h - preview->height - 2 * border;
	preview->x = x >= 0 ? 0 : limit(preview->x, x, 0);
	preview->y = y >= 0 ? 0 : limit(preview->y, y, 0);
	x = border + (x > 0 ? x / 2 : preview->x);
	y = border + (y > 0 ? y / 2 : preview->y);

	x0 = limit(x, 0, w);
	y0 = limit(y, 0, h);
	x1 = limit(x + preview->width, 0, w);
	y1 = limit(y + preview->height, 0, h);
	fill(pixels, pitch, x0, y0, x1, y1, 0xffffffff);
	if (x1 <= x0 || y1 <= y0)
		return EOK;

	/* Only pixels of the page can be drawn */
	surface.pixels = pixels + y0 * pitch + x0;
	surface.width = x1 - x0;
	surface.height = y1 - y0;
	surface.stride = pitch;
	base = (vgfx_matrix_t) {
		scale, 0, 0, scale, VGFX_FIX(x - x0), VGFX_FIX(y - y0)
	};
	rc = vgfx_bitmap_context_create(&surface, &base, &ctx);
	if (rc != EOK)
		return rc;

	visible.p0.x = vgfx_fix_div(VGFX_FIX(x0 - x), scale);
	visible.p0.y = vgfx_fix_div(VGFX_FIX(y0 - y), scale);
	visible.p1.x = vgfx_fix_div(VGFX_FIX(x1 - x), scale);
	visible.p1.y = vgfx_fix_div(VGFX_FIX(y1 - y), scale);
	rc = doc_draw_page(preview->doc, preview->page, ctx, &visible);
	vgfx_context_destroy(ctx);

	for (int j = y0; j < y1 && preview->mono; j++) {
		for (int i = x0; i < x1; i++) {
			uint32_t p = pixels[j * pitch + i];
			uint32_t g = (((p >> 16) & 255) * 77 +
			    ((p >> 8) & 255) * 150 + (p & 255) * 29) >> 8;

			pixels[j * pitch + i] = 0xff000000 | g * 0x10101;
		}
	}
	return rc;
}

errno_t preview_paint(preview_t *preview)
{
	gfx_context_t *gc = ui_window_get_gc(preview->window);
	gfx_bitmap_alloc_t alloc;
	gfx_coord2_t dims;
	errno_t rc;

	gfx_rect_dims(&preview->rect, &dims);
	if (dims.x <= 2 * border || dims.y <= 2 * border)
		return EOK;

	if (preview->bitmap == NULL) {
		gfx_bitmap_params_t params;

		gfx_bitmap_params_init(&params);
		params.rect.p1 = dims;
		rc = gfx_bitmap_create(gc, &params, NULL, &preview->bitmap);
		if (rc != EOK)
			return rc;
		preview->dirty = true;
	}

	if (preview->dirty) {
		rc = gfx_bitmap_get_alloc(preview->bitmap, &alloc);
		if (rc != EOK)
			return rc;
		rc = render(preview, alloc.pixels, alloc.pitch /
		    sizeof(uint32_t), dims.x, dims.y);
		if (rc != EOK)
			return rc;
		preview->dirty = false;
	}

	rc = gfx_bitmap_render(preview->bitmap, NULL, &preview->rect.p0);
	if (rc != EOK)
		return rc;
	return gfx_update(gc);
}

/** Move the page by dragging it. */
static ui_evclaim_t preview_ctl_pos_event(void *arg, pos_event_t *event)
{
	preview_t *preview = (preview_t *) arg;
	gfx_coord2_t pos = { event->hpos, event->vpos };

	if (event->type == POS_PRESS &&
	    gfx_pix_inside_rect(&pos, &preview->rect)) {
		preview->held = preview->zoom != 0;
		preview->held_pos = pos;
		return ui_claimed;
	}
	if (!preview->held)
		return ui_unclaimed;

	if (pos.x != preview->held_pos.x || pos.y != preview->held_pos.y) {
		preview->x += pos.x - preview->held_pos.x;
		preview->y += pos.y - preview->held_pos.y;
		preview->held_pos = pos;
		preview->dirty = true;
		(void) preview_paint(preview);
	}
	if (event->type == POS_RELEASE)
		preview->held = false;
	return ui_claimed;
}

/** @}
 */
