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

/** @addtogroup preview
 * @{
 */
/**
 * @file Files with pictures
 */

#include <errno.h>
#include <gfximage/image.h>
#include <macros.h>
#include <math.h>
#include <mem.h>
#include <stdio.h>
#include <stdlib.h>
#include <vgfx/context.h>
#include <vgfx/fix.h>
#include "server.h"

/** Read one picture of the file, the last one is kept. */
static errno_t load(document_t *document, size_t frame)
{
	gfximage_info_t info;
	gfximage_t image;
	errno_t rc;

	if (document->image.pixels != NULL && document->frame == frame)
		return EOK;
	rc = gfximage_decode(document->data, document->size, frame, &image,
	    &info);
	if (rc != EOK)
		return rc;
	gfximage_fini(&document->image);
	document->image = image;
	document->info = info;
	document->frame = frame;
	return EOK;
}

errno_t picture_start(document_t *document)
{
	errno_t rc = load(document, 0);

	if (rc != EOK)
		return rc;
	document->npages = max(document->info.frames, 1U);
	document->crops = calloc(document->npages, sizeof(crop_t));
	return document->crops != NULL ? EOK : ENOMEM;
}

/** Get size of the visible part of a picture. */
errno_t picture_size(document_t *document, size_t page, preview_page_t *size)
{
	crop_t *crop = &document->crops[page];

	if (crop->x1 == 0) {
		errno_t rc = load(document, page);

		if (rc != EOK)
			return rc;
		crop->x1 = document->image.width;
		crop->y1 = document->image.height;
	}
	size->width = crop->x1 - crop->x0;
	size->height = crop->y1 - crop->y0;
	return EOK;
}

errno_t picture_sizes(document_t *document, buffer_t *result)
{
	for (size_t i = 0; i < document->npages; i++) {
		preview_page_t page;
		errno_t rc = picture_size(document, i, &page);

		if (rc != EOK && i > 0) {
			/* Show at least what is not damaged */
			document->npages = i;
			break;
		}
		if (rc != EOK)
			return rc;
		buffer_add(result, &page, sizeof(page));
	}
	return EOK;
}

errno_t picture_render(document_t *document, const preview_render_t *what,
    vgfx_context_t *ctx)
{
	const crop_t *crop = &document->crops[what->page];
	const gfximage_t *image = &document->image;
	vgfx_image_t source;
	errno_t rc = load(document, what->page);

	if (rc != EOK)
		return rc;
	source = (vgfx_image_t) {
		.pixels = image->pixels + (size_t) crop->y0 * image->width +
		    crop->x0,
		.width = crop->x1 - crop->x0,
		.height = crop->y1 - crop->y0,
		.stride = image->width
	};
	return vgfx_draw_image(ctx, &source, 0, 0, VGFX_FIX(source.width),
	    VGFX_FIX(source.height));
}

errno_t picture_items(document_t *document, preview_items_t kind,
    buffer_t *result)
{
	const gfximage_info_t *info = &document->info;
	char text[64];

	if (kind != preview_items_info)
		return EOK;
	add_item(result, "Format", gfximage_format_name(info->format), 0,
	    SIZE_MAX, NULL);
	snprintf(text, sizeof(text), "%d x %d pixels", document->image.width,
	    document->image.height);
	add_item(result, "Size", text, 0, SIZE_MAX, NULL);
	if (info->depth != 0) {
		snprintf(text, sizeof(text), "%u bits per pixel%s",
		    info->depth, info->alpha ? ", can be transparent" : "");
		add_item(result, "Colors", text, 0, SIZE_MAX, NULL);
	}
	if (info->dpi_x != 0) {
		snprintf(text, sizeof(text), "%u x %u pixels per inch",
		    info->dpi_x, info->dpi_y);
		add_item(result, "Resolution", text, 0, SIZE_MAX, NULL);
	}
	return EOK;
}

/** Set visible part of a picture.
 *
 * @param rect Part in pixels of the whole picture or @c NULL to show everything
 */
errno_t picture_set_crop(document_t *document, size_t page, const double *rect)
{
	crop_t *crop = &document->crops[page];
	crop_t n;

	if (rect == NULL) {
		memset(crop, 0, sizeof(crop_t));
		return EOK;
	}
	for (int i = 0; i < 4; i++) {
		if (!(rect[i] >= 0) || rect[i] > 100000)
			return EINVAL;
	}
	n.x0 = floor(rect[0] + 0.5);
	n.y0 = floor(rect[1] + 0.5);
	n.x1 = floor(rect[2] + 0.5);
	n.y1 = floor(rect[3] + 0.5);
	if (load(document, page) != EOK || n.x0 >= n.x1 || n.y0 >= n.y1 ||
	    n.x1 > document->image.width || n.y1 > document->image.height)
		return EINVAL;
	*crop = n;
	return EOK;
}

/** Get picture as it is shown, without scaling. */
errno_t picture_get(document_t *document, size_t page, int rotate,
    gfximage_t *result)
{
	const crop_t *crop = &document->crops[page];
	const gfximage_t *image = &document->image;
	int w = crop->x1 - crop->x0;
	int h = crop->y1 - crop->y0;
	bool turned = rotate % 180 != 0;
	errno_t rc = load(document, page);

	if (rc == EOK)
		rc = gfximage_create(turned ? h : w, turned ? w : h, result);
	if (rc != EOK)
		return rc;
	for (int y = 0; y < h; y++) {
		const uint32_t *src = image->pixels + (size_t) (y + crop->y0) *
		    image->width + crop->x0;

		for (int x = 0; x < w; x++) {
			size_t pos;

			switch (rotate) {
			case 90:
				pos = (size_t) x * h + h - 1 - y;
				break;
			case 180:
				pos = (size_t) (h - 1 - y) * w + w - 1 - x;
				break;
			case 270:
				pos = (size_t) (w - 1 - x) * h + y;
				break;
			default:
				pos = (size_t) y * w + x;
			}
			result->pixels[pos] = src[x];
		}
	}
	return EOK;
}

/** @}
 */
