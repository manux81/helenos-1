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

/** @addtogroup libpdf
 * @{
 */
/**
 * @file Smooth changes of colors
 */

#include <math.h>
#include <mem.h>
#include <stdlib.h>
#include <str.h>
#include "../private/draw.h"
#include "../private/font.h"
#include "../private/object.h"

enum {
	/** Colors along a line or between circles */
	ramp_size = 1024,
	/** Parts of a side of a patch */
	patch_parts = 12,
	max_vertices = 1000000
};

typedef struct {
	interp_t *it;
	const space_t *space;
	func_t *func;
	layer_t *layer;
	/** From pixels to the coordinates of the shading and back */
	mat_t inverse;
	mat_t mat;
	/** Components of vertices, one if there is a function */
	unsigned comps;
	/** Arguments of the function */
	unsigned inputs;
} shading_t;

typedef struct {
	double x;
	double y;
	double c[max_comps];
} vertex_t;

/** Compute color from a parameter or components. */
static uint32_t get_color(const shading_t *sh, const double *v)
{
	double out[max_comps];

	if (sh->func == NULL)
		return space_color(sh->space, v);
	func_eval(sh->func, v, sh->inputs, out);
	return space_color(sh->space, out);
}

static uint32_t *layer_row(layer_t *layer, int y)
{
	return layer->surface.pixels + (size_t) y * layer->surface.stride;
}

/** Color depends on the position by a function. */
static void draw_function(shading_t *sh, const obj_t *dict)
{
	pdf_doc_t *doc = sh->it->doc;
	double domain[4] = { 0, 1, 0, 1 };
	double m[6] = { 1, 0, 0, 1, 0, 0 };
	mat_t own, inv;

	(void) get_nums(doc, dict_get(doc, dict, "Domain"), domain, 4);
	(void) get_nums(doc, dict_get(doc, dict, "Matrix"), m, 6);
	own = (mat_t) { m[0], m[1], m[2], m[3], m[4], m[5] };
	if (sh->func == NULL || !mat_invert(&own, &inv))
		return;
	inv = mat_mul(&sh->inverse, &inv);
	for (int y = 0; y < sh->layer->surface.height && !cancelled(sh->it);
	    y++) {
		uint32_t *row = layer_row(sh->layer, y);

		for (int x = 0; x < sh->layer->surface.width; x++) {
			double px = x + 0.5;
			double py = y + 0.5;
			double v[2] = { inv.a * px + inv.c * py + inv.e,
			    inv.b * px + inv.d * py + inv.f };

			if (v[0] >= domain[0] && v[0] <= domain[1] &&
			    v[1] >= domain[2] && v[1] <= domain[3])
				row[x] = get_color(sh, v);
		}
	}
}

/** Color changes along a line or between two circles. */
static void draw_gradient(shading_t *sh, const obj_t *dict, bool radial)
{
	pdf_doc_t *doc = sh->it->doc;
	const obj_t *ext = dict_get(doc, dict, "Extend");
	bool before = array_get(doc, ext, 0)->num != 0 &&
	    array_get(doc, ext, 0)->type == obj_bool;
	bool after = array_get(doc, ext, 1)->num != 0 &&
	    array_get(doc, ext, 1)->type == obj_bool;
	double t[2] = { 0, 1 };
	double k[6];
	double x0, y0, r0, dx, dy, dr, len;
	uint32_t *ramp;
	const mat_t *inv = &sh->inverse;

	if (get_nums(doc, dict_get(doc, dict, "Coords"), k, 6) <
	    (radial ? 6u : 4u) || sh->func == NULL)
		return;
	(void) get_nums(doc, dict_get(doc, dict, "Domain"), t, 2);
	ramp = malloc(ramp_size * sizeof(uint32_t));
	if (ramp == NULL)
		return;
	for (int i = 0; i < ramp_size; i++) {
		double v = t[0] + (t[1] - t[0]) * i / (ramp_size - 1);

		ramp[i] = get_color(sh, &v);
	}
	x0 = k[0];
	y0 = k[1];
	r0 = radial ? k[2] : 0;
	dx = (radial ? k[3] : k[2]) - x0;
	dy = (radial ? k[4] : k[3]) - y0;
	dr = radial ? k[5] - r0 : 0;
	len = dx * dx + dy * dy - dr * dr;

	for (int y = 0; y < sh->layer->surface.height && !cancelled(sh->it);
	    y++) {
		uint32_t *row = layer_row(sh->layer, y);

		for (int x = 0; x < sh->layer->surface.width; x++) {
			double px = inv->a * (x + 0.5) + inv->c * (y + 0.5) +
			    inv->e - x0;
			double py = inv->b * (x + 0.5) + inv->d * (y + 0.5) +
			    inv->f - y0;
			double s = 0;
			bool found = false;

			if (!radial) {
				if (len == 0)
					continue;
				s = (px * dx + py * dy) / len;
				found = (s >= 0 || before) && (s <= 1 ||
				    after);
			} else {
				/* The greatest circle through the point */
				double b = px * dx + py * dy + r0 * dr;
				double c = px * px + py * py - r0 * r0;
				double roots[2];
				int n = 0;

				if (fabs(len) < 1e-9) {
					if (b != 0)
						roots[n++] = c / (2 * b);
				} else {
					double d = b * b - len * c;

					if (d < 0)
						continue;
					d = sqrt(d);
					roots[0] = (b + d) / len;
					roots[1] = (b - d) / len;
					if (roots[0] < roots[1]) {
						s = roots[0];
						roots[0] = roots[1];
						roots[1] = s;
					}
					n = 2;
				}
				for (int i = 0; i < n && !found; i++) {
					s = roots[i];
					found = r0 + s * dr >= 0 &&
					    (s >= 0 || before) &&
					    (s <= 1 || after);
				}
			}
			if (found) {
				s = s < 0 ? 0 : s > 1 ? 1 : s;
				row[x] = ramp[(int) (s * (ramp_size - 1) +
				    0.5)];
			}
		}
	}
	free(ramp);
}

/** Fill triangle, colors of its corners are mixed. */
static void draw_triangle(shading_t *sh, const vertex_t *a, const vertex_t *b,
    const vertex_t *c)
{
	const vertex_t *v[3] = { a, b, c };
	const vgfx_surface_t *surface = &sh->layer->surface;
	double x[3], y[3];
	double det, edge, x_min, x_max, y_min, y_max;

	for (int i = 0; i < 3; i++) {
		x[i] = sh->mat.a * v[i]->x + sh->mat.c * v[i]->y + sh->mat.e;
		y[i] = sh->mat.b * v[i]->x + sh->mat.d * v[i]->y + sh->mat.f;
	}
	det = (x[1] - x[0]) * (y[2] - y[0]) - (x[2] - x[0]) * (y[1] - y[0]);
	if (fabs(det) < 1e-9)
		return;
	/* Neighbors overlap a bit so that there are no gaps */
	edge = -fmin(0.3 / sqrt(fabs(det)), 0.02);
	x_min = fmax(floor(fmin(x[0], fmin(x[1], x[2]))), 0);
	y_min = fmax(floor(fmin(y[0], fmin(y[1], y[2]))), 0);
	x_max = fmin(ceil(fmax(x[0], fmax(x[1], x[2]))), surface->width);
	y_max = fmin(ceil(fmax(y[0], fmax(y[1], y[2]))), surface->height);
	for (int py = y_min; py < y_max; py++) {
		uint32_t *row = layer_row(sh->layer, py);

		for (int px = x_min; px < x_max; px++) {
			double qx = px + 0.5 - x[0];
			double qy = py + 0.5 - y[0];
			double w1 = (qx * (y[2] - y[0]) - (x[2] - x[0]) * qy) /
			    det;
			double w2 = ((x[1] - x[0]) * qy - qx * (y[1] - y[0])) /
			    det;
			double w0 = 1 - w1 - w2;
			double comps[max_comps];

			if (w0 < edge || w1 < edge || w2 < edge)
				continue;
			for (unsigned i = 0; i < sh->comps; i++) {
				comps[i] = w0 * a->c[i] + w1 * b->c[i] +
				    w2 * c->c[i];
			}
			row[px] = get_color(sh, comps);
		}
	}
}

/** Reader of vertices */
typedef struct {
	const uint8_t *data;
	size_t size;
	size_t pos;
	int coord_bits;
	int comp_bits;
	int flag_bits;
	double decode[4 + max_comps * 2];
} reader_t;

static double read_value(reader_t *rd, int bits, double low, double high)
{
	uint64_t v = 0;

	for (int i = 0; i < bits; i++, rd->pos++) {
		v <<= 1;
		if (rd->pos / 8 < rd->size)
			v |= rd->data[rd->pos / 8] >> (7 - rd->pos % 8) & 1;
	}
	return low + (double) v * (high - low) /
	    (double) (((uint64_t) 1 << bits) - 1);
}

static void read_point(reader_t *rd, vertex_t *v)
{
	v->x = read_value(rd, rd->coord_bits, rd->decode[0], rd->decode[1]);
	v->y = read_value(rd, rd->coord_bits, rd->decode[2], rd->decode[3]);
}

static void read_color(const shading_t *sh, reader_t *rd, vertex_t *v)
{
	for (unsigned i = 0; i < sh->comps; i++) {
		v->c[i] = read_value(rd, rd->comp_bits, rd->decode[4 + i * 2],
		    rd->decode[5 + i * 2]);
	}
}

static bool at_end(const reader_t *rd)
{
	return rd->pos / 8 + 1 >= rd->size;
}

/** Triangles with vertices in the order in which they are connected. */
static void draw_free(shading_t *sh, reader_t *rd)
{
	vertex_t v[3];
	int have = 0;

	memset(v, 0, sizeof(v));
	for (int i = 0; i < max_vertices && !at_end(rd); i++) {
		int flag = read_value(rd, rd->flag_bits, 0,
		    (1 << rd->flag_bits) - 1);
		vertex_t next;

		read_point(rd, &next);
		read_color(sh, rd, &next);
		rd->pos = (rd->pos + 7) / 8 * 8;
		if (have < 3) {
			v[have++] = next;
			if (have < 3)
				continue;
		} else if ((flag & 3) == 0) {
			v[0] = next;
			have = 1;
			continue;
		} else {
			if ((flag & 3) == 1)
				v[0] = v[1];
			v[1] = v[2];
			v[2] = next;
		}
		draw_triangle(sh, &v[0], &v[1], &v[2]);
		if (i % 64 == 0 && cancelled(sh->it))
			break;
	}
}

/** Triangles between rows of vertices. */
static void draw_lattice(shading_t *sh, reader_t *rd, int columns)
{
	vertex_t *rows;
	bool first = true;

	if (columns < 2 || columns > 10000)
		return;
	rows = calloc(2 * columns, sizeof(vertex_t));
	if (rows == NULL)
		return;
	while (!at_end(rd) && !cancelled(sh->it)) {
		vertex_t *next = rows + columns;

		for (int i = 0; i < columns; i++) {
			read_point(rd, &next[i]);
			read_color(sh, rd, &next[i]);
		}
		for (int i = 0; !first && i + 1 < columns; i++) {
			draw_triangle(sh, &rows[i], &rows[i + 1], &next[i]);
			draw_triangle(sh, &rows[i + 1], &next[i], &next[i +
			    1]);
		}
		memcpy(rows, next, columns * sizeof(vertex_t));
		first = false;
	}
	free(rows);
}

static double bernstein(int i, double t)
{
	double u = 1 - t;

	return i == 0 ? u * u * u : i == 1 ? 3 * t * u * u :
	    i == 2 ? 3 * t * t * u : t * t * t;
}

/** Draw patch with 16 control points and 4 colors. */
static void draw_patch(shading_t *sh, const double p[4][4][2],
    const vertex_t *colors)
{
	vertex_t grid[2][patch_parts + 1];

	for (int i = 0; i <= patch_parts; i++) {
		double u = (double) i / patch_parts;

		for (int j = 0; j <= patch_parts; j++) {
			double v = (double) j / patch_parts;
			vertex_t *out = &grid[1][j];

			out->x = 0;
			out->y = 0;
			for (int k = 0; k < 4; k++) {
				for (int l = 0; l < 4; l++) {
					double w = bernstein(k, u) *
					    bernstein(l, v);

					out->x += w * p[k][l][0];
					out->y += w * p[k][l][1];
				}
			}
			for (unsigned c = 0; c < sh->comps; c++) {
				out->c[c] = (1 - u) * ((1 - v) *
				    colors[0].c[c] + v * colors[1].c[c]) +
				    u * ((1 - v) * colors[3].c[c] +
				    v * colors[2].c[c]);
			}
		}
		for (int j = 0; i > 0 && j < patch_parts; j++) {
			draw_triangle(sh, &grid[0][j], &grid[0][j + 1],
			    &grid[1][j]);
			draw_triangle(sh, &grid[0][j + 1], &grid[1][j],
			    &grid[1][j + 1]);
		}
		memcpy(grid[0], grid[1], sizeof(grid[0]));
	}
}

/** Patches with curved sides. */
static void draw_patches(shading_t *sh, reader_t *rd, bool tensor)
{
	/* Positions of points around the border and then inside */
	static const uint8_t order[16][2] = {
		{ 0, 0 }, { 0, 1 }, { 0, 2 }, { 0, 3 }, { 1, 3 }, { 2, 3 },
		{ 3, 3 }, { 3, 2 }, { 3, 1 }, { 3, 0 }, { 2, 0 }, { 1, 0 },
		{ 1, 1 }, { 1, 2 }, { 2, 2 }, { 2, 1 }
	};
	double p[4][4][2] = { { { 0 } } };
	vertex_t colors[4];
	bool any = false;

	memset(colors, 0, sizeof(colors));
	for (int n = 0; n < max_vertices / 16 && !at_end(rd) &&
	    !cancelled(sh->it); n++) {
		int flag = (int) read_value(rd, rd->flag_bits, 0,
		    (1 << rd->flag_bits) - 1) & 3;
		int points = 0;
		int cols = 0;

		if (!any)
			flag = 0;
		if (flag != 0) {
			/* One side is shared with the previous patch */
			double old[4][2];
			vertex_t c0 = colors[flag];
			vertex_t c1 = colors[(flag + 1) % 4];

			for (int i = 0; i < 4; i++) {
				const uint8_t *o = order[(flag * 3 + i) % 12];

				old[i][0] = p[o[0]][o[1]][0];
				old[i][1] = p[o[0]][o[1]][1];
			}
			for (int i = 0; i < 4; i++) {
				p[0][i][0] = old[i][0];
				p[0][i][1] = old[i][1];
			}
			colors[0] = c0;
			colors[1] = c1;
			points = 4;
			cols = 2;
		}
		for (int i = points; i < (tensor ? 16 : 12); i++) {
			vertex_t v;

			read_point(rd, &v);
			p[order[i][0]][order[i][1]][0] = v.x;
			p[order[i][0]][order[i][1]][1] = v.y;
		}
		for (int i = cols; i < 4; i++)
			read_color(sh, rd, &colors[i]);
		rd->pos = (rd->pos + 7) / 8 * 8;
		if (!tensor) {
			/* Inner points follow from the border */
			for (int i = 0; i < 2; i++) {
				p[1][1][i] = (-4 * p[0][0][i] + 6 *
				    (p[0][1][i] + p[1][0][i]) - 2 *
				    (p[0][3][i] + p[3][0][i]) + 3 *
				    (p[3][1][i] + p[1][3][i]) - p[3][3][i]) /
				    9;
				p[1][2][i] = (-4 * p[0][3][i] + 6 *
				    (p[0][2][i] + p[1][3][i]) - 2 *
				    (p[0][0][i] + p[3][3][i]) + 3 *
				    (p[3][2][i] + p[1][0][i]) - p[3][0][i]) /
				    9;
				p[2][1][i] = (-4 * p[3][0][i] + 6 *
				    (p[3][1][i] + p[2][0][i]) - 2 *
				    (p[3][3][i] + p[0][0][i]) + 3 *
				    (p[0][1][i] + p[2][3][i]) - p[0][3][i]) /
				    9;
				p[2][2][i] = (-4 * p[3][3][i] + 6 *
				    (p[3][2][i] + p[2][3][i]) - 2 *
				    (p[3][0][i] + p[0][3][i]) + 3 *
				    (p[0][2][i] + p[2][0][i]) - p[0][0][i]) /
				    9;
			}
		}
		draw_patch(sh, p, colors);
		any = true;
	}
}

/** Paint a shading to everything that can be seen.
 *
 * @param mat From the coordinates of the shading to the page
 * @param background Paint also the background, which only patterns have
 */
void shading_draw(interp_t *it, const obj_t *dict, const obj_t *resources,
    const mat_t *mat, bool background)
{
	pdf_doc_t *doc = it->doc;
	const obj_t *func = dict_get(doc, dict, "Function");
	const double scale = it->draw->scale;
	int type = dict_int(doc, dict, "ShadingType", 0);
	shading_t sh = { .it = it };
	mat_t pixels;
	layer_t layer;
	double bbox[4];
	double back[max_comps];
	box_t area = it->gs.clip;

	sh.space = space_load(doc, dict_get(doc, dict, "ColorSpace"), resources,
	    &it->pool);
	if (sh.space == NULL || sh.space->kind == space_pattern)
		return;
	if (func->type != obj_null) {
		sh.func = func_load(doc, func, &it->pool);
		if (sh.func == NULL)
			return;
	}
	if (get_nums(doc, dict_get(doc, dict, "BBox"), bbox, 4) == 4) {
		box_t limit;

		box_transform(mat, bbox, &limit);
		if (!box_intersect(&area, &limit))
			return;
	}
	if (!layer_begin(it, &area, &layer))
		return;
	sh.layer = &layer;
	pixels = (mat_t) { scale, 0, 0, scale, -layer.x, -layer.y };
	sh.mat = mat_mul(mat, &pixels);
	sh.inputs = type == 1 ? 2 : 1;
	sh.comps = sh.func != NULL ? 1 : sh.space->comps;
	if (background && get_nums(doc, dict_get(doc, dict, "Background"),
	    back, max_comps) >= sh.space->comps) {
		uint32_t color = space_color(sh.space, back);
		size_t count = (size_t) layer.surface.stride *
		    layer.surface.height;

		for (size_t i = 0; i < count; i++)
			layer.surface.pixels[i] = color;
	}

	if (mat_invert(&sh.mat, &sh.inverse)) {
		if (type == 1) {
			draw_function(&sh, dict);
		} else if (type == 2 || type == 3) {
			draw_gradient(&sh, dict, type == 3);
		} else if (type >= 4 && type <= 7) {
			reader_t rd = {
				.coord_bits = dict_int(doc, dict,
				    "BitsPerCoordinate", 0),
				.comp_bits = dict_int(doc, dict,
				    "BitsPerComponent", 0),
				.flag_bits = dict_int(doc, dict,
				    "BitsPerFlag", 8)
			};
			uint8_t *data;

			if (rd.coord_bits > 0 && rd.coord_bits <= 32 &&
			    rd.comp_bits > 0 && rd.comp_bits <= 16 &&
			    rd.flag_bits > 0 && rd.flag_bits <= 8 &&
			    get_nums(doc, dict_get(doc, dict, "Decode"),
			    rd.decode, 4 + max_comps * 2) >= 4 + sh.comps * 2 &&
			    stream_data(doc, dict, &data, &rd.size) == EOK) {
				rd.data = data;
				if (type == 4)
					draw_free(&sh, &rd);
				else if (type == 5)
					draw_lattice(&sh, &rd, dict_int(doc,
					    dict, "VerticesPerRow", 0));
				else
					draw_patches(&sh, &rd, type == 7);
				free(data);
			}
		}
	}
	layer_end(it, &layer, it->gs.fill_alpha, it->gs.op);
}

/** @}
 */
