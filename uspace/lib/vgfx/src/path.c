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
 * @file Path
 */

#include <errno.h>
#include <stdlib.h>
#include <vgfx/fix.h>
#include <vgfx/matrix.h>
#include <vgfx/path.h>
#include "../private/path.h"

/** Distance of control points of a quarter of a circle, 0.5523 */
#define ARC_CONTROL 36195

/** Create empty path.
 *
 * @param rpath Place to store pointer to new path
 * @return EOK on success, ENOMEM if out of memory
 */
errno_t vgfx_path_create(vgfx_path_t **rpath)
{
	vgfx_path_t *path = calloc(1, sizeof(vgfx_path_t));

	if (path == NULL)
		return ENOMEM;

	*rpath = path;
	return EOK;
}

/** Destroy path.
 *
 * @param path Path or @c NULL
 */
void vgfx_path_destroy(vgfx_path_t *path)
{
	if (path == NULL)
		return;

	free(path->verbs);
	free(path->points);
	free(path);
}

/** Remove everything from a path. Memory is kept for further use. */
void vgfx_path_clear(vgfx_path_t *path)
{
	path->nverbs = 0;
	path->npoints = 0;
	path->has_current = false;
}

/** Add element to a path.
 *
 * The path does not change if the function fails.
 */
static errno_t add_element(vgfx_path_t *path, vgfx_verb_t verb,
    const vgfx_point_t *points, size_t npoints)
{
	for (size_t i = 0; i < npoints; i++) {
		if (!vgfx_coord_valid(points[i].x) ||
		    !vgfx_coord_valid(points[i].y))
			return ERANGE;
	}

	if (path->npoints + npoints > vgfx_path_points_max ||
	    path->nverbs >= vgfx_path_points_max)
		return ELIMIT;

	if (path->nverbs == path->verbs_alloc) {
		size_t alloc = path->verbs_alloc != 0 ?
		    path->verbs_alloc * 2 : 16;
		uint8_t *verbs = realloc(path->verbs, alloc);

		if (verbs == NULL)
			return ENOMEM;
		path->verbs = verbs;
		path->verbs_alloc = alloc;
	}

	if (path->npoints + npoints > path->points_alloc) {
		size_t alloc = path->points_alloc != 0 ?
		    path->points_alloc * 2 : 16;
		vgfx_point_t *npts = realloc(path->points,
		    alloc * sizeof(vgfx_point_t));

		if (npts == NULL)
			return ENOMEM;
		path->points = npts;
		path->points_alloc = alloc;
	}

	path->verbs[path->nverbs++] = verb;
	for (size_t i = 0; i < npoints; i++)
		path->points[path->npoints++] = points[i];

	if (npoints > 0) {
		path->current = points[npoints - 1];
		path->has_current = true;
	}

	return EOK;
}

/** Start new subpath.
 *
 * @return EOK on success, ERANGE if a coordinate is too large, ELIMIT if
 *         the path is too long, ENOMEM if out of memory. The other functions
 *         that add to a path return the same error codes.
 */
errno_t vgfx_path_move_to(vgfx_path_t *path, vgfx_fix_t x, vgfx_fix_t y)
{
	vgfx_point_t p = { x, y };
	errno_t rc = add_element(path, vgfx_move_to, &p, 1);

	if (rc == EOK)
		path->start = p;
	return rc;
}

/** Add line.
 *
 * @return EINVAL if there is no current point
 */
errno_t vgfx_path_line_to(vgfx_path_t *path, vgfx_fix_t x, vgfx_fix_t y)
{
	vgfx_point_t p = { x, y };

	if (!path->has_current)
		return EINVAL;
	return add_element(path, vgfx_line_to, &p, 1);
}

/** Add cubic Bezier curve.
 *
 * @return EINVAL if there is no current point
 */
errno_t vgfx_path_curve_to(vgfx_path_t *path, vgfx_fix_t x1, vgfx_fix_t y1,
    vgfx_fix_t x2, vgfx_fix_t y2, vgfx_fix_t x3, vgfx_fix_t y3)
{
	vgfx_point_t p[3] = { { x1, y1 }, { x2, y2 }, { x3, y3 } };

	if (!path->has_current)
		return EINVAL;
	return add_element(path, vgfx_curve_to, p, 3);
}

/** Get point in two thirds of the way from @a a to @a b. */
static vgfx_fix_t two_thirds(vgfx_fix_t a, vgfx_fix_t b)
{
	return (vgfx_fix_t) ((int64_t) a + ((int64_t) b - a) * 2 / 3);
}

/** Add quadratic Bezier curve. It is stored as a cubic one.
 *
 * @return EINVAL if there is no current point
 */
errno_t vgfx_path_quad_to(vgfx_path_t *path, vgfx_fix_t x1, vgfx_fix_t y1,
    vgfx_fix_t x2, vgfx_fix_t y2)
{
	vgfx_point_t c = path->current;

	if (!path->has_current)
		return EINVAL;
	if (!vgfx_coord_valid(x1) || !vgfx_coord_valid(y1) ||
	    !vgfx_coord_valid(x2) || !vgfx_coord_valid(y2))
		return ERANGE;

	return vgfx_path_curve_to(path, two_thirds(c.x, x1),
	    two_thirds(c.y, y1), two_thirds(x2, x1), two_thirds(y2, y1),
	    x2, y2);
}

/** Close current subpath. Does nothing if there is none. */
errno_t vgfx_path_close(vgfx_path_t *path)
{
	errno_t rc;

	if (!path->has_current || path->nverbs == 0 ||
	    path->verbs[path->nverbs - 1] == vgfx_close)
		return EOK;

	rc = add_element(path, vgfx_close, NULL, 0);
	if (rc == EOK)
		path->current = path->start;
	return rc;
}

/** Remove everything that was added after the path had the given state. */
static errno_t roll_back(vgfx_path_t *path, const vgfx_path_t *old,
    errno_t rc)
{
	path->nverbs = old->nverbs;
	path->npoints = old->npoints;
	path->start = old->start;
	path->current = old->current;
	path->has_current = old->has_current;
	return rc;
}

/** Add rectangle.
 *
 * @param path Path
 * @param x X coordinate of a corner
 * @param y Y coordinate of a corner
 * @param w Width
 * @param h Height
 */
errno_t vgfx_path_rect(vgfx_path_t *path, vgfx_fix_t x, vgfx_fix_t y,
    vgfx_fix_t w, vgfx_fix_t h)
{
	vgfx_fix_t x1 = vgfx_fix_sat((int64_t) x + w);
	vgfx_fix_t y1 = vgfx_fix_sat((int64_t) y + h);
	vgfx_point_t p[4] = { { x, y }, { x1, y }, { x1, y1 }, { x, y1 } };

	return vgfx_path_polygon(path, p, 4);
}

/** Add closed polygon.
 *
 * Nothing is added if the function fails.
 */
errno_t vgfx_path_polygon(vgfx_path_t *path, const vgfx_point_t *points,
    size_t npoints)
{
	vgfx_path_t old = *path;
	errno_t rc;

	if (npoints == 0)
		return EINVAL;

	rc = vgfx_path_move_to(path, points[0].x, points[0].y);
	for (size_t i = 1; rc == EOK && i < npoints; i++)
		rc = vgfx_path_line_to(path, points[i].x, points[i].y);
	if (rc == EOK)
		rc = vgfx_path_close(path);

	return rc == EOK ? EOK : roll_back(path, &old, rc);
}

/** Add rectangle with rounded corners.
 *
 * @param path Path
 * @param x X coordinate of a corner
 * @param y Y coordinate of a corner
 * @param w Width, must not be negative
 * @param h Height, must not be negative
 * @param r Radius, it is reduced if the rectangle is too small for it
 */
errno_t vgfx_path_round_rect(vgfx_path_t *path, vgfx_fix_t x, vgfx_fix_t y,
    vgfx_fix_t w, vgfx_fix_t h, vgfx_fix_t r)
{
	vgfx_path_t old = *path;
	int64_t x1 = (int64_t) x + w;
	int64_t y1 = (int64_t) y + h;
	vgfx_fix_t k;
	errno_t rc;

	if (w < 0 || h < 0 || r < 0)
		return EINVAL;
	if (!vgfx_coord_valid(x) || !vgfx_coord_valid(y) ||
	    x1 > vgfx_coord_max || y1 > vgfx_coord_max)
		return ERANGE;
	if (r > w / 2)
		r = w / 2;
	if (r > h / 2)
		r = h / 2;
	if (r == 0)
		return vgfx_path_rect(path, x, y, w, h);

	/* Distance of control points from the corners */
	k = r - vgfx_fix_mul(r, ARC_CONTROL);

	rc = vgfx_path_move_to(path, x + r, y);
	if (rc == EOK)
		rc = vgfx_path_line_to(path, x1 - r, y);
	if (rc == EOK)
		rc = vgfx_path_curve_to(path, x1 - k, y, x1, y + k, x1, y + r);
	if (rc == EOK)
		rc = vgfx_path_line_to(path, x1, y1 - r);
	if (rc == EOK)
		rc = vgfx_path_curve_to(path, x1, y1 - k, x1 - k, y1, x1 - r,
		    y1);
	if (rc == EOK)
		rc = vgfx_path_line_to(path, x + r, y1);
	if (rc == EOK)
		rc = vgfx_path_curve_to(path, x + k, y1, x, y1 - k, x, y1 - r);
	if (rc == EOK)
		rc = vgfx_path_line_to(path, x, y + r);
	if (rc == EOK)
		rc = vgfx_path_curve_to(path, x, y + k, x + k, y, x + r, y);
	if (rc == EOK)
		rc = vgfx_path_close(path);

	return rc == EOK ? EOK : roll_back(path, &old, rc);
}

/** Add ellipse.
 *
 * @param path Path
 * @param cx X coordinate of the center
 * @param cy Y coordinate of the center
 * @param rx Horizontal radius, must not be negative
 * @param ry Vertical radius, must not be negative
 */
errno_t vgfx_path_ellipse(vgfx_path_t *path, vgfx_fix_t cx, vgfx_fix_t cy,
    vgfx_fix_t rx, vgfx_fix_t ry)
{
	vgfx_path_t old = *path;
	vgfx_fix_t kx, ky;
	errno_t rc;

	if (rx < 0 || ry < 0)
		return EINVAL;
	if (!vgfx_coord_valid(vgfx_fix_sat((int64_t) cx - rx)) ||
	    !vgfx_coord_valid(vgfx_fix_sat((int64_t) cx + rx)) ||
	    !vgfx_coord_valid(vgfx_fix_sat((int64_t) cy - ry)) ||
	    !vgfx_coord_valid(vgfx_fix_sat((int64_t) cy + ry)))
		return ERANGE;

	kx = vgfx_fix_mul(rx, ARC_CONTROL);
	ky = vgfx_fix_mul(ry, ARC_CONTROL);

	rc = vgfx_path_move_to(path, cx + rx, cy);
	if (rc == EOK)
		rc = vgfx_path_curve_to(path, cx + rx, cy + ky, cx + kx,
		    cy + ry, cx, cy + ry);
	if (rc == EOK)
		rc = vgfx_path_curve_to(path, cx - kx, cy + ry, cx - rx,
		    cy + ky, cx - rx, cy);
	if (rc == EOK)
		rc = vgfx_path_curve_to(path, cx - rx, cy - ky, cx - kx,
		    cy - ry, cx, cy - ry);
	if (rc == EOK)
		rc = vgfx_path_curve_to(path, cx + kx, cy - ry, cx + rx,
		    cy - ky, cx + rx, cy);
	if (rc == EOK)
		rc = vgfx_path_close(path);

	return rc == EOK ? EOK : roll_back(path, &old, rc);
}

/** Append transformed copy of another path.
 *
 * Nothing is added if the function fails.
 *
 * @param path Path
 * @param src Path to append, must not be the same as @a path
 * @param m Transformation or @c NULL
 */
errno_t vgfx_path_append(vgfx_path_t *path, const vgfx_path_t *src,
    const vgfx_matrix_t *m)
{
	vgfx_path_t old = *path;
	vgfx_path_iter_t iter;
	const vgfx_point_t *points;
	vgfx_verb_t verb;
	errno_t rc = EOK;

	if (path == src)
		return EINVAL;

	vgfx_path_first(src, &iter);
	while (rc == EOK && vgfx_path_next(&iter, &verb, &points)) {
		vgfx_point_t p[3];
		size_t n = verb == vgfx_curve_to ? 3 :
		    verb == vgfx_close ? 0 : 1;

		for (size_t i = 0; i < n; i++) {
			p[i] = points[i];
			if (m != NULL)
				vgfx_matrix_transform(m, &points[i], &p[i]);
		}

		rc = add_element(path, verb, p, n);
		if (rc != EOK)
			break;
		if (verb == vgfx_move_to)
			path->start = p[0];
		if (verb == vgfx_close)
			path->current = path->start;
	}

	return rc == EOK ? EOK : roll_back(path, &old, rc);
}

/** Determine whether there is nothing in the path. */
bool vgfx_path_is_empty(const vgfx_path_t *path)
{
	return path->nverbs == 0;
}

/** Get current point.
 *
 * @return @c false if there is no current point
 */
bool vgfx_path_get_current(const vgfx_path_t *path, vgfx_point_t *point)
{
	if (path->has_current)
		*point = path->current;
	return path->has_current;
}

/** Get rectangle that contains the entire path.
 *
 * Control points of curves are included, therefore it can be bigger than
 * necessary. All coordinates are zero if the path is empty.
 */
void vgfx_path_get_bounds(const vgfx_path_t *path, vgfx_rect_t *rect)
{
	vgfx_rect_t r = { { 0, 0 }, { 0, 0 } };

	for (size_t i = 0; i < path->npoints; i++) {
		const vgfx_point_t *p = &path->points[i];

		if (i == 0) {
			r.p0 = *p;
			r.p1 = *p;
		}
		if (p->x < r.p0.x)
			r.p0.x = p->x;
		if (p->y < r.p0.y)
			r.p0.y = p->y;
		if (p->x > r.p1.x)
			r.p1.x = p->x;
		if (p->y > r.p1.y)
			r.p1.y = p->y;
	}

	*rect = r;
}

/** Start going through elements of a path. */
void vgfx_path_first(const vgfx_path_t *path, vgfx_path_iter_t *iter)
{
	iter->path = path;
	iter->verb = 0;
	iter->point = 0;
}

/** Get next element of a path.
 *
 * @param iter Position in the path
 * @param verb Place to store type of the element
 * @param points Place to store pointer to points of the element
 * @return @c false if there are no more elements
 */
bool vgfx_path_next(vgfx_path_iter_t *iter, vgfx_verb_t *verb,
    const vgfx_point_t **points)
{
	const vgfx_path_t *path = iter->path;

	if (iter->verb >= path->nverbs)
		return false;

	*verb = path->verbs[iter->verb++];
	*points = path->points + iter->point;
	iter->point += *verb == vgfx_curve_to ? 3 : *verb == vgfx_close ? 0 : 1;
	return true;
}

/** @}
 */
