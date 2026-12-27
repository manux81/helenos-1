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
 * @file Interpreter of page contents
 */

#include <math.h>
#include <mem.h>
#include <stdlib.h>
#include <str.h>
#include <vgfx/context.h>
#include <vgfx/font.h>
#include <vgfx/matrix.h>
#include <vgfx/path.h>
#include <vgfx/stroke.h>
#include "../private/draw.h"
#include "../private/font.h"
#include "../private/object.h"

enum {
	max_args = 40,
	max_forms = 16,
	max_states = 512,
	max_steps = 20000000,
	max_cells = 20000,
	/** Glyphs drawn at once */
	max_run = 200
};

typedef struct {
	interp_t *it;
	const obj_t *resources;
	obj_t *args[max_args];
	size_t nargs;
	/** Path in the coordinates of the page */
	vgfx_path_t *path;
	double x;
	double y;
	double start_x;
	double start_y;
	/** The path is one rectangle with sides parallel to the page */
	bool rect;
	box_t rect_box;
	bool empty;
	/** Clipping that applies after the path is painted */
	int clip;
	mat_t tm;
	mat_t line;
	/** Outlines of texts used for clipping or @c NULL */
	vgfx_path_t *text_clip;
	/** States saved before this content */
	size_t base_depth;
	/** Marked content: which of them are hidden */
	bool marks[64];
	int nmarks;
} content_t;

static void run_content(interp_t *it, const uint8_t *data, size_t size,
    const obj_t *resources);
static void draw_form(interp_t *it, const obj_t *form,
    const obj_t *resources);

bool mat_invert(const mat_t *m, mat_t *inv)
{
	double det = m->a * m->d - m->b * m->c;

	if (fabs(det) < 1e-12)
		return false;
	inv->a = m->d / det;
	inv->b = -m->b / det;
	inv->c = -m->c / det;
	inv->d = m->a / det;
	inv->e = (m->c * m->f - m->d * m->e) / det;
	inv->f = (m->b * m->e - m->a * m->f) / det;
	return true;
}

static void apply(const mat_t *m, double x, double y, double *rx, double *ry)
{
	*rx = m->a * x + m->c * y + m->e;
	*ry = m->b * x + m->d * y + m->f;
}

/** Get rectangle that contains a transformed one. */
void box_transform(const mat_t *m, const double *r, box_t *box)
{
	for (int i = 0; i < 4; i++) {
		double x, y;

		apply(m, r[(i & 1) * 2], r[(i >> 1) * 2 + 1], &x, &y);
		if (i == 0 || x < box->x0)
			box->x0 = x;
		if (i == 0 || x > box->x1)
			box->x1 = x;
		if (i == 0 || y < box->y0)
			box->y0 = y;
		if (i == 0 || y > box->y1)
			box->y1 = y;
	}
}

/** Limit a rectangle by another one, returns @c false if nothing remains. */
bool box_intersect(box_t *box, const box_t *by)
{
	box->x0 = box->x0 > by->x0 ? box->x0 : by->x0;
	box->y0 = box->y0 > by->y0 ? box->y0 : by->y0;
	box->x1 = box->x1 < by->x1 ? box->x1 : by->x1;
	box->y1 = box->y1 < by->y1 ? box->y1 : by->y1;
	return box->x0 < box->x1 && box->y0 < box->y1;
}

/** Find out if drawing should stop. */
bool cancelled(interp_t *it)
{
	if (!it->stop && it->draw != NULL && it->draw->cancel != NULL)
		it->stop = it->draw->cancel(it->draw->arg);
	return it->stop;
}

static void missing(interp_t *it, unsigned what)
{
	if (it->draw != NULL)
		it->draw->missing |= what;
}

/** Start drawing to memory.
 *
 * @param box Area on the page
 */
bool layer_begin(interp_t *it, const box_t *box, layer_t *layer)
{
	const double scale = it->draw->scale;
	const box_t page = { 0, 0, it->width, it->height };
	vgfx_matrix_t base;
	box_t b = *box;
	double w, h;

	if (!box_intersect(&b, &it->gs.clip) || !box_intersect(&b, &page))
		return false;
	layer->x = floor(b.x0 * scale);
	layer->y = floor(b.y0 * scale);
	w = ceil(b.x1 * scale) - layer->x;
	h = ceil(b.y1 * scale) - layer->y;
	if (w < 1 || h < 1 || w > INT16_MAX || h > INT16_MAX ||
	    w * h > 64.0 * 1024 * 1024)
		return false;
	layer->surface.width = w;
	layer->surface.height = h;
	layer->surface.stride = w;
	layer->surface.pixels = calloc((size_t) w * (size_t) h,
	    sizeof(uint32_t));
	if (layer->surface.pixels == NULL)
		return false;
	layer->box = (box_t) { layer->x / scale, layer->y / scale,
	    (layer->x + w) / scale, (layer->y + h) / scale };
	base = (vgfx_matrix_t) { fix(scale), 0, 0, fix(scale), fix(-layer->x),
	    fix(-layer->y) };
	layer->saved = it->ctx;
	if (vgfx_bitmap_context_create(&layer->surface, &base, &it->ctx) !=
	    EOK) {
		it->ctx = layer->saved;
		free(layer->surface.pixels);
		return false;
	}
	return true;
}

/** Limit following drawing to the clipping rectangle of the state. */
static bool clip_to_box(interp_t *it, const box_t *box)
{
	vgfx_path_t *path;
	bool ok;

	if (vgfx_path_create(&path) != EOK)
		return false;
	ok = vgfx_path_rect(path, fix(box->x0), fix(box->y0),
	    fix(box->x1 - box->x0), fix(box->y1 - box->y0)) == EOK &&
	    vgfx_clip(it->ctx, path, vgfx_fill_nonzero) == EOK;
	vgfx_path_destroy(path);
	return ok;
}

static bool box_inside(const box_t *a, const box_t *b)
{
	return a->x0 >= b->x0 && a->y0 >= b->y0 && a->x1 <= b->x1 &&
	    a->y1 <= b->y1;
}

/** Finish drawing to memory and draw the result. */
void layer_end(interp_t *it, layer_t *layer, double alpha, vgfx_op_t op)
{
	const vgfx_image_t image = {
		.pixels = layer->surface.pixels,
		.width = layer->surface.width,
		.height = layer->surface.height,
		.stride = layer->surface.stride
	};

	vgfx_context_destroy(it->ctx);
	it->ctx = layer->saved;
	if (alpha > 0 && !it->stop && vgfx_save(it->ctx) == EOK) {
		if (!box_inside(&layer->box, &it->gs.clip))
			(void) clip_to_box(it, &it->gs.clip);
		(void) vgfx_set_alpha(it->ctx, fix(alpha));
		(void) vgfx_set_op(it->ctx, op);
		(void) vgfx_draw_image(it->ctx, &image, fix(layer->box.x0),
		    fix(layer->box.y0), fix(layer->box.x1 - layer->box.x0),
		    fix(layer->box.y1 - layer->box.y0));
		(void) vgfx_restore(it->ctx);
	}
	free(layer->surface.pixels);
}

static void mask_unref(mask_t *mask)
{
	if (mask != NULL && --mask->refcnt == 0) {
		free(mask->values);
		free(mask);
	}
}

static size_t mask_stride(const interp_t *it)
{
	return (size_t) ceil(it->width * it->draw->scale);
}

/** Make mask of the whole page. */
static mask_t *make_mask(interp_t *it, const obj_t *dict)
{
	const obj_t *group = dict_get(it->doc, dict, "G");
	bool luminosity = is_name(dict_get(it->doc, dict, "S"), "Luminosity");
	const obj_t *tr = dict_get(it->doc, dict, "TR");
	const obj_t *bc = dict_get(it->doc, dict, "BC");
	const box_t page = { 0, 0, it->width, it->height };
	size_t stride = mask_stride(it);
	size_t height = ceil(it->height * it->draw->scale);
	gstate_t saved = it->gs;
	func_t *func = NULL;
	uint32_t back = 0;
	mask_t *mask;
	layer_t layer;

	if (group->type != obj_stream || it->in_mask)
		return NULL;
	mask = calloc(1, sizeof(mask_t));
	if (mask == NULL)
		return NULL;
	mask->refcnt = 1;
	mask->dict = dict;
	mask->ctm = it->gs.ctm;
	mask->values = calloc(stride, height);
	if (mask->values == NULL) {
		free(mask);
		return NULL;
	}
	if (is_dict(tr))
		func = func_load(it->doc, tr, &it->pool);
	if (luminosity && bc->type == obj_array) {
		const space_t *space = space_load(it->doc, dict_get(it->doc,
		    dict_get(it->doc, group, "Group"), "CS"), &null_obj,
		    &it->pool);
		double comps[max_comps] = { 0 };

		if (get_nums(it->doc, bc, comps, max_comps) > 0) {
			if (space == NULL)
				space = space_device(bc->count);
			back = space_color(space, comps);
			back = ((back >> 16 & 255) * 77 + (back >> 8 & 255) *
			    151 + (back & 255) * 28) >> 8;
		}
	}
	memset(mask->values, back, stride * height);

	it->in_mask = true;
	it->gs.mask = NULL;
	it->gs.clip = page;
	it->gs.fill_alpha = 1;
	it->gs.stroke_alpha = 1;
	it->gs.op = vgfx_op_over;
	it->gs.fill = (color_t) { .space = space_device(1),
	    .color = 0xff000000 };
	it->gs.stroke = it->gs.fill;
	if (layer_begin(it, &page, &layer)) {
		draw_form(it, group, &null_obj);
		for (int y = 0; y < layer.surface.height; y++) {
			const uint32_t *src = layer.surface.pixels +
			    (size_t) y * layer.surface.stride;
			uint8_t *out = mask->values + (size_t) y * stride;

			for (int x = 0; x < layer.surface.width; x++) {
				uint32_t a = src[x] >> 24;
				uint32_t v = a;

				if (luminosity) {
					v = ((src[x] >> 16 & 255) * 77 +
					    (src[x] >> 8 & 255) * 151 +
					    (src[x] & 255) * 28) >> 8;
					v += back * (255 - a) / 255;
				}
				out[x] = v > 255 ? 255 : v;
			}
		}
		layer_end(it, &layer, 0, vgfx_op_over);
	}
	it->gs = saved;
	it->in_mask = false;

	if (func != NULL && func_outputs(func) >= 1) {
		uint8_t map[256];

		for (int i = 0; i < 256; i++) {
			double in = i / 255.0;
			double out[max_comps];

			func_eval(func, &in, 1, out);
			map[i] = out[0] <= 0 ? 0 : out[0] >= 1 ? 255 :
			    out[0] * 255;
		}
		for (size_t i = 0; i < stride * height; i++)
			mask->values[i] = map[mask->values[i]];
	}
	return mask;
}

/** Multiply everything in a layer by the mask of the state. */
static void apply_mask(interp_t *it, layer_t *layer)
{
	const mask_t *mask = it->gs.mask;
	size_t stride = mask_stride(it);

	for (int y = 0; y < layer->surface.height; y++) {
		uint32_t *p = layer->surface.pixels +
		    (size_t) y * layer->surface.stride;
		const uint8_t *m = mask->values +
		    (size_t) (layer->y + y) * stride + layer->x;

		for (int x = 0; x < layer->surface.width; x++) {
			uint32_t v = m[x];
			uint32_t c = p[x];

			if (v == 255 || c == 0)
				continue;
			p[x] = ((c >> 24) * v / 255) << 24 |
			    ((c >> 16 & 255) * v / 255) << 16 |
			    ((c >> 8 & 255) * v / 255) << 8 |
			    (c & 255) * v / 255;
		}
	}
}

/** Start painting that is limited by the mask of the state.
 *
 * @return @c true if mask_end() has to be called
 */
static bool mask_begin(interp_t *it, const box_t *box, layer_t *layer)
{
	return it->gs.mask != NULL && layer_begin(it, box, layer);
}

static void mask_end(interp_t *it, layer_t *layer)
{
	apply_mask(it, layer);
	layer_end(it, layer, 1, vgfx_op_over);
}

static void get_bounds(const vgfx_path_t *path, double grow, box_t *box)
{
	vgfx_rect_t r;

	vgfx_path_get_bounds(path, &r);
	box->x0 = (double) r.p0.x / vgfx_fix_one - grow;
	box->y0 = (double) r.p0.y / vgfx_fix_one - grow;
	box->x1 = (double) r.p1.x / vgfx_fix_one + grow;
	box->y1 = (double) r.p1.y / vgfx_fix_one + grow;
}

/** Fill area of the clipping path with a tiling pattern. */
static void draw_tiles(interp_t *it, const obj_t *pattern,
    const color_t *color, const box_t *area)
{
	pdf_doc_t *doc = it->doc;
	double bbox[4], m[6];
	double xstep = dict_num(doc, pattern, "XStep", 0);
	double ystep = dict_num(doc, pattern, "YStep", 0);
	bool colored = dict_int(doc, pattern, "PaintType", 1) != 2;
	bool no_color = it->no_color;
	gstate_t saved = it->gs;
	mat_t mat = it->base;
	mat_t inv;
	box_t range;
	double corners[4] = { area->x0, area->y0, area->x1, area->y1 };
	int i0, i1, j0, j1;
	uint8_t *data;
	size_t size;

	if (get_nums(doc, dict_get(doc, pattern, "BBox"), bbox, 4) < 4 ||
	    pattern->type != obj_stream || it->forms >= max_forms)
		return;
	if (get_nums(doc, dict_get(doc, pattern, "Matrix"), m, 6) == 6) {
		mat_t own = { m[0], m[1], m[2], m[3], m[4], m[5] };

		mat = mat_mul(&own, &it->base);
	}
	xstep = fabs(xstep) < 1e-3 ? bbox[2] - bbox[0] : fabs(xstep);
	ystep = fabs(ystep) < 1e-3 ? bbox[3] - bbox[1] : fabs(ystep);
	if (!mat_invert(&mat, &inv) || xstep <= 0 || ystep <= 0)
		return;
	box_transform(&inv, corners, &range);
	i0 = floor((range.x0 - bbox[2]) / xstep);
	i1 = ceil((range.x1 - bbox[0]) / xstep);
	j0 = floor((range.y0 - bbox[3]) / ystep);
	j1 = ceil((range.y1 - bbox[1]) / ystep);
	if ((double) (i1 - i0 + 1) * (j1 - j0 + 1) > max_cells) {
		missing(it, pdf_missing_other);
		return;
	}
	if (stream_data(doc, pattern, &data, &size) != EOK)
		return;

	it->forms++;
	it->gs.mask = NULL;
	for (int j = j0; j <= j1; j++) {
		for (int i = i0; i <= i1 && !cancelled(it); i++) {
			mat_t move = { 1, 0, 0, 1, i * xstep, j * ystep };
			box_t cell;

			it->gs.ctm = mat_mul(&move, &mat);
			box_transform(&it->gs.ctm, bbox, &cell);
			it->gs.clip = saved.clip;
			if (!box_intersect(&cell, area) ||
			    !box_intersect(&it->gs.clip, &cell))
				continue;
			if (colored) {
				it->gs.fill = (color_t) {
				    .space = space_device(1),
				    .color = 0xff000000 };
				it->gs.stroke = it->gs.fill;
			} else {
				it->gs.fill.pattern = NULL;
				it->gs.fill.color = color->space->base !=
				    NULL ? space_color(color->space->base,
				    color->comps) : 0xff000000;
				it->gs.stroke = it->gs.fill;
				it->no_color = true;
			}
			run_content(it, data, size, dict_get(doc, pattern,
			    "Resources"));
			it->no_color = no_color;
			mask_unref(it->gs.mask);
			it->gs.mask = NULL;
		}
	}
	it->forms--;
	it->gs = saved;
	free(data);
}

/** Paint with a pattern to the area of a path. */
static void paint_pattern(interp_t *it, const vgfx_path_t *path,
    vgfx_fill_rule_t rule, const color_t *color, double alpha)
{
	const obj_t *pattern = color->pattern;
	layer_t layer;
	box_t box;
	bool direct = alpha >= 1 && it->gs.op == vgfx_op_over;

	get_bounds(path, 1, &box);
	if (!box_intersect(&box, &it->gs.clip))
		return;
	if (!direct && !layer_begin(it, &box, &layer))
		return;
	if (vgfx_save(it->ctx) == EOK) {
		if (vgfx_clip(it->ctx, path, rule) == EOK) {
			gstate_t saved = it->gs;

			it->gs.fill_alpha = 1;
			it->gs.stroke_alpha = 1;
			it->gs.op = vgfx_op_over;
			it->gs.mask = NULL;
			if (dict_int(it->doc, pattern, "PatternType", 1) ==
			    2) {
				double m[6];
				mat_t mat = it->base;

				if (get_nums(it->doc, dict_get(it->doc,
				    pattern, "Matrix"), m, 6) == 6) {
					mat_t own = { m[0], m[1], m[2], m[3],
					    m[4], m[5] };

					mat = mat_mul(&own, &it->base);
				}
				it->gs.clip = box;
				shading_draw(it, dict_get(it->doc, pattern,
				    "Shading"), &null_obj, &mat, true);
			} else {
				draw_tiles(it, pattern, color, &box);
			}
			it->gs = saved;
		}
		(void) vgfx_restore(it->ctx);
	}
	if (!direct)
		layer_end(it, &layer, alpha, it->gs.op);
}

/** Fill path. */
static void fill_path(interp_t *it, const vgfx_path_t *path,
    vgfx_fill_rule_t rule)
{
	gstate_t *gs = &it->gs;
	box_t box, limited;
	layer_t layer;
	bool masked;

	if (it->ctx == NULL || it->hidden > 0 || vgfx_path_is_empty(path))
		return;
	get_bounds(path, 0, &box);
	/* Something very thin should be visible */
	if (box.x1 - box.x0 < 0.01)
		box.x1 += 0.01;
	if (box.y1 - box.y0 < 0.01)
		box.y1 += 0.01;
	limited = box;
	if (!box_intersect(&limited, &gs->clip))
		return;
	masked = mask_begin(it, &limited, &layer);
	if (gs->fill.pattern != NULL) {
		paint_pattern(it, path, rule, &gs->fill, gs->fill_alpha);
	} else if (vgfx_save(it->ctx) == EOK) {
		if (!box_inside(&box, &gs->clip))
			(void) clip_to_box(it, &gs->clip);
		vgfx_set_fill_color(it->ctx, gs->fill.color);
		(void) vgfx_set_alpha(it->ctx, fix(gs->fill_alpha));
		(void) vgfx_set_op(it->ctx, gs->op);
		(void) vgfx_fill(it->ctx, path, rule);
		(void) vgfx_restore(it->ctx);
	}
	if (masked)
		mask_end(it, &layer);
}

/** Get how many times is a length greater on the page. */
static double mat_scale(const mat_t *m)
{
	return sqrt(fabs(m->a * m->d - m->b * m->c));
}

static void stroke_path(interp_t *it, const vgfx_path_t *path)
{
	gstate_t *gs = &it->gs;
	double scale = mat_scale(&gs->ctm);
	double width = gs->width * scale;
	vgfx_stroke_style_t style;
	box_t box, limited;
	layer_t layer;
	bool masked;
	double total = 0;

	if (it->ctx == NULL || it->hidden > 0 || vgfx_path_is_empty(path))
		return;
	/* The thinnest line has one pixel */
	if (width * it->draw->scale < 1)
		width = 1 / it->draw->scale;
	if (width > 5000)
		return;
	get_bounds(path, width * (gs->join == vgfx_join_miter ? 3 : 1), &box);
	limited = box;
	if (!box_intersect(&limited, &gs->clip))
		return;

	vgfx_stroke_style_init(&style);
	style.width = fix(width);
	style.cap = gs->cap;
	style.join = gs->join;
	style.miter_limit = fix(gs->miter < 1 ? 1 : gs->miter > 100 ? 100 :
	    gs->miter);
	for (size_t i = 0; i < gs->ndash; i++) {
		style.dash[i] = fix(gs->dash[i] * scale);
		total += gs->dash[i] * scale;
	}
	/* Dashes that cannot be seen would only take time */
	if (total * it->draw->scale > 0.5) {
		style.ndash = gs->ndash;
		style.dash_phase = fix(fmod(gs->phase * scale, total * 2));
	}
	if (vgfx_stroke_style_check(&style) != EOK) {
		style.ndash = 0;
		style.dash_phase = 0;
	}

	masked = mask_begin(it, &limited, &layer);
	if (gs->stroke.pattern != NULL) {
		vgfx_path_t *outline;

		if (vgfx_path_create(&outline) == EOK) {
			if (vgfx_stroke_to_path(path, &style,
			    fix(it->draw->scale), outline) == EOK)
				paint_pattern(it, outline, vgfx_fill_nonzero,
				    &gs->stroke, gs->stroke_alpha);
			vgfx_path_destroy(outline);
		}
	} else if (vgfx_save(it->ctx) == EOK) {
		if (!box_inside(&box, &gs->clip))
			(void) clip_to_box(it, &gs->clip);
		vgfx_set_stroke_color(it->ctx, gs->stroke.color);
		(void) vgfx_set_alpha(it->ctx, fix(gs->stroke_alpha));
		(void) vgfx_set_op(it->ctx, gs->op);
		(void) vgfx_set_stroke_style(it->ctx, &style);
		(void) vgfx_stroke(it->ctx, path);
		(void) vgfx_restore(it->ctx);
	}
	if (masked)
		mask_end(it, &layer);
}

/** Save graphics state, state_restore() can be called only on success. */
static bool state_save(interp_t *it)
{
	if (it->depth >= max_states)
		return false;
	if (it->depth == it->astack) {
		size_t alloc = it->astack * 2 + 16;
		gstate_t *stack = realloc(it->stack, alloc *
		    sizeof(gstate_t));

		if (stack == NULL)
			return false;
		it->stack = stack;
		it->astack = alloc;
	}
	if (it->ctx != NULL && vgfx_save(it->ctx) != EOK)
		return false;
	it->stack[it->depth++] = it->gs;
	if (it->gs.mask != NULL)
		it->gs.mask->refcnt++;
	return true;
}

static void state_restore(interp_t *it)
{
	if (it->depth == 0)
		return;
	mask_unref(it->gs.mask);
	it->gs = it->stack[--it->depth];
	if (it->ctx != NULL)
		(void) vgfx_restore(it->ctx);
}

/** Apply clipping to a path, which can be a simple rectangle. */
static void clip_path(interp_t *it, const vgfx_path_t *path, bool rect,
    const box_t *rect_box, vgfx_fill_rule_t rule)
{
	box_t box;

	if (rect)
		box = *rect_box;
	else if (vgfx_path_is_empty(path))
		box = (box_t) { 0, 0, 0, 0 };
	else
		get_bounds(path, 0, &box);
	if (!rect && it->ctx != NULL && !vgfx_path_is_empty(path))
		(void) vgfx_clip(it->ctx, path, rule);
	if (!box_intersect(&it->gs.clip, &box)) {
		/* Nothing will be visible */
		it->gs.clip.x1 = it->gs.clip.x0;
		it->gs.clip.y1 = it->gs.clip.y0;
	}
}

static double arg_num(const content_t *c, size_t i)
{
	return i < c->nargs ? obj_num(c->args[i]) : 0;
}

/** Forget the path. */
static void path_reset(content_t *c)
{
	vgfx_path_clear(c->path);
	c->rect = false;
	c->empty = true;
}

static void path_point(content_t *c, double x, double y, vgfx_fix_t *px,
    vgfx_fix_t *py)
{
	double dx, dy;

	apply(&c->it->gs.ctm, x, y, &dx, &dy);
	*px = fix(dx);
	*py = fix(dy);
}

static void path_move(content_t *c, double x, double y)
{
	vgfx_fix_t px, py;

	path_point(c, x, y, &px, &py);
	(void) vgfx_path_move_to(c->path, px, py);
	c->x = x;
	c->y = y;
	c->start_x = x;
	c->start_y = y;
	c->rect = false;
	c->empty = false;
}

static void path_line(content_t *c, double x, double y)
{
	vgfx_fix_t px, py;

	if (c->empty) {
		path_move(c, x, y);
		return;
	}
	path_point(c, x, y, &px, &py);
	(void) vgfx_path_line_to(c->path, px, py);
	c->x = x;
	c->y = y;
	c->rect = false;
}

static void path_curve(content_t *c, double x1, double y1, double x2,
    double y2, double x3, double y3)
{
	vgfx_fix_t p[6];

	if (c->empty)
		path_move(c, x1, y1);
	path_point(c, x1, y1, &p[0], &p[1]);
	path_point(c, x2, y2, &p[2], &p[3]);
	path_point(c, x3, y3, &p[4], &p[5]);
	(void) vgfx_path_curve_to(c->path, p[0], p[1], p[2], p[3], p[4], p[5]);
	c->x = x3;
	c->y = y3;
	c->rect = false;
}

static void path_close(content_t *c)
{
	if (c->empty)
		return;
	(void) vgfx_path_close(c->path);
	c->x = c->start_x;
	c->y = c->start_y;
}

static void path_rect(content_t *c, double x, double y, double w, double h)
{
	const mat_t *m = &c->it->gs.ctm;
	bool only = c->empty;
	const double r[4] = { x, y, x + w, y + h };

	path_move(c, x, y);
	path_line(c, x + w, y);
	path_line(c, x + w, y + h);
	path_line(c, x, y + h);
	path_close(c);
	if (only && ((m->b == 0 && m->c == 0) || (m->a == 0 && m->d == 0))) {
		c->rect = true;
		box_transform(m, r, &c->rect_box);
	}
}

/** Paint the path and apply clipping. */
static void path_paint(content_t *c, bool fill, bool stroke,
    vgfx_fill_rule_t rule)
{
	interp_t *it = c->it;

	if (it->ctx != NULL) {
		if (fill)
			fill_path(it, c->path, rule);
		if (stroke)
			stroke_path(it, c->path);
	}
	if (c->clip >= 0)
		clip_path(it, c->path, c->rect, &c->rect_box, c->clip);
	c->clip = -1;
	path_reset(c);
}

static void set_space(interp_t *it, color_t *color, const space_t *space)
{
	if (space == NULL || it->no_color)
		return;
	color->space = space;
	color->pattern = NULL;
	space_initial(space, color->comps);
	color->color = space_color(space, color->comps);
}

/** Set color by numbers and possibly a name of a pattern. */
static void set_color(content_t *c, color_t *color)
{
	interp_t *it = c->it;
	size_t n = 0;

	if (it->no_color)
		return;
	while (n < c->nargs && n < max_comps && is_num(c->args[n])) {
		color->comps[n] = obj_num(c->args[n]);
		++n;
	}
	if (color->space->kind == space_pattern) {
		const obj_t *name = c->nargs > 0 ? c->args[c->nargs - 1] :
		    &null_obj;

		if (name->type == obj_name) {
			const obj_t *p = dict_get(it->doc, dict_get(it->doc,
			    c->resources, "Pattern"), name->str);

			color->pattern = is_dict(p) ? p : NULL;
		}
		return;
	}
	color->pattern = NULL;
	color->color = space_color(color->space, color->comps);
}

static void set_device_color(content_t *c, color_t *color, unsigned comps)
{
	if (c->it->no_color || c->nargs < comps)
		return;
	color->space = space_device(comps);
	set_color(c, color);
}

static vgfx_op_t find_blend(pdf_doc_t *doc, const obj_t *obj)
{
	static const struct {
		const char *name;
		vgfx_op_t op;
	} modes[] = {
		{ "Multiply", vgfx_op_multiply },
		{ "Screen", vgfx_op_screen },
		{ "Overlay", vgfx_op_overlay },
		{ "Darken", vgfx_op_darken },
		{ "Lighten", vgfx_op_lighten },
		{ "ColorDodge", vgfx_op_color_dodge },
		{ "ColorBurn", vgfx_op_color_burn },
		{ "HardLight", vgfx_op_hard_light },
		{ "SoftLight", vgfx_op_soft_light },
		{ "Difference", vgfx_op_difference },
		{ "Exclusion", vgfx_op_exclusion }
	};

	if (obj->type == obj_array)
		obj = array_get(doc, obj, 0);
	for (size_t i = 0; i < sizeof(modes) / sizeof(modes[0]); i++) {
		if (is_name(obj, modes[i].name))
			return modes[i].op;
	}
	return vgfx_op_over;
}

static void set_dash(interp_t *it, const obj_t *array, double phase)
{
	gstate_t *gs = &it->gs;
	size_t n = get_nums(it->doc, array, gs->dash, vgfx_dash_max / 2);
	double total = 0;

	for (size_t i = 0; i < n; i++) {
		if (gs->dash[i] < 0)
			gs->dash[i] = 0;
		total += gs->dash[i];
	}
	if (n % 2 != 0) {
		memcpy(gs->dash + n, gs->dash, n * sizeof(double));
		n *= 2;
	}
	gs->ndash = total > 0 ? n : 0;
	gs->phase = phase < 0 ? 0 : phase;
}

/** Apply dictionary with parameters. */
static void set_params(interp_t *it, const obj_t *dict)
{
	pdf_doc_t *doc = it->doc;
	gstate_t *gs = &it->gs;

	for (size_t i = 0; is_dict(dict) && i < dict->count; i++) {
		const char *key = dict->keys[i];
		const obj_t *v = obj_resolve(doc, dict->items[i]);

		if (str_cmp(key, "LW") == 0) {
			gs->width = fabs(obj_num(v));
		} else if (str_cmp(key, "LC") == 0) {
			gs->cap = (unsigned) fabs(obj_num(v)) % 3;
		} else if (str_cmp(key, "LJ") == 0) {
			gs->join = (unsigned) fabs(obj_num(v)) % 3;
		} else if (str_cmp(key, "ML") == 0) {
			gs->miter = obj_num(v);
		} else if (str_cmp(key, "D") == 0) {
			set_dash(it, array_get(doc, v, 0),
			    obj_num(array_get(doc, v, 1)));
		} else if (str_cmp(key, "CA") == 0) {
			gs->stroke_alpha = fmin(fmax(obj_num(v), 0), 1);
		} else if (str_cmp(key, "ca") == 0) {
			gs->fill_alpha = fmin(fmax(obj_num(v), 0), 1);
		} else if (str_cmp(key, "BM") == 0) {
			gs->op = find_blend(doc, v);
		} else if (str_cmp(key, "Font") == 0) {
			gs->font = font_get(doc, array_get(doc, v, 0));
			gs->size = obj_num(array_get(doc, v, 1));
		} else if (str_cmp(key, "SMask") == 0 && it->ctx != NULL) {
			if (gs->mask != NULL && gs->mask->dict == v &&
			    memcmp(&gs->mask->ctm, &gs->ctm, sizeof(mat_t)) ==
			    0)
				continue;
			mask_unref(gs->mask);
			gs->mask = NULL;
			if (is_dict(v))
				gs->mask = make_mask(it, v);
		}
	}
}

/** Add character to the collected text. */
static void add_char(sink_t *sink, uint32_t unicode, const vgfx_point_t *quad)
{
	pdf_text_t *text = sink->text;

	if (text->count == sink->alloc) {
		size_t alloc = sink->alloc * 2 + 256;
		pdf_char_t *chars = realloc(text->chars, alloc *
		    sizeof(pdf_char_t));

		if (chars == NULL) {
			sink->failed = true;
			return;
		}
		text->chars = chars;
		sink->alloc = alloc;
	}
	text->chars[text->count].unicode = unicode;
	memcpy(text->chars[text->count].quad, quad, 4 * sizeof(vgfx_point_t));
	++text->count;
}

/** Collect characters of one code. */
static void collect(content_t *c, uint32_t code, uint32_t cid, double width)
{
	interp_t *it = c->it;
	gstate_t *gs = &it->gs;
	pdf_text_t *text = it->sink->text;
	double low = gs->font->descent / 1000;
	double high = gs->font->ascent / 1000;
	mat_t m = { gs->size * gs->stretch, 0, 0, gs->size, 0, gs->rise };
	uint32_t chars[8];
	size_t n = font_unicode(gs->font, code, cid, chars, 8);
	double x, y;
	vgfx_point_t quad[4];

	if (gs->font->kind == font_type3) {
		width *= gs->font->matrix.a;
		low = 0;
		high = 0.8;
	} else {
		width /= 1000;
	}
	m = mat_mul(&m, &c->tm);
	m = mat_mul(&m, &gs->ctm);
	for (int i = 0; i < 4; i++) {
		apply(&m, i == 1 || i == 2 ? width : 0, i < 2 ? low : high,
		    &x, &y);
		quad[i].x = fix(x);
		quad[i].y = fix(y);
	}
	if (n == 0) {
		chars[0] = 0xfffd;
		n = 1;
	}

	if (text->count > 0) {
		/* Find out if a space or a new line is missing */
		const pdf_char_t *last = &text->chars[text->count - 1];
		double hx = ((double) quad[0].x - quad[3].x) / vgfx_fix_one;
		double hy = ((double) quad[0].y - quad[3].y) / vgfx_fix_one;
		double height = sqrt(hx * hx + hy * hy);
		double dx = ((double) quad[0].x - last->quad[1].x) /
		    vgfx_fix_one;
		double dy = ((double) quad[0].y - last->quad[1].y) /
		    vgfx_fix_one;
		double wx, wy, along, across;

		if (height < 0.1)
			height = 0.1;
		/* Direction of the line is perpendicular to the height */
		wx = hy / height;
		wy = -hx / height;
		along = dx * wx + dy * wy;
		across = dx * hx / height + dy * hy / height;
		if (last->unicode != '\n' && chars[0] != '\n') {
			vgfx_point_t empty[4] = { last->quad[1], last->quad[1],
			    last->quad[2], last->quad[2] };

			if (fabs(across) > height * 0.55 ||
			    along < -height * 1.5)
				add_char(it->sink, '\n', empty);
			else if (along > height * 0.16 &&
			    last->unicode != ' ' && chars[0] != ' ')
				add_char(it->sink, ' ', empty);
		}
	}
	for (size_t i = 0; i < n; i++) {
		vgfx_point_t part[4];

		if (chars[i] < ' ' || chars[i] == 0xa0 || chars[i] == 0xad)
			chars[i] = chars[i] == 0xad ? '-' : ' ';
		/* Letters of a ligature share its area */
		for (int j = 0; j < 4; j++) {
			int from = j < 2 ? 0 : 3;
			int to = j < 2 ? 1 : 2;
			int k = i + (j == 1 || j == 2 ? 1 : 0);

			part[j].x = quad[from].x + ((int64_t) quad[to].x -
			    quad[from].x) * k / (int) n;
			part[j].y = quad[from].y + ((int64_t) quad[to].y -
			    quad[from].y) * k / (int) n;
		}
		add_char(it->sink, chars[i], part);
	}
}

/** Paint outlines of texts. */
static void paint_text(content_t *c, vgfx_path_t *path)
{
	interp_t *it = c->it;
	int mode = it->gs.render & 3;

	if (vgfx_path_is_empty(path))
		return;
	if (mode == 0 || mode == 2)
		fill_path(it, path, vgfx_fill_nonzero);
	if (mode == 1 || mode == 2)
		stroke_path(it, path);
	if (it->gs.render >= 4 && c->text_clip != NULL)
		(void) vgfx_path_append(c->text_clip, path, NULL);
	vgfx_path_clear(path);
}

/** Draw glyph made by operators. */
static void draw_proc(content_t *c, font_t *font, unsigned code,
    const mat_t *mat)
{
	interp_t *it = c->it;
	const obj_t *proc = font->procs[code];
	const obj_t *resources = dict_get(it->doc, font->dict, "Resources");
	uint8_t *data;
	size_t size;

	if (proc == NULL || proc->type != obj_stream || font->busy ||
	    it->forms >= max_forms || it->ctx == NULL || it->hidden > 0 ||
	    stream_data(it->doc, proc, &data, &size) != EOK)
		return;
	if (!state_save(it)) {
		free(data);
		return;
	}
	font->busy = true;
	it->forms++;
	it->gs.ctm = mat_mul(&font->matrix, mat);
	it->gs.stroke = it->gs.fill;
	run_content(it, data, size, is_dict(resources) ? resources :
	    c->resources);
	state_restore(it);
	it->forms--;
	font->busy = false;
	free(data);
}

static void show_string(content_t *c, const obj_t *str)
{
	interp_t *it = c->it;
	gstate_t *gs = &it->gs;
	font_t *font = gs->font;
	const uint8_t *s = (const uint8_t *) str->str;
	vgfx_path_t *path = NULL;
	size_t pos = 0;
	int run = 0;

	if (font == NULL || str->type != obj_string)
		return;
	if (it->ctx != NULL && font->kind != font_type3 &&
	    vgfx_path_create(&path) != EOK)
		return;
	while (pos < str->len) {
		uint32_t code = s[pos];
		uint32_t cid = code;
		unsigned bytes = 1;
		double width, advance;
		double vx = 0, vy = 0;

		if (font->kind == font_cid) {
			bytes = cmap_next(font->encoding, s + pos,
			    str->len - pos, &code);
			(void) cmap_cid(font->encoding, code, bytes, &cid);
		}
		pos += bytes;
		width = font_width(it->doc, font, cid);
		if (it->sink != NULL && it->hidden == 0)
			collect(c, code, cid, width);

		if (font->vertical) {
			/* The origin is in the middle of the top */
			vx = -width / 2000;
			vy = -0.88;
		}
		if (path != NULL && gs->render != 3) {
			unsigned glyph = font_glyph(font, cid);
			const vgfx_path_t *outline;
			double sx = 1;

			if (font->outline == NULL) {
				vgfx_glyph_t g;

				if (font->kind == font_cid) {
					uint32_t chars[8];

					glyph = font_unicode(font, code, cid,
					    chars, 8) > 0 ? chars[0] : 0;
				}
				/* Keep widths of the original font */
				if (font->system != NULL && width > 0 &&
				    vgfx_font_map(font->system, glyph, &g) ==
				    EOK && g.width > 0) {
					sx = width / g.width;
					sx = sx > 1.15 ? 1.15 : sx;
				}
			}
			outline = font_path(font, glyph);
			if (outline != NULL && !vgfx_path_is_empty(outline)) {
				mat_t m = {
					gs->size * gs->stretch * sx / glyph_em,
					0, 0, gs->size / glyph_em,
					vx * gs->size * gs->stretch,
					gs->rise + vy * gs->size
				};
				vgfx_matrix_t f;

				m = mat_mul(&m, &c->tm);
				m = mat_mul(&m, &gs->ctm);
				f = (vgfx_matrix_t) { fix(m.a), fix(m.b),
				    fix(m.c), fix(m.d), fix(m.e), fix(m.f) };
				(void) vgfx_path_append(path, outline, &f);
				if (++run >= max_run) {
					paint_text(c, path);
					run = 0;
				}
			}
		} else if (font->kind == font_type3 && gs->render != 3) {
			mat_t m = { gs->size * gs->stretch, 0, 0, gs->size, 0,
			    gs->rise };

			m = mat_mul(&m, &c->tm);
			m = mat_mul(&m, &gs->ctm);
			draw_proc(c, font, code & 255, &m);
		}

		advance = font->kind == font_type3 ?
		    width * font->matrix.a * gs->size : width / 1000 * gs->size;
		advance += gs->char_space;
		if (bytes == 1 && code == ' ')
			advance += gs->word_space;
		if (font->vertical) {
			mat_t move = { 1, 0, 0, 1, 0, -gs->size +
			    gs->char_space };

			c->tm = mat_mul(&move, &c->tm);
		} else {
			mat_t move = { 1, 0, 0, 1, advance * gs->stretch, 0 };

			c->tm = mat_mul(&move, &c->tm);
		}
	}
	if (path != NULL) {
		paint_text(c, path);
		vgfx_path_destroy(path);
	}
	if (font->missing)
		missing(it, pdf_missing_font);
}

static void next_line(content_t *c, double x, double y)
{
	mat_t move = { 1, 0, 0, 1, x, y };

	c->line = mat_mul(&move, &c->line);
	c->tm = c->line;
}

/** Find out if a layer of the document is switched off. */
static bool is_hidden(interp_t *it, const obj_t *oc, int level)
{
	pdf_doc_t *doc = it->doc;
	const obj_t *config = dict_get(doc, dict_get(doc, doc->root,
	    "OCProperties"), "D");
	bool off = is_name(dict_get(doc, config, "BaseState"), "OFF");
	const obj_t *list = dict_get(doc, config, off ? "ON" : "OFF");

	if (!is_dict(oc) || level > 4)
		return false;
	if (is_name(dict_get(doc, oc, "Type"), "OCMD")) {
		const obj_t *groups = dict_get(doc, oc, "OCGs");
		const obj_t *policy = dict_get(doc, oc, "P");
		size_t hidden = 0;

		if (groups->type != obj_array)
			return is_hidden(it, groups, level + 1);
		if (groups->count == 0)
			return false;
		for (size_t i = 0; i < groups->count; i++) {
			if (is_hidden(it, array_get(doc, groups, i),
			    level + 1))
				++hidden;
		}
		if (is_name(policy, "AllOn"))
			return hidden > 0;
		if (is_name(policy, "AnyOff"))
			return hidden == 0;
		if (is_name(policy, "AllOff"))
			return hidden < groups->count;
		return hidden == groups->count;
	}
	for (size_t i = 0; list->type == obj_array && i < list->count; i++) {
		if (array_get(doc, list, i) == oc)
			return !off;
	}
	return off;
}

/** Draw form or picture. */
static void draw_object(content_t *c, const obj_t *obj)
{
	interp_t *it = c->it;
	const obj_t *subtype = dict_get(it->doc, obj, "Subtype");
	const obj_t *oc = dict_get(it->doc, obj, "OC");

	if (obj->type != obj_stream || it->hidden > 0)
		return;
	if (is_dict(oc) && is_hidden(it, oc, 0))
		return;
	if (is_name(subtype, "Image")) {
		layer_t layer;
		const double unit[4] = { 0, 0, 1, 1 };
		box_t box;
		bool masked;

		if (it->ctx == NULL)
			return;
		box_transform(&it->gs.ctm, unit, &box);
		if (!box_intersect(&box, &it->gs.clip))
			return;
		masked = mask_begin(it, &box, &layer);
		image_draw(it, obj, c->resources, NULL, 0);
		if (masked)
			mask_end(it, &layer);
	} else if (is_name(subtype, "Form") ||
	    dict_get(it->doc, obj, "BBox")->type == obj_array) {
		draw_form(it, obj, c->resources);
	}
}

/** Draw form. Its group is composed in memory only if it is necessary. */
static void draw_form(interp_t *it, const obj_t *form, const obj_t *resources)
{
	pdf_doc_t *doc = it->doc;
	const obj_t *own = dict_get(doc, form, "Resources");
	const obj_t *group = dict_get(doc, form, "Group");
	double m[6], bbox[4];
	layer_t layer;
	layer_t mask_layer;
	bool layered = false;
	bool masked = false;
	double alpha = it->gs.fill_alpha;
	vgfx_op_t op = it->gs.op;
	box_t box;
	uint8_t *data;
	size_t size;

	if (it->forms >= max_forms || cancelled(it) ||
	    stream_data(doc, form, &data, &size) != EOK)
		return;
	if (!state_save(it)) {
		free(data);
		return;
	}
	it->forms++;
	if (get_nums(doc, dict_get(doc, form, "Matrix"), m, 6) == 6) {
		mat_t mat = { m[0], m[1], m[2], m[3], m[4], m[5] };

		it->gs.ctm = mat_mul(&mat, &it->gs.ctm);
	}
	if (get_nums(doc, dict_get(doc, form, "BBox"), bbox, 4) == 4) {
		const mat_t *t = &it->gs.ctm;

		box_transform(t, bbox, &box);
		if ((t->b == 0 && t->c == 0) || (t->a == 0 && t->d == 0) ||
		    it->ctx == NULL) {
			clip_path(it, NULL, true, &box, vgfx_fill_nonzero);
		} else {
			vgfx_path_t *path;

			if (vgfx_path_create(&path) == EOK) {
				for (int i = 0; i < 4; i++) {
					double x, y;

					apply(t, bbox[i == 1 || i == 2 ? 2 :
					    0], bbox[i < 2 ? 1 : 3], &x, &y);
					if (i == 0)
						(void) vgfx_path_move_to(path,
						    fix(x), fix(y));
					else
						(void) vgfx_path_line_to(path,
						    fix(x), fix(y));
				}
				(void) vgfx_path_close(path);
				clip_path(it, path, false, NULL,
				    vgfx_fill_nonzero);
				vgfx_path_destroy(path);
			}
		}
	}
	box = it->gs.clip;
	if (it->ctx != NULL && is_dict(group) && box.x1 > box.x0 &&
	    box.y1 > box.y0) {
		if (it->gs.mask != NULL) {
			masked = layer_begin(it, &box, &mask_layer);
		}
		if (alpha < 1 || op != vgfx_op_over)
			layered = layer_begin(it, &box, &layer);
		if (layered || masked) {
			it->gs.fill_alpha = 1;
			it->gs.stroke_alpha = 1;
			it->gs.op = vgfx_op_over;
		}
	}
	if (it->ctx == NULL || (box.x1 > box.x0 && box.y1 > box.y0)) {
		mask_t *mask = it->gs.mask;

		if (masked)
			it->gs.mask = NULL;
		run_content(it, data, size, is_dict(own) ? own : resources);
		if (masked) {
			mask_unref(it->gs.mask);
			it->gs.mask = mask;
		}
	}
	it->gs.clip = box;
	if (layered)
		layer_end(it, &layer, alpha, op);
	if (masked)
		mask_end(it, &mask_layer);
	state_restore(it);
	it->forms--;
	free(data);
}

/** Read dictionary and data of a picture inside of the contents. */
static void inline_image(content_t *c, lexer_t *lex)
{
	interp_t *it = c->it;
	obj_t *dict = obj_new(&it->temp, obj_dict);
	uint8_t *data;
	size_t start, end;

	if (dict == &null_obj)
		return;
	dict->keys = pool_alloc(&it->temp, 32 * sizeof(char *));
	dict->items = pool_alloc(&it->temp, 32 * sizeof(obj_t *));
	if (dict->keys == NULL || dict->items == NULL)
		return;
	while (true) {
		obj_t *key = obj_parse(lex);
		obj_t *value;

		if (key == NULL && lex->pos >= lex->size)
			return;
		if (key != NULL && key->type == obj_word)
			break;
		if (key == NULL || key->type != obj_name)
			continue;
		value = obj_parse(lex);
		if (value != NULL && dict->count < 32) {
			dict->keys[dict->count] = key->str;
			dict->items[dict->count++] = value;
		}
	}
	start = lex->pos + 1;
	for (end = start; end + 2 < lex->size; end++) {
		const uint8_t *p = lex->data + end;
		bool text = true;

		if (p[0] != 'E' || p[1] != 'I' || (p[2] != ' ' &&
		    p[2] != '\n' && p[2] != '\r' && p[2] != '\t') ||
		    (end > start && p[-1] != ' ' && p[-1] != '\n' &&
		    p[-1] != '\r' && p[-1] != '\t'))
			continue;
		/* Operators should follow, not other data */
		for (size_t i = 2; i < 12 && end + i < lex->size; i++) {
			if (p[i] > 126 || (p[i] < ' ' && p[i] != '\n' &&
			    p[i] != '\r' && p[i] != '\t'))
				text = false;
		}
		if (text)
			break;
	}
	if (start > lex->size)
		return;
	if (end + 2 >= lex->size && lex->size >= start + 2 &&
	    memcmp(lex->data + lex->size - 2, "EI", 2) == 0)
		end = lex->size - 2;
	lex->pos = end + 2 < lex->size ? end + 2 : lex->size;
	data = malloc(end - start + 1);
	if (data == NULL)
		return;
	memcpy(data, lex->data + start, end - start);
	if (it->ctx != NULL && it->hidden == 0)
		image_draw(it, dict, c->resources, data, end - start);
	else
		free(data);
}

/** Start marked content. */
static void mark_begin(content_t *c, bool props)
{
	interp_t *it = c->it;
	bool hidden = false;

	if (props && c->nargs >= 2 && is_name(c->args[0], "OC") &&
	    c->args[1]->type == obj_name) {
		hidden = is_hidden(it, dict_get(it->doc, dict_get(it->doc,
		    c->resources, "Properties"), c->args[1]->str), 0);
	}
	if (c->nmarks < 64) {
		c->marks[c->nmarks] = hidden;
		if (hidden)
			it->hidden++;
	}
	c->nmarks++;
}

static void mark_end(content_t *c)
{
	if (c->nmarks == 0)
		return;
	--c->nmarks;
	if (c->nmarks < 64 && c->marks[c->nmarks])
		c->it->hidden--;
}

/** Number that identifies an operator with up to three letters. */
#define OP(a, b, c)	((a) << 16 | (b) << 8 | (c))

static void execute(content_t *c, const obj_t *word, lexer_t *lex)
{
	interp_t *it = c->it;
	pdf_doc_t *doc = it->doc;
	gstate_t *gs = &it->gs;
	const uint8_t *s = (const uint8_t *) word->str;
	const obj_t *last = c->nargs > 0 ? c->args[c->nargs - 1] : &null_obj;
	const obj_t *obj;
	int op = 0;

	if (word->len > 3)
		return;
	op = OP(s[0], word->len > 1 ? s[1] : 0, word->len > 2 ? s[2] : 0);

	switch (op) {
	case OP('q', 0, 0):
		(void) state_save(it);
		break;
	case OP('Q', 0, 0):
		if (it->depth > c->base_depth)
			state_restore(it);
		break;
	case OP('c', 'm', 0):
		if (c->nargs >= 6) {
			mat_t m = { arg_num(c, 0), arg_num(c, 1),
			    arg_num(c, 2), arg_num(c, 3), arg_num(c, 4),
			    arg_num(c, 5) };

			gs->ctm = mat_mul(&m, &gs->ctm);
		}
		break;
	case OP('w', 0, 0):
		gs->width = fabs(arg_num(c, 0));
		break;
	case OP('J', 0, 0):
		gs->cap = (unsigned) fabs(arg_num(c, 0)) % 3;
		break;
	case OP('j', 0, 0):
		gs->join = (unsigned) fabs(arg_num(c, 0)) % 3;
		break;
	case OP('M', 0, 0):
		gs->miter = arg_num(c, 0);
		break;
	case OP('d', 0, 0):
		if (c->nargs >= 1)
			set_dash(it, c->args[0], arg_num(c, 1));
		break;
	case OP('g', 's', 0):
		if (last->type == obj_name)
			set_params(it, dict_get(doc, dict_get(doc,
			    c->resources, "ExtGState"), last->str));
		break;

	case OP('m', 0, 0):
		path_move(c, arg_num(c, 0), arg_num(c, 1));
		break;
	case OP('l', 0, 0):
		path_line(c, arg_num(c, 0), arg_num(c, 1));
		break;
	case OP('c', 0, 0):
		path_curve(c, arg_num(c, 0), arg_num(c, 1), arg_num(c, 2),
		    arg_num(c, 3), arg_num(c, 4), arg_num(c, 5));
		break;
	case OP('v', 0, 0):
		path_curve(c, c->x, c->y, arg_num(c, 0), arg_num(c, 1),
		    arg_num(c, 2), arg_num(c, 3));
		break;
	case OP('y', 0, 0):
		path_curve(c, arg_num(c, 0), arg_num(c, 1), arg_num(c, 2),
		    arg_num(c, 3), arg_num(c, 2), arg_num(c, 3));
		break;
	case OP('h', 0, 0):
		path_close(c);
		break;
	case OP('r', 'e', 0):
		path_rect(c, arg_num(c, 0), arg_num(c, 1), arg_num(c, 2),
		    arg_num(c, 3));
		break;
	case OP('S', 0, 0):
		path_paint(c, false, true, vgfx_fill_nonzero);
		break;
	case OP('s', 0, 0):
		path_close(c);
		path_paint(c, false, true, vgfx_fill_nonzero);
		break;
	case OP('f', 0, 0):
	case OP('F', 0, 0):
		path_paint(c, true, false, vgfx_fill_nonzero);
		break;
	case OP('f', '*', 0):
		path_paint(c, true, false, vgfx_fill_even_odd);
		break;
	case OP('B', 0, 0):
		path_paint(c, true, true, vgfx_fill_nonzero);
		break;
	case OP('B', '*', 0):
		path_paint(c, true, true, vgfx_fill_even_odd);
		break;
	case OP('b', 0, 0):
		path_close(c);
		path_paint(c, true, true, vgfx_fill_nonzero);
		break;
	case OP('b', '*', 0):
		path_close(c);
		path_paint(c, true, true, vgfx_fill_even_odd);
		break;
	case OP('n', 0, 0):
		path_paint(c, false, false, vgfx_fill_nonzero);
		break;
	case OP('W', 0, 0):
		c->clip = vgfx_fill_nonzero;
		break;
	case OP('W', '*', 0):
		c->clip = vgfx_fill_even_odd;
		break;

	case OP('C', 'S', 0):
		set_space(it, &gs->stroke, space_load(doc, last, c->resources,
		    &it->pool));
		break;
	case OP('c', 's', 0):
		set_space(it, &gs->fill, space_load(doc, last, c->resources,
		    &it->pool));
		break;
	case OP('S', 'C', 0):
	case OP('S', 'C', 'N'):
		set_color(c, &gs->stroke);
		break;
	case OP('s', 'c', 0):
	case OP('s', 'c', 'n'):
		set_color(c, &gs->fill);
		break;
	case OP('G', 0, 0):
		set_device_color(c, &gs->stroke, 1);
		break;
	case OP('g', 0, 0):
		set_device_color(c, &gs->fill, 1);
		break;
	case OP('R', 'G', 0):
		set_device_color(c, &gs->stroke, 3);
		break;
	case OP('r', 'g', 0):
		set_device_color(c, &gs->fill, 3);
		break;
	case OP('K', 0, 0):
		set_device_color(c, &gs->stroke, 4);
		break;
	case OP('k', 0, 0):
		set_device_color(c, &gs->fill, 4);
		break;

	case OP('B', 'T', 0):
		c->tm = (mat_t) { 1, 0, 0, 1, 0, 0 };
		c->line = c->tm;
		if (c->text_clip == NULL && it->ctx != NULL)
			(void) vgfx_path_create(&c->text_clip);
		break;
	case OP('E', 'T', 0):
		if (c->text_clip != NULL) {
			if (gs->render >= 4)
				clip_path(it, c->text_clip, false, NULL,
				    vgfx_fill_nonzero);
			vgfx_path_destroy(c->text_clip);
			c->text_clip = NULL;
		}
		break;
	case OP('T', 'c', 0):
		gs->char_space = arg_num(c, 0);
		break;
	case OP('T', 'w', 0):
		gs->word_space = arg_num(c, 0);
		break;
	case OP('T', 'z', 0):
		gs->stretch = arg_num(c, 0) / 100;
		break;
	case OP('T', 'L', 0):
		gs->leading = arg_num(c, 0);
		break;
	case OP('T', 's', 0):
		gs->rise = arg_num(c, 0);
		break;
	case OP('T', 'r', 0):
		gs->render = (unsigned) fabs(arg_num(c, 0)) % 8;
		break;
	case OP('T', 'f', 0):
		if (c->nargs >= 2 && c->args[0]->type == obj_name) {
			obj = dict_get(doc, dict_get(doc, c->resources,
			    "Font"), c->args[0]->str);
			gs->font = is_dict(obj) ? font_get(doc, obj) : NULL;
			gs->size = arg_num(c, 1);
		}
		break;
	case OP('T', 'd', 0):
		next_line(c, arg_num(c, 0), arg_num(c, 1));
		break;
	case OP('T', 'D', 0):
		gs->leading = -arg_num(c, 1);
		next_line(c, arg_num(c, 0), arg_num(c, 1));
		break;
	case OP('T', 'm', 0):
		if (c->nargs >= 6) {
			c->line = (mat_t) { arg_num(c, 0), arg_num(c, 1),
			    arg_num(c, 2), arg_num(c, 3), arg_num(c, 4),
			    arg_num(c, 5) };
			c->tm = c->line;
		}
		break;
	case OP('T', '*', 0):
		next_line(c, 0, -gs->leading);
		break;
	case OP('T', 'j', 0):
		show_string(c, last);
		break;
	case OP('\'', 0, 0):
		next_line(c, 0, -gs->leading);
		show_string(c, last);
		break;
	case OP('"', 0, 0):
		gs->word_space = arg_num(c, 0);
		gs->char_space = arg_num(c, 1);
		next_line(c, 0, -gs->leading);
		show_string(c, last);
		break;
	case OP('T', 'J', 0):
		for (size_t i = 0; last->type == obj_array && i < last->count;
		    i++) {
			const obj_t *item = last->items[i];

			if (is_num(item)) {
				double by = -obj_num(item) / 1000 * gs->size;
				mat_t move = { 1, 0, 0, 1, by * gs->stretch,
				    0 };

				if (gs->font != NULL && gs->font->vertical) {
					move.e = 0;
					move.f = by;
				}
				c->tm = mat_mul(&move, &c->tm);
			} else {
				show_string(c, item);
			}
		}
		break;

	case OP('D', 'o', 0):
		if (last->type == obj_name)
			draw_object(c, dict_get(doc, dict_get(doc,
			    c->resources, "XObject"), last->str));
		break;
	case OP('s', 'h', 0):
		if (last->type == obj_name && it->ctx != NULL &&
		    it->hidden == 0) {
			layer_t layer;
			bool masked = mask_begin(it, &gs->clip, &layer);

			shading_draw(it, dict_get(doc, dict_get(doc,
			    c->resources, "Shading"), last->str), c->resources,
			    &gs->ctm, false);
			if (masked)
				mask_end(it, &layer);
		}
		break;
	case OP('B', 'I', 0):
		inline_image(c, lex);
		break;
	case OP('B', 'D', 'C'):
		mark_begin(c, true);
		break;
	case OP('B', 'M', 'C'):
		mark_begin(c, false);
		break;
	case OP('E', 'M', 'C'):
		mark_end(c);
		break;
	case OP('d', '1', 0):
		/* The glyph has only a shape */
		it->no_color = true;
		break;
	default:
		break;
	}
}

static void run_content(interp_t *it, const uint8_t *data, size_t size,
    const obj_t *resources)
{
	lexer_t lex = { .data = data, .size = size, .pool = &it->temp };
	content_t c = { .it = it, .resources = resources, .clip = -1,
	    .empty = true, .base_depth = it->depth };
	bool no_color = it->no_color;
	pool_t saved = it->temp;

	/* Objects of the caller are still in use */
	it->temp = (pool_t) { NULL };
	c.tm = (mat_t) { 1, 0, 0, 1, 0, 0 };
	c.line = c.tm;
	if (vgfx_path_create(&c.path) == EOK) {
		while (lex.pos < lex.size && !it->stop) {
			obj_t *obj = obj_parse(&lex);

			if (obj == NULL)
				continue;
			if (obj->type != obj_word) {
				/* Too many of them are an error */
				if (c.nargs == max_args) {
					memmove(c.args, c.args + 1,
					    (max_args - 1) * sizeof(obj_t *));
					--c.nargs;
				}
				c.args[c.nargs++] = obj;
				continue;
			}
			execute(&c, obj, &lex);
			c.nargs = 0;
			pool_reset(&it->temp);
			if (++it->steps % 32 == 0)
				(void) cancelled(it);
			if (it->steps > max_steps)
				it->stop = true;
		}
		vgfx_path_destroy(c.path);
	}
	while (it->depth > c.base_depth)
		state_restore(it);
	while (c.nmarks > 0)
		mark_end(&c);
	if (c.text_clip != NULL)
		vgfx_path_destroy(c.text_clip);
	pool_clear(&it->temp);
	it->temp = saved;
	it->no_color = no_color;
}

/** Draw annotations, only their prepared appearance is used. */
static void draw_annotations(interp_t *it, const page_t *page)
{
	pdf_doc_t *doc = it->doc;
	const obj_t *annots = dict_get(doc, page->dict, "Annots");

	for (size_t i = 0; annots->type == obj_array && i < annots->count &&
	    !cancelled(it); i++) {
		const obj_t *annot = array_get(doc, annots, i);
		const obj_t *form = dict_get(doc, dict_get(doc, annot, "AP"),
		    "N");
		int flags = dict_int(doc, annot, "F", 0);
		double rect[4], bbox[4], m[6];
		mat_t mat = { 1, 0, 0, 1, 0, 0 };
		mat_t fit;
		box_t box;
		double x0, y0, x1, y1;

		/* Hidden or not displayed */
		if ((flags & (2 | 32)) != 0 || is_name(dict_get(doc, annot,
		    "Subtype"), "Popup"))
			continue;
		if (form->type == obj_dict) {
			const obj_t *as = dict_get(doc, annot, "AS");

			if (as->type != obj_name)
				continue;
			form = dict_get(doc, form, as->str);
		}
		if (form->type != obj_stream ||
		    get_nums(doc, dict_get(doc, annot, "Rect"), rect, 4) < 4 ||
		    get_nums(doc, dict_get(doc, form, "BBox"), bbox, 4) < 4 ||
		    (is_dict(dict_get(doc, annot, "OC")) &&
		    is_hidden(it, dict_get(doc, annot, "OC"), 0)))
			continue;
		if (get_nums(doc, dict_get(doc, form, "Matrix"), m, 6) == 6)
			mat = (mat_t) { m[0], m[1], m[2], m[3], m[4], m[5] };
		box_transform(&mat, bbox, &box);
		if (box.x1 <= box.x0 || box.y1 <= box.y0)
			continue;
		x0 = fmin(rect[0], rect[2]);
		x1 = fmax(rect[0], rect[2]);
		y0 = fmin(rect[1], rect[3]);
		y1 = fmax(rect[1], rect[3]);
		fit.a = (x1 - x0) / (box.x1 - box.x0);
		fit.b = 0;
		fit.c = 0;
		fit.d = (y1 - y0) / (box.y1 - box.y0);
		fit.e = x0 - box.x0 * fit.a;
		fit.f = y0 - box.y0 * fit.d;
		if (!state_save(it))
			continue;
		it->gs.ctm = mat_mul(&fit, &it->gs.ctm);
		draw_form(it, form, &null_obj);
		state_restore(it);
	}
}

/** Get contents of a page, which can be in more parts. */
static uint8_t *page_data(pdf_doc_t *doc, const page_t *page, size_t *rsize)
{
	const obj_t *contents = dict_get(doc, page->dict, "Contents");
	size_t count = contents->type == obj_array ? contents->count : 1;
	uint8_t *all = NULL;
	size_t size = 0;

	for (size_t i = 0; i < count; i++) {
		const obj_t *part = contents->type == obj_array ?
		    array_get(doc, contents, i) : contents;
		uint8_t *data;
		uint8_t *p;
		size_t n;

		if (stream_data(doc, part, &data, &n) != EOK)
			continue;
		p = realloc(all, size + n + 1);
		if (p == NULL) {
			free(data);
			break;
		}
		all = p;
		memcpy(all + size, data, n);
		all[size + n] = '\n';
		size += n + 1;
		free(data);
	}
	*rsize = size;
	return all;
}

static void run_page(interp_t *it, const page_t *page)
{
	const double *b = page->box;
	uint8_t *data;
	size_t size;

	switch (page->rotate) {
	case 90:
		it->base = (mat_t) { 0, 1, 1, 0, -b[1], -b[0] };
		break;
	case 180:
		it->base = (mat_t) { -1, 0, 0, 1, b[2], -b[1] };
		break;
	case 270:
		it->base = (mat_t) { 0, -1, -1, 0, b[3], b[2] };
		break;
	default:
		it->base = (mat_t) { 1, 0, 0, -1, -b[0], b[3] };
	}
	it->width = b[2] - b[0];
	it->height = b[3] - b[1];
	if (page->rotate % 180 != 0) {
		it->width = b[3] - b[1];
		it->height = b[2] - b[0];
	}
	it->gs = (gstate_t) {
		.ctm = it->base,
		.fill = { .space = space_device(1), .color = 0xff000000 },
		.stroke = { .space = space_device(1), .color = 0xff000000 },
		.fill_alpha = 1,
		.stroke_alpha = 1,
		.op = vgfx_op_over,
		.width = 1,
		.cap = vgfx_cap_butt,
		.join = vgfx_join_miter,
		.miter = 10,
		.clip = { 0, 0, it->width, it->height },
		.stretch = 1
	};
	data = page_data(it->doc, page, &size);
	if (data != NULL) {
		gstate_t start = it->gs;

		run_content(it, data, size, page->resources);
		free(data);
		mask_unref(it->gs.mask);
		it->gs = start;
	}
	if (it->ctx != NULL)
		draw_annotations(it, page);
	mask_unref(it->gs.mask);
	free(it->stack);
	pool_clear(&it->temp);
	pool_clear(&it->pool);
}

/** Draw a page.
 *
 * The background is not drawn. The origin is the top left corner of the page
 * and units are points.
 *
 * @param draw Parameters, features that are missing are stored to it
 * @return EOK on success, EINTR if it was cancelled or another error code
 */
errno_t pdf_draw_page(pdf_doc_t *doc, size_t index, vgfx_context_t *ctx,
    pdf_draw_t *draw)
{
	interp_t it = { .doc = doc, .draw = draw, .ctx = ctx };

	draw->missing = 0;
	if (index >= doc->npages)
		return ENOENT;
	if (draw->scale <= 0.001 || draw->scale > 100)
		return EINVAL;
	if (vgfx_save(ctx) != EOK)
		return ENOMEM;
	run_page(&it, &doc->pages[index]);
	(void) vgfx_restore(ctx);
	return it.stop ? EINTR : EOK;
}

/** Get text of a page.
 *
 * @param text Place to store the text, pdf_text_fini() frees it
 */
errno_t pdf_page_text(pdf_doc_t *doc, size_t index, pdf_text_t *text)
{
	sink_t sink = { .text = text };
	interp_t it = { .doc = doc, .sink = &sink };

	text->chars = NULL;
	text->count = 0;
	if (index >= doc->npages)
		return ENOENT;
	run_page(&it, &doc->pages[index]);
	if (sink.failed) {
		pdf_text_fini(text);
		return ENOMEM;
	}
	return EOK;
}

/** @}
 */
