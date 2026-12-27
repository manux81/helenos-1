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
 * @file Recorded drawing
 */

#include <errno.h>
#include <mem.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <str.h>
#include <vgfx/context.h>
#include <vgfx/fix.h>
#include <vgfx/font.h>
#include <vgfx/matrix.h>
#include <vgfx/path.h>
#include <vgfx/record.h>
#include <vgfx/stroke.h>
#include "../private/context.h"

enum {
	/** Limits which a file must not exceed */
	items_max = 1 << 20,
	pixels_max = 1 << 26,
	name_max = 1024,
	chunk_max = 4096
};

typedef enum {
	op_fill,
	op_stroke,
	op_image,
	op_glyphs
} op_kind_t;

/** Recorded operation */
typedef struct {
	op_kind_t kind;
	/** Index of the state */
	size_t state;
	/** Area that can be affected, before replay */
	vgfx_rect_t bounds;
	vgfx_fill_rule_t rule;
	vgfx_path_t *path;
	/** Index of the image */
	size_t image;
	vgfx_rect_t rect;
	vgfx_run_t run;
} op_t;

struct vgfx_record {
	vgfx_context_t *ctx;
	op_t *ops;
	size_t nops;
	size_t aops;
	/** States which are different from the previous one */
	vgfx_state_t *states;
	size_t nstates;
	size_t astates;
	/** Copies of images without gaps between rows */
	vgfx_image_t *images;
	size_t nimages;
	size_t aimages;
};

static errno_t reserve(void *array, size_t *alloc, size_t count, size_t item)
{
	void **ptr = array;
	size_t n = *alloc != 0 ? *alloc : 8;
	void *p;

	if (count < *alloc)
		return EOK;
	if (count >= items_max)
		return ELIMIT;
	while (n <= count)
		n *= 2;
	p = realloc(*ptr, n * item);
	if (p == NULL)
		return ENOMEM;
	*ptr = p;
	*alloc = n;
	return EOK;
}

/*
 * Bounds
 */

/** Transform rectangle, the result contains all of its corners. */
static void transform_rect(const vgfx_matrix_t *m, const vgfx_rect_t *r,
    vgfx_rect_t *res)
{
	vgfx_rect_t b = { { INT32_MAX, INT32_MAX }, { INT32_MIN, INT32_MIN } };

	for (int i = 0; i < 4; i++) {
		vgfx_point_t p = {
			(i & 1) != 0 ? r->p1.x : r->p0.x,
			(i & 2) != 0 ? r->p1.y : r->p0.y
		};

		vgfx_matrix_transform(m, &p, &p);
		b.p0.x = p.x < b.p0.x ? p.x : b.p0.x;
		b.p0.y = p.y < b.p0.y ? p.y : b.p0.y;
		b.p1.x = p.x > b.p1.x ? p.x : b.p1.x;
		b.p1.y = p.y > b.p1.y ? p.y : b.p1.y;
	}
	*res = b;
}

static void op_bounds(vgfx_record_t *rec, op_t *op)
{
	const vgfx_state_t *state = &rec->states[op->state];
	vgfx_rect_t r = op->rect;
	int64_t extra = 0;

	if (op->kind == op_glyphs) {
		const int *bbox = vgfx_font_get_info(op->run.font)->bbox;
		int64_t size = op->run.size;

		/* No glyph is outside of the box of its font */
		r.p0.x = vgfx_fix_sat(op->run.pos.x + size * bbox[0] / 1000);
		r.p1.x = vgfx_fix_sat((int64_t) op->run.pos.x +
		    vgfx_glyphs_width(op->run.glyphs, op->run.count,
		    op->run.size) + size * bbox[2] / 1000);
		r.p0.y = vgfx_fix_sat(op->run.pos.y - size * bbox[3] / 1000);
		r.p1.y = vgfx_fix_sat(op->run.pos.y - size * bbox[1] / 1000);
	} else if (op->kind != op_image) {
		vgfx_path_get_bounds(op->path, &r);
	}

	if (op->kind == op_stroke) {
		extra = state->style.width;
		if (state->style.join == vgfx_join_miter)
			extra = extra * state->style.miter_limit / vgfx_fix_one;
		if (extra < state->style.width)
			extra = state->style.width;
	}
	r.p0.x = vgfx_fix_sat(r.p0.x - extra);
	r.p0.y = vgfx_fix_sat(r.p0.y - extra);
	r.p1.x = vgfx_fix_sat(r.p1.x + extra);
	r.p1.y = vgfx_fix_sat(r.p1.y + extra);
	transform_rect(&state->ctm, &r, &op->bounds);
}

/*
 * Recording
 */

/** Add operation with the given state.
 *
 * @return New operation or @c NULL if out of memory
 */
static op_t *add_op(vgfx_record_t *rec, op_kind_t kind,
    const vgfx_state_t *state)
{
	op_t *op;

	if (reserve(&rec->ops, &rec->aops, rec->nops, sizeof(op_t)) != EOK ||
	    reserve(&rec->states, &rec->astates, rec->nstates,
	    sizeof(vgfx_state_t)) != EOK)
		return NULL;

	/* Different padding only makes a needless copy */
	if (rec->nstates == 0 || memcmp(&rec->states[rec->nstates - 1], state,
	    sizeof(vgfx_state_t)) != 0) {
		memcpy(&rec->states[rec->nstates], state, sizeof(vgfx_state_t));
		if (state->clip != NULL)
			++state->clip->refcnt;
		++rec->nstates;
	}

	op = &rec->ops[rec->nops];
	memset(op, 0, sizeof(op_t));
	op->kind = kind;
	op->state = rec->nstates - 1;
	return op;
}

static errno_t add_path(vgfx_record_t *rec, op_kind_t kind,
    const vgfx_state_t *state, const vgfx_path_t *path, vgfx_fill_rule_t rule)
{
	op_t *op = add_op(rec, kind, state);
	errno_t rc;

	if (op == NULL)
		return ENOMEM;

	op->rule = rule;
	rc = vgfx_path_create(&op->path);
	if (rc != EOK)
		return rc;
	rc = vgfx_path_append(op->path, path, NULL);
	if (rc != EOK) {
		vgfx_path_destroy(op->path);
		return rc;
	}

	op_bounds(rec, op);
	++rec->nops;
	return EOK;
}

static errno_t record_fill(void *arg, const vgfx_state_t *state,
    const vgfx_path_t *path, vgfx_fill_rule_t rule)
{
	return vgfx_path_is_empty(path) ? EOK :
	    add_path(arg, op_fill, state, path, rule);
}

static errno_t record_stroke(void *arg, const vgfx_state_t *state,
    const vgfx_path_t *path)
{
	return vgfx_path_is_empty(path) ? EOK :
	    add_path(arg, op_stroke, state, path, vgfx_fill_nonzero);
}

/** Keep a copy of an image or find the one that already exists. */
static errno_t add_image(vgfx_record_t *rec, const vgfx_image_t *image,
    size_t *rindex)
{
	size_t row = (size_t) image->width * sizeof(uint32_t);
	uint32_t *pixels;
	errno_t rc;

	for (size_t i = 0; i < rec->nimages; i++) {
		const vgfx_image_t *old = &rec->images[i];
		int y = 0;

		if (old->width != image->width || old->height != image->height)
			continue;
		while (y < image->height && memcmp(old->pixels + (size_t) y *
		    old->stride, image->pixels + (size_t) y * image->stride,
		    row) == 0)
			++y;
		if (y == image->height) {
			*rindex = i;
			return EOK;
		}
	}

	if ((int64_t) image->width * image->height > pixels_max)
		return ELIMIT;
	rc = reserve(&rec->images, &rec->aimages, rec->nimages,
	    sizeof(vgfx_image_t));
	if (rc != EOK)
		return rc;
	pixels = malloc(row * image->height);
	if (pixels == NULL)
		return ENOMEM;
	for (int y = 0; y < image->height; y++) {
		memcpy(pixels + (size_t) y * image->width, image->pixels +
		    (size_t) y * image->stride, row);
	}
	rec->images[rec->nimages] = (vgfx_image_t) {
		.pixels = pixels,
		.width = image->width,
		.height = image->height,
		.stride = image->width
	};
	*rindex = rec->nimages++;
	return EOK;
}

static errno_t record_image(void *arg, const vgfx_state_t *state,
    const vgfx_image_t *image, const vgfx_rect_t *rect)
{
	vgfx_record_t *rec = arg;
	op_t *op = add_op(rec, op_image, state);
	errno_t rc;

	if (op == NULL)
		return ENOMEM;
	op->rect = *rect;
	rc = add_image(rec, image, &op->image);
	if (rc != EOK)
		return rc;
	op_bounds(rec, op);
	++rec->nops;
	return EOK;
}

static errno_t record_glyphs(void *arg, const vgfx_state_t *state,
    const vgfx_run_t *run)
{
	vgfx_record_t *rec = arg;
	op_t *op = add_op(rec, op_glyphs, state);
	vgfx_glyph_t *glyphs;

	if (op == NULL)
		return ENOMEM;
	if (run->count >= items_max)
		return ELIMIT;
	glyphs = malloc(run->count * sizeof(vgfx_glyph_t));
	if (glyphs == NULL)
		return ENOMEM;
	memcpy(glyphs, run->glyphs, run->count * sizeof(vgfx_glyph_t));

	op->run = *run;
	op->run.glyphs = glyphs;
	vgfx_font_ref(run->font);
	op_bounds(rec, op);
	++rec->nops;
	return EOK;
}

static const vgfx_backend_ops_t record_ops = {
	.fill = record_fill,
	.stroke = record_stroke,
	.image = record_image,
	.glyphs = record_glyphs
};

/** Create empty record.
 *
 * @param rrec Place to store pointer to new record
 * @return EOK on success, ENOMEM if out of memory
 */
errno_t vgfx_record_create(vgfx_record_t **rrec)
{
	vgfx_record_t *rec = calloc(1, sizeof(vgfx_record_t));
	errno_t rc;

	if (rec == NULL)
		return ENOMEM;
	rc = vgfx_context_create(&record_ops, rec, NULL, &rec->ctx);
	if (rc != EOK) {
		free(rec);
		return rc;
	}
	*rrec = rec;
	return EOK;
}

/** Destroy record.
 *
 * @param rec Record or @c NULL
 */
void vgfx_record_destroy(vgfx_record_t *rec)
{
	if (rec == NULL)
		return;

	vgfx_context_destroy(rec->ctx);
	for (size_t i = 0; i < rec->nops; i++) {
		vgfx_path_destroy(rec->ops[i].path);
		vgfx_font_unref(rec->ops[i].run.font);
		free((void *) rec->ops[i].run.glyphs);
	}
	for (size_t i = 0; i < rec->nstates; i++)
		vgfx_clip_release(rec->states[i].clip);
	for (size_t i = 0; i < rec->nimages; i++)
		free((void *) rec->images[i].pixels);
	free(rec->ops);
	free(rec->states);
	free(rec->images);
	free(rec);
}

/** Get graphics context whose operations are recorded. */
vgfx_context_t *vgfx_record_context(vgfx_record_t *rec)
{
	return rec->ctx;
}

/** Get number of recorded operations. */
size_t vgfx_record_count(const vgfx_record_t *rec)
{
	return rec->nops;
}

/*
 * Replay
 */

static errno_t apply_clip(vgfx_context_t *ctx, const vgfx_clip_t *clip)
{
	errno_t rc = EOK;

	/* Their order does not matter */
	for (; clip != NULL && rc == EOK; clip = clip->parent)
		rc = vgfx_clip(ctx, clip->path, clip->rule);
	return rc;
}

static errno_t replay_op(const vgfx_record_t *rec, const op_t *op,
    vgfx_context_t *ctx)
{
	const vgfx_state_t *state = &rec->states[op->state];
	const vgfx_rect_t *r = &op->rect;
	errno_t rc;

	rc = vgfx_save(ctx);
	if (rc != EOK)
		return rc;

	vgfx_transform(ctx, &state->ctm);
	rc = vgfx_set_fill_paint(ctx, &state->fill);
	if (rc == EOK)
		rc = vgfx_set_stroke_paint(ctx, &state->stroke);
	if (rc == EOK)
		rc = vgfx_set_stroke_style(ctx, &state->style);
	if (rc == EOK)
		rc = vgfx_set_alpha(ctx, state->alpha);
	if (rc == EOK)
		rc = vgfx_set_op(ctx, state->op);
	if (rc != EOK)
		goto exit;

	switch (op->kind) {
	case op_fill:
		rc = vgfx_fill(ctx, op->path, op->rule);
		break;
	case op_stroke:
		rc = vgfx_stroke(ctx, op->path);
		break;
	case op_image:
		rc = vgfx_draw_image(ctx, &rec->images[op->image], r->p0.x,
		    r->p0.y, vgfx_fix_sat((int64_t) r->p1.x - r->p0.x),
		    vgfx_fix_sat((int64_t) r->p1.y - r->p0.y));
		break;
	case op_glyphs:
		rc = vgfx_draw_glyphs(ctx, &op->run);
		break;
	}
exit:
	(void) vgfx_restore(ctx);
	return rc;
}

/** Repeat recorded operations.
 *
 * @param rec Record
 * @param ctx Graphics context to which they are drawn. Its transformation and
 *            clipping apply to everything, its state does not change.
 * @param visible Part of the record that is needed or @c NULL for all of it.
 *                Operations that do not touch it are skipped.
 */
errno_t vgfx_record_replay(const vgfx_record_t *rec, vgfx_context_t *ctx,
    const vgfx_rect_t *visible)
{
	const vgfx_clip_t *clip = NULL;
	errno_t rc = vgfx_save(ctx);

	for (size_t i = 0; i < rec->nops && rc == EOK; i++) {
		const op_t *op = &rec->ops[i];

		if (visible != NULL && (op->bounds.p1.x < visible->p0.x ||
		    op->bounds.p1.y < visible->p0.y ||
		    op->bounds.p0.x > visible->p1.x ||
		    op->bounds.p0.y > visible->p1.y))
			continue;

		/* Backends keep a prepared clipping path until it changes */
		if (rec->states[op->state].clip != clip) {
			clip = rec->states[op->state].clip;
			(void) vgfx_restore(ctx);
			rc = vgfx_save(ctx);
			if (rc != EOK)
				return rc;
			rc = apply_clip(ctx, clip);
			if (rc != EOK)
				break;
		}
		rc = replay_op(rec, op, ctx);
	}

	(void) vgfx_restore(ctx);
	return rc;
}

/*
 * File
 */

/** File being written or read, all numbers are little endian */
typedef struct {
	FILE *f;
	errno_t rc;
} stream_t;

static void put(stream_t *s, const void *data, size_t size)
{
	if (s->rc == EOK && size > 0 && fwrite(data, 1, size, s->f) != size)
		s->rc = EIO;
}

static void put_num(stream_t *s, uint32_t v, unsigned size)
{
	uint8_t b[4] = { v, v >> 8, v >> 16, v >> 24 };

	put(s, b, size);
}

static void put32(stream_t *s, uint32_t v)
{
	put_num(s, v, 4);
}

static void get(stream_t *s, void *data, size_t size)
{
	if (s->rc == EOK && size > 0 && fread(data, 1, size, s->f) != size)
		s->rc = EIO;
	if (s->rc != EOK)
		memset(data, 0, size);
}

static uint32_t get_num(stream_t *s, unsigned size)
{
	uint8_t b[4] = { 0, 0, 0, 0 };

	get(s, b, size);
	return b[0] | (b[1] << 8) | (b[2] << 16) | ((uint32_t) b[3] << 24);
}

static uint32_t get32(stream_t *s)
{
	return get_num(s, 4);
}

/** Read number which has to be less than a limit. */
static uint32_t get_below(stream_t *s, uint32_t limit)
{
	uint32_t v = get32(s);

	if (v < limit)
		return v;
	if (s->rc == EOK)
		s->rc = EINVAL;
	return 0;
}

static void put_path(stream_t *s, const vgfx_path_t *path)
{
	vgfx_path_iter_t it;
	vgfx_verb_t verb;
	const vgfx_point_t *points;

	vgfx_path_first(path, &it);
	while (vgfx_path_next(&it, &verb, &points)) {
		int n = verb == vgfx_curve_to ? 3 : verb == vgfx_close ? 0 : 1;

		put_num(s, verb, 1);
		for (int i = 0; i < n; i++) {
			put32(s, points[i].x);
			put32(s, points[i].y);
		}
	}
	put_num(s, 0xff, 1);
}

static vgfx_path_t *get_path(stream_t *s)
{
	vgfx_path_t *path = NULL;

	if (s->rc == EOK)
		s->rc = vgfx_path_create(&path);

	while (s->rc == EOK) {
		uint32_t verb = get_num(s, 1);
		vgfx_fix_t v[6];
		int n = verb == vgfx_curve_to ? 6 : verb < vgfx_curve_to ?
		    2 : 0;

		for (int i = 0; i < n; i++)
			v[i] = get32(s);
		if (s->rc != EOK || verb == 0xff)
			break;

		switch (verb) {
		case vgfx_move_to:
			s->rc = vgfx_path_move_to(path, v[0], v[1]);
			break;
		case vgfx_line_to:
			s->rc = vgfx_path_line_to(path, v[0], v[1]);
			break;
		case vgfx_curve_to:
			s->rc = vgfx_path_curve_to(path, v[0], v[1], v[2],
			    v[3], v[4], v[5]);
			break;
		case vgfx_close:
			s->rc = vgfx_path_close(path);
			break;
		default:
			s->rc = EINVAL;
		}
	}

	return path;
}

static void put_paint(stream_t *s, const vgfx_paint_t *p)
{
	put32(s, p->kind);
	put32(s, p->color);
	if (p->kind == vgfx_paint_solid)
		return;
	put32(s, p->p0.x);
	put32(s, p->p0.y);
	put32(s, p->p1.x);
	put32(s, p->p1.y);
	put32(s, p->radius);
	put32(s, p->nstops);
	for (size_t i = 0; i < p->nstops; i++) {
		put32(s, p->stops[i].offset);
		put32(s, p->stops[i].color);
	}
}

static void get_paint(stream_t *s, vgfx_paint_t *p)
{
	memset(p, 0, sizeof(*p));
	p->kind = get_below(s, vgfx_paint_radial + 1);
	p->color = get32(s);
	if (p->kind == vgfx_paint_solid)
		return;
	p->p0.x = get32(s);
	p->p0.y = get32(s);
	p->p1.x = get32(s);
	p->p1.y = get32(s);
	p->radius = get32(s);
	p->nstops = get_below(s, vgfx_stops_max + 1);
	for (size_t i = 0; i < p->nstops; i++) {
		p->stops[i].offset = get32(s);
		p->stops[i].color = get32(s);
	}
}

static void put_clip(stream_t *s, const vgfx_clip_t *clip)
{
	for (; clip != NULL; clip = clip->parent) {
		put_num(s, 1, 1);
		put32(s, clip->rule);
		put_path(s, clip->path);
	}
	put_num(s, 0, 1);
}

static vgfx_clip_t *get_clip(stream_t *s)
{
	vgfx_clip_t *first = NULL;
	vgfx_clip_t **next = &first;

	for (int i = 0; get_num(s, 1) != 0; i++) {
		vgfx_clip_t *clip = calloc(1, sizeof(vgfx_clip_t));

		if (clip == NULL || i == 256) {
			free(clip);
			s->rc = ENOMEM;
			break;
		}
		clip->refcnt = 1;
		clip->rule = get_below(s, vgfx_fill_even_odd + 1);
		*next = clip;
		next = &clip->parent;
		clip->path = get_path(s);
	}

	return first;
}

static void put_state(stream_t *s, const vgfx_state_t *st, bool same_clip)
{
	const vgfx_fix_t m[] = {
		st->ctm.a, st->ctm.b, st->ctm.c, st->ctm.d, st->ctm.e, st->ctm.f
	};

	for (int i = 0; i < 6; i++)
		put32(s, m[i]);
	put_paint(s, &st->fill);
	put_paint(s, &st->stroke);
	put32(s, st->style.width);
	put32(s, st->style.cap);
	put32(s, st->style.join);
	put32(s, st->style.miter_limit);
	put32(s, st->style.ndash);
	for (size_t i = 0; i < st->style.ndash; i++)
		put32(s, st->style.dash[i]);
	put32(s, st->style.dash_phase);
	put32(s, st->alpha);
	put32(s, st->op);
	put_num(s, same_clip, 1);
	if (!same_clip)
		put_clip(s, st->clip);
}

static void get_state(stream_t *s, vgfx_state_t *st, vgfx_clip_t *last)
{
	vgfx_fix_t m[6];

	memset(st, 0, sizeof(*st));
	for (int i = 0; i < 6; i++)
		m[i] = get32(s);
	st->ctm = (vgfx_matrix_t) { m[0], m[1], m[2], m[3], m[4], m[5] };
	get_paint(s, &st->fill);
	get_paint(s, &st->stroke);
	st->style.width = get32(s);
	st->style.cap = get_below(s, vgfx_cap_square + 1);
	st->style.join = get_below(s, vgfx_join_bevel + 1);
	st->style.miter_limit = get32(s);
	st->style.ndash = get_below(s, vgfx_dash_max + 1);
	for (size_t i = 0; i < st->style.ndash; i++)
		st->style.dash[i] = get32(s);
	st->style.dash_phase = get32(s);
	st->alpha = get32(s);
	st->op = get_below(s, vgfx_op_exclusion + 1);
	if (get_num(s, 1) != 0) {
		st->clip = last;
		if (last != NULL)
			++last->refcnt;
	} else {
		st->clip = get_clip(s);
	}
}

/** Write pixels, only with colors if the image is opaque. */
static void put_image(stream_t *s, const vgfx_image_t *image)
{
	size_t count = (size_t) image->width * image->height;
	uint8_t buf[chunk_max];
	bool opaque = true;
	size_t used = 0;

	for (size_t i = 0; i < count && opaque; i++)
		opaque = (image->pixels[i] >> 24) == 255;

	put32(s, image->width);
	put32(s, image->height);
	put_num(s, opaque, 1);
	for (size_t i = 0; i < count; i++) {
		uint32_t p = image->pixels[i];

		buf[used++] = p;
		buf[used++] = p >> 8;
		buf[used++] = p >> 16;
		if (!opaque)
			buf[used++] = p >> 24;
		if (used > sizeof(buf) - 4) {
			put(s, buf, used);
			used = 0;
		}
	}
	put(s, buf, used);
}

static void get_image(stream_t *s, vgfx_image_t *image)
{
	size_t count, unit;
	uint32_t *pixels;

	image->width = get_below(s, INT16_MAX);
	image->height = get_below(s, INT16_MAX);
	image->stride = image->width;
	unit = get_num(s, 1) != 0 ? 3 : 4;
	count = (size_t) image->width * image->height;
	if (s->rc == EOK && (count == 0 || count > pixels_max))
		s->rc = EINVAL;
	if (s->rc != EOK)
		return;

	pixels = malloc(count * sizeof(uint32_t));
	if (pixels == NULL) {
		s->rc = ENOMEM;
		return;
	}
	image->pixels = pixels;

	for (size_t i = 0; i < count && s->rc == EOK; ) {
		uint8_t buf[chunk_max / 4 * 4];
		size_t n = count - i;

		if (n > sizeof(buf) / 4)
			n = sizeof(buf) / 4;
		get(s, buf, n * unit);
		for (size_t j = 0; j < n; j++) {
			const uint8_t *b = buf + j * unit;

			pixels[i++] = b[0] | (b[1] << 8) | (b[2] << 16) |
			    ((uint32_t) (unit == 4 ? b[3] : 255) << 24);
		}
	}
}

/** Write record to a file.
 *
 * Fonts are not included, only their identifiers.
 */
errno_t vgfx_record_save(const vgfx_record_t *rec, FILE *file)
{
	stream_t s = { file, EOK };
	const vgfx_font_t *last = NULL;

	put32(&s, rec->nstates);
	put32(&s, rec->nimages);
	put32(&s, rec->nops);
	for (size_t i = 0; i < rec->nstates; i++) {
		put_state(&s, &rec->states[i], i > 0 && rec->states[i].clip ==
		    rec->states[i - 1].clip);
	}
	for (size_t i = 0; i < rec->nimages; i++)
		put_image(&s, &rec->images[i]);

	for (size_t i = 0; i < rec->nops && s.rc == EOK; i++) {
		const op_t *op = &rec->ops[i];
		const char *id;

		put_num(&s, op->kind, 1);
		put32(&s, op->state);
		switch (op->kind) {
		case op_fill:
		case op_stroke:
			put_num(&s, op->rule, 1);
			put_path(&s, op->path);
			break;
		case op_image:
			put32(&s, op->image);
			put32(&s, op->rect.p0.x);
			put32(&s, op->rect.p0.y);
			put32(&s, op->rect.p1.x);
			put32(&s, op->rect.p1.y);
			break;
		case op_glyphs:
			/* Empty name is the font of the previous text */
			id = op->run.font != last ?
			    vgfx_font_get_info(op->run.font)->id : "";
			last = op->run.font;
			put32(&s, str_size(id));
			put(&s, id, str_size(id));
			put32(&s, op->run.pos.x);
			put32(&s, op->run.pos.y);
			put32(&s, op->run.size);
			put32(&s, op->run.count);
			for (size_t j = 0; j < op->run.count; j++) {
				put32(&s, op->run.glyphs[j].unicode);
				put_num(&s, op->run.glyphs[j].glyph, 2);
				put_num(&s, op->run.glyphs[j].width, 2);
			}
			break;
		}
	}

	return s.rc;
}

static void get_glyphs(stream_t *s, vgfx_font_find_t find, void *arg,
    vgfx_font_t **last, vgfx_run_t *run)
{
	char name[name_max];
	uint32_t size = get_below(s, name_max);
	vgfx_glyph_t *glyphs;

	get(s, name, size);
	name[size] = '\0';
	run->pos.x = get32(s);
	run->pos.y = get32(s);
	run->size = get32(s);
	run->count = get_below(s, items_max);

	if (s->rc == EOK && size > 0)
		s->rc = find(arg, name, &run->font);
	else if (s->rc == EOK && *last != NULL)
		run->font = vgfx_font_ref(*last);
	if (s->rc != EOK || run->font == NULL) {
		run->font = NULL;
		s->rc = s->rc != EOK ? s->rc : EINVAL;
		return;
	}
	*last = run->font;

	glyphs = calloc(run->count + 1, sizeof(vgfx_glyph_t));
	if (glyphs == NULL) {
		s->rc = ENOMEM;
		return;
	}
	run->glyphs = glyphs;
	for (size_t i = 0; i < run->count && s->rc == EOK; i++) {
		glyphs[i].unicode = get32(s);
		glyphs[i].glyph = get_num(s, 2);
		glyphs[i].width = get_num(s, 2);
	}
}

/** Read record from a file.
 *
 * The file does not have to be trusted.
 *
 * @param file File
 * @param find Function which finds fonts
 * @param arg Argument to @a find
 * @param rrec Place to store pointer to new record
 * @return EOK on success, EINVAL if the file is damaged, EIO if it is not
 *         complete or an error code
 */
errno_t vgfx_record_load(FILE *file, vgfx_font_find_t find, void *arg,
    vgfx_record_t **rrec)
{
	stream_t s = { file, EOK };
	vgfx_record_t *rec;
	vgfx_font_t *font = NULL;
	size_t nstates, nimages, nops;
	errno_t rc;

	rc = vgfx_record_create(&rec);
	if (rc != EOK)
		return rc;

	nstates = get_below(&s, items_max);
	nimages = get_below(&s, items_max);
	nops = get_below(&s, items_max);

	while (s.rc == EOK && rec->nstates < nstates) {
		s.rc = reserve(&rec->states, &rec->astates, rec->nstates,
		    sizeof(vgfx_state_t));
		if (s.rc != EOK)
			break;
		get_state(&s, &rec->states[rec->nstates], rec->nstates > 0 ?
		    rec->states[rec->nstates - 1].clip : NULL);
		++rec->nstates;
	}

	while (s.rc == EOK && rec->nimages < nimages) {
		s.rc = reserve(&rec->images, &rec->aimages, rec->nimages,
		    sizeof(vgfx_image_t));
		if (s.rc != EOK)
			break;
		memset(&rec->images[rec->nimages], 0, sizeof(vgfx_image_t));
		get_image(&s, &rec->images[rec->nimages]);
		++rec->nimages;
	}

	while (s.rc == EOK && rec->nops < nops) {
		op_t *op;

		s.rc = reserve(&rec->ops, &rec->aops, rec->nops, sizeof(op_t));
		if (s.rc != EOK)
			break;
		op = &rec->ops[rec->nops++];
		memset(op, 0, sizeof(op_t));
		op->kind = get_num(&s, 1);
		op->state = get_below(&s, nstates);
		switch (op->kind) {
		case op_fill:
		case op_stroke:
			op->rule = get_num(&s, 1) != 0 ? vgfx_fill_even_odd :
			    vgfx_fill_nonzero;
			op->path = get_path(&s);
			break;
		case op_image:
			op->image = get_below(&s, nimages);
			op->rect.p0.x = get32(&s);
			op->rect.p0.y = get32(&s);
			op->rect.p1.x = get32(&s);
			op->rect.p1.y = get32(&s);
			break;
		case op_glyphs:
			get_glyphs(&s, find, arg, &font, &op->run);
			break;
		default:
			s.rc = EINVAL;
		}
		if (s.rc == EOK)
			op_bounds(rec, op);
	}

	if (s.rc != EOK) {
		vgfx_record_destroy(rec);
		return s.rc;
	}
	*rrec = rec;
	return EOK;
}

/** @}
 */
