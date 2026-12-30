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
 * @file Compositing of two pictures
 */

#pragma GCC optimize("O3")

#include <macros.h>
#include <math.h>
#include <mem.h>
#include "../private/imagefx.h"

typedef enum {
	mode_normal,
	mode_multiply,
	mode_screen,
	mode_overlay,
	mode_darken,
	mode_lighten,
	mode_difference
} blend_mode_t;

/** Mix two colors which are not multiplied by alpha. */
static inline ifx_v4_t mix(blend_mode_t mode, ifx_v4_t below, ifx_v4_t above)
{
	const ifx_v4_t one = ifx_set1(1);
	const ifx_v4_t two = ifx_set1(2);

	switch (mode) {
	case mode_multiply:
		return below * above;
	case mode_screen:
		return below + above - below * above;
	case mode_overlay:
		return ifx_select(below <= ifx_set1(0.5f), two * below * above,
		    one - two * (one - below) * (one - above));
	case mode_darken:
		return ifx_min(below, above);
	case mode_lighten:
		return ifx_max(below, above);
	case mode_difference:
		return ifx_max(below, above) - ifx_min(below, above);
	default:
		return above;
	}
}

/** Mix all pixels. The compiler makes a version for each mode. */
static inline void mix_all(blend_mode_t mode, ifx_buf_t *buf,
    const ifx_buf_t *over, float opacity)
{
	size_t count = (size_t) buf->w * buf->h;

	for (size_t i = 0; i < count; i++) {
		ifx_v4_t below = buf->px[i];
		ifx_v4_t above = over->px[i];
		float ab = below[3];
		float as = above[3] * opacity;
		float a = as + ab - as * ab;
		ifx_v4_t c;

		if (as <= 0)
			continue;
		c = ifx_set1(as * (1 - ab)) * above + ifx_set1(as * ab) *
		    mix(mode, below, above) + ifx_set1((1 - as) * ab) * below;
		c *= ifx_set1(1 / a);
		c[3] = a;
		buf->px[i] = c;
	}
}

/** Compute the other picture for a rectangle, transparent around it. */
static bool eval_second(ifx_worker_t *worker, const ifx_node_t *node, double x,
    double y, bool linear, ifx_buf_t *over, const ifx_buf_t *buf)
{
	int left = buf->x - (int) floor(x * node->scale + 0.5);
	int top = buf->y - (int) floor(y * node->scale + 0.5);

	return ifx_eval_around(worker, node->second, ifx_edge_clear, linear,
	    false, over, left, top, buf->w, buf->h);
}

static bool blend(ifx_worker_t *worker, const ifx_node_t *node, ifx_buf_t *buf,
    blend_mode_t mode)
{
	float opacity = ifx_num(node, 1);
	bool linear = mode == mode_normal;
	ifx_buf_t in, over;

	if (!ifx_eval(worker, node->in, &in, buf->x, buf->y, buf->w, buf->h))
		return false;
	ifx_convert(&in, linear, false);
	if (!eval_second(worker, node, ifx_num(node, 2), ifx_num(node, 3),
	    linear, &over, &in)) {
		ifx_buf_fini(worker, &in);
		return false;
	}
	switch (mode) {
	case mode_normal:
		mix_all(mode_normal, &in, &over, opacity);
		break;
	case mode_multiply:
		mix_all(mode_multiply, &in, &over, opacity);
		break;
	case mode_screen:
		mix_all(mode_screen, &in, &over, opacity);
		break;
	case mode_overlay:
		mix_all(mode_overlay, &in, &over, opacity);
		break;
	case mode_darken:
		mix_all(mode_darken, &in, &over, opacity);
		break;
	case mode_lighten:
		mix_all(mode_lighten, &in, &over, opacity);
		break;
	case mode_difference:
		mix_all(mode_difference, &in, &over, opacity);
		break;
	}
	ifx_buf_fini(worker, &over);
	ifx_buf_fini(worker, buf);
	*buf = in;
	return true;
}

static bool blend_run(ifx_worker_t *worker, const ifx_node_t *node,
    ifx_buf_t *buf)
{
	return blend(worker, node, buf, mode_normal);
}

static bool multiply_run(ifx_worker_t *worker, const ifx_node_t *node,
    ifx_buf_t *buf)
{
	return blend(worker, node, buf, mode_multiply);
}

static bool screen_run(ifx_worker_t *worker, const ifx_node_t *node,
    ifx_buf_t *buf)
{
	return blend(worker, node, buf, mode_screen);
}

static bool overlay_run(ifx_worker_t *worker, const ifx_node_t *node,
    ifx_buf_t *buf)
{
	return blend(worker, node, buf, mode_overlay);
}

static bool darken_run(ifx_worker_t *worker, const ifx_node_t *node,
    ifx_buf_t *buf)
{
	return blend(worker, node, buf, mode_darken);
}

static bool lighten_run(ifx_worker_t *worker, const ifx_node_t *node,
    ifx_buf_t *buf)
{
	return blend(worker, node, buf, mode_lighten);
}

static bool difference_run(ifx_worker_t *worker, const ifx_node_t *node,
    ifx_buf_t *buf)
{
	return blend(worker, node, buf, mode_difference);
}

static bool mask_run(ifx_worker_t *worker, const ifx_node_t *node,
    ifx_buf_t *buf)
{
	bool invert = ifx_num(node, 1) != 0;
	ifx_buf_t in, mask;

	if (!ifx_eval(worker, node->in, &in, buf->x, buf->y, buf->w, buf->h))
		return false;
	ifx_convert(&in, in.linear, false);
	if (!eval_second(worker, node, 0, 0, false, &mask, &in)) {
		ifx_buf_fini(worker, &in);
		return false;
	}
	for (int i = 0; i < in.w * in.h; i++) {
		ifx_v4_t m = mask.px[i];
		float keep = (0.299f * m[0] + 0.587f * m[1] + 0.114f * m[2]) *
		    m[3];

		keep = ifx_clampf(keep, 0, 1);
		in.px[i][3] *= invert ? 1 - keep : keep;
	}
	in.opaque = false;
	ifx_buf_fini(worker, &mask);
	ifx_buf_fini(worker, buf);
	*buf = in;
	return true;
}

const ifx_ops_t ifx_blend_ops = { .run = blend_run };
const ifx_ops_t ifx_multiply_ops = { .run = multiply_run };
const ifx_ops_t ifx_screen_ops = { .run = screen_run };
const ifx_ops_t ifx_overlay_ops = { .run = overlay_run };
const ifx_ops_t ifx_darken_ops = { .run = darken_run };
const ifx_ops_t ifx_lighten_ops = { .run = lighten_run };
const ifx_ops_t ifx_difference_ops = { .run = difference_run };
const ifx_ops_t ifx_mask_ops = { .run = mask_run };

/** @}
 */
