/*
 * Copyright (c) 2021 Jiri Svoboda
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

/** @addtogroup libmemgfx
 * @{
 */
/**
 * @file GFX memory backend
 *
 * This implements a graphics context over a block of memory (i.e. a simple
 * software renderer).
 */

#include <as.h>
#include <assert.h>
#include <gfx/color.h>
#include <gfx/context.h>
#include <gfx/render.h>
#include <io/pixel.h>
#include <io/pixelmap.h>
#include <macros.h>
#include <mem.h>
#include <memgfx/memgc.h>
#include <stdlib.h>
#include "../private/memgc.h"

static errno_t mem_gc_set_clip_rect(void *, gfx_rect_t *);
static errno_t mem_gc_set_color(void *, gfx_color_t *);
static errno_t mem_gc_fill_rect(void *, gfx_rect_t *);
static errno_t mem_gc_update(void *);
static errno_t mem_gc_bitmap_create(void *, gfx_bitmap_params_t *,
    gfx_bitmap_alloc_t *, void **);
static errno_t mem_gc_bitmap_destroy(void *);
static errno_t mem_gc_bitmap_render(void *, gfx_rect_t *, gfx_coord2_t *);
static errno_t mem_gc_bitmap_get_alloc(void *, gfx_bitmap_alloc_t *);
static errno_t mem_gc_cursor_get_pos(void *, gfx_coord2_t *);
static errno_t mem_gc_cursor_set_pos(void *, gfx_coord2_t *);
static errno_t mem_gc_cursor_set_visible(void *, bool);
static void mem_gc_invalidate_rect(mem_gc_t *, gfx_rect_t *);

gfx_context_ops_t mem_gc_ops = {
	.set_clip_rect = mem_gc_set_clip_rect,
	.set_color = mem_gc_set_color,
	.fill_rect = mem_gc_fill_rect,
	.update = mem_gc_update,
	.bitmap_create = mem_gc_bitmap_create,
	.bitmap_destroy = mem_gc_bitmap_destroy,
	.bitmap_render = mem_gc_bitmap_render,
	.bitmap_get_alloc = mem_gc_bitmap_get_alloc,
	.cursor_get_pos = mem_gc_cursor_get_pos,
	.cursor_set_pos = mem_gc_cursor_set_pos,
	.cursor_set_visible = mem_gc_cursor_set_visible
};

/** Set clipping rectangle on memory GC.
 *
 * @param arg Memory GC
 * @param rect Rectangle
 *
 * @return EOK on success or an error code
 */
static errno_t mem_gc_set_clip_rect(void *arg, gfx_rect_t *rect)
{
	mem_gc_t *mgc = (mem_gc_t *) arg;

	if (rect != NULL)
		gfx_rect_clip(rect, &mgc->rect, &mgc->clip_rect);
	else
		mgc->clip_rect = mgc->rect;

	return EOK;
}

/** Set color on memory GC.
 *
 * Set drawing color on memory GC.
 *
 * @param arg Memory GC
 * @param color Color
 *
 * @return EOK on success or an error code
 */
static errno_t mem_gc_set_color(void *arg, gfx_color_t *color)
{
	mem_gc_t *mgc = (mem_gc_t *) arg;
	uint16_t r, g, b;
	uint8_t attr;

	gfx_color_get_rgb_i16(color, &r, &g, &b);
	gfx_color_get_ega(color, &attr);
	mgc->color = PIXEL(attr, r >> 8, g >> 8, b >> 8);
	return EOK;
}

/** Determine if all pixels of a rectangle exist.
 *
 * It is not the case if the GC or bitmap was created with invalid dimensions.
 *
 * @param rect Rectangle, which is not empty
 * @param bounds Bounding rectangle of pixels
 * @return @c true if it is possible to access all pixels
 */
static bool mem_gc_is_inside(gfx_rect_t *rect, gfx_rect_t *bounds)
{
	return rect->p0.x < rect->p1.x && rect->p0.y < rect->p1.y &&
	    rect->p0.x >= bounds->p0.x && rect->p0.y >= bounds->p0.y &&
	    rect->p1.x <= bounds->p1.x && rect->p1.y <= bounds->p1.y;
}

/** Fill rectangle on memory GC.
 *
 * @param arg Memory GC
 * @param rect Rectangle
 *
 * @return EOK on success or an error code
 */
static errno_t mem_gc_fill_rect(void *arg, gfx_rect_t *rect)
{
	mem_gc_t *mgc = (mem_gc_t *) arg;
	gfx_rect_t crect;
	gfx_coord_t x, y;
	pixelmap_t pixelmap;

	/* Make sure we have a sorted, clipped rectangle */
	gfx_rect_clip(rect, &mgc->clip_rect, &crect);

	assert(mgc->rect.p0.x == 0);
	assert(mgc->rect.p0.y == 0);
	assert(mgc->alloc.pitch == mgc->rect.p1.x * (int)sizeof(uint32_t));
	pixelmap.width = mgc->rect.p1.x;
	pixelmap.height = mgc->rect.p1.y;
	pixelmap.data = mgc->alloc.pixels;

	if (!mem_gc_is_inside(&crect, &mgc->rect))
		return EOK;

	/* The compiler does not know that drawing cannot change these. */
	const gfx_coord_t width = crect.p1.x - crect.p0.x;
	const pixel_t color = mgc->color;

	for (y = crect.p0.y; y < crect.p1.y; y++) {
		pixel_t *dp = pixelmap.data + (size_t)y * pixelmap.width +
		    crect.p0.x;

		for (x = 0; x < width; x++)
			dp[x] = color;
	}

	mem_gc_invalidate_rect(mgc, &crect);
	return EOK;
}

/** Update memory GC.
 *
 * @param arg Memory GC
 *
 * @return EOK on success or an error code
 */
static errno_t mem_gc_update(void *arg)
{
	mem_gc_t *mgc = (mem_gc_t *) arg;

	mgc->cb->update(mgc->cb_arg);
	return EOK;
}

/** Create memory GC.
 *
 * Create graphics context for rendering into a block of memory.
 *
 * @param rect Bounding rectangle
 * @param alloc Allocation info
 * @param cb Pointer to memory GC callbacks
 * @param cb_arg Argument to callback functions
 * @param rgc Place to store pointer to new memory GC
 *
 * @return EOK on success or an error code
 */
errno_t mem_gc_create(gfx_rect_t *rect, gfx_bitmap_alloc_t *alloc,
    mem_gc_cb_t *cb, void *cb_arg, mem_gc_t **rgc)
{
	mem_gc_t *mgc = NULL;
	gfx_context_t *gc = NULL;
	errno_t rc;

	mgc = calloc(1, sizeof(mem_gc_t));
	if (mgc == NULL) {
		rc = ENOMEM;
		goto error;
	}

	rc = gfx_context_new(&mem_gc_ops, mgc, &gc);
	if (rc != EOK)
		goto error;

	mgc->gc = gc;
	mgc->rect = *rect;
	mgc->clip_rect = *rect;
	mgc->alloc = *alloc;

	mgc->cb = cb;
	mgc->cb_arg = cb_arg;

	*rgc = mgc;
	return EOK;
error:
	if (mgc != NULL)
		free(mgc);
	gfx_context_delete(gc);
	return rc;
}

/** Delete memory GC.
 *
 * @param mgc Memory GC
 */
errno_t mem_gc_delete(mem_gc_t *mgc)
{
	errno_t rc;

	rc = gfx_context_delete(mgc->gc);
	if (rc != EOK)
		return rc;

	free(mgc);
	return EOK;
}

/** Retarget memory GC to a different block of memory.
 *
 * @param mgc Memory GC
 * @param rect New bounding rectangle
 * @param alloc Allocation info of the new block
 */
void mem_gc_retarget(mem_gc_t *mgc, gfx_rect_t *rect,
    gfx_bitmap_alloc_t *alloc)
{
	mgc->rect = *rect;
	mgc->clip_rect = *rect;
	mgc->alloc = *alloc;
}

/** Get generic graphic context from memory GC.
 *
 * @param mgc Memory GC
 * @return Graphic context
 */
gfx_context_t *mem_gc_get_ctx(mem_gc_t *mgc)
{
	return mgc->gc;
}

static void mem_gc_invalidate_rect(mem_gc_t *mgc, gfx_rect_t *rect)
{
	mgc->cb->invalidate(mgc->cb_arg, rect);
}

/** Create bitmap in memory GC.
 *
 * @param arg Memory GC
 * @param params Bitmap params
 * @param alloc Bitmap allocation info or @c NULL
 * @param rbm Place to store pointer to new bitmap
 * @return EOK on success or an error code
 */
errno_t mem_gc_bitmap_create(void *arg, gfx_bitmap_params_t *params,
    gfx_bitmap_alloc_t *alloc, void **rbm)
{
	mem_gc_t *mgc = (mem_gc_t *) arg;
	mem_gc_bitmap_t *mbm = NULL;
	gfx_coord2_t dim;
	errno_t rc;

	/* Check that we support all requested flags */
	if ((params->flags & ~(bmpf_color_key | bmpf_colorize |
	    bmpf_direct_output | bmpf_alpha | bmpf_alpha_frame)) != 0)
		return ENOTSUP;

	mbm = calloc(1, sizeof(mem_gc_bitmap_t));
	if (mbm == NULL)
		return ENOMEM;

	gfx_coord2_subtract(&params->rect.p1, &params->rect.p0, &dim);
	mbm->rect = params->rect;
	mbm->flags = params->flags;
	mbm->key_color = params->key_color;

	if ((params->flags & bmpf_direct_output) != 0) {
		/* Caller cannot specify allocation for direct output */
		if (alloc != NULL) {
			rc = EINVAL;
			goto error;
		}

		/* Bounding rectangle must be within GC bounding rectangle */
		if (!gfx_rect_is_inside(&mbm->rect, &mgc->rect)) {
			rc = EINVAL;
			goto error;
		}

		mbm->alloc = mgc->alloc;

		/* Don't free pixel array when destroying bitmap */
		mbm->myalloc = false;
	} else if (alloc == NULL) {
#if 0
		/*
		 * TODO: If the bitmap is not required to be sharable,
		 * we could allocate it with a simple malloc.
		 * Need to have a bitmap flag specifying that the
		 * allocation should be sharable. IPC GC could
		 * automatically add this flag
		 */
		mbm->alloc.pitch = dim.x * sizeof(uint32_t);
		mbm->alloc.off0 = 0;
		mbm->alloc.pixels = malloc(mbm->alloc.pitch * dim.y);
		mbm->myalloc = true;

		if (mbm->alloc.pixels == NULL) {
			rc = ENOMEM;
			goto error;
		}
#endif
		mbm->alloc.pitch = dim.x * sizeof(uint32_t);
		mbm->alloc.off0 = 0;
		mbm->alloc.pixels = as_area_create(AS_AREA_ANY,
		    dim.x * dim.y * sizeof(uint32_t), AS_AREA_READ |
		    AS_AREA_WRITE | AS_AREA_CACHEABLE, AS_AREA_UNPAGED);
		mbm->myalloc = true;

		if (mbm->alloc.pixels == AS_MAP_FAILED) {
			rc = ENOMEM;
			goto error;
		}
	} else {
		mbm->alloc = *alloc;
	}

	mbm->mgc = mgc;
	*rbm = (void *)mbm;
	return EOK;
error:
	if (mbm != NULL)
		free(mbm);
	return rc;
}

/** Destroy bitmap in memory GC.
 *
 * @param bm Bitmap
 * @return EOK on success or an error code
 */
static errno_t mem_gc_bitmap_destroy(void *bm)
{
	mem_gc_bitmap_t *mbm = (mem_gc_bitmap_t *)bm;
	if (mbm->myalloc) {
#if 0
		/* TODO: if we alloc allocating the bitmap with malloc */
		free(mbm->alloc.pixels);
#endif
		as_area_destroy(mbm->alloc.pixels);
	}

	free(mbm);
	return EOK;
}

/** Blend pixel with premultiplied alpha over another one.
 *
 * @param dp Destination pixel
 * @param s Source pixel
 */
static inline void mem_gc_blend_pixel(pixel_t *dp, pixel_t s)
{
	uint32_t na = 255 - (s >> 24);
	uint32_t rb, g;

	if (na == 0) {
		*dp = s;
	} else if (na != 255 || s != 0) {
		rb = (*dp & 0xff00ff) * na + 0x800080;
		rb = ((rb + ((rb >> 8) & 0xff00ff)) >> 8) & 0xff00ff;
		g = ((*dp >> 8) & 0xff) * na + 0x80;
		g = (g + (g >> 8)) & 0xff00;
		*dp = 0xff000000 | ((s & 0xffffff) + rb + g);
	}
}

/** Blend color over a pixel according to coverage.
 *
 * @param dp Destination pixel
 * @param c Color
 * @param cov Coverage (0 - 255)
 */
static inline void mem_gc_cover_pixel(pixel_t *dp, pixel_t c, uint32_t cov)
{
	uint32_t rb, g;

	if (cov == 0)
		return;
	if (cov == 255) {
		*dp = c;
		return;
	}

	rb = (*dp & 0xff00ff) * (255 - cov) + (c & 0xff00ff) * cov + 0x800080;
	rb = ((rb + ((rb >> 8) & 0xff00ff)) >> 8) & 0xff00ff;
	g = ((*dp >> 8) & 0xff) * (255 - cov) + ((c >> 8) & 0xff) * cov + 0x80;
	g = (g + (g >> 8)) & 0xff00;
	*dp = (*dp & 0xff000000) | rb | g;
}

/** Get coverage of a pixel near a bottom corner of a bitmap with a frame.
 *
 * @param dx Distance from the left or right edge of the bitmap
 * @param dy Distance from the bottom edge
 * @param r Radius, all circles have the center of the corner of the window
 * @return Coverage (0 - 255)
 */
static uint32_t mem_gc_corner_coverage(gfx_coord_t dx, gfx_coord_t dy, int r)
{
	/* The curve starts one pixel before the inside */
	const int c = bmp_frame_side - 1 + bmp_frame_radius;
	/* Doubled distance of the center of the pixel from the center */
	int x = 2 * (c - dx) - 1;
	int y = 2 * (c - dy) - 1;
	int cov;

	if (x <= 0 || y <= 0)
		return 255;

	/* The difference of squares is almost linear near the curve */
	cov = 255 * (4 * r * r - x * x - y * y) / (8 * r) + 128;
	return cov < 0 ? 0 : cov > 255 ? 255 : cov;
}

/** Paint a pixel near a bottom corner of a bitmap with a frame.
 *
 * The inside belongs to the application, which does not know about the round
 * corners. Continue the shadow and the outline of the frame there.
 *
 * @param dp Destination pixel
 * @param s Source pixel
 * @param edge Pixels in the middle of the bottom border, from the inside
 * @param dx Distance from the left or right edge of the bitmap
 * @param dy Distance from the bottom edge
 */
static void mem_gc_corner_pixel(pixel_t *dp, pixel_t s, const pixel_t *edge,
    gfx_coord_t dx, gfx_coord_t dy)
{
	const int r = bmp_frame_radius;
	uint32_t inner = mem_gc_corner_coverage(dx, dy, r - 1);
	uint32_t outer;
	uint32_t cov;

	if (inner == 255) {
		*dp = s;
		return;
	}

	/* The shadow is black, its strength is in the alpha channel */
	outer = 255;
	for (int i = bmp_frame_side - 1; i > 0; i--) {
		cov = mem_gc_corner_coverage(dx, dy, r + i - 1);
		mem_gc_blend_pixel(dp, ((edge[i] >> 24) * (outer - cov) / 255) <<
		    24);
		outer = cov;
	}
	mem_gc_cover_pixel(dp, edge[0], outer);
	mem_gc_cover_pixel(dp, s, inner);
}

/** Render bitmap in memory GC.
 *
 * @param bm Bitmap
 * @param srect0 Source rectangle or @c NULL
 * @param offs0 Offset or @c NULL
 * @return EOK on success or an error code
 */
static errno_t mem_gc_bitmap_render(void *bm, gfx_rect_t *srect0,
    gfx_coord2_t *offs0)
{
	mem_gc_bitmap_t *mbm = (mem_gc_bitmap_t *)bm;
	gfx_rect_t srect;
	gfx_rect_t drect;
	gfx_rect_t crect;
	gfx_coord2_t offs;
	gfx_coord_t x, y;
	pixelmap_t smap;
	pixelmap_t dmap;
	pixel_t pixel;

	if (srect0 != NULL)
		gfx_rect_clip(srect0, &mbm->rect, &srect);
	else
		srect = mbm->rect;

	if (offs0 != NULL) {
		offs = *offs0;
	} else {
		offs.x = 0;
		offs.y = 0;
	}

	/* Destination rectangle */
	gfx_rect_translate(&offs, &srect, &drect);

	/* Clip destination rectangle */
	gfx_rect_clip(&drect, &mbm->mgc->clip_rect, &crect);

	assert(mbm->alloc.pitch == (mbm->rect.p1.x - mbm->rect.p0.x) *
	    (int)sizeof(uint32_t));
	smap.width = mbm->rect.p1.x - mbm->rect.p0.x;
	smap.height = mbm->rect.p1.y - mbm->rect.p0.y;
	smap.data = mbm->alloc.pixels;

	assert(mbm->mgc->rect.p0.x == 0);
	assert(mbm->mgc->rect.p0.y == 0);
	assert(mbm->mgc->alloc.pitch == mbm->mgc->rect.p1.x * (int)sizeof(uint32_t));
	dmap.width = mbm->mgc->rect.p1.x;
	dmap.height = mbm->mgc->rect.p1.y;
	dmap.data = mbm->mgc->alloc.pixels;

	/* Bounds are not checked for each pixel */
	gfx_rect_rtranslate(&offs, &crect, &srect);
	if ((mbm->flags & bmpf_direct_output) == 0 &&
	    (!mem_gc_is_inside(&crect, &mbm->mgc->rect) ||
	    !mem_gc_is_inside(&srect, &mbm->rect)))
		return EOK;

	if ((mbm->flags & bmpf_direct_output) != 0) {
		/* Nothing to do */
	} else if ((mbm->flags & bmpf_alpha) != 0 &&
	    (mbm->flags & bmpf_colorize) != 0) {
		/* Blend current color, alpha channel is coverage */
		pixel_t color = mbm->mgc->color;

		for (y = crect.p0.y; y < crect.p1.y; y++) {
			gfx_coord_t sy = y - mbm->rect.p0.y - offs.y;
			gfx_coord_t sx = crect.p0.x - mbm->rect.p0.x - offs.x;
			pixel_t *sp = smap.data + (size_t)sy * smap.width;
			pixel_t *dp = dmap.data + (size_t)y * dmap.width;

			for (x = crect.p0.x; x < crect.p1.x; x++, sx++)
				mem_gc_cover_pixel(&dp[x], color, sp[sx] >> 24);
		}
	} else if ((mbm->flags & (bmpf_alpha | bmpf_alpha_frame)) != 0) {
		/* Blend with premultiplied alpha */
		const gfx_coord_t corner = bmp_frame_side - 1 +
		    bmp_frame_radius;
		bool round = (mbm->flags & bmpf_alpha) == 0 &&
		    (gfx_coord_t)smap.width > 2 * corner &&
		    (gfx_coord_t)smap.height > 2 * corner &&
		    (smap.data[(size_t)(smap.height - 1) * smap.width] >>
		    24) != 255;
		pixel_t edge[bmp_frame_side];

		for (int i = 0; round && i < bmp_frame_side; i++) {
			edge[i] = smap.data[(size_t)(smap.height -
			    bmp_frame_side + i) * smap.width + smap.width / 2];
		}

		for (y = crect.p0.y; y < crect.p1.y; y++) {
			gfx_coord_t sy = y - mbm->rect.p0.y - offs.y;
			gfx_coord_t sx = crect.p0.x - mbm->rect.p0.x - offs.x;
			pixel_t *sp = smap.data + (size_t)sy * smap.width;
			pixel_t *dp = dmap.data + (size_t)y * dmap.width;
			bool opaque = (mbm->flags & bmpf_alpha) == 0 &&
			    sy >= bmp_frame_top &&
			    sy < (gfx_coord_t)smap.height - bmp_frame_side;

			for (x = crect.p0.x; x < crect.p1.x; x++, sx++) {
				/* Inside without corners */
				if (opaque && sx >= bmp_frame_side &&
				    sx < (gfx_coord_t)smap.width - bmp_frame_side &&
				    (!round || sy < (gfx_coord_t)smap.height -
				    corner)) {
					gfx_coord_t n = min(crect.p1.x - x,
					    (gfx_coord_t)smap.width -
					    bmp_frame_side - sx);

					memcpy(&dp[x], &sp[sx],
					    n * sizeof(pixel_t));
					x += n - 1;
					sx += n - 1;
					continue;
				}

				if (opaque && sx >= bmp_frame_side &&
				    sx < (gfx_coord_t)smap.width - bmp_frame_side) {
					gfx_coord_t dy = smap.height - 1 - sy;
					gfx_coord_t dx = min(sx,
					    (gfx_coord_t)smap.width - 1 - sx);

					if (round && dy < corner && dx < corner) {
						mem_gc_corner_pixel(&dp[x], sp[sx],
						    edge, dx, dy);
					} else {
						dp[x] = sp[sx];
					}
				} else {
					mem_gc_blend_pixel(&dp[x], sp[sx]);
				}
			}
		}
	} else if ((mbm->flags & bmpf_color_key) == 0) {
		/* Simple copy, source and destination can be the same */
		for (y = crect.p0.y; y < crect.p1.y && crect.p0.x <
		    crect.p1.x; y++) {
			gfx_coord_t sy = y - mbm->rect.p0.y - offs.y;
			gfx_coord_t sx = crect.p0.x - mbm->rect.p0.x - offs.x;

			memmove(dmap.data + (size_t)y * dmap.width + crect.p0.x,
			    smap.data + (size_t)sy * smap.width + sx,
			    (crect.p1.x - crect.p0.x) * sizeof(pixel_t));
		}
	} else if ((mbm->flags & bmpf_colorize) == 0) {
		/* Color key */
		for (y = crect.p0.y; y < crect.p1.y; y++) {
			for (x = crect.p0.x; x < crect.p1.x; x++) {
				pixel = pixelmap_get_pixel(&smap,
				    x - mbm->rect.p0.x - offs.x,
				    y - mbm->rect.p0.y - offs.y);
				if (pixel != mbm->key_color)
					pixelmap_put_pixel(&dmap, x, y, pixel);
			}
		}
	} else {
		/* Color key & colorization */
		for (y = crect.p0.y; y < crect.p1.y; y++) {
			for (x = crect.p0.x; x < crect.p1.x; x++) {
				pixel = pixelmap_get_pixel(&smap,
				    x - mbm->rect.p0.x - offs.x,
				    y - mbm->rect.p0.y - offs.y);
				if (pixel != mbm->key_color)
					pixelmap_put_pixel(&dmap, x, y,
					    mbm->mgc->color);
			}
		}
	}

	mem_gc_invalidate_rect(mbm->mgc, &crect);
	return EOK;
}

/** Get allocation info for bitmap in memory GC.
 *
 * @param bm Bitmap
 * @param alloc Place to store allocation info
 * @return EOK on success or an error code
 */
static errno_t mem_gc_bitmap_get_alloc(void *bm, gfx_bitmap_alloc_t *alloc)
{
	mem_gc_bitmap_t *mbm = (mem_gc_bitmap_t *)bm;
	*alloc = mbm->alloc;
	return EOK;
}

/** Get cursor position on memory GC.
 *
 * @param arg Memory GC
 * @param pos Place to store position
 *
 * @return EOK on success or an error code
 */
static errno_t mem_gc_cursor_get_pos(void *arg, gfx_coord2_t *pos)
{
	mem_gc_t *mgc = (mem_gc_t *) arg;

	if (mgc->cb->cursor_get_pos != NULL)
		return mgc->cb->cursor_get_pos(mgc->cb_arg, pos);
	else
		return ENOTSUP;
}

/** Set cursor position on memory GC.
 *
 * @param arg Memory GC
 * @param pos New position
 *
 * @return EOK on success or an error code
 */
static errno_t mem_gc_cursor_set_pos(void *arg, gfx_coord2_t *pos)
{
	mem_gc_t *mgc = (mem_gc_t *) arg;

	if (mgc->cb->cursor_set_pos != NULL)
		return mgc->cb->cursor_set_pos(mgc->cb_arg, pos);
	else
		return ENOTSUP;
}

/** Set cursor visibility on memory GC.
 *
 * @param arg Memory GC
 * @param visible @c true iff cursor should be made visible
 *
 * @return EOK on success or an error code
 */
static errno_t mem_gc_cursor_set_visible(void *arg, bool visible)
{
	mem_gc_t *mgc = (mem_gc_t *) arg;

	if (mgc->cb->cursor_set_visible != NULL)
		return mgc->cb->cursor_set_visible(mgc->cb_arg, visible);
	else
		return ENOTSUP;
}

/** @}
 */
