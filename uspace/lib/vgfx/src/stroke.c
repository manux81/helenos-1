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
 * @file Conversion of strokes to outlines
 */

#include <errno.h>
#include <stdbool.h>
#include <stdlib.h>
#include <vgfx/fix.h>
#include <vgfx/path.h>
#include <vgfx/stroke.h>
#include "../private/flatten.h"

/*
 * Every part of the stroke, that is a line, a corner or an end, is added to
 * the outline as a separate polygon. All of them have the same orientation,
 * so their union is what gets filled when the non-zero rule is used.
 */

enum {
	circle_min = 8,
	circle_max = 64,
	/** Greatest number of dashes and gaps in a stroke */
	dashes_max = 65536
};

typedef struct {
	const vgfx_stroke_style_t *style;
	/** Half of line width */
	vgfx_fix_t radius;
	/** Resulting outline */
	vgfx_path_t *out;
	/** Number of dashes and gaps so far */
	unsigned ndashes;
	/** Points of current subpath */
	vgfx_point_t *points;
	size_t npoints;
	size_t alloc;
	/** Points of current dash */
	vgfx_point_t *dash;
	size_t dash_alloc;
	/** Circle with the diameter of line width */
	vgfx_point_t circle[circle_max];
	size_t ncircle;
} stroker_t;

/** Initialize style to a solid line of width one. */
void vgfx_stroke_style_init(vgfx_stroke_style_t *style)
{
	style->width = vgfx_fix_one;
	style->cap = vgfx_cap_butt;
	style->join = vgfx_join_miter;
	style->miter_limit = VGFX_FIX(10);
	style->ndash = 0;
	style->dash_phase = 0;
}

/** Determine whether stroke style is valid.
 *
 * @return EOK or EINVAL
 */
errno_t vgfx_stroke_style_check(const vgfx_stroke_style_t *style)
{
	int64_t total = 0;

	if (style->width < 0 || !vgfx_coord_valid(style->width) ||
	    style->miter_limit < vgfx_fix_one || style->ndash > vgfx_dash_max ||
	    style->dash_phase < 0 || style->cap > vgfx_cap_square ||
	    style->join > vgfx_join_bevel)
		return EINVAL;

	for (size_t i = 0; i < style->ndash; i++) {
		if (style->dash[i] < 0)
			return EINVAL;
		total += style->dash[i];
	}

	return style->ndash > 0 && total == 0 ? EINVAL : EOK;
}

/** Add offset to a point. */
static vgfx_point_t offset(vgfx_point_t p, int64_t x, int64_t y)
{
	p.x = vgfx_fix_sat(p.x + x);
	p.y = vgfx_fix_sat(p.y + y);
	return p;
}

/** Get unit vector pointing from @a a to @a b. The points must differ. */
static vgfx_point_t direction(vgfx_point_t a, vgfx_point_t b)
{
	int64_t dx = (int64_t) b.x - a.x;
	int64_t dy = (int64_t) b.y - a.y;
	int64_t len;
	vgfx_point_t d;

	/* Short vectors need to be enlarged to keep precision */
	while (dx < vgfx_fix_one && dx > -vgfx_fix_one && dy < vgfx_fix_one &&
	    dy > -vgfx_fix_one) {
		dx *= 2;
		dy *= 2;
	}

	len = vgfx_fix_hypot(dx, dy);
	d.x = (vgfx_fix_t) (dx * vgfx_fix_one / len);
	d.y = (vgfx_fix_t) (dy * vgfx_fix_one / len);
	return d;
}

static errno_t add_circle(stroker_t *s, vgfx_point_t c)
{
	vgfx_point_t p[circle_max];

	for (size_t i = 0; i < s->ncircle; i++)
		p[i] = offset(c, s->circle[i].x, s->circle[i].y);
	return vgfx_path_polygon(s->out, p, s->ncircle);
}

/** Add line of the given direction. */
static errno_t add_line(stroker_t *s, vgfx_point_t a, vgfx_point_t b,
    vgfx_point_t d)
{
	vgfx_fix_t nx = vgfx_fix_mul(d.y, s->radius);
	vgfx_fix_t ny = -vgfx_fix_mul(d.x, s->radius);
	vgfx_point_t p[4] = {
		offset(a, nx, ny), offset(b, nx, ny),
		offset(b, -nx, -ny), offset(a, -nx, -ny)
	};

	return vgfx_path_polygon(s->out, p, 4);
}

/** Add corner between two lines.
 *
 * @param p Common point
 * @param d0 Direction of the first line
 * @param d1 Direction of the second line
 */
static errno_t add_join(stroker_t *s, vgfx_point_t p, vgfx_point_t d0,
    vgfx_point_t d1)
{
	/* Sine and cosine of the angle between the lines */
	int64_t sin = ((int64_t) d0.x * d1.y - (int64_t) d0.y * d1.x) >> 16;
	int64_t cos = ((int64_t) d0.x * d1.x + (int64_t) d0.y * d1.y) >> 16;
	vgfx_join_t join = s->style->join;
	vgfx_point_t q[4];
	int64_t n0x, n0y, n1x, n1y;
	int64_t limit;
	size_t n = 0;

	if (sin == 0 && cos > 0)
		return EOK;

	/* Shape does not matter if the lines are almost parallel */
	if (cos > VGFX_FRAC(97, 100))
		join = vgfx_join_miter;
	if (join == vgfx_join_round)
		return add_circle(s, p);

	/* Normals on the outer side */
	n0x = vgfx_fix_mul(d0.y, s->radius);
	n0y = -vgfx_fix_mul(d0.x, s->radius);
	n1x = vgfx_fix_mul(d1.y, s->radius);
	n1y = -vgfx_fix_mul(d1.x, s->radius);
	if (sin < 0) {
		int64_t t = n0x;

		n0x = -n1x;
		n1x = -t;
		t = n0y;
		n0y = -n1y;
		n1y = -t;
	}

	q[n++] = p;
	q[n++] = offset(p, n0x, n0y);

	/* Length of the corner squared is 2 / (1 + cos) times line width */
	limit = s->style->miter_limit < VGFX_FIX(100) ?
	    s->style->miter_limit : VGFX_FIX(100);
	if (join == vgfx_join_miter && vgfx_fix_one + cos > 0 &&
	    ((limit * limit) >> 16) * (vgfx_fix_one + cos) >=
	    (int64_t) 2 << 32) {
		q[n++] = offset(p,
		    (n0x + n1x) * vgfx_fix_one / (vgfx_fix_one + cos),
		    (n0y + n1y) * vgfx_fix_one / (vgfx_fix_one + cos));
	}

	q[n++] = offset(p, n1x, n1y);
	return vgfx_path_polygon(s->out, q, n);
}

/** Add end of a line.
 *
 * @param p End point
 * @param d Direction out of the line
 */
static errno_t add_cap(stroker_t *s, vgfx_point_t p, vgfx_point_t d)
{
	vgfx_point_t q;

	switch (s->style->cap) {
	case vgfx_cap_round:
		return add_circle(s, p);
	case vgfx_cap_square:
		q = offset(p, vgfx_fix_mul(d.x, s->radius),
		    vgfx_fix_mul(d.y, s->radius));
		return add_line(s, p, q, d);
	default:
		return EOK;
	}
}

/** Add line that consists of any number of points. */
static errno_t add_polyline(stroker_t *s, const vgfx_point_t *p, size_t n,
    bool closed)
{
	vgfx_point_t first = { vgfx_fix_one, 0 };
	vgfx_point_t last = first;
	size_t lines = 0;
	size_t cnt = closed ? n : n - 1;
	errno_t rc;

	for (size_t i = 0; i < cnt; i++) {
		vgfx_point_t a = p[i];
		vgfx_point_t b = p[(i + 1) % n];
		vgfx_point_t d;

		if (a.x == b.x && a.y == b.y)
			continue;

		d = direction(a, b);
		if (lines == 0) {
			first = d;
		} else {
			rc = add_join(s, a, last, d);
			if (rc != EOK)
				return rc;
		}

		rc = add_line(s, a, b, d);
		if (rc != EOK)
			return rc;
		last = d;
		++lines;
	}

	if (closed && lines > 1)
		return add_join(s, p[0], last, first);

	/* A single point is drawn as a dot, if the ends are visible */
	rc = add_cap(s, p[n - 1], last);
	if (rc != EOK)
		return rc;
	first.x = -first.x;
	first.y = -first.y;
	return add_cap(s, p[0], first);
}

/** Add point to an array. */
static errno_t push(vgfx_point_t **points, size_t *n, size_t *alloc,
    vgfx_point_t p)
{
	if (*n == *alloc) {
		size_t nalloc = *alloc != 0 ? *alloc * 2 : 64;
		vgfx_point_t *npoints = realloc(*points,
		    nalloc * sizeof(vgfx_point_t));

		if (npoints == NULL)
			return ENOMEM;
		*points = npoints;
		*alloc = nalloc;
	}

	(*points)[(*n)++] = p;
	return EOK;
}

/** Split line to dashes. */
static errno_t add_dashed(stroker_t *s, bool closed)
{
	const vgfx_stroke_style_t *style = s->style;
	size_t cnt = closed ? s->npoints : s->npoints - 1;
	int64_t left = style->dash_phase;
	int64_t total = 0;
	size_t idx = 0;
	bool on = true;
	size_t n = 0;
	errno_t rc;

	/* Odd number of lengths repeats with dashes and gaps swapped */
	for (size_t i = 0; i < style->ndash; i++)
		total += style->dash[i];
	left %= 2 * total;
	while (left >= style->dash[idx]) {
		left -= style->dash[idx];
		idx = (idx + 1) % style->ndash;
		on = !on;
	}
	left = style->dash[idx] - left;

	if (on) {
		rc = push(&s->dash, &n, &s->dash_alloc, s->points[0]);
		if (rc != EOK)
			return rc;
	}

	for (size_t i = 0; i < cnt; i++) {
		vgfx_point_t a = s->points[i];
		vgfx_point_t b = s->points[(i + 1) % s->npoints];
		int64_t dx = (int64_t) b.x - a.x;
		int64_t dy = (int64_t) b.y - a.y;
		int64_t len = vgfx_fix_hypot(dx, dy);
		int64_t pos = 0;

		if (len == 0)
			continue;

		while (len - pos >= left) {
			vgfx_point_t p;

			/* Protection from dashes that are too short to see */
			if (++s->ndashes > dashes_max)
				return ELIMIT;

			pos += left;
			/* The products would not fit in 64 bits */
			p = offset(a, dx * (pos >> 2) / ((len >> 2) + 1),
			    dy * (pos >> 2) / ((len >> 2) + 1));

			if (on) {
				rc = push(&s->dash, &n, &s->dash_alloc, p);
				if (rc == EOK)
					rc = add_polyline(s, s->dash, n, false);
				if (rc != EOK)
					return rc;
			}

			/* Next dash or gap starts where this one ended */
			n = 0;
			on = !on;
			idx = (idx + 1) % style->ndash;
			left = style->dash[idx];
			if (on) {
				rc = push(&s->dash, &n, &s->dash_alloc, p);
				if (rc != EOK)
					return rc;
			}
		}

		left -= len - pos;
		if (on) {
			rc = push(&s->dash, &n, &s->dash_alloc, b);
			if (rc != EOK)
				return rc;
		}
	}

	return on && n > 1 ? add_polyline(s, s->dash, n, false) : EOK;
}

static errno_t stroke_line_to(void *arg, const vgfx_point_t *p)
{
	stroker_t *s = (stroker_t *) arg;

	return push(&s->points, &s->npoints, &s->alloc, *p);
}

static errno_t stroke_move_to(void *arg, const vgfx_point_t *p)
{
	stroker_t *s = (stroker_t *) arg;

	s->npoints = 0;
	return stroke_line_to(arg, p);
}

static errno_t stroke_end(void *arg, bool closed)
{
	stroker_t *s = (stroker_t *) arg;

	if (s->style->ndash > 0)
		return add_dashed(s, closed);
	return add_polyline(s, s->points, s->npoints, closed);
}

static const vgfx_flatten_ops_t stroke_ops = {
	.move_to = stroke_move_to,
	.line_to = stroke_line_to,
	.end = stroke_end
};

/** Convert stroke to an outline.
 *
 * Filling the outline using the non-zero rule gives the same picture as
 * drawing the stroke.
 *
 * @param path Path to be stroked
 * @param style Stroke style
 * @param scale How much is the result going to be enlarged. This affects
 *              precision, the result is not multiplied by it.
 * @param out Path to which the outline is added
 * @return EOK on success, EINVAL if the style is not valid, ERANGE if
 *         a coordinate is too large, ELIMIT if the outline is too long,
 *         ENOMEM if out of memory
 */
errno_t vgfx_stroke_to_path(const vgfx_path_t *path,
    const vgfx_stroke_style_t *style, vgfx_fix_t scale, vgfx_path_t *out)
{
	stroker_t s = { .style = style, .out = out };
	uint32_t pixels;
	errno_t rc;

	rc = vgfx_stroke_style_check(style);
	if (rc != EOK)
		return rc;

	s.radius = style->width / 2;
	if (s.radius == 0)
		return EOK;

	/* Radius in pixels determines how smooth the circle needs to be */
	pixels = (uint32_t) (vgfx_fix_mul(s.radius, scale) >> vgfx_fix_shift);
	s.ncircle = circle_min + 4 * vgfx_isqrt(4 * (uint64_t) pixels);
	if (s.ncircle > circle_max)
		s.ncircle = circle_max;
	for (size_t i = 0; i < s.ncircle; i++) {
		vgfx_fix_t sin, cos;

		vgfx_sincos((vgfx_fix_t) ((int64_t) VGFX_FIX(360) * i /
		    s.ncircle), &sin, &cos);
		s.circle[i].x = vgfx_fix_mul(cos, s.radius);
		s.circle[i].y = vgfx_fix_mul(sin, s.radius);
	}

	rc = vgfx_flatten(path, NULL, scale, &stroke_ops, &s);
	free(s.points);
	free(s.dash);
	return rc;
}

/** @}
 */
