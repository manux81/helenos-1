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
 * @file Conversion of curves to lines
 */

#include <errno.h>
#include <stdbool.h>
#include <vgfx/fix.h>
#include <vgfx/matrix.h>
#include <vgfx/path.h>
#include "../private/flatten.h"

enum {
	/** Greatest number of lines that replace one curve */
	segments_max = 256
};

/** Magnitude of second difference of three numbers. */
static int64_t second_diff(vgfx_fix_t a, vgfx_fix_t b, vgfx_fix_t c)
{
	int64_t d = (int64_t) a - 2 * (int64_t) b + c;

	return d < 0 ? -d : d;
}

/** Choose number of lines that replace a curve.
 *
 * With n lines the curve is at most 3/4 * d / n^2 away from them, where d is
 * the greatest second difference of the control points. The result keeps
 * the distance under 1/16 of a pixel.
 *
 * @param p Four control points
 * @param scale How much are the points going to be enlarged
 */
static unsigned segments(const vgfx_point_t *p, vgfx_fix_t scale)
{
	int64_t d = 0;
	uint64_t n2;
	unsigned n;

	for (int i = 0; i < 2; i++) {
		int64_t dx = second_diff(p[i].x, p[i + 1].x, p[i + 2].x);
		int64_t dy = second_diff(p[i].y, p[i + 1].y, p[i + 2].y);

		if (dx + dy > d)
			d = dx + dy;
	}

	/* The sum is less than 2^35, the product would not fit */
	n2 = 12 * (((uint64_t) d >> 8) * ((uint32_t) scale >> 8) >> 16);
	n = vgfx_isqrt(n2) + 1;
	return n < segments_max ? n : segments_max;
}

/** Compute coordinate of a point on cubic Bezier curve at i / n. */
static vgfx_fix_t bezier(vgfx_fix_t a, vgfx_fix_t b, vgfx_fix_t c,
    vgfx_fix_t d, int64_t i, int64_t n)
{
	int64_t j = n - i;
	int64_t sum = j * j * j * a + 3 * j * j * i * b + 3 * j * i * i * c +
	    i * i * i * d;
	int64_t n3 = n * n * n;

	return (vgfx_fix_t) ((sum + (sum < 0 ? -n3 : n3) / 2) / n3);
}

/** Convert path to lines.
 *
 * @param path Path
 * @param m Transformation applied to the points or @c NULL
 * @param scale How much are the results going to be enlarged. This affects
 *              precision, the results are not multiplied by it.
 * @param ops Receiver of lines
 * @param arg Argument to @a ops
 * @return EOK on success or error returned by the receiver
 */
errno_t vgfx_flatten(const vgfx_path_t *path, const vgfx_matrix_t *m,
    vgfx_fix_t scale, const vgfx_flatten_ops_t *ops, void *arg)
{
	vgfx_path_iter_t iter;
	const vgfx_point_t *points;
	vgfx_verb_t verb;
	vgfx_point_t start = { 0, 0 };
	/* Current point followed by points of the element */
	vgfx_point_t p[4] = { { 0, 0 } };
	bool open = false;
	unsigned cnt;
	errno_t rc = EOK;

	vgfx_path_first(path, &iter);
	while (rc == EOK && vgfx_path_next(&iter, &verb, &points)) {
		size_t n = verb == vgfx_curve_to ? 3 :
		    verb == vgfx_close ? 0 : 1;

		for (size_t i = 0; i < n; i++) {
			p[i + 1] = points[i];
			if (m != NULL)
				vgfx_matrix_transform(m, &points[i], &p[i + 1]);
		}

		if ((verb == vgfx_line_to || verb == vgfx_curve_to) && !open) {
			/* Previous subpath was closed, continue from its start */
			rc = ops->move_to(arg, &p[0]);
			if (rc != EOK)
				return rc;
			start = p[0];
			open = true;
		}

		switch (verb) {
		case vgfx_move_to:
			if (open)
				rc = ops->end(arg, false);
			if (rc == EOK)
				rc = ops->move_to(arg, &p[1]);
			open = true;
			start = p[1];
			p[0] = p[1];
			break;
		case vgfx_line_to:
			rc = ops->line_to(arg, &p[1]);
			p[0] = p[1];
			break;
		case vgfx_curve_to:
			cnt = segments(p, scale);
			for (unsigned i = 1; rc == EOK && i < cnt; i++) {
				vgfx_point_t q;

				q.x = bezier(p[0].x, p[1].x, p[2].x, p[3].x,
				    i, cnt);
				q.y = bezier(p[0].y, p[1].y, p[2].y, p[3].y,
				    i, cnt);
				rc = ops->line_to(arg, &q);
			}
			if (rc == EOK)
				rc = ops->line_to(arg, &p[3]);
			p[0] = p[3];
			break;
		case vgfx_close:
			if (open)
				rc = ops->end(arg, true);
			open = false;
			p[0] = start;
			break;
		}
	}

	if (rc == EOK && open)
		rc = ops->end(arg, false);
	return rc;
}

/** @}
 */
