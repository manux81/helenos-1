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

/** @addtogroup libpdf
 * @{
 */
/**
 * @file Pictures of documents
 */

#include <gfximage/image.h>
#include <math.h>
#include <mem.h>
#include <stdlib.h>
#include <str.h>
#include <vgfx/context.h>
#include <vgfx/fix.h>
#include <vgfx/path.h>
#include "../private/draw.h"
#include "../private/font.h"
#include "../private/object.h"

enum {
	max_size = 65535,
	max_level = 2
};

/** Decoded samples of a picture */
typedef struct {
	uint8_t *data;
	size_t size;
	int width;
	int height;
	unsigned bits;
	unsigned comps;
	const space_t *space;
	double decode[max_comps * 2];
	/** Only shape of an area */
	bool stencil;
	/** Range of colors that are transparent */
	bool has_key;
	int key[max_comps * 2];
} samples_t;

/** Get samples as they are in the document. */
static bool load_samples(interp_t *it, const obj_t *dict,
    const obj_t *resources, uint8_t *raw, size_t raw_size, samples_t *s)
{
	pdf_doc_t *doc = it->doc;
	const obj_t *space = dict_get2(doc, dict, "ColorSpace", "CS");
	const obj_t *decode = dict_get2(doc, dict, "Decode", "D");
	const obj_t *stencil = dict_get2(doc, dict, "ImageMask", "IM");
	const obj_t *mask = dict_get(doc, dict, "Mask");
	obj_t *parms = &null_obj;
	filter_t filter;
	size_t count;
	errno_t rc;

	memset(s, 0, sizeof(*s));
	s->width = obj_int_value(dict_get2(doc, dict, "Width", "W"), 0);
	s->height = obj_int_value(dict_get2(doc, dict, "Height", "H"), 0);
	s->bits = obj_int_value(dict_get2(doc, dict, "BitsPerComponent",
	    "BPC"), 8);
	s->stencil = stencil->type == obj_bool && stencil->num != 0;
	if (raw != NULL)
		rc = filter_data(doc, dict, raw, raw_size, &s->data, &s->size,
		    &filter, &parms);
	else
		rc = stream_image(doc, dict, &s->data, &s->size, &filter,
		    &parms);
	if (rc != EOK)
		return false;
	if (s->width < 1 || s->height < 1 || s->width > max_size ||
	    s->height > max_size)
		goto error;

	if (s->stencil) {
		s->bits = 1;
		s->comps = 1;
	} else if (space->type != obj_null) {
		s->space = space_load(doc, space, resources, &it->pool);
	}

	if (filter == filter_jpx || filter == filter_jbig2) {
		it->draw->missing |= filter == filter_jpx ? pdf_missing_jpx :
		    pdf_missing_jbig2;
		goto error;
	}
	if (filter == filter_jpeg) {
		uint8_t *pixels;
		int w, h, n;

		if (gfximage_jpeg_samples(s->data, s->size, dict_int(doc,
		    parms, "ColorTransform", -1), &w, &h, &n, &pixels) != EOK)
			goto error;
		free(s->data);
		s->data = pixels;
		s->size = (size_t) w * h * n;
		s->width = w;
		s->height = h;
		s->bits = 8;
		s->comps = n;
		if (s->space == NULL || s->space->comps != (unsigned) n)
			s->space = space_device(n);
	} else if (filter == filter_ccitt) {
		uint8_t *pixels;
		int columns = dict_int(doc, parms, "Columns", 1728);
		const obj_t *black = dict_get(doc, parms, "BlackIs1");
		const obj_t *align = dict_get(doc, parms, "EncodedByteAlign");
		int rows;

		if (gfximage_ccitt(s->data, s->size, dict_int(doc, parms, "K",
		    0), columns, s->height, align->type == obj_bool &&
		    align->num != 0 ? gfximage_ccitt_align : 0, &pixels,
		    &rows) != EOK)
			goto error;
		free(s->data);
		s->data = pixels;
		s->size = ((size_t) columns + 7) / 8 * rows;
		s->width = columns;
		s->bits = 1;
		if (black->type != obj_bool || black->num == 0) {
			for (size_t i = 0; i < s->size; i++)
				pixels[i] = ~pixels[i];
		}
	}
	if (!s->stencil) {
		if (s->space == NULL || s->space->kind == space_pattern)
			s->space = space_device(1);
		s->comps = s->space->comps;
	}
	if (s->bits != 1 && s->bits != 2 && s->bits != 4 && s->bits != 8 &&
	    s->bits != 16)
		goto error;

	count = get_nums(doc, decode, s->decode, max_comps * 2);
	for (size_t i = count / 2; i < s->comps; i++) {
		s->decode[i * 2] = 0;
		s->decode[i * 2 + 1] = 1;
		if (s->space == NULL)
			continue;
		if (s->space->kind == space_indexed) {
			s->decode[i * 2 + 1] = (1u << s->bits) - 1;
		} else if (s->space->kind == space_lab) {
			s->decode[i * 2] = i == 0 ? 0 :
			    s->space->range[i * 2 - 2];
			s->decode[i * 2 + 1] = i == 0 ? 100 :
			    s->space->range[i * 2 - 1];
		}
	}
	if (mask->type == obj_array && mask->count >= s->comps * 2) {
		s->has_key = true;
		for (size_t i = 0; i < s->comps * 2; i++)
			s->key[i] = obj_num(array_get(doc, mask, i));
	}
	return true;
error:
	free(s->data);
	s->data = NULL;
	return false;
}

/** Get one sample of a row. */
static inline unsigned get_sample(const uint8_t *row, size_t i, unsigned bits)
{
	switch (bits) {
	case 8:
		return row[i];
	case 16:
		return row[i * 2] << 8 | row[i * 2 + 1];
	default:
		return row[i * bits / 8] >> (8 - bits - i * bits % 8) &
		    ((1u << bits) - 1);
	}
}

static inline uint32_t premultiply(uint32_t color, uint32_t a)
{
	if (a == 255)
		return color | 0xff000000;
	return a << 24 | ((color >> 16 & 255) * a / 255) << 16 |
	    ((color >> 8 & 255) * a / 255) << 8 | (color & 255) * a / 255;
}

/** Make picture for drawing.
 *
 * Every pixel is the average of nx x ny pixels of the original.
 *
 * @param color Color of a stencil
 */
static uint32_t *make_pixels(interp_t *it, const samples_t *s, int nx, int ny,
    uint32_t color, int *rwidth, int *rheight)
{
	const int width = (s->width + nx - 1) / nx;
	const int height = (s->height + ny - 1) / ny;
	const size_t stride = ((size_t) s->width * s->comps * s->bits + 7) / 8;
	const unsigned max = (1u << s->bits) - 1;
	const bool indexed = s->space != NULL &&
	    (s->space->kind == space_indexed);
	/* Averages are computed from colors or from samples */
	const unsigned n = indexed ? 3 : s->comps;
	const bool direct = s->space != NULL && s->space->kind == space_rgb;
	uint32_t *pixels = malloc((size_t) width * height * sizeof(uint32_t));
	uint32_t *sums = malloc((size_t) width * (n + 1) * sizeof(uint32_t));
	uint32_t *table = NULL;
	double last[max_comps];
	uint32_t last_color = 0;
	bool has_last = false;

	if (pixels == NULL || sums == NULL)
		goto error;
	/* Colors of all values of one component */
	if (s->comps == 1 && !s->stencil) {
		unsigned count = s->bits < 8 ? 1u << s->bits : 256;

		table = malloc(count * sizeof(uint32_t));
		if (table == NULL)
			goto error;
		for (unsigned i = 0; i < count; i++) {
			double v[max_comps] = { s->decode[0] + i *
			    (s->decode[1] - s->decode[0]) / (count - 1) };

			table[i] = space_color(s->space, v);
		}
	}

	for (int y = 0; y < height; y++) {
		uint32_t *out = pixels + (size_t) y * width;
		int rows = 0;

		if (y % 16 == 0 && cancelled(it))
			goto error;
		memset(sums, 0, (size_t) width * (n + 1) * sizeof(uint32_t));
		for (int sy = y * ny; sy < (y + 1) * ny && sy < s->height;
		    sy++) {
			const uint8_t *row = s->data + sy * stride;

			/* The rest of the data is missing */
			if ((sy + 1) * stride > s->size)
				break;
			++rows;
			for (int x = 0; x < s->width; x++) {
				uint32_t *sum = sums + (size_t) (x / nx) *
				    (n + 1);
				bool visible = !s->has_key;
				unsigned v = 0;

				for (unsigned i = 0; i < s->comps; i++) {
					v = get_sample(row, (size_t) x *
					    s->comps + i, s->bits);
					if (s->has_key && ((int) v <
					    s->key[i * 2] || (int) v >
					    s->key[i * 2 + 1]))
						visible = true;
					if (!indexed)
						sum[i] += s->bits == 16 ?
						    v >> 8 : v;
				}
				if (indexed) {
					uint32_t c = table[v & 255];

					sum[0] += c >> 16 & 255;
					sum[1] += c >> 8 & 255;
					sum[2] += c & 255;
				}
				sum[n] += visible ? 1 : 0;
			}
		}
		for (int x = 0; x < width; x++) {
			const uint32_t *sum = sums + (size_t) x * (n + 1);
			int cols = (x + 1) * nx <= s->width ? nx :
			    s->width - x * nx;
			uint32_t count = cols * rows;
			uint32_t alpha;
			uint32_t c;

			if (count == 0) {
				out[x] = 0;
				continue;
			}
			alpha = s->has_key ? sum[n] * 255 / count : 255;
			if (s->stencil) {
				alpha = sum[0] * 255 / count;
				if (s->decode[0] < s->decode[1])
					alpha = 255 - alpha;
				out[x] = premultiply(color, alpha);
				continue;
			}
			if (indexed) {
				c = ((sum[0] + count / 2) / count) << 16 |
				    ((sum[1] + count / 2) / count) << 8 |
				    (sum[2] + count / 2) / count;
			} else if (table != NULL && count == 1) {
				c = table[sum[0]];
			} else if (direct && s->bits >= 8 &&
			    s->decode[0] == 0 && s->decode[1] == 1) {
				c = ((sum[0] + count / 2) / count) << 16 |
				    ((sum[1] + count / 2) / count) << 8 |
				    (sum[2] + count / 2) / count;
			} else {
				double v[max_comps];
				const double top = (s->bits == 16 ? 255.0 :
				    max) * count;

				for (unsigned i = 0; i < s->comps; i++) {
					v[i] = s->decode[i * 2] + sum[i] *
					    (s->decode[i * 2 + 1] -
					    s->decode[i * 2]) / top;
				}
				/* Neighbors are often the same */
				if (!has_last || memcmp(last, v, s->comps *
				    sizeof(double)) != 0) {
					last_color = space_color(s->space, v);
					memcpy(last, v, s->comps *
					    sizeof(double));
					has_last = true;
				}
				c = last_color;
			}
			out[x] = premultiply(c, alpha);
		}
	}
	free(sums);
	free(table);
	*rwidth = width;
	*rheight = height;
	return pixels;
error:
	free(pixels);
	free(sums);
	free(table);
	return NULL;
}

/** Find out how many samples fall to one pixel of the output. */
static int reduction(int size, double out)
{
	double n = out < 1 ? size : size / out;

	return n < 1 ? 1 : n > 4096 ? 4096 : (int) n;
}

/** Load picture in gray that is the opacity of another one. */
static uint8_t *load_mask(interp_t *it, const obj_t *dict, bool stencil,
    double out_w, double out_h, int *rwidth, int *rheight)
{
	samples_t s;
	uint32_t *pixels;
	uint8_t *mask;
	size_t count;

	if (!load_samples(it, dict, &null_obj, NULL, 0, &s))
		return NULL;
	if (stencil && !s.stencil) {
		s.stencil = true;
		s.comps = 1;
	}
	pixels = make_pixels(it, &s, reduction(s.width, out_w),
	    reduction(s.height, out_h), 0, rwidth, rheight);
	free(s.data);
	if (pixels == NULL)
		return NULL;
	count = (size_t) *rwidth * *rheight;
	mask = malloc(count);
	for (size_t i = 0; mask != NULL && i < count; i++)
		mask[i] = stencil ? pixels[i] >> 24 : pixels[i] & 255;
	free(pixels);
	return mask;
}

/** Put opacity to a picture, the greater of both sizes is used. */
static bool join_mask(uint32_t **pixels, int *width, int *height,
    const uint8_t *mask, int mask_w, int mask_h)
{
	const int w = *width > mask_w ? *width : mask_w;
	const int h = *height > mask_h ? *height : mask_h;
	uint32_t *out = malloc((size_t) w * h * sizeof(uint32_t));

	if (out == NULL)
		return false;
	for (int y = 0; y < h; y++) {
		const uint32_t *src = *pixels +
		    (size_t) ((int64_t) y * *height / h) * *width;
		const uint8_t *m = mask +
		    (size_t) ((int64_t) y * mask_h / h) * mask_w;

		for (int x = 0; x < w; x++) {
			uint32_t c = src[(int64_t) x * *width / w];
			uint32_t a = m[(int64_t) x * mask_w / w];

			a = a * (c >> 24) / 255;
			out[(size_t) y * w + x] = premultiply(c, a);
		}
	}
	free(*pixels);
	*pixels = out;
	*width = w;
	*height = h;
	return true;
}

/** Draw picture to the unit square.
 *
 * @param dict Dictionary with parameters
 * @param raw Data of a picture inside of contents, they are freed, or @c NULL
 */
void image_draw(interp_t *it, const obj_t *dict, const obj_t *resources,
    uint8_t *raw, size_t raw_size)
{
	/* The unit is divided to more parts because of precision */
	enum { unit = 256 };
	const gstate_t *gs = &it->gs;
	const mat_t *m = &gs->ctm;
	const double scale = it->draw->scale;
	const double out_w = sqrt(m->a * m->a + m->b * m->b) * scale;
	const double out_h = sqrt(m->c * m->c + m->d * m->d) * scale;
	const double square[4] = { 0, 0, 1, 1 };
	const obj_t *smask = dict_get(it->doc, dict, "SMask");
	const obj_t *mask = dict_get(it->doc, dict, "Mask");
	vgfx_matrix_t t;
	vgfx_image_t image;
	uint32_t *pixels;
	samples_t s;
	int width, height;
	box_t box, all;

	if (!load_samples(it, dict, resources, raw, raw_size, &s)) {
		/* Show where something is missing */
		if (it->draw->missing != 0 && vgfx_save(it->ctx) == EOK) {
			vgfx_path_t *path;

			box_transform(m, square, &box);
			if (vgfx_path_create(&path) == EOK) {
				(void) vgfx_path_rect(path, fix(box.x0),
				    fix(box.y0), fix(box.x1 - box.x0),
				    fix(box.y1 - box.y0));
				vgfx_set_fill_color(it->ctx, 0x30808080);
				(void) vgfx_fill(it->ctx, path,
				    vgfx_fill_nonzero);
				vgfx_path_destroy(path);
			}
			(void) vgfx_restore(it->ctx);
		}
		return;
	}
	pixels = make_pixels(it, &s, reduction(s.width, out_w),
	    reduction(s.height, out_h), gs->fill.color, &width, &height);
	free(s.data);
	if (pixels == NULL)
		return;
	if (smask->type == obj_stream || mask->type == obj_stream) {
		bool stencil = smask->type != obj_stream;
		int mw, mh;
		uint8_t *alpha = load_mask(it, stencil ? mask : smask, stencil,
		    out_w, out_h, &mw, &mh);

		if (alpha != NULL)
			(void) join_mask(&pixels, &width, &height, alpha, mw,
			    mh);
		free(alpha);
	}

	image = (vgfx_image_t) { pixels, width, height, width };
	/* Rows start at the top */
	t = (vgfx_matrix_t) {
		fix(m->a / unit), fix(m->b / unit),
		fix(-m->c / unit), fix(-m->d / unit),
		fix(m->e + m->c), fix(m->f + m->d)
	};
	box_transform(m, square, &box);
	all = box;
	if (box_intersect(&box, &gs->clip) && vgfx_save(it->ctx) == EOK) {
		if (box.x0 > all.x0 || box.y0 > all.y0 || box.x1 < all.x1 ||
		    box.y1 < all.y1) {
			vgfx_path_t *path;

			if (vgfx_path_create(&path) == EOK) {
				(void) vgfx_path_rect(path, fix(box.x0),
				    fix(box.y0), fix(box.x1 - box.x0),
				    fix(box.y1 - box.y0));
				(void) vgfx_clip(it->ctx, path,
				    vgfx_fill_nonzero);
				vgfx_path_destroy(path);
			}
		}
		(void) vgfx_set_alpha(it->ctx, fix(gs->fill_alpha));
		(void) vgfx_set_op(it->ctx, gs->op);
		vgfx_transform(it->ctx, &t);
		(void) vgfx_draw_image(it->ctx, &image, 0, 0, VGFX_FIX(unit),
		    VGFX_FIX(unit));
		(void) vgfx_restore(it->ctx);
	}
	free(pixels);
}

/** @}
 */
