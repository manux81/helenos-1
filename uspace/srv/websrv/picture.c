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

/** @addtogroup websrv
 * @{
 */
/**
 * @file Pictures of pages
 */

/*
 * Pictures are decoded by libgfximage of the system. NetSurf keeps them in its
 * cache, forgets the pixels when they are not used and asks for them again.
 */

#include <adt/list.h>
#include <errno.h>
#include <gfximage/image.h>
#include <macros.h>
#include <mem.h>
#include <stdlib.h>
#include <str.h>
#include <string.h>
#include "server.h"
#include "svg.h"

#include "content/content_factory.h"
#include "content/content_protected.h"
#include "content/llcache.h"
#include "desktop/bitmap.h"
#include "image/image_cache.h"
#include "netsurf/bitmap.h"

enum {
	/** Greatest number of pixels of one picture */
	max_pixels = 64 * 1024 * 1024,
	/** Bytes of pixels of all pictures, the oldest ones are freed */
	max_memory = 24 * 1024 * 1024
};

/** Pictures with pixels, the last used one is the first */
static LIST_INITIALIZE(used);
static size_t used_memory;

static void forget_pixels(struct bitmap *b)
{
	if (b->source != NULL && b->pixels != NULL) {
		used_memory -= (size_t) b->stored_width * b->stored_height *
		    sizeof(uint32_t);
		list_remove(&b->link);
	}
	free(b->pixels);
	b->pixels = NULL;
}

/** Make a smaller picture, every pixel is an average of the original ones. */
static uint32_t *shrink(const uint32_t *pixels, int width, int height, int w,
    int h)
{
	uint32_t *out = malloc((size_t) w * h * sizeof(uint32_t));

	if (out == NULL)
		return NULL;
	for (int y = 0; y < h; y++) {
		int y0 = (int64_t) y * height / h;
		int y1 = max((int) ((int64_t) (y + 1) * height / h), y0 + 1);

		for (int x = 0; x < w; x++) {
			int x0 = (int64_t) x * width / w;
			int x1 = max((int) ((int64_t) (x + 1) * width / w),
			    x0 + 1);
			uint32_t a = 0, r = 0, g = 0, b = 0;
			uint32_t n = (x1 - x0) * (y1 - y0);

			for (int sy = y0; sy < y1; sy++) {
				const uint32_t *p = pixels +
				    (size_t) sy * width;

				for (int sx = x0; sx < x1; sx++) {
					a += p[sx] >> 24;
					r += p[sx] >> 16 & 255;
					g += p[sx] >> 8 & 255;
					b += p[sx] & 255;
				}
			}
			out[(size_t) y * w + x] = (a / n) << 24 |
			    (r / n) << 16 | (g / n) << 8 | b / n;
		}
	}
	return out;
}

/** Pixels of a picture are used now. */
static void remember_pixels(struct bitmap *b)
{
	list_prepend(&b->link, &used);
	used_memory += (size_t) b->stored_width * b->stored_height *
	    sizeof(uint32_t);
	while (used_memory > max_memory && list_last(&used) != &b->link)
		forget_pixels(list_get_instance(list_last(&used),
		    struct bitmap, link));
}

/** Draw a picture made of lines, it is sharp only in the right size. */
static bool prepare_svg(struct bitmap *b, int width, int height)
{
	uint32_t *pixels;

	if (b->pixels != NULL && b->asked_width == width &&
	    b->asked_height == height) {
		list_remove(&b->link);
		list_prepend(&b->link, &used);
		return true;
	}
	forget_pixels(b);
	b->asked_width = width;
	b->asked_height = height;
	trace_begin(port_work_picture, NULL);
	if (svg_render(b->svg, &width, &height, &pixels) == EOK) {
		b->pixels = pixels;
		b->stored_width = width;
		b->stored_height = height;
		b->opaque = false;
		remember_pixels(b);
	}
	trace_end();
	return b->pixels != NULL;
}

/** Decode a picture when it is really drawn.
 *
 * Only pixels for the given size are kept. Photos are usually several times
 * larger than their place on the page.
 *
 * @return @c false if there is nothing to draw
 */
bool picture_prepare(struct bitmap *b, int width, int height)
{
	gfximage_info_t info;
	gfximage_t image;
	const uint8_t *data;
	size_t size;

	if (b->source == NULL)
		return b->pixels != NULL;
	if (b->svg != NULL)
		return prepare_svg(b, width, height);
	width = min(width, b->width);
	height = min(height, b->height);
	if (b->pixels != NULL && b->stored_width >= width &&
	    b->stored_height >= height) {
		list_remove(&b->link);
		list_prepend(&b->link, &used);
		return true;
	}
	if (b->failed)
		return false;
	forget_pixels(b);
	data = content__get_source_data(b->source, &size);
	trace_begin(port_work_picture, nsurl_access(content_get_url(
	    b->source)));
	if (data == NULL || size == 0 || gfximage_decode_small(data, size,
	    width, height, &image, &info) != EOK) {
		b->failed = true;
		trace_end();
		return false;
	}
	b->opaque = !info.alpha;
	if (image.width > width * 5 / 4 && image.height > height) {
		uint32_t *pixels = shrink(image.pixels, image.width,
		    image.height, width, height);

		if (pixels != NULL) {
			gfximage_fini(&image);
			image.pixels = pixels;
			image.width = width;
			image.height = height;
		}
	}
	trace_end();
	b->pixels = image.pixels;
	b->stored_width = image.width;
	b->stored_height = image.height;
	remember_pixels(b);
	return true;
}

static void *picture_create(int width, int height, enum gui_bitmap_flags flags)
{
	struct bitmap *b;

	if (width <= 0 || height <= 0 || height > max_pixels / width)
		return NULL;
	b = calloc(1, sizeof(struct bitmap));
	if (b == NULL)
		return NULL;
	b->pixels = calloc((size_t) width * height, sizeof(uint32_t));
	if (b->pixels == NULL) {
		free(b);
		return NULL;
	}
	b->width = b->stored_width = width;
	b->height = b->stored_height = height;
	b->opaque = (flags & BITMAP_OPAQUE) != 0;
	return b;
}

static void picture_destroy(void *arg)
{
	struct bitmap *b = arg;

	forget_pixels(b);
	svg_close(b->svg);
	free(b);
}

static void picture_set_opaque(void *arg, bool opaque)
{
	struct bitmap *b = arg;

	b->opaque = opaque;
}

static bool picture_get_opaque(void *arg)
{
	struct bitmap *b = arg;

	return b->opaque;
}

static unsigned char *picture_get_buffer(void *arg)
{
	struct bitmap *b = arg;

	(void) picture_prepare(b, b->width, b->height);
	return (unsigned char *) b->pixels;
}

static size_t picture_get_rowstride(void *arg)
{
	struct bitmap *b = arg;

	return (size_t) b->width * sizeof(uint32_t);
}

static int picture_get_width(void *arg)
{
	struct bitmap *b = arg;

	return b->width;
}

static int picture_get_height(void *arg)
{
	struct bitmap *b = arg;

	return b->height;
}

static void picture_modified(void *arg)
{
	(void) arg;
}

/** Draw a small picture of a page, the history uses it. */
static nserror picture_render(struct bitmap *b, struct hlcache_handle *page)
{
	plot_target_t target;
	struct redraw_context ctx = {
		.interactive = false,
		.background_images = true,
		.plot = &plot_table,
		.priv = &target
	};

	if (plot_begin_bitmap(&target, b->pixels, b->width, b->height) != EOK)
		return NSERROR_NOMEM;
	for (size_t i = 0; i < (size_t) b->width * b->height; i++)
		b->pixels[i] = 0xffffffff;
	(void) content_scaled_redraw(page, b->width, b->height, &ctx);
	plot_end(&target);
	return NSERROR_OK;
}

struct gui_bitmap_table picture_table = {
	.create = picture_create,
	.destroy = picture_destroy,
	.set_opaque = picture_set_opaque,
	.get_opaque = picture_get_opaque,
	.get_buffer = picture_get_buffer,
	.get_rowstride = picture_get_rowstride,
	.get_width = picture_get_width,
	.get_height = picture_get_height,
	.modified = picture_modified,
	.render = picture_render
};

static bool is_svg(struct content *c)
{
	const char *type = lwc_string_data(c->mime_type);

	return strstr(type, "svg") != NULL;
}

/** Create a picture whose pixels are decoded later. */
static struct bitmap *create_later(struct content *c)
{
	struct bitmap *b;
	const uint8_t *data;
	size_t size;

	data = content__get_source_data(c, &size);
	if (data == NULL || size == 0)
		return NULL;
	b = calloc(1, sizeof(struct bitmap));
	if (b == NULL)
		return NULL;
	b->source = c;
	if (is_svg(c)) {
		if (svg_open((const char *) data, size, &b->svg) != EOK) {
			free(b);
			return NULL;
		}
		svg_size(b->svg, &b->width, &b->height);
		return b;
	}
	if (gfximage_size(data, size, &b->width, &b->height) != EOK) {
		gfximage_t image;

		if (gfximage_decode(data, size, 0, &image, NULL) != EOK) {
			free(b);
			return NULL;
		}
		b->width = image.width;
		b->height = image.height;
		gfximage_fini(&image);
	}
	return b;
}

static nserror content_create(const content_handler *handler,
    lwc_string *type, const struct http_parameter *params,
    struct llcache_handle *data, const char *charset, bool quirks,
    struct content **rcontent)
{
	struct content *c = calloc(1, sizeof(struct content));
	nserror ret;

	if (c == NULL)
		return NSERROR_NOMEM;
	ret = content__init(c, handler, type, params, data, charset, quirks);
	if (ret != NSERROR_OK) {
		free(c);
		return ret;
	}
	*rcontent = c;
	return NSERROR_OK;
}

static bool content_complete(struct content *c)
{
	struct bitmap *b = create_later(c);

	if (b == NULL) {
		content_broadcast_error(c, NSERROR_INVALID,
		    "The picture cannot be read");
		return false;
	}
	c->width = b->width;
	c->height = b->height;
	if (image_cache_add(c, b, create_later) != NSERROR_OK) {
		picture_destroy(b);
		return false;
	}
	content_set_ready(c);
	content_set_done(c);
	content_set_status(c, "");
	return true;
}

static nserror clone_picture(const struct content *old, struct content **rnew)
{
	struct content *c = calloc(1, sizeof(struct content));
	nserror ret;

	if (c == NULL)
		return NSERROR_NOMEM;
	ret = content__clone(old, c);
	if (ret == NSERROR_OK && (old->status == CONTENT_STATUS_READY ||
	    old->status == CONTENT_STATUS_DONE) && !content_complete(c))
		ret = NSERROR_CLONE_FAILED;
	if (ret != NSERROR_OK) {
		content_destroy(c);
		return ret;
	}
	*rnew = c;
	return NSERROR_OK;
}

static const content_handler picture_handler = {
	.create = content_create,
	.data_complete = content_complete,
	.clone = clone_picture,
	.destroy = image_cache_destroy,
	.redraw = image_cache_redraw,
	.get_internal = image_cache_get_internal,
	.type = image_cache_content_type,
	.is_opaque = image_cache_is_opaque,
	.no_share = false
};

static const char *picture_types[] = {
	"image/png",
	"image/x-png",
	"image/jpeg",
	"image/jpg",
	"image/pjpeg",
	"image/gif",
	"image/bmp",
	"image/x-bmp",
	"image/x-ms-bmp",
	"image/tiff",
	"image/svg",
	"image/svg+xml"
};

/** Say to NetSurf which pictures can be shown. */
nserror picture_init(void)
{
	static const bitmap_fmt_t format = {
		.layout = BITMAP_LAYOUT_ARGB8888,
		.pma = true
	};

	nserror ret = NSERROR_OK;

	bitmap_set_format(&format);
	for (size_t i = 0; i < ARRAY_SIZE(picture_types) &&
	    ret == NSERROR_OK; i++)
		ret = content_factory_register_handler(picture_types[i],
		    &picture_handler);
	return ret;
}

/** @}
 */
