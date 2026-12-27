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
 * @file Bitmap backend
 */

#include <errno.h>
#include <mem.h>
#include <stdbool.h>
#include <stdlib.h>
#include <vgfx/bitmap.h>
#include <vgfx/context.h>
#include <vgfx/fix.h>
#include <vgfx/matrix.h>
#include <vgfx/path.h>
#include <vgfx/stroke.h>
#include "../private/context.h"
#include "../private/raster.h"

enum {
	/** Number of colors to which gradients are converted */
	ramp_size = 256
};

typedef struct {
	vgfx_surface_t surface;
	/** Clipping path for which the mask was made or @c NULL */
	vgfx_clip_t *clip;
	/** Coverage by the clipping path, the size is the same as the surface */
	uint8_t *mask;
	/** Rectangle that contains the clipping path */
	vgfx_irect_t bounds;
} bitmap_t;

/** Source of colors for the pixels being painted */
typedef struct {
	bitmap_t *bmp;
	vgfx_op_t op;
	/** Opacity 0 - 255 */
	uint32_t alpha;
	bool use_mask;
	const vgfx_paint_t *paint;
	const vgfx_image_t *image;
	vgfx_rect_t image_rect;
	/** Transformation from pixels to user space */
	vgfx_matrix_t inverse;
	/** Premultiplied color of solid paint */
	uint32_t color;
	/** Premultiplied colors of gradient */
	uint32_t *ramp;
} source_t;

/** Divide product of two numbers up to 255 by 255 with rounding. */
static inline uint32_t div255(uint32_t v)
{
	v += 128;
	return (v + (v >> 8)) >> 8;
}

/** Multiply all components of a pixel by number from 0 to 255. */
static inline uint32_t pixel_mul(uint32_t p, uint32_t m)
{
	uint32_t rb = (p & 0xff00ff) * m + 0x800080;
	uint32_t ag = ((p >> 8) & 0xff00ff) * m + 0x800080;

	rb = ((rb + ((rb >> 8) & 0xff00ff)) >> 8) & 0xff00ff;
	ag = (ag + ((ag >> 8) & 0xff00ff)) & 0xff00ff00;
	return rb | ag;
}

/** Add pixels, components that are too big are limited to 255. */
static inline uint32_t pixel_add(uint32_t a, uint32_t b)
{
	uint32_t rb = (a & 0xff00ff) + (b & 0xff00ff);
	uint32_t ag = ((a >> 8) & 0xff00ff) + ((b >> 8) & 0xff00ff);

	rb |= 0x1000100 - ((rb >> 8) & 0xff00ff);
	ag |= 0x1000100 - ((ag >> 8) & 0xff00ff);
	return (rb & 0xff00ff) | ((ag & 0xff00ff) << 8);
}

static uint32_t premultiply(vgfx_color_t c)
{
	uint32_t a = c >> 24;

	return (a << 24) | (pixel_mul(c, a) & 0xffffff);
}

/** Compute one component between two colors. */
static uint32_t mix(vgfx_color_t a, vgfx_color_t b, unsigned shift, int64_t t,
    int64_t len)
{
	int64_t x = (a >> shift) & 0xff;
	int64_t y = (b >> shift) & 0xff;

	return (uint32_t) ((x * (len - t) + y * t + len / 2) / len) << shift;
}

/** Convert gradient to a table of colors. */
static void make_ramp(const vgfx_paint_t *paint, uint32_t *ramp)
{
	const vgfx_stop_t *stops = paint->stops;
	size_t s = 0;

	for (int i = 0; i < ramp_size; i++) {
		vgfx_fix_t t = (vgfx_fix_t) ((int64_t) i * vgfx_fix_one /
		    (ramp_size - 1));
		vgfx_color_t c;

		while (s < paint->nstops && stops[s].offset <= t)
			++s;

		if (s == 0) {
			c = stops[0].color;
		} else if (s == paint->nstops) {
			c = stops[s - 1].color;
		} else {
			int64_t len = stops[s].offset - stops[s - 1].offset;
			int64_t pos = t - stops[s - 1].offset;

			c = 0;
			for (unsigned shift = 0; shift < 32; shift += 8) {
				c |= mix(stops[s - 1].color, stops[s].color,
				    shift, pos, len);
			}
		}

		ramp[i] = premultiply(c);
	}
}

/** Get color of gradient at a point in user space. */
static uint32_t gradient_color(const source_t *src, const vgfx_point_t *p)
{
	const vgfx_paint_t *paint = src->paint;
	int64_t x = (int64_t) p->x - paint->p0.x;
	int64_t y = (int64_t) p->y - paint->p0.y;
	int64_t t;

	if (paint->kind == vgfx_paint_radial) {
		t = (int64_t) vgfx_fix_hypot(x, y) * vgfx_fix_one /
		    paint->radius;
	} else {
		int64_t dx = (int64_t) paint->p1.x - paint->p0.x;
		int64_t dy = (int64_t) paint->p1.y - paint->p0.y;
		unsigned shift = 0;

		/* Keep 16 bits of the direction, the products have to fit */
		while (dx > INT16_MAX || dx < -INT16_MAX || dy > INT16_MAX ||
		    dy < -INT16_MAX) {
			dx /= 2;
			dy /= 2;
			++shift;
		}

		/* The dividend is less than 2^62 */
		t = ((x >> 2) * dx + (y >> 2) * dy) * (1 << 14) /
		    ((dx * dx + dy * dy) * ((int64_t) 1 << shift)) * 16;
	}

	if (t < 0)
		t = 0;
	if (t > vgfx_fix_one)
		t = vgfx_fix_one;
	return src->ramp[(t * (ramp_size - 1) + vgfx_fix_half) >> 16];
}

/** Get pixel of an image, coordinates outside of it are limited. */
static uint32_t image_pixel(const vgfx_image_t *image, int x, int y)
{
	if (x < 0)
		x = 0;
	if (y < 0)
		y = 0;
	if (x >= image->width)
		x = image->width - 1;
	if (y >= image->height)
		y = image->height - 1;
	return image->pixels[(size_t) y * image->stride + x];
}

/** Mix pixels, @a t is from 0 to 256. */
static inline uint32_t pixel_mix(uint32_t a, uint32_t b, uint32_t t)
{
	uint32_t rb = (a & 0xff00ff) * (256 - t) + (b & 0xff00ff) * t;
	uint32_t ag = ((a >> 8) & 0xff00ff) * (256 - t) +
	    ((b >> 8) & 0xff00ff) * t;

	return ((rb >> 8) & 0xff00ff) | (ag & 0xff00ff00);
}

/** Get color of image at a point in user space using linear interpolation. */
static uint32_t image_color(const source_t *src, const vgfx_point_t *p)
{
	const vgfx_image_t *image = src->image;
	const vgfx_rect_t *r = &src->image_rect;
	int64_t w = (int64_t) r->p1.x - r->p0.x;
	int64_t h = (int64_t) r->p1.y - r->p0.y;
	/* Position in 1/256 of an image pixel relative to centers of pixels */
	int64_t x = ((int64_t) p->x - r->p0.x) * image->width * 256 / w - 128;
	int64_t y = ((int64_t) p->y - r->p0.y) * image->height * 256 / h - 128;
	int ix, iy;

	if (x < 0)
		x = 0;
	if (y < 0)
		y = 0;
	if (x > (int64_t) image->width * 256)
		x = (int64_t) image->width * 256;
	if (y > (int64_t) image->height * 256)
		y = (int64_t) image->height * 256;

	ix = x >> 8;
	iy = y >> 8;
	return pixel_mix(
	    pixel_mix(image_pixel(image, ix, iy),
	    image_pixel(image, ix + 1, iy), x & 255),
	    pixel_mix(image_pixel(image, ix, iy + 1),
	    image_pixel(image, ix + 1, iy + 1), x & 255), y & 255);
}

/** Combine one component of an old and a new color (0 - 255).
 *
 * The functions are the same as in PDF.
 */
static uint32_t blend(uint32_t b, uint32_t s, vgfx_op_t op)
{
	uint32_t d;

	switch (op) {
	case vgfx_op_multiply:
		return div255(b * s);
	case vgfx_op_screen:
		return b + s - div255(b * s);
	case vgfx_op_overlay:
		return blend(s, b, vgfx_op_hard_light);
	case vgfx_op_darken:
		return b < s ? b : s;
	case vgfx_op_lighten:
		return b > s ? b : s;
	case vgfx_op_color_dodge:
		if (b == 0)
			return 0;
		return b >= 255 - s ? 255 : b * 255 / (255 - s);
	case vgfx_op_color_burn:
		if (b == 255)
			return 255;
		return 255 - b >= s ? 0 : 255 - (255 - b) * 255 / s;
	case vgfx_op_hard_light:
		if (s < 128)
			return div255(b * 2 * s);
		return blend(b, 2 * s - 255, vgfx_op_screen);
	case vgfx_op_soft_light:
		if (s < 128)
			return b - (255 - 2 * s) * b * (255 - b) / 65025;
		d = b < 64 ? ((16 * b - 12 * 255) * b / 255 + 4 * 255) * b /
		    255 : vgfx_isqrt(b * 255);
		return b + (2 * s - 255) * (d - b) / 255;
	case vgfx_op_difference:
		return b > s ? b - s : s - b;
	case vgfx_op_exclusion:
		return b + s - div255(2 * b * s);
	default:
		return s;
	}
}

/** Change new color depending on what is already there. */
static uint32_t blend_pixel(uint32_t d, uint32_t s, vgfx_op_t op)
{
	const uint32_t da = d >> 24;
	const uint32_t sa = s >> 24;
	uint32_t r = sa << 24;

	if (da == 0 || sa == 0)
		return s;
	for (unsigned shift = 0; shift < 24; shift += 8) {
		uint32_t dc = d >> shift & 255;
		uint32_t sc = s >> shift & 255;
		uint32_t c;

		/* Colors without alpha */
		if (da != 255)
			dc = dc * 255 / da;
		c = sa != 255 ? sc * 255 / sa : sc;
		c = blend(dc > 255 ? 255 : dc, c > 255 ? 255 : c, op);
		if (sa != 255)
			c = div255(c * sa);
		if (da != 255)
			c = div255(sc * (255 - da) + c * da);
		r |= (c > sa ? sa : c) << shift;
	}
	return r;
}

/** Combine color with a pixel.
 *
 * @param d Pixel
 * @param s Premultiplied color
 * @param cover How much of the pixel is covered (0 - 255)
 */
static inline uint32_t composite(uint32_t d, uint32_t s, uint32_t cover,
    vgfx_op_t op)
{
	switch (op) {
	case vgfx_op_source:
		return pixel_add(pixel_mul(d, 255 - cover),
		    pixel_mul(s, cover));
	case vgfx_op_clear:
		return pixel_mul(d, 255 - cover);
	case vgfx_op_add:
		return pixel_add(d, pixel_mul(s, cover));
	default:
		if (op != vgfx_op_over)
			s = blend_pixel(d, s, op);
		if (cover != 255)
			s = pixel_mul(s, cover);
		if ((s >> 24) == 255)
			return s;
		return pixel_add(s, pixel_mul(d, 255 - (s >> 24)));
	}
}

/** Paint pixels of one row. */
static void paint_span(void *arg, int y, int x, int n, const uint8_t *cover)
{
	source_t *src = (source_t *) arg;
	bitmap_t *bmp = src->bmp;
	size_t pos = (size_t) y * bmp->surface.stride + x;
	uint32_t *dp = bmp->surface.pixels + pos;
	const uint8_t *mask = src->use_mask ?
	    bmp->mask + (size_t) y * bmp->surface.width + x : NULL;
	uint32_t color = src->color;
	vgfx_point_t p;

	for (int i = 0; i < n; i++) {
		uint32_t c = cover[i];

		if (mask != NULL)
			c = div255(c * mask[i]);
		if (c == 0)
			continue;

		if (src->ramp != NULL || src->image != NULL) {
			/* Color of the center of the pixel */
			p.x = VGFX_FIX(x + i) + vgfx_fix_half;
			p.y = VGFX_FIX(y) + vgfx_fix_half;
			vgfx_matrix_transform(&src->inverse, &p, &p);
			color = src->image != NULL ? image_color(src, &p) :
			    gradient_color(src, &p);
			if (src->alpha != 255)
				color = pixel_mul(color, src->alpha);
		}

		dp[i] = composite(dp[i], color, c, src->op);
	}
}

/** Mask that is being made */
typedef struct {
	bitmap_t *bmp;
	/** Row for which nothing was received yet */
	int y;
} mask_t;

/** Erase rows of the mask up to the given one. */
static void mask_skip(mask_t *m, int y)
{
	int width = m->bmp->surface.width;

	for (; m->y < y; m->y++)
		memset(m->bmp->mask + (size_t) m->y * width, 0, width);
}

/** Multiply mask by coverage of one row. */
static void mask_span(void *arg, int y, int x, int n, const uint8_t *cover)
{
	mask_t *m = (mask_t *) arg;
	int width = m->bmp->surface.width;
	uint8_t *row = m->bmp->mask + (size_t) y * width;

	mask_skip(m, y);
	memset(row, 0, x);
	for (int i = 0; i < n; i++)
		row[x + i] = div255(row[x + i] * cover[i]);
	memset(row + x + n, 0, width - x - n);
	m->y = y + 1;
}

/** Limit rectangle to pixels touched by a path in device coordinates. */
static void limit_rect(const vgfx_path_t *path, vgfx_irect_t *r)
{
	vgfx_rect_t b;
	int v;

	vgfx_path_get_bounds(path, &b);

	v = b.p0.x >> vgfx_fix_shift;
	r->x0 = v > r->x0 ? v : r->x0;
	v = b.p0.y >> vgfx_fix_shift;
	r->y0 = v > r->y0 ? v : r->y0;
	/* One more pixel because of rounding */
	v = (b.p1.x >> vgfx_fix_shift) + 2;
	r->x1 = v < r->x1 ? v : r->x1;
	v = (b.p1.y >> vgfx_fix_shift) + 2;
	r->y1 = v < r->y1 ? v : r->y1;
}

/** Prepare mask for the current clipping path. */
static errno_t prepare_clip(bitmap_t *bmp, vgfx_clip_t *clip)
{
	size_t size = (size_t) bmp->surface.width * bmp->surface.height;
	const vgfx_irect_t all = {
		0, 0, bmp->surface.width, bmp->surface.height
	};
	errno_t rc;

	if (bmp->clip == clip)
		return EOK;

	vgfx_clip_release(bmp->clip);
	bmp->clip = NULL;
	bmp->bounds = all;
	if (clip == NULL)
		return EOK;

	if (bmp->mask == NULL) {
		bmp->mask = malloc(size);
		if (bmp->mask == NULL)
			return ENOMEM;
	}

	memset(bmp->mask, 255, size);
	for (vgfx_clip_t *c = clip; c != NULL; c = c->parent) {
		mask_t m = { .bmp = bmp, .y = 0 };

		limit_rect(c->path, &bmp->bounds);
		rc = vgfx_raster_path(c->path, NULL, c->rule, &all, mask_span,
		    &m);
		if (rc != EOK)
			return rc;
		mask_skip(&m, bmp->surface.height);
	}

	/* The mask can be used until a different clipping path is needed */
	++clip->refcnt;
	bmp->clip = clip;
	return EOK;
}

/** Fill path with prepared source of colors. */
static errno_t paint_path(bitmap_t *bmp, const vgfx_state_t *state,
    const vgfx_path_t *path, vgfx_fill_rule_t rule, source_t *src)
{
	errno_t rc;

	src->bmp = bmp;
	src->op = state->op;
	src->alpha = (uint32_t) ((int64_t) state->alpha * 255 +
	    vgfx_fix_half) >> vgfx_fix_shift;

	if (src->image != NULL || src->paint->kind != vgfx_paint_solid) {
		/* Nothing is visible if the area is reduced to a line */
		if (vgfx_matrix_invert(&state->ctm, &src->inverse) != EOK)
			return EOK;
	} else {
		src->color = pixel_mul(premultiply(src->paint->color),
		    src->alpha);
	}

	if (src->image == NULL && src->paint->kind != vgfx_paint_solid) {
		src->ramp = malloc(ramp_size * sizeof(uint32_t));
		if (src->ramp == NULL)
			return ENOMEM;
		make_ramp(src->paint, src->ramp);
	}

	rc = prepare_clip(bmp, state->clip);
	if (rc == EOK) {
		src->use_mask = state->clip != NULL;
		rc = vgfx_raster_path(path, &state->ctm, rule, &bmp->bounds,
		    paint_span, src);
	}

	free(src->ramp);
	return rc;
}

static errno_t bitmap_fill(void *arg, const vgfx_state_t *state,
    const vgfx_path_t *path, vgfx_fill_rule_t rule)
{
	source_t src = { .paint = &state->fill };

	return paint_path((bitmap_t *) arg, state, path, rule, &src);
}

static errno_t bitmap_stroke(void *arg, const vgfx_state_t *state,
    const vgfx_path_t *path)
{
	source_t src = { .paint = &state->stroke };
	vgfx_path_t *outline;
	errno_t rc;

	rc = vgfx_path_create(&outline);
	if (rc != EOK)
		return rc;

	rc = vgfx_stroke_to_path(path, &state->style,
	    vgfx_matrix_max_scale(&state->ctm), outline);
	if (rc == EOK) {
		rc = paint_path((bitmap_t *) arg, state, outline,
		    vgfx_fill_nonzero, &src);
	}

	vgfx_path_destroy(outline);
	return rc;
}

/** Find out how many pixels of an image fall to one pixel of the output. */
static int reduction(int64_t size, vgfx_fix_t length, vgfx_fix_t x,
    vgfx_fix_t y)
{
	/* Length in pixels with 8 bits after the point */
	int64_t out = (int64_t) vgfx_fix_hypot(x, y) * length >> 24;

	if (out < 256)
		out = 256;
	size = size * 256 / out;
	return size > 256 ? 256 : size;
}

/** Make image smaller, every new pixel is the average of old ones. */
static errno_t reduce_image(const vgfx_image_t *image, int nx, int ny,
    vgfx_image_t *small)
{
	uint32_t *pixels;

	small->width = (image->width + nx - 1) / nx;
	small->height = (image->height + ny - 1) / ny;
	small->stride = small->width;
	pixels = malloc((size_t) small->width * small->height *
	    sizeof(uint32_t));
	if (pixels == NULL)
		return ENOMEM;
	small->pixels = pixels;

	for (int y = 0; y < small->height; y++) {
		int y1 = (y + 1) * ny < image->height ? (y + 1) * ny :
		    image->height;

		for (int x = 0; x < small->width; x++) {
			int x1 = (x + 1) * nx < image->width ? (x + 1) * nx :
			    image->width;
			uint32_t sums[4] = { 0, 0, 0, 0 };
			uint32_t count = (x1 - x * nx) * (y1 - y * ny);

			for (int i = y * ny; i < y1; i++) {
				const uint32_t *p = image->pixels +
				    (size_t) i * image->stride;

				for (int j = x * nx; j < x1; j++) {
					sums[0] += p[j] & 255;
					sums[1] += p[j] >> 8 & 255;
					sums[2] += p[j] >> 16 & 255;
					sums[3] += p[j] >> 24;
				}
			}
			for (int i = 0; i < 4; i++)
				sums[i] = (sums[i] + count / 2) / count;
			*pixels++ = sums[3] << 24 | sums[2] << 16 |
			    sums[1] << 8 | sums[0];
		}
	}
	return EOK;
}

static errno_t bitmap_image(void *arg, const vgfx_state_t *state,
    const vgfx_image_t *image, const vgfx_rect_t *rect)
{
	source_t src = { .image = image, .image_rect = *rect };
	vgfx_image_t small;
	vgfx_path_t *path;
	int nx, ny;
	errno_t rc;

	/* Interpolation alone would skip most pixels of a big image */
	nx = reduction(image->width, rect->p1.x - rect->p0.x, state->ctm.a,
	    state->ctm.b);
	ny = reduction(image->height, rect->p1.y - rect->p0.y, state->ctm.c,
	    state->ctm.d);
	small.pixels = NULL;
	if (nx > 1 || ny > 1) {
		int w = image->width;
		int h = image->height;

		nx = nx < 1 ? 1 : nx;
		ny = ny < 1 ? 1 : ny;
		rc = reduce_image(image, nx, ny, &small);
		if (rc != EOK)
			return rc;
		/* The last pixels can be made of less of them */
		src.image = &small;
		src.image_rect.p1.x = vgfx_fix_sat(rect->p0.x +
		    ((int64_t) rect->p1.x - rect->p0.x) * small.width * nx /
		    w);
		src.image_rect.p1.y = vgfx_fix_sat(rect->p0.y +
		    ((int64_t) rect->p1.y - rect->p0.y) * small.height * ny /
		    h);
	}

	rc = vgfx_path_create(&path);
	if (rc != EOK) {
		free((void *) small.pixels);
		return rc;
	}

	rc = vgfx_path_rect(path, rect->p0.x, rect->p0.y,
	    vgfx_fix_sat((int64_t) rect->p1.x - rect->p0.x),
	    vgfx_fix_sat((int64_t) rect->p1.y - rect->p0.y));
	if (rc == EOK) {
		rc = paint_path((bitmap_t *) arg, state, path,
		    vgfx_fill_nonzero, &src);
	}

	vgfx_path_destroy(path);
	free((void *) small.pixels);
	return rc;
}

static void bitmap_destroy(void *arg)
{
	bitmap_t *bmp = (bitmap_t *) arg;

	vgfx_clip_release(bmp->clip);
	free(bmp->mask);
	free(bmp);
}

static const vgfx_backend_ops_t bitmap_ops = {
	.fill = bitmap_fill,
	.stroke = bitmap_stroke,
	.image = bitmap_image,
	.destroy = bitmap_destroy
};

/** Create graphics context that draws to memory.
 *
 * @param surface Pixels, which have to exist as long as the context
 * @param base Transformation from logical units to pixels or @c NULL
 * @param rctx Place to store pointer to new context
 * @return EOK on success, EINVAL if dimensions are not valid, ENOMEM if out
 *         of memory
 */
errno_t vgfx_bitmap_context_create(const vgfx_surface_t *surface,
    const vgfx_matrix_t *base, vgfx_context_t **rctx)
{
	bitmap_t *bmp;
	errno_t rc;

	if (surface->pixels == NULL || surface->width <= 0 ||
	    surface->height <= 0 || surface->width > INT16_MAX ||
	    surface->height > INT16_MAX || surface->stride < surface->width)
		return EINVAL;

	bmp = calloc(1, sizeof(bitmap_t));
	if (bmp == NULL)
		return ENOMEM;

	bmp->surface = *surface;
	bmp->bounds.x1 = surface->width;
	bmp->bounds.y1 = surface->height;

	rc = vgfx_context_create(&bitmap_ops, bmp, base, rctx);
	if (rc != EOK)
		bitmap_destroy(bmp);
	return rc;
}

/** @}
 */
