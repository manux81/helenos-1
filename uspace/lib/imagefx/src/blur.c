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
 * @file Blur and sharpening
 */

#pragma GCC optimize("O3")

#include <macros.h>
#include <math.h>
#include "../private/imagefx.h"

enum {
	/** Longest half of a kernel which is used directly */
	max_half = 16,
	/** A larger blur is made by three averages */
	passes = 3,
	max_steps = 200
};

/** Average of 2 r + 1 pixels in each row, rows become columns.
 *
 * @param in Pixels
 * @param w Width, the result is shorter by 2 r
 * @param h Height
 * @param r Pixels on each side
 * @param out Result, h pixels in a row
 */
static void average(const ifx_v4_t *in, int w, int h, int r, ifx_v4_t *out)
{
	const ifx_v4_t part = ifx_set1(1.0f / (2 * r + 1));

	for (int y = 0; y < h; y++, in += w) {
		ifx_v4_t sum = ifx_set1(0);

		for (int x = 0; x < 2 * r; x++)
			sum += in[x];
		for (int x = 0; x < w - 2 * r; x++) {
			sum += in[x + 2 * r];
			out[(size_t) x * h + y] = sum * part;
			sum -= in[x];
		}
	}
}

/** The same with weights of a symmetric kernel, the first is the middle. */
static void weighted(const ifx_v4_t *in, int w, int h, const float *weights,
    int r, ifx_v4_t *out)
{
	for (int y = 0; y < h; y++, in += w) {
		for (int x = 0; x < w - 2 * r; x++) {
			const ifx_v4_t *middle = in + x + r;
			ifx_v4_t sum = middle[0] * ifx_set1(weights[0]);

			for (int i = 1; i <= r; i++) {
				sum += (middle[i] + middle[-i]) *
				    ifx_set1(weights[i]);
			}
			out[(size_t) x * h + y] = sum;
		}
	}
}

/** Blur rows and columns of a buffer by averages. */
static bool average_all(ifx_worker_t *worker, ifx_buf_t *buf, const int *r,
    int count)
{
	for (int i = 0; i < 2 * count; i++) {
		int radius = r[i / 2];
		ifx_buf_t next;

		if (!ifx_buf_init(worker, &next, 0, 0, buf->h, buf->w - 2 *
		    radius))
			return false;
		average(buf->px, buf->w, buf->h, radius, next.px);
		ifx_buf_fini(worker, buf);
		*buf = next;
	}
	return true;
}

/** Compute a rectangle of a blurred picture.
 *
 * @param worker Thread
 * @param node Picture
 * @param sigma Standard deviation in pixels
 * @param edge What is behind edges
 * @param linear Blur light, not values with gamma
 * @param buf Place to store new buffer, colors are multiplied by alpha
 */
bool ifx_blur(ifx_worker_t *worker, const ifx_node_t *node, double sigma,
    ifx_edge_t edge, bool linear, ifx_buf_t *buf, int x, int y, int w, int h)
{
	float weights[max_half + 1];
	int radius[passes];
	int r = ceil(3 * sigma);
	bool opaque;

	if (sigma < 0.2) {
		return ifx_eval_around(worker, node, edge, linear, true, buf, x,
		    y, w, h);
	}
	if (r > max_half) {
		/* Sizes of averages which have the same deviation together */
		double ideal = sqrt(12 * sigma * sigma / passes + 1);
		int low = (int) ideal;
		int count;

		if (low % 2 == 0)
			low--;
		count = floor((12 * sigma * sigma - passes * low * low - 4 *
		    passes * low - 3 * passes) / (-4 * low - 4) + 0.5);
		r = 0;
		for (int i = 0; i < passes; i++) {
			radius[i] = (i < count ? low : low + 2) / 2;
			r += radius[i];
		}
	}

	if (!ifx_eval_around(worker, node, edge, linear, true, buf, x - r,
	    y - r, w + 2 * r, h + 2 * r))
		return false;
	opaque = buf->opaque;
	if (r > max_half) {
		if (!average_all(worker, buf, radius, passes))
			goto error;
	} else {
		float sum = 0;

		for (int i = 0; i <= r; i++) {
			weights[i] = exp(-0.5 * i * i / (sigma * sigma));
			sum += i == 0 ? weights[i] : 2 * weights[i];
		}
		for (int i = 0; i <= r; i++)
			weights[i] /= sum;
		for (int i = 0; i < 2; i++) {
			ifx_buf_t next;

			if (!ifx_buf_init(worker, &next, 0, 0, buf->h, buf->w -
			    2 * r))
				goto error;
			weighted(buf->px, buf->w, buf->h, weights, r, next.px);
			ifx_buf_fini(worker, buf);
			*buf = next;
		}
	}
	buf->x = x;
	buf->y = y;
	buf->linear = linear;
	buf->premult = true;
	buf->opaque = opaque;
	return true;
error:
	ifx_buf_fini(worker, buf);
	return false;
}

/** Use another buffer as the result of a filter. */
static void replace(ifx_worker_t *worker, ifx_buf_t *buf, ifx_buf_t *result)
{
	ifx_buf_fini(worker, buf);
	*buf = *result;
}

static bool gaussian_run(ifx_worker_t *worker, const ifx_node_t *node,
    ifx_buf_t *buf)
{
	ifx_buf_t result;

	if (!ifx_blur(worker, node->in, ifx_num(node, 0) * node->scale,
	    ifx_edge_repeat, true, &result, buf->x, buf->y, buf->w, buf->h))
		return false;
	replace(worker, buf, &result);
	return true;
}

static bool box_run(ifx_worker_t *worker, const ifx_node_t *node,
    ifx_buf_t *buf)
{
	int r = ifx_num(node, 0) * node->scale + 0.5;
	ifx_buf_t result;
	bool opaque;

	if (!ifx_eval_around(worker, node->in, ifx_edge_repeat, true, true,
	    &result, buf->x - r, buf->y - r, buf->w + 2 * r, buf->h + 2 * r))
		return false;
	opaque = result.opaque;
	if (r > 0 && !average_all(worker, &result, &r, 1)) {
		ifx_buf_fini(worker, &result);
		return false;
	}
	result.x = buf->x;
	result.y = buf->y;
	result.linear = true;
	result.premult = true;
	result.opaque = opaque;
	replace(worker, buf, &result);
	return true;
}

static bool motion_run(ifx_worker_t *worker, const ifx_node_t *node,
    ifx_buf_t *buf)
{
	double length = ifx_num(node, 0) * node->scale;
	double angle = ifx_num(node, 1) * M_PI / 180;
	double dx = cos(angle) * length;
	double dy = sin(angle) * length;
	int steps = min((int) ceil(length) + 1, max_steps);
	int r = ceil(length / 2) + 1;
	ifx_buf_t in;

	if (!ifx_eval_around(worker, node->in, ifx_edge_repeat, true, true,
	    &in, buf->x - r, buf->y - r, buf->w + 2 * r, buf->h + 2 * r))
		return false;
	for (int i = 0; i < buf->w * buf->h; i++)
		buf->px[i] = ifx_set1(0);
	for (int s = 0; s < steps; s++) {
		double t = steps > 1 ? (double) s / (steps - 1) - 0.5 : 0;
		float px = r + t * dx;
		float py = r + t * dy;
		int ix = (int) px;
		int iy = (int) py;
		float fx = px - ix;
		float fy = py - iy;
		const ifx_v4_t w00 = ifx_set1((1 - fx) * (1 - fy) / steps);
		const ifx_v4_t w01 = ifx_set1(fx * (1 - fy) / steps);
		const ifx_v4_t w10 = ifx_set1((1 - fx) * fy / steps);
		const ifx_v4_t w11 = ifx_set1(fx * fy / steps);

		for (int y = 0; y < buf->h; y++) {
			const ifx_v4_t *a = in.px + (size_t) in.w * (y + iy) +
			    ix;
			const ifx_v4_t *b = a + in.w;
			ifx_v4_t *out = buf->px + (size_t) buf->w * y;

			for (int x = 0; x < buf->w; x++) {
				out[x] += a[x] * w00 + a[x + 1] * w01 +
				    b[x] * w10 + b[x + 1] * w11;
			}
		}
	}
	buf->linear = true;
	buf->premult = true;
	buf->opaque = in.opaque;
	ifx_buf_fini(worker, &in);
	return true;
}

/** Add differences from the blurred picture. */
static bool sharpen(ifx_worker_t *worker, const ifx_node_t *node,
    ifx_buf_t *buf, double sigma, float amount, float threshold)
{
	ifx_buf_t in, blurred;

	if (!ifx_eval(worker, node->in, &in, buf->x, buf->y, buf->w, buf->h))
		return false;
	ifx_convert(&in, false, true);
	if (!ifx_blur(worker, node->in, sigma, ifx_edge_repeat, false,
	    &blurred, buf->x, buf->y, buf->w, buf->h)) {
		ifx_buf_fini(worker, &in);
		return false;
	}
	for (int i = 0; i < in.w * in.h; i++) {
		ifx_v4_t diff = in.px[i] - blurred.px[i];
		float light = fabsf(0.299f * diff[0] + 0.587f * diff[1] +
		    0.114f * diff[2]);
		float a = in.px[i][3];

		if (threshold > 0) {
			diff *= ifx_set1(ifx_clampf(2 * light / threshold - 1,
			    0, 1));
		}
		in.px[i] = ifx_min(ifx_max(in.px[i] + diff * ifx_set1(amount),
		    ifx_set1(0)), ifx_set1(a));
		in.px[i][3] = a;
	}
	ifx_buf_fini(worker, &blurred);
	replace(worker, buf, &in);
	return true;
}

static bool sharpen_run(ifx_worker_t *worker, const ifx_node_t *node,
    ifx_buf_t *buf)
{
	return sharpen(worker, node, buf, node->scale, 2 * ifx_num(node, 0),
	    0);
}

static bool unsharp_run(ifx_worker_t *worker, const ifx_node_t *node,
    ifx_buf_t *buf)
{
	return sharpen(worker, node, buf, ifx_num(node, 0) * node->scale,
	    ifx_num(node, 1), ifx_num(node, 2));
}

const ifx_ops_t ifx_gaussian_ops = { .run = gaussian_run };
const ifx_ops_t ifx_box_ops = { .run = box_run };
const ifx_ops_t ifx_motion_ops = { .run = motion_run };
const ifx_ops_t ifx_sharpen_ops = { .run = sharpen_run };
const ifx_ops_t ifx_unsharp_ops = { .run = unsharp_run };

/** @}
 */
