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
 * @file Colors: conversions and filters which change each pixel separately
 */

#pragma GCC optimize("O3")

#include <macros.h>
#include <math.h>
#include <stdlib.h>
#include "../private/imagefx.h"

enum {
	table_size = 4096,
	lut_size = 1024,
	max_points = ifx_max_list / 2
};

/** Lightness of linear colors and of those with gamma */
#define LINEAR_R 0.2126f
#define LINEAR_G 0.7152f
#define LINEAR_B 0.0722f
#define GAMMA_R 0.299f
#define GAMMA_G 0.587f
#define GAMMA_B 0.114f

static float linear_table[table_size + 1];
static float gamma_table[table_size + 1];

/** Matrix 4 x 5, by columns */
typedef struct {
	ifx_v4_t col[5];
} matrix_t;

/** Tables of red, green and blue */
typedef struct {
	float value[3][lut_size + 1];
} lut_t;

void ifx_color_init(void)
{
	for (int i = 0; i <= table_size; i++) {
		double x = (double) i / table_size;

		linear_table[i] = x <= 0.04045 ? x / 12.92 :
		    pow((x + 0.055) / 1.055, 2.4);
		gamma_table[i] = x <= 0.0031308 ? x * 12.92 :
		    1.055 * pow(x, 1 / 2.4) - 0.055;
	}
}

static inline float look(const float *table, int size, float x)
{
	float pos = x * size;
	int i = (int) pos;

	return table[i] + (table[i + 1] - table[i]) * (pos - i);
}

/** Remove gamma of sRGB. */
float ifx_to_linear(float x)
{
	if (x < 0)
		return x / 12.92f;
	if (x >= 1)
		return x == 1 ? 1 : powf((x + 0.055f) / 1.055f, 2.4f);
	return look(linear_table, table_size, x);
}

/** Add gamma of sRGB. */
float ifx_to_gamma(float x)
{
	if (x < 0)
		return x * 12.92f;
	if (x >= 1)
		return x == 1 ? 1 : 1.055f * powf(x, 1 / 2.4f) - 0.055f;
	return look(gamma_table, table_size, x);
}

/** Convert a buffer to the form which is needed. */
void ifx_convert(ifx_buf_t *buf, bool linear, bool premult)
{
	size_t count = (size_t) buf->w * buf->h;
	ifx_v4_t *px = buf->px;

	if (buf->premult && (buf->linear != linear || !premult)) {
		for (size_t i = 0; i < count && !buf->opaque; i++) {
			float a = px[i][3];

			if (a > 0 && a < 1) {
				px[i] *= ifx_set1(1 / a);
				px[i][3] = a;
			}
		}
		buf->premult = false;
	}
	if (buf->linear != linear) {
		float (*func)(float) = linear ? ifx_to_linear : ifx_to_gamma;

		for (size_t i = 0; i < count; i++) {
			float a = px[i][3];

			px[i] = (ifx_v4_t) { func(px[i][0]), func(px[i][1]),
			    func(px[i][2]), a };
		}
		buf->linear = linear;
	}
	if (premult && !buf->premult) {
		for (size_t i = 0; i < count && !buf->opaque; i++) {
			float a = px[i][3];

			px[i] *= ifx_set1(a);
			px[i][3] = a;
		}
		buf->premult = true;
	}
}

/** Convert 0xRRGGBB. */
ifx_v4_t ifx_color_value(double color, bool linear)
{
	unsigned c = (unsigned) color;
	ifx_v4_t value = { (c >> 16 & 0xff) / 255.0f, (c >> 8 & 0xff) / 255.0f,
	    (c & 0xff) / 255.0f, 1 };

	for (int i = 0; i < 3 && linear; i++)
		value[i] = ifx_to_linear(value[i]);
	return value;
}

/** Convert a color with gamma, not multiplied, to a pixel for the screen. */
uint32_t ifx_pack(ifx_v4_t c)
{
	float a = ifx_clampf(c[3], 0, 1);
	uint32_t pixel = (uint32_t) (a * 255 + 0.5f) << 24;

	for (int i = 0; i < 3; i++) {
		pixel |= (uint32_t) (ifx_clampf(c[i], 0, 1) * a * 255 + 0.5f) <<
		    (16 - 8 * i);
	}
	return pixel;
}

/*
 * Filters which are a matrix
 */

static double power_of_two(double x)
{
	return pow(2, x);
}

static errno_t matrix_new(ifx_node_t *node, matrix_t **rm)
{
	matrix_t *m = memalign(16, sizeof(matrix_t));

	if (m == NULL)
		return ENOMEM;
	*m = (matrix_t) { { { 1, 0, 0, 0 }, { 0, 1, 0, 0 }, { 0, 0, 1, 0 },
	    { 0, 0, 0, 1 }, { 0, 0, 0, 0 } } };
	node->data = m;
	*rm = m;
	return EOK;
}

static void matrix_point(const ifx_node_t *node, ifx_buf_t *buf)
{
	const matrix_t m = *(const matrix_t *) node->data;
	size_t count = (size_t) buf->w * buf->h;

	for (size_t i = 0; i < count; i++) {
		ifx_v4_t c = buf->px[i];

		buf->px[i] = m.col[0] * ifx_set1(c[0]) +
		    m.col[1] * ifx_set1(c[1]) + m.col[2] * ifx_set1(c[2]) +
		    m.col[3] * ifx_set1(c[3]) + m.col[4];
	}
}

/** Mix each color with gray, 1 changes nothing. */
static void matrix_gray(matrix_t *m, float keep, float r, float g, float b)
{
	const float weights[] = { r, g, b };

	for (int in = 0; in < 3; in++) {
		for (int out = 0; out < 3; out++) {
			m->col[in][out] = (1 - keep) * weights[in] +
			    (in == out ? keep : 0);
		}
	}
}

static errno_t brightness_prepare(ifx_worker_t *worker, ifx_node_t *node)
{
	float v = ifx_num(node, 0);
	matrix_t *m;
	errno_t rc = matrix_new(node, &m);

	if (rc == EOK)
		m->col[4] = (ifx_v4_t) { v, v, v, 0 };
	return rc;
}

static errno_t contrast_prepare(ifx_worker_t *worker, ifx_node_t *node)
{
	float v = ifx_num(node, 0);
	float add = 0.5f - 0.5f * v;
	matrix_t *m;
	errno_t rc = matrix_new(node, &m);

	if (rc != EOK)
		return rc;
	for (int i = 0; i < 3; i++)
		m->col[i][i] = v;
	m->col[4] = (ifx_v4_t) { add, add, add, 0 };
	return EOK;
}

static errno_t saturation_prepare(ifx_worker_t *worker, ifx_node_t *node)
{
	matrix_t *m;
	errno_t rc = matrix_new(node, &m);

	if (rc == EOK)
		matrix_gray(m, ifx_num(node, 0), GAMMA_R, GAMMA_G, GAMMA_B);
	return rc;
}

static errno_t grayscale_prepare(ifx_worker_t *worker, ifx_node_t *node)
{
	matrix_t *m;
	errno_t rc = matrix_new(node, &m);

	if (rc == EOK) {
		matrix_gray(m, 1 - ifx_num(node, 0), LINEAR_R, LINEAR_G,
		    LINEAR_B);
	}
	return rc;
}

static errno_t exposure_prepare(ifx_worker_t *worker, ifx_node_t *node)
{
	matrix_t *m;
	errno_t rc = matrix_new(node, &m);

	for (int i = 0; i < 3 && rc == EOK; i++)
		m->col[i][i] = power_of_two(ifx_num(node, 0));
	return rc;
}

/** Multiply channels and keep the lightness of white. */
static void matrix_gains(matrix_t *m, float r, float g, float b)
{
	float sum = r * LINEAR_R + g * LINEAR_G + b * LINEAR_B;

	m->col[0][0] = r / sum;
	m->col[1][1] = g / sum;
	m->col[2][2] = b / sum;
}

static errno_t temperature_prepare(ifx_worker_t *worker, ifx_node_t *node)
{
	double warm = ifx_num(node, 0);
	double tint = ifx_num(node, 1);
	matrix_t *m;
	errno_t rc = matrix_new(node, &m);

	if (rc == EOK) {
		matrix_gains(m, power_of_two(0.6 * warm + 0.2 * tint), power_of_two(-0.5 *
		    tint), power_of_two(-0.9 * warm + 0.2 * tint));
	}
	return rc;
}

static errno_t white_prepare(ifx_worker_t *worker, ifx_node_t *node)
{
	ifx_v4_t c = ifx_color_value(ifx_num(node, 0), true);
	double strength = ifx_num(node, 1);
	matrix_t *m;
	errno_t rc = matrix_new(node, &m);

	if (rc != EOK)
		return rc;
	/* There is nothing to divide by in black */
	for (int i = 0; i < 3; i++)
		c[i] = pow(max(c[i], 0.002f), -strength);
	matrix_gains(m, c[0], c[1], c[2]);
	return EOK;
}

static errno_t hue_prepare(ifx_worker_t *worker, ifx_node_t *node)
{
	double angle = ifx_num(node, 0) * M_PI / 180;
	float c = cos(angle);
	float s = sin(angle);
	matrix_t *m;
	errno_t rc = matrix_new(node, &m);

	if (rc != EOK)
		return rc;
	/* Rotation around the gray axis which keeps the lightness */
	m->col[0] = (ifx_v4_t) { 0.213f + 0.787f * c - 0.213f * s,
	    0.213f - 0.213f * c + 0.143f * s, 0.213f - 0.213f * c - 0.787f * s,
	    0 };
	m->col[1] = (ifx_v4_t) { 0.715f - 0.715f * c - 0.715f * s,
	    0.715f + 0.285f * c + 0.140f * s, 0.715f - 0.715f * c + 0.715f * s,
	    0 };
	m->col[2] = (ifx_v4_t) { 0.072f - 0.072f * c + 0.928f * s,
	    0.072f - 0.072f * c - 0.283f * s, 0.072f + 0.928f * c + 0.072f * s,
	    0 };
	return EOK;
}

static errno_t sepia_prepare(ifx_worker_t *worker, ifx_node_t *node)
{
	static const float sepia[3][3] = {
		{ 0.393f, 0.349f, 0.272f },
		{ 0.769f, 0.686f, 0.534f },
		{ 0.189f, 0.168f, 0.131f }
	};
	float amount = ifx_num(node, 0);
	matrix_t *m;
	errno_t rc = matrix_new(node, &m);

	for (int in = 0; in < 3 && rc == EOK; in++) {
		for (int out = 0; out < 3; out++) {
			m->col[in][out] = amount * sepia[in][out] +
			    (in == out ? 1 - amount : 0);
		}
	}
	return rc;
}

static errno_t invert_prepare(ifx_worker_t *worker, ifx_node_t *node)
{
	float amount = ifx_num(node, 0);
	matrix_t *m;
	errno_t rc = matrix_new(node, &m);

	if (rc != EOK)
		return rc;
	for (int i = 0; i < 3; i++)
		m->col[i][i] = 1 - 2 * amount;
	m->col[4] = (ifx_v4_t) { amount, amount, amount, 0 };
	return EOK;
}

static errno_t matrix_prepare(ifx_worker_t *worker, ifx_node_t *node)
{
	const double *list = node->image->params->values[0].list;
	matrix_t *m;
	errno_t rc = matrix_new(node, &m);

	for (int out = 0; out < 4 && rc == EOK; out++) {
		for (int in = 0; in < 5; in++)
			m->col[in][out] = list[5 * out + in];
	}
	return rc;
}

static void free_matrix_point(const ifx_node_t *node, ifx_buf_t *buf)
{
	size_t count = (size_t) buf->w * buf->h;

	matrix_point(node, buf);
	/* It is the only one which can change alpha */
	buf->opaque = false;
	for (size_t i = 0; i < count; i++)
		buf->px[i][3] = ifx_clampf(buf->px[i][3], 0, 1);
}

const ifx_ops_t ifx_brightness_ops = {
	.prepare = brightness_prepare,
	.point = matrix_point
};

const ifx_ops_t ifx_contrast_ops = {
	.prepare = contrast_prepare,
	.point = matrix_point
};

const ifx_ops_t ifx_saturation_ops = {
	.prepare = saturation_prepare,
	.point = matrix_point
};

const ifx_ops_t ifx_grayscale_ops = {
	.prepare = grayscale_prepare,
	.point = matrix_point,
	.linear = true
};

const ifx_ops_t ifx_exposure_ops = {
	.prepare = exposure_prepare,
	.point = matrix_point,
	.linear = true
};

const ifx_ops_t ifx_temperature_ops = {
	.prepare = temperature_prepare,
	.point = matrix_point,
	.linear = true
};

const ifx_ops_t ifx_white_ops = {
	.prepare = white_prepare,
	.point = matrix_point,
	.linear = true
};

const ifx_ops_t ifx_hue_ops = {
	.prepare = hue_prepare,
	.point = matrix_point
};

const ifx_ops_t ifx_sepia_ops = {
	.prepare = sepia_prepare,
	.point = matrix_point
};

const ifx_ops_t ifx_invert_ops = {
	.prepare = invert_prepare,
	.point = matrix_point
};

const ifx_ops_t ifx_matrix_ops = {
	.prepare = matrix_prepare,
	.point = free_matrix_point
};

/*
 * Filters which are a table
 */

static errno_t lut_new(ifx_node_t *node, lut_t **rlut)
{
	*rlut = malloc(sizeof(lut_t));
	node->data = *rlut;
	return *rlut != NULL ? EOK : ENOMEM;
}

static void lut_point(const ifx_node_t *node, ifx_buf_t *buf)
{
	const lut_t *lut = node->data;
	size_t count = (size_t) buf->w * buf->h;

	for (size_t i = 0; i < count; i++) {
		for (int c = 0; c < 3; c++) {
			float x = buf->px[i][c];

			buf->px[i][c] = x <= 0 ? lut->value[c][0] : x >= 1 ?
			    lut->value[c][lut_size] : look(lut->value[c],
			    lut_size, x);
		}
	}
}

static errno_t gamma_prepare(ifx_worker_t *worker, ifx_node_t *node)
{
	double power = 1 / ifx_num(node, 0);
	lut_t *lut;
	errno_t rc = lut_new(node, &lut);

	for (int i = 0; i <= lut_size && rc == EOK; i++) {
		lut->value[0][i] = lut->value[1][i] = lut->value[2][i] =
		    pow((double) i / lut_size, power);
	}
	return rc;
}

static errno_t levels_prepare(ifx_worker_t *worker, ifx_node_t *node)
{
	double black = ifx_num(node, 0);
	double range = ifx_num(node, 1) - black;
	double power = 1 / ifx_num(node, 2);
	double low = ifx_num(node, 3);
	double high = ifx_num(node, 4);
	lut_t *lut;
	errno_t rc = lut_new(node, &lut);

	for (int i = 0; i <= lut_size && rc == EOK; i++) {
		double x = (double) i / lut_size - black;

		/* Without any range there are only two values */
		x = range > 0 ? x / range : x > 0 ? 1 : 0;
		x = pow(ifx_clampf(x, 0, 1), power);
		lut->value[0][i] = lut->value[1][i] = lut->value[2][i] =
		    low + x * (high - low);
	}
	return rc;
}

/** Compute a smooth curve which never goes beyond its points. */
static void curve(const ifx_value_t *points, float *table)
{
	const double *p = points->list;
	int n = points->count / 2;
	double slope[max_points] = { 0 };
	double tangent[max_points];
	int k = 0;

	for (int i = 0; i < n - 1; i++) {
		slope[i] = (p[2 * i + 3] - p[2 * i + 1]) /
		    (p[2 * i + 2] - p[2 * i]);
	}
	/* Fritsch and Carlson */
	tangent[0] = slope[0];
	tangent[n - 1] = slope[n - 2];
	for (int i = 1; i < n - 1; i++) {
		double a = slope[i - 1];
		double b = slope[i];

		tangent[i] = a * b <= 0 ? 0 : 2 * a * b / (a + b);
	}
	for (int i = 0; i <= lut_size; i++) {
		double x = (double) i / lut_size;
		double width, t, y;

		while (k < n - 2 && x > p[2 * k + 2])
			k++;
		if (x <= p[0]) {
			y = p[1];
		} else if (x >= p[2 * n - 2]) {
			y = p[2 * n - 1];
		} else {
			width = p[2 * k + 2] - p[2 * k];
			t = (x - p[2 * k]) / width;
			y = (1 + 2 * t) * (1 - t) * (1 - t) * p[2 * k + 1] +
			    t * (1 - t) * (1 - t) * width * tangent[k] +
			    t * t * (3 - 2 * t) * p[2 * k + 3] +
			    t * t * (t - 1) * width * tangent[k + 1];
		}
		table[i] = ifx_clampf(y, 0, 1);
	}
}

static errno_t curves_prepare(ifx_worker_t *worker, ifx_node_t *node)
{
	const ifx_value_t *values = node->image->params->values;
	float all[lut_size + 2];
	lut_t *lut;
	errno_t rc = lut_new(node, &lut);

	if (rc != EOK)
		return rc;
	curve(&values[0], all);
	all[lut_size + 1] = all[lut_size];
	for (int c = 0; c < 3; c++) {
		curve(&values[c + 1], lut->value[c]);
		for (int i = 0; i <= lut_size; i++) {
			lut->value[c][i] = look(all, lut_size,
			    lut->value[c][i]);
		}
	}
	return EOK;
}

const ifx_ops_t ifx_gamma_ops = {
	.prepare = gamma_prepare,
	.point = lut_point
};

const ifx_ops_t ifx_levels_ops = {
	.prepare = levels_prepare,
	.point = lut_point
};

const ifx_ops_t ifx_curves_ops = {
	.prepare = curves_prepare,
	.point = lut_point
};

/** @}
 */
