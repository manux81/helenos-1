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
 * @file Effects
 */

#pragma GCC optimize("O3")

#include <macros.h>
#include <math.h>
#include <mem.h>
#include <stdlib.h>
#include "../private/imagefx.h"

enum {
	/** Size of the picture whose histogram is used */
	sample_size = 256,
	tones = 256
};

static inline float lightness(ifx_v4_t c)
{
	return 0.299f * c[0] + 0.587f * c[1] + 0.114f * c[2];
}

static inline float smooth(float low, float high, float x)
{
	float t = high > low ? ifx_clampf((x - low) / (high - low), 0, 1) :
	    x >= high ? 1 : 0;

	return t * t * (3 - 2 * t);
}

/*
 * Edges and relief
 */

/** Use lightness of eight neighbours of each pixel. */
static bool relief(ifx_worker_t *worker, const ifx_node_t *node,
    ifx_buf_t *buf, bool emboss)
{
	double angle = emboss ? ifx_num(node, 1) * M_PI / 180 : 0;
	float amount = ifx_num(node, 0);
	float ax = cos(angle) * amount / 4;
	float ay = sin(angle) * amount / 4;
	float *light;
	ifx_buf_t in;
	int w = buf->w + 2;

	if (!ifx_eval_around(worker, node->in, ifx_edge_repeat, false, false,
	    &in, buf->x - 1, buf->y - 1, w, buf->h + 2))
		return false;
	light = malloc((size_t) w * (buf->h + 2) * sizeof(float));
	if (light == NULL) {
		worker->rc = ENOMEM;
		ifx_buf_fini(worker, &in);
		return false;
	}
	for (int i = 0; i < in.w * in.h; i++)
		light[i] = lightness(in.px[i]);

	for (int y = 0; y < buf->h; y++) {
		const float *a = light + (size_t) w * y;
		const float *b = a + w;
		const float *c = b + w;

		for (int x = 0; x < buf->w; x++, a++, b++, c++) {
			float dx = a[2] + 2 * b[2] + c[2] - a[0] - 2 * b[0] -
			    c[0];
			float dy = c[0] + 2 * c[1] + c[2] - a[0] - 2 * a[1] -
			    a[2];
			float v = emboss ? 0.5f + dx * ax + dy * ay :
			    sqrtf(dx * dx + dy * dy) * amount / 4;
			ifx_v4_t out = ifx_set1(ifx_clampf(v, 0, 1));

			out[3] = in.px[(size_t) w * (y + 1) + x + 1][3];
			buf->px[(size_t) buf->w * y + x] = out;
		}
	}
	buf->opaque = in.opaque;
	free(light);
	ifx_buf_fini(worker, &in);
	return true;
}

static bool edges_run(ifx_worker_t *worker, const ifx_node_t *node,
    ifx_buf_t *buf)
{
	return relief(worker, node, buf, false);
}

static bool emboss_run(ifx_worker_t *worker, const ifx_node_t *node,
    ifx_buf_t *buf)
{
	return relief(worker, node, buf, true);
}

/*
 * Pixelation
 */

static bool pixelate_run(ifx_worker_t *worker, const ifx_node_t *node,
    ifx_buf_t *buf)
{
	double size = max(ifx_num(node, 0) * node->scale, 1);
	int first_x = buf->x / size;
	int first_y = buf->y / size;
	int last_x = (buf->x + buf->w - 1) / size;
	int last_y = (buf->y + buf->h - 1) / size;
	int left = first_x * size;
	int top = first_y * size;
	int right = min((int) ((last_x + 1) * size) + 1, node->w);
	int bottom = min((int) ((last_y + 1) * size) + 1, node->h);
	ifx_buf_t in;

	if (!ifx_eval(worker, node->in, &in, left, top, right - left, bottom -
	    top))
		return false;
	ifx_convert(&in, true, true);
	for (int j = first_y; j <= last_y; j++) {
		int y0 = j * size;
		int y1 = ifx_clamp((j + 1) * size, y0 + 1, bottom);

		for (int i = first_x; i <= last_x; i++) {
			int x0 = i * size;
			int x1 = ifx_clamp((i + 1) * size, x0 + 1, right);
			ifx_v4_t sum = ifx_set1(0);

			for (int y = y0; y < y1; y++) {
				const ifx_v4_t *row = in.px + (size_t) in.w *
				    (y - top) - left;

				for (int x = x0; x < x1; x++)
					sum += row[x];
			}
			sum *= ifx_set1(1.0f / ((x1 - x0) * (y1 - y0)));
			for (int y = max(y0, buf->y); y < min(y1 + 1, buf->y +
			    buf->h); y++) {
				ifx_v4_t *row = buf->px + (size_t) buf->w *
				    (y - buf->y) - buf->x;

				for (int x = max(x0, buf->x); x < min(x1 + 1,
				    buf->x + buf->w); x++)
					row[x] = sum;
			}
		}
	}
	buf->linear = true;
	buf->premult = true;
	buf->opaque = in.opaque;
	ifx_buf_fini(worker, &in);
	return true;
}

/*
 * Vignette
 */

static void vignette_point(const ifx_node_t *node, ifx_buf_t *buf)
{
	float intensity = ifx_num(node, 0);
	float start = ifx_num(node, 1);
	float end = start + ifx_num(node, 2);
	float sx = 2.0f / node->w;
	float sy = 2.0f / node->h;
	ifx_v4_t *px = buf->px;

	for (int j = 0; j < buf->h; j++) {
		float y = (buf->y + j + 0.5f) * sy - 1;

		for (int i = 0; i < buf->w; i++, px++) {
			float x = (buf->x + i + 0.5f) * sx - 1;
			float r = sqrtf((x * x + y * y) / 2);
			float a = px[0][3];

			*px *= ifx_set1(1 - intensity * smooth(start, end, r));
			px[0][3] = a;
		}
	}
}

/*
 * Drop shadow
 */

typedef struct {
	int left;
	int top;
	int right;
	int bottom;
	int dx;
	int dy;
	double sigma;
} shadow_t;

static shadow_t shadow_place(const ifx_params_t *params, double scale)
{
	shadow_t s;
	int around;

	s.dx = floor(params->values[0].list[0] * scale + 0.5);
	s.dy = floor(params->values[1].list[0] * scale + 0.5);
	s.sigma = params->values[2].list[0] * scale;
	around = ceil(3 * s.sigma);
	s.left = max(around - s.dx, 0);
	s.right = max(around + s.dx, 0);
	s.top = max(around - s.dy, 0);
	s.bottom = max(around + s.dy, 0);
	return s;
}

static void shadow_size(const ifx_params_t *params, double scale, int w, int h,
    int *rw, int *rh)
{
	shadow_t s = shadow_place(params, scale);

	*rw = w + s.left + s.right;
	*rh = h + s.top + s.bottom;
}

static bool shadow_run(ifx_worker_t *worker, const ifx_node_t *node,
    ifx_buf_t *buf)
{
	shadow_t s = shadow_place(node->image->params, node->scale);
	ifx_v4_t color = ifx_color_value(ifx_num(node, 4), true);
	float opacity = ifx_num(node, 3);
	ifx_buf_t in, blurred;

	if (!ifx_eval_around(worker, node->in, ifx_edge_clear, true, true,
	    &in, buf->x - s.left, buf->y - s.top, buf->w, buf->h))
		return false;
	if (!ifx_blur(worker, node->in, s.sigma, ifx_edge_clear, true,
	    &blurred, buf->x - s.left - s.dx, buf->y - s.top - s.dy, buf->w,
	    buf->h)) {
		ifx_buf_fini(worker, &in);
		return false;
	}
	for (int i = 0; i < buf->w * buf->h; i++) {
		float under = blurred.px[i][3] * opacity * (1 - in.px[i][3]);

		buf->px[i] = in.px[i] + color * ifx_set1(under);
	}
	buf->linear = true;
	buf->premult = true;
	ifx_buf_fini(worker, &blurred);
	ifx_buf_fini(worker, &in);
	return true;
}

/*
 * Tones
 */

static void threshold_point(const ifx_node_t *node, ifx_buf_t *buf)
{
	float level = ifx_num(node, 0);

	for (int i = 0; i < buf->w * buf->h; i++) {
		float a = buf->px[i][3];

		buf->px[i] = ifx_set1(lightness(buf->px[i]) >= level ? 1 : 0);
		buf->px[i][3] = a;
	}
}

static void posterize_point(const ifx_node_t *node, ifx_buf_t *buf)
{
	float steps = ifx_num(node, 0) - 1;

	for (int i = 0; i < buf->w * buf->h; i++) {
		for (int c = 0; c < 3; c++) {
			float v = ifx_clampf(buf->px[i][c], 0, 1);

			buf->px[i][c] = (int) (v * steps + 0.5f) / steps;
		}
	}
}

/** Compute how tones have to be changed.
 *
 * The histogram is always from the same small version, so that a preview and
 * the full picture have the same tones.
 */
static errno_t equalize_prepare(ifx_worker_t *worker, ifx_node_t *node)
{
	const ifx_image_t *image = node->image->input;
	double scale = min(1, (double) sample_size / max(image->width,
	    image->height));
	float count[tones] = { 0 };
	float all = 0, sum = 0;
	ifx_node_t *small;
	ifx_buf_t buf;
	float *table;
	errno_t rc;

	rc = ifx_node_prepare(worker, image, scale, &small);
	if (rc != EOK)
		return rc;
	if (!ifx_eval(worker, small, &buf, 0, 0, small->w, small->h)) {
		ifx_node_destroy(small);
		return worker->rc;
	}
	ifx_convert(&buf, false, false);
	for (int i = 0; i < buf.w * buf.h; i++) {
		float v = ifx_clampf(lightness(buf.px[i]), 0, 1);

		count[(int) (v * (tones - 1) + 0.5f)] += buf.px[i][3];
		all += buf.px[i][3];
	}
	ifx_buf_fini(worker, &buf);
	ifx_node_destroy(small);

	table = malloc((tones + 1) * sizeof(float));
	if (table == NULL)
		return ENOMEM;
	node->data = table;
	for (int i = 0; i < tones; i++) {
		sum += count[i];
		table[i] = all > 0 ? (sum - count[i] / 2) / all :
		    (float) i / (tones - 1);
	}
	table[tones] = table[tones - 1];
	return EOK;
}

static void equalize_point(const ifx_node_t *node, ifx_buf_t *buf)
{
	const float *table = node->data;
	float amount = ifx_num(node, 0);

	for (int i = 0; i < buf->w * buf->h; i++) {
		float a = buf->px[i][3];
		float light = ifx_clampf(lightness(buf->px[i]), 0, 1);
		float pos = light * (tones - 1);
		int index = (int) pos;
		float better = table[index] + (table[index + 1] -
		    table[index]) * (pos - index);

		buf->px[i] += ifx_set1((better - light) * amount);
		buf->px[i][3] = a;
	}
}

/*
 * Noise reduction
 */

static bool denoise_run(ifx_worker_t *worker, const ifx_node_t *node,
    ifx_buf_t *buf)
{
	float strength = ifx_num(node, 0);
	int r = max((int) (ifx_num(node, 1) * node->scale + 0.5), 1);
	/* Differences much larger than this one are edges */
	float range = 0.005f + 0.25f * strength * strength;
	float factor = 1 / (range * range);
	ifx_buf_t in;

	if (!ifx_eval_around(worker, node->in, ifx_edge_repeat, false, true,
	    &in, buf->x - r, buf->y - r, buf->w + 2 * r, buf->h + 2 * r))
		return false;
	for (int y = 0; y < buf->h; y++) {
		for (int x = 0; x < buf->w; x++) {
			const ifx_v4_t *middle = in.px + (size_t) in.w *
			    (y + r) + x + r;
			ifx_v4_t sum = ifx_set1(0);
			float weights = 0;

			for (int j = -r; j <= r && strength > 0; j++) {
				const ifx_v4_t *row = middle + j * in.w;

				for (int i = -r; i <= r; i++) {
					ifx_v4_t d = row[i] - middle[0];
					float w;

					d *= d;
					w = 1 + (d[0] + d[1] + d[2]) * factor;
					w = 1 / (w * w);
					sum += row[i] * ifx_set1(w);
					weights += w;
				}
			}
			buf->px[(size_t) buf->w * y + x] = weights > 0 ?
			    sum * ifx_set1(1 / weights) : middle[0];
		}
	}
	buf->premult = true;
	buf->opaque = in.opaque;
	ifx_buf_fini(worker, &in);
	return true;
}

/*
 * Chroma key
 */

static void chroma_point(const ifx_node_t *node, ifx_buf_t *buf)
{
	ifx_v4_t key = ifx_color_value(ifx_num(node, 0), false);
	float tolerance = ifx_num(node, 1);
	float end = tolerance + ifx_num(node, 2);
	float spill = ifx_num(node, 3);
	float key_light = lightness(key);
	ifx_v4_t hue = key - ifx_set1(key_light);
	float length;

	hue[3] = 0;
	length = sqrtf(hue[0] * hue[0] + hue[1] * hue[1] + hue[2] * hue[2]);
	if (length > 0)
		hue *= ifx_set1(1 / length);
	buf->opaque = false;
	for (int i = 0; i < buf->w * buf->h; i++) {
		ifx_v4_t c = buf->px[i];
		float light = lightness(c);
		ifx_v4_t d = c - ifx_set1(light) - (key - ifx_set1(key_light));
		float a = c[3];
		float different = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] *
		    d[2]);
		float extra;

		/* A key without any color is found by lightness */
		if (length < 0.05f)
			different = fabsf(light - key_light);
		extra = c[0] * hue[0] + c[1] * hue[1] + c[2] * hue[2] -
		    light * (hue[0] + hue[1] + hue[2]);
		if (extra > 0)
			c -= hue * ifx_set1(extra * spill);
		c[3] = a * smooth(tolerance, end, different);
		buf->px[i] = c;
	}
}

const ifx_ops_t ifx_edges_ops = { .run = edges_run };
const ifx_ops_t ifx_emboss_ops = { .run = emboss_run };
const ifx_ops_t ifx_pixelate_ops = { .run = pixelate_run };

const ifx_ops_t ifx_vignette_ops = {
	.point = vignette_point,
	.linear = true
};

const ifx_ops_t ifx_shadow_ops = {
	.size = shadow_size,
	.run = shadow_run
};

const ifx_ops_t ifx_threshold_ops = { .point = threshold_point };
const ifx_ops_t ifx_posterize_ops = { .point = posterize_point };
const ifx_ops_t ifx_denoise_ops = { .run = denoise_run };

const ifx_ops_t ifx_equalize_ops = {
	.prepare = equalize_prepare,
	.point = equalize_point
};

const ifx_ops_t ifx_chroma_ops = { .point = chroma_point };

/** @}
 */
