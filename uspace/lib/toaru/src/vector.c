/**
 * @file lib/vector.c
 * @brief Parts of the desktop drawn by libvgfx (HelenOS only).
 *
 * Copyright (c) 2026 Manuele Conti
 * This file is released under the same terms as the rest of the library,
 * see LICENSE.toaru.
 */
#include <errno.h>
#include <string.h>
#include <toaru/frame.h>
#include <toaru/vector.h>
#include <vgfx/bitmap.h>
#include <vgfx/context.h>
#include <vgfx/path.h>
#include <vgfx/stroke.h>

#define FX(v) ((vgfx_fix_t)((v) * 65536.0f))

struct vec {
	vgfx_context_t * ctx;
	vgfx_path_t * path;
};

/** Start drawing. Nothing is drawn if there is not enough memory. */
static int vec_begin(struct vec * v, gfx_context_t * ctx) {
	vgfx_surface_t surface = {
		(uint32_t *)ctx->backbuffer, ctx->width, ctx->height, ctx->stride / 4
	};
	if (vgfx_bitmap_context_create(&surface, NULL, &v->ctx) != EOK) return 0;
	if (vgfx_path_create(&v->path) != EOK) {
		vgfx_context_destroy(v->ctx);
		return 0;
	}
	return 1;
}

static void vec_end(struct vec * v) {
	vgfx_path_destroy(v->path);
	vgfx_context_destroy(v->ctx);
}

/** Fill current path with vertical gradient and start a new path. */
static void vec_fill(struct vec * v, float y0, float y1, uint32_t top, uint32_t bottom) {
	if (top == bottom || y1 <= y0) {
		vgfx_set_fill_color(v->ctx, top);
	} else {
		vgfx_paint_t paint;
		vgfx_paint_linear_init(&paint, 0, FX(y0), 0, FX(y1));
		(void) vgfx_paint_add_stop(&paint, 0, top);
		(void) vgfx_paint_add_stop(&paint, FX(1), bottom);
		(void) vgfx_set_fill_paint(v->ctx, &paint);
	}
	(void) vgfx_fill(v->ctx, v->path, vgfx_fill_even_odd);
	vgfx_path_clear(v->path);
}

static void vec_stroke(struct vec * v, float width, uint32_t color) {
	vgfx_stroke_style_t style;
	vgfx_stroke_style_init(&style);
	style.width = FX(width);
	style.cap = vgfx_cap_round;
	style.join = vgfx_join_round;
	(void) vgfx_set_stroke_style(v->ctx, &style);
	vgfx_set_stroke_color(v->ctx, color);
	(void) vgfx_stroke(v->ctx, v->path);
	vgfx_path_clear(v->path);
}

static void vec_round(struct vec * v, float x, float y, float w, float h, float r) {
	(void) vgfx_path_round_rect(v->path, FX(x), FX(y), FX(w), FX(h), FX(r));
}

static void vec_line(struct vec * v, float x0, float y0, float x1, float y1) {
	(void) vgfx_path_move_to(v->path, FX(x0), FX(y0));
	(void) vgfx_path_line_to(v->path, FX(x1), FX(y1));
}

void toaru_vec_box(gfx_context_t * ctx, float x, float y, float w, float h, float r, uint32_t top, uint32_t bottom) {
	struct vec v;
	if (w <= 0 || h <= 0 || !vec_begin(&v, ctx)) return;
	vec_round(&v, x, y, w, h, r);
	vec_fill(&v, y, y + h, top, bottom);
	vec_end(&v);
}

void toaru_vec_outline(gfx_context_t * ctx, float x, float y, float w, float h, float r, float width, uint32_t color) {
	struct vec v;
	if (w <= 0 || h <= 0 || !vec_begin(&v, ctx)) return;
	vec_round(&v, x, y, w, h, r);
	vec_stroke(&v, width, color);
	vec_end(&v);
}

/** Shape with round corners at the top and square ones at the bottom. */
static void vec_window(struct vec * v, float x, float y, float w, float h, float r) {
	const float k = r * 0.4477f;
	(void) vgfx_path_move_to(v->path, FX(x), FX(y + h));
	(void) vgfx_path_line_to(v->path, FX(x), FX(y + r));
	(void) vgfx_path_curve_to(v->path, FX(x), FX(y + k), FX(x + k), FX(y), FX(x + r), FX(y));
	(void) vgfx_path_line_to(v->path, FX(x + w - r), FX(y));
	(void) vgfx_path_curve_to(v->path, FX(x + w - k), FX(y), FX(x + w), FX(y + k), FX(x + w), FX(y + r));
	(void) vgfx_path_line_to(v->path, FX(x + w), FX(y + h));
	(void) vgfx_path_close(v->path);
}

void toaru_vec_frame(gfx_context_t * ctx, int top, int side, int active, int maximized) {
	const float w = ctx->width, h = ctx->height;
	const uint32_t light = active ? 0xff66788f : 0xff484c53;
	const uint32_t dark = active ? 0xff2f3947 : 0xff303338;
	/* Distance of the edge of the window from the edge of the bitmap */
	const float e = maximized ? 0 : side - 1;
	const float r = maximized ? 0 : 10;
	struct vec v;

	for (int y = 0; y < ctx->height; ++y) {
		uint32_t * row = (uint32_t *)(ctx->backbuffer + (size_t)y * ctx->stride);
		if (y < top || y >= ctx->height - side) {
			memset(row, 0, ctx->width * 4);
		} else {
			memset(row, 0, side * 4);
			memset(row + ctx->width - side, 0, side * 4);
		}
	}

	if (!vec_begin(&v, ctx)) return;

	/* Shadow gets lighter with distance */
	for (int i = 0; !maximized && i < side - 1; ++i) {
		const float d = e - i - 0.5f;
		vec_window(&v, d, d < 0 ? 0 : d, w - 2 * d, h - 2 * d, r + i);
		vec_stroke(&v, 1, (uint32_t)((active ? 110 : 60) >> i) << 24);
	}

	/* Everything but the inside, which belongs to the application */
	const float in = side;
	vec_window(&v, e, e, w - 2 * e, h - 2 * e, r);
	(void) vgfx_path_rect(v.path, FX(in), FX((float)top), FX(w - 2 * in), FX(h - top - in));
	vec_fill(&v, e, top, light, dark);

	/* Light reflected by the upper edge */
	(void) vgfx_path_move_to(v.path, FX(e + 0.7f), FX(e + r));
	(void) vgfx_path_curve_to(v.path, FX(e + 0.7f), FX(e + r * 0.45f), FX(e + r * 0.45f), FX(e + 0.7f), FX(e + r), FX(e + 0.7f));
	(void) vgfx_path_line_to(v.path, FX(w - e - r), FX(e + 0.7f));
	(void) vgfx_path_curve_to(v.path, FX(w - e - r * 0.45f), FX(e + 0.7f), FX(w - e - 0.7f), FX(e + r * 0.45f), FX(w - e - 0.7f), FX(e + r));
	vec_stroke(&v, 1, active ? 0x70ffffff : 0x28ffffff);
	vec_end(&v);
}

void toaru_vec_button(gfx_context_t * ctx, int kind, float x, float y, int active, int pressed, int maximized) {
	const uint32_t glyph = active ? 0xffffffff : 0xff9a9ea6;
	uint32_t top = active ? 0x48ffffff : 0x18ffffff;
	uint32_t bottom = active ? 0x20ffffff : 0x18ffffff;
	struct vec v;

	if (!vec_begin(&v, ctx)) return;
	if (kind == toaru_btn_close && active) {
		top = 0xfff4736b;
		bottom = 0xffc93a34;
	}
	if (pressed == 1) {
		top = bottom = 0xa0000000;
	} else if (pressed == 2) {
		/* Mouse is over the button */
		top = (kind == toaru_btn_close) ? 0xffff8f88 : 0x90ffffff;
		bottom = (kind == toaru_btn_close) ? 0xffe5554e : 0x60ffffff;
	}

	(void) vgfx_path_ellipse(v.path, FX(x), FX(y), FX(7.5f), FX(7.5f));
	vec_fill(&v, y - 7.5f, y + 7.5f, top, bottom);

	if (kind == toaru_btn_close) {
		vec_line(&v, x - 2.6f, y - 2.6f, x + 2.6f, y + 2.6f);
		vec_line(&v, x + 2.6f, y - 2.6f, x - 2.6f, y + 2.6f);
	} else if (kind == toaru_btn_minimize) {
		vec_line(&v, x - 3, y, x + 3, y);
	} else if (maximized) {
		vec_round(&v, x - 3.2f, y - 1.6f, 4.8f, 4.8f, 1);
		vec_line(&v, x - 0.8f, y - 3.4f, x + 3.4f, y - 3.4f);
		(void) vgfx_path_line_to(v.path, FX(x + 3.4f), FX(y + 0.8f));
	} else {
		vec_round(&v, x - 3, y - 3, 6, 6, 1.4f);
	}
	vec_stroke(&v, 1.5f, glyph);
	vec_end(&v);
}

void toaru_vec_bubble(gfx_context_t * ctx, float t) {
	const float w = ctx->width - 1, h = ctx->height - 0.5f, r = 9, y = 6.5f, k = r * 0.4477f, x = 0.5f + 0.5f;
	struct vec v;

	if (!vec_begin(&v, ctx)) return;
	/* The same path is filled and then stroked */
	for (int pass = 0; pass < 2; ++pass) {
		vgfx_path_t * p = v.path;
		if (t < x + r + 8) t = x + r + 8;
		if (t > w - r - 8) t = w - r - 8;
		(void) vgfx_path_move_to(p, FX(x + r), FX(y));
		(void) vgfx_path_line_to(p, FX(t - 8), FX(y));
		(void) vgfx_path_curve_to(p, FX(t - 4), FX(y), FX(t - 2), FX(0.7f), FX(t), FX(0.7f));
		(void) vgfx_path_curve_to(p, FX(t + 2), FX(0.7f), FX(t + 4), FX(y), FX(t + 8), FX(y));
		(void) vgfx_path_line_to(p, FX(w - r), FX(y));
		(void) vgfx_path_curve_to(p, FX(w - k), FX(y), FX(w), FX(y + k), FX(w), FX(y + r));
		(void) vgfx_path_line_to(p, FX(w), FX(h - r));
		(void) vgfx_path_curve_to(p, FX(w), FX(h - k), FX(w - k), FX(h), FX(w - r), FX(h));
		(void) vgfx_path_line_to(p, FX(x + r), FX(h));
		(void) vgfx_path_curve_to(p, FX(x + k), FX(h), FX(x), FX(h - k), FX(x), FX(h - r));
		(void) vgfx_path_line_to(p, FX(x), FX(y + r));
		(void) vgfx_path_curve_to(p, FX(x), FX(y + k), FX(x + k), FX(y), FX(x + r), FX(y));
		(void) vgfx_path_close(p);
		if (pass == 0) vec_fill(&v, 0, h, 0xfffbfbfa, 0xffe4e6ea);
		else vec_stroke(&v, 1, 0xff747b85);
	}
	vec_end(&v);
}
