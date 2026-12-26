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
 * @file Scan conversion
 */

#include <errno.h>
#include <mem.h>
#include <stdbool.h>
#include <stdlib.h>
#include <vgfx/fix.h>
#include <vgfx/matrix.h>
#include <vgfx/path.h>
#include "../private/flatten.h"
#include "../private/raster.h"

/*
 * Every row of pixels is divided into several lines. Crossings of the path
 * with each of them are found with the precision of 1/256 of a pixel. This
 * gives exact results for both fill rules, even if the path crosses itself.
 */

enum {
	/** Lines per row of pixels */
	sublines_shift = 4,
	sublines = 1 << sublines_shift,
	/** Distance of lines in 1/256 of a pixel */
	subline_h = 256 / sublines,
	/** Coverage of a pixel that is entirely inside */
	cover_full = 256 * sublines,
	/** Fractional bits of X coordinate that are added to the 8 basic ones */
	x_shift = 24
};

/** Edge of the path */
typedef struct {
	/** First line crossed by the edge, relative to the clipping rectangle */
	int32_t first;
	/** Line after the last one crossed by the edge */
	int32_t end;
	/** X coordinate on the current line */
	int64_t x;
	/** Change of X coordinate between lines */
	int64_t step;
	/** Direction, 1 or -1 */
	int32_t dir;
	/** Next edge that starts on the same line or -1 */
	int32_t next;
} edge_t;

typedef struct {
	const vgfx_irect_t *clip;
	int32_t nlines;
	edge_t *edges;
	size_t nedges;
	size_t alloc;
	vgfx_point_t start;
	vgfx_point_t current;
} raster_t;

/** Round fixed point number to 1/256. */
static int32_t to_sub(vgfx_fix_t v)
{
	return (int32_t) (((int64_t) v + 128) >> 8);
}

static errno_t add_edge(raster_t *r, const vgfx_point_t *a,
    const vgfx_point_t *b)
{
	int32_t x0 = to_sub(a->x);
	int32_t y0 = to_sub(a->y);
	int32_t x1 = to_sub(b->x);
	int32_t y1 = to_sub(b->y);
	int32_t dir = 1;
	int32_t top = r->clip->y0 * sublines;
	int32_t first, end;
	edge_t *e;

	if (y0 > y1) {
		int32_t t = x0;

		x0 = x1;
		x1 = t;
		t = y0;
		y0 = y1;
		y1 = t;
		dir = -1;
	}

	/* Lines go through centers, that is y = (i + 1/2) * subline_h */
	first = (y0 + subline_h / 2 - 1) >> (8 - sublines_shift);
	end = (y1 + subline_h / 2 - 1) >> (8 - sublines_shift);

	if (first < top)
		first = top;
	if (end > top + r->nlines)
		end = top + r->nlines;
	if (first >= end)
		return EOK;

	if (r->nedges == r->alloc) {
		size_t alloc = r->alloc != 0 ? r->alloc * 2 : 128;
		edge_t *edges;

		if (alloc > INT32_MAX / 2)
			return ELIMIT;
		edges = realloc(r->edges, alloc * sizeof(edge_t));
		if (edges == NULL)
			return ENOMEM;
		r->edges = edges;
		r->alloc = alloc;
	}

	e = &r->edges[r->nedges++];
	e->first = first - top;
	e->end = end - top;
	e->dir = dir;
	e->step = (int64_t) (x1 - x0) * ((int64_t) 1 << x_shift) / (y1 - y0);
	e->x = (int64_t) x0 * ((int64_t) 1 << x_shift) + e->step *
	    ((int64_t) first * subline_h + subline_h / 2 - y0);
	e->step *= subline_h;
	return EOK;
}

static errno_t raster_move_to(void *arg, const vgfx_point_t *p)
{
	raster_t *r = (raster_t *) arg;

	r->start = *p;
	r->current = *p;
	return EOK;
}

static errno_t raster_line_to(void *arg, const vgfx_point_t *p)
{
	raster_t *r = (raster_t *) arg;
	errno_t rc = add_edge(r, &r->current, p);

	r->current = *p;
	return rc;
}

static errno_t raster_end(void *arg, bool closed)
{
	raster_t *r = (raster_t *) arg;

	/* The inside is defined as if all subpaths were closed */
	(void) closed;
	return add_edge(r, &r->current, &r->start);
}

static const vgfx_flatten_ops_t raster_ops = {
	.move_to = raster_move_to,
	.line_to = raster_line_to,
	.end = raster_end
};

/** Row of pixels that is being computed */
typedef struct {
	int width;
	/** Coverage of pixels at the ends of spans */
	int32_t *part;
	/** Changes of coverage of the following pixels */
	int32_t *delta;
	/** Range of pixels that were changed */
	int min;
	int max;
} row_t;

/** Add part of a line to the row.
 *
 * @param x0 Start in 1/256 of a pixel relative to the clipping rectangle
 * @param x1 End
 */
static void add_span(row_t *row, int64_t x0, int64_t x1)
{
	const int64_t limit = (int64_t) row->width * 256;
	int i0, i1;

	if (x0 < 0)
		x0 = 0;
	if (x1 > limit)
		x1 = limit;
	if (x0 >= x1)
		return;

	i0 = x0 >> 8;
	i1 = x1 >> 8;
	if (i0 == i1) {
		row->part[i0] += x1 - x0;
	} else {
		row->part[i0] += 256 - (x0 & 255);
		row->part[i1] += x1 & 255;
		row->delta[i0 + 1] += 256;
		row->delta[i1] -= 256;
	}

	if (i0 < row->min)
		row->min = i0;
	if (i1 > row->max)
		row->max = i1;
}

/** Convert finished row to coverage and pass it on. */
static void finish_row(row_t *row, uint8_t *cover, int x, int y,
    vgfx_span_cb_t cb, void *arg)
{
	int32_t sum = 0;
	int end = row->max < row->width ? row->max + 1 : row->width;

	for (int i = row->min; i < end; i++) {
		sum += row->delta[i];
		cover[i] = ((sum + row->part[i]) * 255 + cover_full / 2) /
		    cover_full;
	}

	cb(arg, y, x + row->min, end - row->min, cover + row->min);

	memset(row->part + row->min, 0,
	    (row->max + 1 - row->min) * sizeof(int32_t));
	memset(row->delta + row->min, 0,
	    (row->max + 1 - row->min) * sizeof(int32_t));
	row->min = row->width;
	row->max = -1;
}

/** Find spans on one line. The edges are sorted. */
static void scan_line(edge_t *edges, const int32_t *active, size_t nactive,
    vgfx_fill_rule_t rule, int64_t left, row_t *row)
{
	int32_t mask = rule == vgfx_fill_even_odd ? 1 : -1;
	int32_t winding = 0;
	int64_t start = 0;

	for (size_t i = 0; i < nactive; i++) {
		edge_t *e = &edges[active[i]];
		bool was_inside = (winding & mask) != 0;
		int64_t x = (e->x >> x_shift) - left;

		winding += e->dir;
		if (!was_inside && (winding & mask) != 0)
			start = x;
		else if (was_inside && (winding & mask) == 0)
			add_span(row, start, x);
	}
}

/** Move edge down in a heap to its place. */
static void heap_down(const edge_t *edges, int32_t *active, size_t i,
    size_t n)
{
	int32_t e = active[i];
	size_t child;

	while ((child = 2 * i + 1) < n) {
		if (child + 1 < n && edges[active[child + 1]].x >
		    edges[active[child]].x)
			++child;
		if (edges[active[child]].x <= edges[e].x)
			break;
		active[i] = active[child];
		i = child;
	}

	active[i] = e;
}

/** Sort active edges by X coordinate. */
static void sort_active(const edge_t *edges, int32_t *active, size_t n)
{
	/* Moves after which the edges are considered not to be sorted */
	size_t budget = 16 * n + 256;

	/* The order seldom changes between lines */
	for (size_t i = 1; i < n; i++) {
		int32_t e = active[i];
		size_t j = i;

		while (j > 0 && edges[active[j - 1]].x > edges[e].x) {
			active[j] = active[j - 1];
			--j;
		}
		active[j] = e;

		if (i - j > budget)
			goto unsorted;
		budget -= i - j;
	}
	return;

unsorted:
	for (size_t i = n / 2; i-- > 0; )
		heap_down(edges, active, i, n);
	for (size_t i = n - 1; i > 0; i--) {
		int32_t e = active[0];

		active[0] = active[i];
		active[i] = e;
		heap_down(edges, active, 0, i);
	}
}

/** Compute coverage of pixels by a path.
 *
 * @param path Path
 * @param m Transformation to pixels or @c NULL
 * @param rule Fill rule
 * @param clip Rectangle outside of which nothing is computed
 * @param cb Receiver of coverage
 * @param arg Argument to @a cb
 * @return EOK on success, ELIMIT if the path is too complicated, ENOMEM if
 *         out of memory
 */
errno_t vgfx_raster_path(const vgfx_path_t *path, const vgfx_matrix_t *m,
    vgfx_fill_rule_t rule, const vgfx_irect_t *clip, vgfx_span_cb_t cb,
    void *arg)
{
	const int width = clip->x1 - clip->x0;
	raster_t r = { .clip = clip };
	row_t row = { .width = width, .min = width, .max = -1 };
	int32_t *heads = NULL;
	int32_t *active = NULL;
	uint8_t *cover = NULL;
	size_t nactive = 0;
	int64_t left = (int64_t) clip->x0 * 256;
	errno_t rc;

	if (width <= 0 || clip->y1 <= clip->y0)
		return EOK;

	r.nlines = (clip->y1 - clip->y0) * sublines;
	rc = vgfx_flatten(path, m, vgfx_fix_one, &raster_ops, &r);
	if (rc != EOK || r.nedges == 0)
		goto finish;

	heads = malloc(r.nlines * sizeof(int32_t));
	active = malloc(r.nedges * sizeof(int32_t));
	cover = malloc(width);
	/* One more element is used by spans that end at the right border */
	row.part = calloc(width + 1, sizeof(int32_t));
	row.delta = calloc(width + 1, sizeof(int32_t));
	if (heads == NULL || active == NULL || cover == NULL ||
	    row.part == NULL || row.delta == NULL) {
		rc = ENOMEM;
		goto finish;
	}

	/* Edges are grouped by the line on which they start */
	for (int32_t i = 0; i < r.nlines; i++)
		heads[i] = -1;
	for (size_t i = 0; i < r.nedges; i++) {
		r.edges[i].next = heads[r.edges[i].first];
		heads[r.edges[i].first] = i;
	}

	for (int32_t line = 0; line < r.nlines; line++) {
		size_t n = 0;

		/* Remove edges that ended and move the other ones */
		for (size_t i = 0; i < nactive; i++) {
			edge_t *e = &r.edges[active[i]];

			if (e->end > line) {
				e->x += e->step;
				active[n++] = active[i];
			}
		}
		nactive = n;

		for (int32_t i = heads[line]; i >= 0; i = r.edges[i].next)
			active[nactive++] = i;

		sort_active(r.edges, active, nactive);
		scan_line(r.edges, active, nactive, rule, left, &row);

		if ((line + 1) % sublines == 0 && row.max >= 0) {
			finish_row(&row, cover, clip->x0,
			    clip->y0 + line / sublines, cb, arg);
		}
	}

finish:
	free(r.edges);
	free(heads);
	free(active);
	free(cover);
	free(row.part);
	free(row.delta);
	return rc;
}

/** @}
 */
