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

/** @addtogroup websrv
 * @{
 */
/**
 * @file Boxes with round corners, shadows and gradients
 *
 * It is drawn directly to pixels. Only pixels in corners need to know how much
 * of them is covered, the rest of a row is filled at once.
 */

#include <macros.h>
#include <math.h>
#include <mem.h>
#include <stdlib.h>
#include <vgfx/context.h>
#include <vgfx/fix.h>
#include <vgfx/path.h>
#include "server.h"

#include "netsurf/plotters.h"
#include "netsurf_port.h"

/** Rectangle with round corners */
typedef struct {
	float x0, y0, x1, y1;
	/** Radii x and y of corners, clockwise from the top left one */
	float r[8];
} shape_t;

/** Colors of a gradient */
typedef struct {
	const port_gradient_t *g;
	/** From the start to the last stop, 0xAARRGGBB */
	uint32_t table[256];
	float last;
	/** Change of the index for a pixel */
	float dx, dy, start;
} ramp_t;

/** Pixels in corners before contents are drawn */
typedef struct {
	shape_t shape;
	struct rect corner[4];
	uint32_t *saved[4];
	uint32_t pixels[];
} corners_t;

static uint32_t mix(uint32_t below, uint32_t color, unsigned alpha)
{
	/* 0 to 256 */
	uint32_t a = alpha + (alpha >> 7);
	uint32_t rb = (below & 0xff00ff) * (256 - a) + (color & 0xff00ff) * a;
	uint32_t g = (below & 0xff00) * (256 - a) + (color & 0xff00) * a;

	return 0xff000000 | (rb >> 8 & 0xff00ff) | (g >> 8 & 0xff00);
}

/** Change a color of NetSurf to 0xAARRGGBB. */
static uint32_t from_colour(uint32_t c)
{
	return (255 - (c >> 24)) << 24 | (c & 0xff) << 16 | (c & 0xff00) |
	    (c >> 16 & 0xff);
}

static uint32_t with_opacity(uint32_t color)
{
	return port_opacity == 256 ? color : (color & 0xffffff) |
	    ((color >> 24) * port_opacity / 256) << 24;
}

static shape_t make_shape(const struct rect *r, const float *radii)
{
	shape_t shape = {
		.x0 = r->x0, .y0 = r->y0, .x1 = r->x1, .y1 = r->y1
	};

	memcpy(shape.r, radii, sizeof(shape.r));
	return shape;
}

/** Find out how much of a pixel is inside, x and y are of its center. */
static float coverage(const shape_t *s, float x, float y)
{
	bool left = x < (s->x0 + s->x1) / 2;
	bool top = y < (s->y0 + s->y1) / 2;
	int corner = top ? left ? 0 : 1 : left ? 3 : 2;
	float rx = s->r[2 * corner];
	float ry = s->r[2 * corner + 1];
	float ex = left ? x - s->x0 : s->x1 - x;
	float ey = top ? y - s->y0 : s->y1 - y;
	float dx, dy, slope;

	if (ex <= 0 || ey <= 0)
		return 0;
	if (ex >= rx || ey >= ry)
		return 1;
	/* Distance from the ellipse, divided by its slope */
	dx = (rx - ex) / rx;
	dy = (ry - ey) / ry;
	slope = 2 * sqrtf(dx * dx / (rx * rx) + dy * dy / (ry * ry));
	if (slope <= 0)
		return 1;
	return max(min((1 - dx * dx - dy * dy) / slope + 0.5f, 1), 0);
}

/** Get the part of a row which is completely inside.
 *
 * @param s Shape
 * @param y Center of the row
 * @param x0 Place for the first pixel
 * @param x1 Place for the pixel after the last one
 */
static void inner_part(const shape_t *s, float y, int *x0, int *x1)
{
	float left = 0;
	float right = 0;

	if (y < s->y0 || y > s->y1) {
		*x0 = 0;
		*x1 = 0;
		return;
	}
	if (y < s->y0 + s->r[1])
		left = s->r[0];
	if (y > s->y1 - s->r[7])
		left = max(left, s->r[6]);
	if (y < s->y0 + s->r[3])
		right = s->r[2];
	if (y > s->y1 - s->r[5])
		right = max(right, s->r[4]);
	*x0 = ceilf(s->x0 + left);
	*x1 = max((int) floorf(s->x1 - right), *x0);
}

/** Prepare colors of a gradient. */
static void make_ramp(ramp_t *ramp, const port_gradient_t *g)
{
	int next = 0;

	ramp->g = g;
	ramp->dx = 0;
	ramp->dy = 0;
	ramp->start = 0;
	ramp->last = max(g->stops[g->count - 1].position, 0.0001f);
	for (int i = 0; i < 256; i++) {
		float pos = ramp->last * i / 255;
		const port_stop_t *a;
		const port_stop_t *b;
		float t, alpha;
		uint32_t color = 0;

		while (next < g->count - 1 && g->stops[next].position < pos)
			next++;
		b = &g->stops[next];
		a = next > 0 ? b - 1 : b;
		t = b->position > a->position ? (pos - a->position) /
		    (b->position - a->position) : 1;
		t = max(min(t, 1), 0);
		/* A transparent color does not change the other one */
		alpha = (a->color >> 24) * (1 - t) + (b->color >> 24) * t;
		for (int k = 0; k < 24 && alpha > 0; k += 8) {
			float v = (a->color >> k & 0xff) * (a->color >> 24) *
			    (1 - t) + (b->color >> k & 0xff) *
			    (b->color >> 24) * t;

			color |= (uint32_t) (v / alpha + 0.5f) << k;
		}
		ramp->table[i] = color | (uint32_t) (alpha + 0.5f) << 24;
	}
	if (!g->radial) {
		float dx = g->x1 - g->x0;
		float dy = g->y1 - g->y0;
		float square = max(dx * dx + dy * dy, 0.0001f);

		ramp->dx = dx / square / ramp->last * 255;
		ramp->dy = dy / square / ramp->last * 255;
		/* A vertical one is not exactly vertical in numbers */
		if (fabsf(dx) < 0.01f)
			ramp->dx = 0;
		ramp->start = -(g->x0 * ramp->dx + g->y0 * ramp->dy);
	}
}

static uint32_t ramp_color(const ramp_t *ramp, float x, float y)
{
	const port_gradient_t *g = ramp->g;
	float t;

	if (g->radial) {
		float dx = (x - g->x0) / g->x1;
		float dy = (y - g->y0) / g->y1;

		t = sqrtf(dx * dx + dy * dy) / ramp->last * 255;
	} else {
		t = ramp->start + x * ramp->dx + y * ramp->dy;
	}
	return ramp->table[t <= 0 ? 0 : t >= 255 ? 255 : (int) (t + 0.5f)];
}

/** Draw to a file, all corners have the same radius there. */
static void export_fill(plot_target_t *t, const struct rect *r,
    const float *radii, uint32_t color)
{
	vgfx_path_t *path;

	if (color >> 24 == 0 || vgfx_path_create(&path) != EOK)
		return;
	(void) vgfx_path_round_rect(path, r->x0 * vgfx_fix_one, r->y0 *
	    vgfx_fix_one, (r->x1 - r->x0) * vgfx_fix_one, (r->y1 - r->y0) *
	    vgfx_fix_one, radii[0] * vgfx_fix_one);
	vgfx_set_fill_color(t->context, color);
	(void) vgfx_fill(t->context, path, vgfx_fill_nonzero);
	vgfx_path_destroy(path);
}

static void paint_fill(const struct redraw_context *ctx, const struct rect *r,
    const float *radii, uint32_t colour, const port_gradient_t *g)
{
	plot_target_t *t = ctx->priv;
	shape_t shape = make_shape(r, radii);
	uint32_t color = with_opacity(from_colour(colour));
	int x0 = max(r->x0, t->clip.x0);
	int x1 = min(r->x1, t->clip.x1);
	int y1 = min(r->y1, t->clip.y1);
	bool varies = false;
	ramp_t ramp = { .g = NULL };

	if (t->pixels == NULL) {
		export_fill(t, r, radii, g != NULL ? g->stops[0].color :
		    color);
		return;
	}
	if (g != NULL) {
		make_ramp(&ramp, g);
		varies = g->radial || ramp.dx != 0;
	}
	for (int y = max(r->y0, t->clip.y0); y < y1; y++) {
		uint32_t *line = t->pixels + (size_t) y * t->width;
		int in0, in1;

		inner_part(&shape, y + 0.5f, &in0, &in1);
		if (g != NULL && !varies)
			color = with_opacity(ramp_color(&ramp, 0, y + 0.5f));
		for (int x = x0; x < x1; x++) {
			unsigned alpha = 255;

			if (x < in0 || x >= in1) {
				alpha = coverage(&shape, x + 0.5f, y + 0.5f) *
				    255;
				if (alpha == 0)
					continue;
			}
			if (varies) {
				color = with_opacity(ramp_color(&ramp,
				    x + 0.5f, y + 0.5f));
			}
			alpha = alpha * (color >> 24) / 255;
			line[x] = alpha == 255 ? color : mix(line[x], color,
			    alpha);
		}
	}
}

static void paint_border(const struct redraw_context *ctx, const struct rect *r,
    const float *radii, const int *widths, const uint32_t *colors)
{
	plot_target_t *t = ctx->priv;
	const struct rect inside = {
		r->x0 + widths[3], r->y0 + widths[0], r->x1 - widths[1],
		r->y1 - widths[2]
	};
	/* Sides next to x and y of each corner */
	static const int side[8] = { 3, 0, 1, 0, 1, 2, 3, 2 };
	shape_t outer = make_shape(r, radii);
	shape_t inner;
	float smaller[8];
	int x0 = max(r->x0, t->clip.x0);
	int x1 = min(r->x1, t->clip.x1);
	int y1 = min(r->y1, t->clip.y1);

	/* TODO: draw them to files too */
	if (t->pixels == NULL)
		return;
	for (int i = 0; i < 8; i++)
		smaller[i] = max(radii[i] - widths[side[i]], 0);
	inner = make_shape(&inside, smaller);

	for (int y = max(r->y0, t->clip.y0); y < y1; y++) {
		uint32_t *line = t->pixels + (size_t) y * t->width;
		int in0, in1;

		inner_part(&inner, y + 0.5f, &in0, &in1);
		for (int x = x0; x < x1; x++) {
			float distance[4];
			float covered;
			int nearest = 0;
			unsigned alpha;
			uint32_t color;

			if (x >= in0 && x < in1) {
				x = in1 - 1;
				continue;
			}
			covered = coverage(&outer, x + 0.5f, y + 0.5f) *
			    (1 - coverage(&inner, x + 0.5f, y + 0.5f));
			if (covered <= 0)
				continue;
			distance[0] = y - r->y0;
			distance[1] = r->x1 - 1 - x;
			distance[2] = r->y1 - 1 - y;
			distance[3] = x - r->x0;
			for (int i = 0; i < 4; i++) {
				distance[i] = widths[i] > 0 ? distance[i] /
				    widths[i] : 1e9f;
				if (distance[i] < distance[nearest])
					nearest = i;
			}
			color = with_opacity(colors[nearest]);
			alpha = covered * (color >> 24);
			line[x] = alpha == 255 ? color : mix(line[x], color,
			    alpha);
		}
	}
}

/** Distance of a point from the edge of a shape, negative inside. */
static float edge_distance(const shape_t *s, float x, float y)
{
	bool left = x < (s->x0 + s->x1) / 2;
	bool top = y < (s->y0 + s->y1) / 2;
	int corner = top ? left ? 0 : 1 : left ? 3 : 2;
	float r = (s->r[2 * corner] + s->r[2 * corner + 1]) / 2;
	float dx = (left ? s->x0 - x : x - s->x1) + r;
	float dy = (top ? s->y0 - y : y - s->y1) + r;

	if (dx > 0 && dy > 0)
		return sqrtf(dx * dx + dy * dy) - r;
	return max(dx, dy) - r;
}

static void paint_shadow(const struct redraw_context *ctx, const struct rect *r,
    const float *radii, const port_shadow_t *shadow)
{
	plot_target_t *t = ctx->priv;
	uint32_t color = with_opacity(shadow->color);
	/* The change from nothing to the full color is twice as wide */
	float soft = max(shadow->blur, 0.5f);
	float spread = shadow->inside ? -shadow->spread : shadow->spread;
	shape_t box = make_shape(r, radii);
	shape_t shape = box;
	struct rect area = *r;
	float most;

	if (t->pixels == NULL)
		return;
	shape.x0 += shadow->x - spread;
	shape.y0 += shadow->y - spread;
	shape.x1 += shadow->x + spread;
	shape.y1 += shadow->y + spread;
	most = min(shape.x1 - shape.x0, shape.y1 - shape.y0) / 2;
	if (most <= 0)
		return;
	for (int i = 0; i < 8; i++) {
		float radius = box.r[i] > 0 ? box.r[i] + spread : 0;

		/* Blurred corners are rounder */
		shape.r[i] = max(min(radius + shadow->blur * 0.6f, most), 0);
	}
	if (!shadow->inside) {
		area.x0 = floorf(shape.x0 - soft);
		area.y0 = floorf(shape.y0 - soft);
		area.x1 = ceilf(shape.x1 + soft);
		area.y1 = ceilf(shape.y1 + soft);
	}
	area.x0 = max(area.x0, t->clip.x0);
	area.y0 = max(area.y0, t->clip.y0);
	area.x1 = min(area.x1, t->clip.x1);
	area.y1 = min(area.y1, t->clip.y1);

	for (int y = area.y0; y < area.y1; y++) {
		uint32_t *line = t->pixels + (size_t) y * t->width;
		int in0, in1;

		inner_part(&box, y + 0.5f, &in0, &in1);
		for (int x = area.x0; x < area.x1; x++) {
			bool in = x >= in0 && x < in1;
			float level, covered;
			unsigned alpha;

			if (in && !shadow->inside) {
				/* The box is there */
				x = in1 - 1;
				continue;
			}
			level = (soft - edge_distance(&shape, x + 0.5f,
			    y + 0.5f)) / (2 * soft);
			level = max(min(level, 1), 0);
			level = level * level * (3 - 2 * level);
			if (shadow->inside)
				level = 1 - level;
			if (level <= 0)
				continue;
			covered = in ? 1 : coverage(&box, x + 0.5f, y + 0.5f);
			if (!shadow->inside)
				covered = 1 - covered;
			alpha = level * covered * (color >> 24) + 0.5f;
			if (alpha != 0)
				line[x] = mix(line[x], color, alpha);
		}
	}
}

static void *corners_start(const struct redraw_context *ctx,
    const struct rect *r, const float *radii)
{
	plot_target_t *t = ctx->priv;
	struct rect corner[4];
	size_t count = 0;
	corners_t *corners;

	if (t->pixels == NULL)
		return NULL;
	for (int i = 0; i < 4; i++) {
		int w = ceilf(radii[2 * i]);
		int h = ceilf(radii[2 * i + 1]);
		int x = i == 0 || i == 3 ? r->x0 : r->x1 - w;
		int y = i < 2 ? r->y0 : r->y1 - h;
		struct rect *c = &corner[i];

		c->x0 = max(x, t->clip.x0);
		c->y0 = max(y, t->clip.y0);
		c->x1 = max(min(x + w, t->clip.x1), c->x0);
		c->y1 = max(min(y + h, t->clip.y1), c->y0);
		count += (size_t) (c->x1 - c->x0) * (c->y1 - c->y0);
	}
	if (count == 0)
		return NULL;
	corners = malloc(sizeof(corners_t) + count * sizeof(uint32_t));
	if (corners == NULL)
		return NULL;
	corners->shape = make_shape(r, radii);
	count = 0;
	for (int i = 0; i < 4; i++) {
		const struct rect *c = &corner[i];
		size_t w = c->x1 - c->x0;

		corners->corner[i] = *c;
		corners->saved[i] = corners->pixels + count;
		for (int y = c->y0; y < c->y1; y++) {
			memcpy(corners->pixels + count, t->pixels +
			    (size_t) y * t->width + c->x0, w *
			    sizeof(uint32_t));
			count += w;
		}
	}
	return corners;
}

static void corners_end(const struct redraw_context *ctx, void *data)
{
	plot_target_t *t = ctx->priv;
	corners_t *corners = data;

	if (corners == NULL)
		return;
	for (int i = 0; i < 4; i++) {
		const struct rect *c = &corners->corner[i];
		const uint32_t *below = corners->saved[i];

		for (int y = c->y0; y < c->y1; y++) {
			uint32_t *line = t->pixels + (size_t) y * t->width;

			for (int x = c->x0; x < c->x1; x++, below++) {
				if (line[x] == *below)
					continue;
				line[x] = mix(*below, line[x],
				    coverage(&corners->shape, x + 0.5f,
				    y + 0.5f) * 255);
			}
		}
	}
	free(corners);
}

void paint_init(void)
{
	port_paint = (port_paint_t) {
		.fill = paint_fill,
		.border = paint_border,
		.shadow = paint_shadow,
		.corners_start = corners_start,
		.corners_end = corners_end
	};
}

/** @}
 */
