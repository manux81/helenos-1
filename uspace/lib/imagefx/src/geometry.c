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
 * @file Changes of size, position and shape
 */

#pragma GCC optimize("O3")

#include <macros.h>
#include <math.h>
#include <mem.h>
#include <stdlib.h>
#include "../private/imagefx.h"

/** Position in the original by position in the result, projective */
typedef struct {
	double m[9];
	/** The result cannot be computed */
	bool empty;
} warp_t;

static double value(const ifx_params_t *params, int i)
{
	return params->values[i].list[0];
}

static void replace(ifx_worker_t *worker, ifx_buf_t *buf, ifx_buf_t *result)
{
	int x = buf->x;
	int y = buf->y;

	ifx_buf_fini(worker, buf);
	*buf = *result;
	buf->x = x;
	buf->y = y;
}

/*
 * Crop
 */

static void crop_place(const ifx_params_t *params, double scale, int w, int h,
    int *x, int *y, int *rw, int *rh)
{
	int width = value(params, 2) * scale + 0.5;
	int height = value(params, 3) * scale + 0.5;

	*x = min((int) (value(params, 0) * scale + 0.5), w - 1);
	*y = min((int) (value(params, 1) * scale + 0.5), h - 1);
	*rw = value(params, 2) == 0 ? w - *x : ifx_clamp(width, 1, w - *x);
	*rh = value(params, 3) == 0 ? h - *y : ifx_clamp(height, 1, h - *y);
}

static void crop_size(const ifx_params_t *params, double scale, int w, int h,
    int *rw, int *rh)
{
	int x, y;

	crop_place(params, scale, w, h, &x, &y, rw, rh);
}

static bool crop_run(ifx_worker_t *worker, const ifx_node_t *node,
    ifx_buf_t *buf)
{
	int x, y, w, h;
	ifx_buf_t in;

	crop_place(node->image->params, node->scale, node->in->w, node->in->h,
	    &x, &y, &w, &h);
	if (!ifx_eval(worker, node->in, &in, buf->x + x, buf->y + y, buf->w,
	    buf->h))
		return false;
	replace(worker, buf, &in);
	return true;
}

/*
 * Mirrors and right angles
 */

/** Compute a rectangle rotated by right angles or mirrored.
 *
 * @param turns Clockwise by 90 degrees
 * @param mirror Swap left and right after that
 */
static bool turn(ifx_worker_t *worker, const ifx_node_t *node, ifx_buf_t *buf,
    int turns, bool mirror)
{
	int x = mirror ? node->w - buf->x - buf->w : buf->x;
	int y = buf->y;
	int w = buf->w;
	int h = buf->h;
	ifx_buf_t in;
	bool ok = false;

	switch (turns) {
	case 0:
		ok = ifx_eval(worker, node->in, &in, x, y, w, h);
		break;
	case 1:
		ok = ifx_eval(worker, node->in, &in, y, node->w - x - w, h, w);
		break;
	case 2:
		ok = ifx_eval(worker, node->in, &in, node->w - x - w, node->h -
		    y - h, w, h);
		break;
	case 3:
		ok = ifx_eval(worker, node->in, &in, node->h - y - h, x, h, w);
		break;
	}
	if (!ok)
		return false;
	for (int j = 0; j < h; j++) {
		for (int i = 0; i < w; i++) {
			int from = mirror ? w - 1 - i : i;
			int pos = turns == 0 ? in.w * j + from :
			    turns == 1 ? in.w * (w - 1 - from) + j :
			    turns == 2 ? in.w * (h - 1 - j) + w - 1 - from :
			    in.w * from + h - 1 - j;

			buf->px[(size_t) w * j + i] = in.px[pos];
		}
	}
	buf->linear = in.linear;
	buf->premult = in.premult;
	buf->opaque = in.opaque;
	ifx_buf_fini(worker, &in);
	return true;
}

static bool flip_h_run(ifx_worker_t *worker, const ifx_node_t *node,
    ifx_buf_t *buf)
{
	return turn(worker, node, buf, 0, true);
}

static bool flip_v_run(ifx_worker_t *worker, const ifx_node_t *node,
    ifx_buf_t *buf)
{
	return turn(worker, node, buf, 2, true);
}

/*
 * General transformations
 */

/** Weights of four neighbours for a smooth curve (Catmull and Rom). */
static void cubic(float t, float *w)
{
	w[0] = t * (-0.5f + t * (1 - 0.5f * t));
	w[1] = 1 + t * t * (-2.5f + 1.5f * t);
	w[2] = t * (0.5f + t * (2 - 1.5f * t));
	w[3] = t * t * (-0.5f + 0.5f * t);
}

static bool warp_run(ifx_worker_t *worker, const ifx_node_t *node,
    ifx_buf_t *buf)
{
	const warp_t *warp = node->data;
	const double *m = warp->m;
	double x0 = INFINITY, y0 = INFINITY, x1 = -INFINITY, y1 = -INFINITY;
	bool far = false;
	int left, top, right, bottom;
	ifx_buf_t in;

	/* Find which part of the original is needed */
	for (int i = 0; i < 4 && !warp->empty; i++) {
		double x = buf->x + (i & 1 ? buf->w : 0);
		double y = buf->y + (i & 2 ? buf->h : 0);
		double z = m[6] * x + m[7] * y + m[8];

		if (z < 1e-6) {
			far = true;
			break;
		}
		x0 = min(x0, (m[0] * x + m[1] * y + m[2]) / z);
		x1 = max(x1, (m[0] * x + m[1] * y + m[2]) / z);
		y0 = min(y0, (m[3] * x + m[4] * y + m[5]) / z);
		y1 = max(y1, (m[3] * x + m[4] * y + m[5]) / z);
	}
	if (far) {
		x0 = y0 = 0;
		x1 = node->in->w;
		y1 = node->in->h;
	}
	left = floor(max(x0, -2)) - 2;
	top = floor(max(y0, -2)) - 2;
	right = ceil(min(x1, node->in->w + 2)) + 3;
	bottom = ceil(min(y1, node->in->h + 2)) + 3;
	buf->linear = true;
	buf->premult = true;
	if (warp->empty || right <= 0 || bottom <= 0 || left >= node->in->w ||
	    top >= node->in->h || right <= left || bottom <= top) {
		memset(buf->px, 0, (size_t) buf->w * buf->h *
		    sizeof(ifx_v4_t));
		return true;
	}
	if (!ifx_eval_around(worker, node->in, ifx_edge_clear, true, true, &in,
	    left, top, right - left, bottom - top))
		return false;

	for (int j = 0; j < buf->h; j++) {
		for (int i = 0; i < buf->w; i++) {
			double x = buf->x + i + 0.5;
			double y = buf->y + j + 0.5;
			double z = m[6] * x + m[7] * y + m[8];
			ifx_v4_t *out = &buf->px[(size_t) buf->w * j + i];
			float px, py, wx[4], wy[4];
			ifx_v4_t sum = ifx_set1(0);
			const ifx_v4_t *row;
			int ix, iy;

			*out = sum;
			if (z < 1e-6)
				continue;
			px = (m[0] * x + m[1] * y + m[2]) / z - 0.5 - left;
			py = (m[3] * x + m[4] * y + m[5]) / z - 0.5 - top;
			if (!(px >= 1 && py >= 1 && px < in.w - 2 &&
			    py < in.h - 2))
				continue;
			ix = (int) px;
			iy = (int) py;
			cubic(px - ix, wx);
			cubic(py - iy, wy);
			row = in.px + (size_t) in.w * (iy - 1) + ix - 1;
			for (int k = 0; k < 4; k++, row += in.w) {
				sum += (row[0] * ifx_set1(wx[0]) + row[1] *
				    ifx_set1(wx[1]) + row[2] * ifx_set1(wx[2]) +
				    row[3] * ifx_set1(wx[3])) *
				    ifx_set1(wy[k]);
			}
			sum = ifx_max(sum, ifx_set1(0));
			sum[3] = min(sum[3], 1);
			*out = sum;
		}
	}
	ifx_buf_fini(worker, &in);
	return true;
}

static errno_t warp_new(ifx_node_t *node, warp_t **rwarp)
{
	*rwarp = calloc(1, sizeof(warp_t));
	node->data = *rwarp;
	return *rwarp != NULL ? EOK : ENOMEM;
}

/** Number of right angles or -1. */
static int right_angles(double angle)
{
	double turns = angle / 90;

	if (fabs(turns - floor(turns + 0.5)) > 1e-9)
		return -1;
	return (((int) floor(turns + 0.5)) % 4 + 4) % 4;
}

static void rotate_size(const ifx_params_t *params, double scale, int w, int h,
    int *rw, int *rh)
{
	double angle = value(params, 0) * M_PI / 180;
	int turns = right_angles(value(params, 0));

	*rw = w;
	*rh = h;
	if (value(params, 1) == 0)
		return;
	if (turns >= 0) {
		*rw = turns % 2 == 0 ? w : h;
		*rh = turns % 2 == 0 ? h : w;
	} else {
		*rw = ceil(fabs(w * cos(angle)) + fabs(h * sin(angle)) - 1e-6);
		*rh = ceil(fabs(w * sin(angle)) + fabs(h * cos(angle)) - 1e-6);
	}
}

static errno_t rotate_prepare(ifx_worker_t *worker, ifx_node_t *node)
{
	double angle = ifx_num(node, 0) * M_PI / 180;
	double c = cos(angle);
	double s = sin(angle);
	double x = node->w / 2.0;
	double y = node->h / 2.0;
	warp_t *warp;
	errno_t rc = warp_new(node, &warp);

	if (rc != EOK)
		return rc;
	warp->m[0] = c;
	warp->m[1] = s;
	warp->m[2] = node->in->w / 2.0 - c * x - s * y;
	warp->m[3] = -s;
	warp->m[4] = c;
	warp->m[5] = node->in->h / 2.0 + s * x - c * y;
	warp->m[8] = 1;
	return EOK;
}

static bool rotate_run(ifx_worker_t *worker, const ifx_node_t *node,
    ifx_buf_t *buf)
{
	int turns = right_angles(ifx_num(node, 0));

	/* Pixels stay exactly as they are if it is possible */
	if (turns >= 0 && (turns % 2 == 0 || ifx_num(node, 1) != 0 ||
	    node->in->w == node->in->h))
		return turn(worker, node, buf, turns, false);
	return warp_run(worker, node, buf);
}

static errno_t affine_prepare(ifx_worker_t *worker, ifx_node_t *node)
{
	double a = ifx_num(node, 0);
	double b = ifx_num(node, 1);
	double c = ifx_num(node, 2);
	double d = ifx_num(node, 3);
	double x = ifx_num(node, 4) * node->scale;
	double y = ifx_num(node, 5) * node->scale;
	double det = a * d - b * c;
	warp_t *warp;
	errno_t rc = warp_new(node, &warp);

	if (rc != EOK)
		return rc;
	warp->empty = fabs(det) < 1e-9;
	if (warp->empty)
		return EOK;
	warp->m[0] = d / det;
	warp->m[1] = -c / det;
	warp->m[2] = (c * y - d * x) / det;
	warp->m[3] = -b / det;
	warp->m[4] = a / det;
	warp->m[5] = (b * x - a * y) / det;
	warp->m[8] = 1;
	return EOK;
}

static double distance(const double *p, int i, int j, int w, int h)
{
	double x = (p[2 * i] - p[2 * j]) * w;
	double y = (p[2 * i + 1] - p[2 * j + 1]) * h;

	return sqrt(x * x + y * y);
}

static void perspective_size(const ifx_params_t *params, double scale, int w,
    int h, int *rw, int *rh)
{
	const double *p = params->values[0].list;
	double width = value(params, 1) * scale;
	double height = value(params, 2) * scale;

	if (width == 0)
		width = max(distance(p, 0, 1, w, h), distance(p, 3, 2, w, h));
	if (height == 0)
		height = max(distance(p, 0, 3, w, h), distance(p, 1, 2, w, h));
	*rw = max((int) (width + 0.5), 1);
	*rh = max((int) (height + 0.5), 1);
}

static errno_t perspective_prepare(ifx_worker_t *worker, ifx_node_t *node)
{
	const double *p = node->image->params->values[0].list;
	double x[4], y[4];
	double dx1, dx2, dx3, dy1, dy2, dy3, det;
	double g, h;
	warp_t *warp;
	errno_t rc = warp_new(node, &warp);

	if (rc != EOK)
		return rc;
	for (int i = 0; i < 4; i++) {
		x[i] = p[2 * i] * node->in->w;
		y[i] = p[2 * i + 1] * node->in->h;
	}
	/* Unit square to a quadrilateral */
	dx1 = x[1] - x[2];
	dx2 = x[3] - x[2];
	dx3 = x[0] - x[1] + x[2] - x[3];
	dy1 = y[1] - y[2];
	dy2 = y[3] - y[2];
	dy3 = y[0] - y[1] + y[2] - y[3];
	det = dx1 * dy2 - dx2 * dy1;
	warp->empty = fabs(det) < 1e-9;
	if (warp->empty)
		return EOK;
	g = (dx3 * dy2 - dx2 * dy3) / det;
	h = (dx1 * dy3 - dx3 * dy1) / det;
	warp->m[0] = (x[1] - x[0] + g * x[1]) / node->w;
	warp->m[1] = (x[3] - x[0] + h * x[3]) / node->h;
	warp->m[2] = x[0];
	warp->m[3] = (y[1] - y[0] + g * y[1]) / node->w;
	warp->m[4] = (y[3] - y[0] + h * y[3]) / node->h;
	warp->m[5] = y[0];
	warp->m[6] = g / node->w;
	warp->m[7] = h / node->h;
	warp->m[8] = 1;
	return EOK;
}

/*
 * Resize
 */

static void resize_size(const ifx_params_t *params, double scale, int w, int h,
    int *rw, int *rh)
{
	double width = value(params, 0) * scale;
	double height = value(params, 1) * scale;

	if (width == 0 && height == 0) {
		width = w;
		height = h;
	} else if (width == 0) {
		width = height * w / h;
	} else if (height == 0) {
		height = width * h / w;
	}
	*rw = ifx_clamp(width + 0.5, 1, 2 * ifx_max_side);
	*rh = ifx_clamp(height + 0.5, 1, 2 * ifx_max_side);
}

static float cubic_at(float x)
{
	x = fabsf(x);
	if (x < 1)
		return 1 + x * x * (-2.5f + 1.5f * x);
	if (x < 2)
		return 2 + x * (-4 + x * (2.5f - 0.5f * x));
	return 0;
}

/** Range of the original for a range of the result. */
static void resize_range(double ratio, int pos, int count, int *start,
    int *length)
{
	double support = 2 * max(ratio, 1);

	*start = floor((pos + 0.5) * ratio - 0.5 - support);
	*length = (int) ceil((pos + count - 0.5) * ratio - 0.5 + support) + 1 -
	    *start;
}

/** Change length of rows, rows become columns. */
static bool resize_rows(const ifx_buf_t *in, int start, double ratio, int pos,
    int count, ifx_v4_t *out)
{
	double wide = max(ratio, 1);
	int size = (int) ceil(4 * wide) + 2;
	float *weights = malloc(size * sizeof(float));

	if (weights == NULL)
		return false;
	for (int x = 0; x < count; x++) {
		double center = (pos + x + 0.5) * ratio - 0.5;
		int first = ceil(center - 2 * wide);
		int n = min(size, in->w - (first - start));
		float sum = 0;

		for (int i = 0; i < n; i++) {
			weights[i] = cubic_at((first + i - center) / wide);
			sum += weights[i];
		}
		for (int i = 0; i < n; i++)
			weights[i] /= sum;
		for (int y = 0; y < in->h; y++) {
			const ifx_v4_t *row = in->px + (size_t) in->w * y +
			    first - start;
			ifx_v4_t result = ifx_set1(0);

			for (int i = 0; i < n; i++)
				result += row[i] * ifx_set1(weights[i]);
			out[(size_t) in->h * x + y] = result;
		}
	}
	free(weights);
	return true;
}

static bool resize_run(ifx_worker_t *worker, const ifx_node_t *node,
    ifx_buf_t *buf)
{
	double rx = (double) node->in->w / node->w;
	double ry = (double) node->in->h / node->h;
	int x, y, w, h;
	ifx_buf_t in, half;
	bool ok = false;

	if (node->in->w == node->w && node->in->h == node->h) {
		if (!ifx_eval(worker, node->in, &in, buf->x, buf->y, buf->w,
		    buf->h))
			return false;
		replace(worker, buf, &in);
		return true;
	}
	resize_range(rx, buf->x, buf->w, &x, &w);
	resize_range(ry, buf->y, buf->h, &y, &h);
	if (!ifx_eval_around(worker, node->in, ifx_edge_repeat, true, true,
	    &in, x, y, w, h))
		return false;
	if (ifx_buf_init(worker, &half, 0, 0, h, buf->w)) {
		ok = resize_rows(&in, x, rx, buf->x, buf->w, half.px) &&
		    resize_rows(&half, y, ry, buf->y, buf->h, buf->px);
		ifx_buf_fini(worker, &half);
		if (!ok)
			worker->rc = ENOMEM;
	}
	for (int i = 0; i < buf->w * buf->h && ok; i++) {
		/* Smooth curves go a little beyond the original values */
		buf->px[i] = ifx_max(buf->px[i], ifx_set1(0));
		buf->px[i][3] = in.opaque ? 1 : min(buf->px[i][3], 1);
	}
	buf->linear = true;
	buf->premult = true;
	buf->opaque = in.opaque;
	ifx_buf_fini(worker, &in);
	return ok;
}

const ifx_ops_t ifx_crop_ops = {
	.size = crop_size,
	.run = crop_run
};

const ifx_ops_t ifx_resize_ops = {
	.size = resize_size,
	.run = resize_run
};

const ifx_ops_t ifx_rotate_ops = {
	.size = rotate_size,
	.prepare = rotate_prepare,
	.run = rotate_run
};

const ifx_ops_t ifx_flip_h_ops = { .run = flip_h_run };
const ifx_ops_t ifx_flip_v_ops = { .run = flip_v_run };

const ifx_ops_t ifx_affine_ops = {
	.prepare = affine_prepare,
	.run = warp_run
};

const ifx_ops_t ifx_perspective_ops = {
	.size = perspective_size,
	.prepare = perspective_prepare,
	.run = warp_run
};

/** @}
 */
