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

/** @addtogroup libimagefx
 * @{
 */
/**
 * @file Pictures, a tree of filters with sources in its leaves
 */

#include <macros.h>
#include <math.h>
#include <mem.h>
#include <stdlib.h>
#include <str.h>
#include "../private/imagefx.h"

static uint64_t hash_add(uint64_t hash, const void *data, size_t size)
{
	const uint8_t *bytes = data;

	/* FNV-1a */
	for (size_t i = 0; i < size; i++)
		hash = (hash ^ bytes[i]) * 0x100000001b3;
	return hash;
}

/** Create a picture from pixels.
 *
 * @param pixels Pixels, they belong to the new picture after success
 * @param info Information about the file or @c NULL
 * @param path Path of the file or @c NULL
 * @param rimage Place to store the picture
 * @return EOK on success or ENOMEM
 */
errno_t ifx_image_create(gfximage_t *pixels, const gfximage_info_t *info,
    const char *path, ifx_image_t **rimage)
{
	static atomic_uint last;
	ifx_image_t *image = calloc(1, sizeof(ifx_image_t));
	ifx_source_t *source = calloc(1, sizeof(ifx_source_t));
	size_t count = (size_t) pixels->width * pixels->height;
	unsigned number = atomic_fetch_add(&last, 1);

	if (image == NULL || source == NULL)
		goto error;
	if (path != NULL && (source->path = str_dup(path)) == NULL)
		goto error;
	if (info != NULL)
		source->info = *info;
	source->levels[0] = *pixels;
	source->nlevels = 1;
	source->opaque = true;
	for (size_t i = 0; i < count && source->opaque; i++)
		source->opaque = pixels->pixels[i] >> 24 == 0xff;

	atomic_store(&image->refs, 1);
	image->hash = hash_add(0xcbf29ce484222325, &number, sizeof(number));
	image->width = pixels->width;
	image->height = pixels->height;
	image->source = source;
	memset(pixels, 0, sizeof(*pixels));
	*rimage = image;
	return EOK;
error:
	free(source);
	free(image);
	return ENOMEM;
}

ifx_image_t *ifx_image_ref(ifx_image_t *image)
{
	atomic_fetch_add(&image->refs, 1);
	return image;
}

void ifx_image_unref(ifx_image_t *image)
{
	/* Chains can be long, therefore there is no recursion for inputs */
	while (image != NULL && atomic_fetch_sub(&image->refs, 1) == 1) {
		ifx_image_t *input = image->input;

		ifx_image_unref(image->second);
		ifx_params_unref(image->params);
		if (image->source != NULL) {
			for (int i = 0; i < image->source->nlevels; i++)
				gfximage_fini(&image->source->levels[i]);
			free(image->source->path);
			free(image->source);
		}
		free(image);
		image = input;
	}
}

/** Get the size of a picture if everything is in another scale. */
void ifx_size_at(const ifx_image_t *image, double scale, int *w, int *h)
{
	if (image->source != NULL) {
		*w = max((int) (image->width * scale + 0.5), 1);
		*h = max((int) (image->height * scale + 0.5), 1);
		return;
	}
	ifx_size_at(image->input, scale, w, h);
	if (image->params->filter->ops->size != NULL) {
		image->params->filter->ops->size(image->params, scale, *w, *h,
		    w, h);
	}
}

/** Prepare the other picture of a filter with parameter fit. */
static errno_t get_second(ifx_image_t *input, const ifx_params_t *params,
    ifx_image_t **rsecond)
{
	const ifx_filter_t *filter = params->filter;

	*rsecond = NULL;
	for (size_t i = 0; i < filter->nparams; i++) {
		ifx_image_t *image = params->values[i].image;
		int fit = ifx_param_find(filter, "fit");

		if (filter->params[i].type != ifx_picture)
			continue;
		if (image == NULL)
			return EINVAL;
		if (fit >= 0 && params->values[fit].list[0] == 1 &&
		    (image->width != input->width ||
		    image->height != input->height)) {
			double size[] = { input->width, input->height };

			return ifx_apply(image, "resize", size, 2, rsecond);
		}
		*rsecond = ifx_image_ref(image);
	}
	return EOK;
}

/** Apply a filter. Nothing is computed until pixels are needed.
 *
 * @param input Picture, it does not change
 * @param params Filter and its parameters, they must not be changed any more
 * @param rimage Place to store new picture
 * @return EOK on success, EINVAL if a parameter is missing or ELIMIT if the
 *         result would be too large
 */
errno_t ifx_image_apply(ifx_image_t *input, ifx_params_t *params,
    ifx_image_t **rimage)
{
	const ifx_filter_t *filter = params->filter;
	ifx_image_t *image;
	errno_t rc;

	if (input->depth >= ifx_max_depth)
		return ELIMIT;
	image = calloc(1, sizeof(ifx_image_t));
	if (image == NULL)
		return ENOMEM;
	atomic_store(&image->refs, 1);
	image->input = ifx_image_ref(input);
	image->params = ifx_params_ref(params);
	image->depth = input->depth + 1;
	rc = get_second(input, params, &image->second);
	if (rc == EOK) {
		if (image->second != NULL) {
			image->depth = max(image->depth, image->second->depth +
			    1);
		}
		ifx_size_at(image, 1, &image->width, &image->height);
		if (image->depth > ifx_max_depth || image->width > ifx_max_side ||
		    image->height > ifx_max_side ||
		    (int64_t) image->width * image->height > ifx_max_pixels)
			rc = ELIMIT;
	}
	if (rc != EOK) {
		ifx_image_unref(image);
		return rc;
	}

	image->hash = hash_add(input->hash, filter->id, str_size(filter->id));
	for (size_t i = 0; i < filter->nparams; i++) {
		const ifx_value_t *value = &params->values[i];

		image->hash = hash_add(image->hash, &value->count,
		    sizeof(value->count));
		image->hash = hash_add(image->hash, value->list, value->count *
		    sizeof(double));
	}
	if (image->second != NULL) {
		image->hash = hash_add(image->hash, &image->second->hash,
		    sizeof(uint64_t));
	}
	*rimage = image;
	return EOK;
}

void ifx_image_size(const ifx_image_t *image, int *width, int *height)
{
	*width = image->width;
	*height = image->height;
}

/** Get the original picture. */
ifx_image_t *ifx_image_source(ifx_image_t *image)
{
	while (image->input != NULL)
		image = image->input;
	return image;
}

/** Get the path of the original or @c NULL. */
const char *ifx_image_path(const ifx_image_t *image)
{
	return ifx_image_source((ifx_image_t *) image)->source->path;
}

/** Get information about the file of the original. */
const gfximage_info_t *ifx_image_info(const ifx_image_t *image)
{
	return &ifx_image_source((ifx_image_t *) image)->source->info;
}

/** @}
 */
