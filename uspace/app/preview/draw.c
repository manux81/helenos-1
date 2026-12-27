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

/** @addtogroup preview
 * @{
 */
/**
 * @file Drawing to memory
 */

#include <doc/doc.h>
#include <errno.h>
#include <macros.h>
#include <mem.h>
#include <str.h>
#include <stdlib.h>
#include <toaru/theme.h>
#include <vgfx/bitmap.h>
#include <vgfx/context.h>
#include <vgfx/fix.h>
#include <vgfx/font.h>
#include <vgfx/path.h>
#include <vgfx/stroke.h>
#include "icon.h"
#include "preview.h"

/** Set part that can be changed, it cannot be larger than the canvas. */
void canvas_clip(canvas_t *canvas, int x0, int y0, int x1, int y1)
{
	canvas->x0 = max(x0, 0);
	canvas->y0 = max(y0, 0);
	canvas->x1 = max(min(x1, canvas->width), canvas->x0);
	canvas->y1 = max(min(y1, canvas->height), canvas->y0);
}

/** Fill rectangle. Colors do not have alpha. */
void canvas_fill(canvas_t *canvas, int x0, int y0, int x1, int y1,
    uint32_t color)
{
	color |= 0xff000000;
	x0 = max(x0, canvas->x0);
	x1 = min(x1, canvas->x1);
	y1 = min(y1, canvas->y1);
	for (int y = max(y0, canvas->y0); y < y1; y++) {
		uint32_t *row = canvas->pixels + (size_t) y * canvas->pitch;

		for (int x = x0; x < x1; x++)
			row[x] = color;
	}
}

/** Mix rectangle with a color, its highest byte is alpha. */
void canvas_mix(canvas_t *canvas, int x0, int y0, int x1, int y1,
    uint32_t color)
{
	uint32_t a = color >> 24;
	uint32_t rb = (color & 0xff00ff) * a;
	uint32_t g = (color >> 8 & 255) * a;

	x0 = max(x0, canvas->x0);
	x1 = min(x1, canvas->x1);
	y1 = min(y1, canvas->y1);
	for (int y = max(y0, canvas->y0); y < y1; y++) {
		uint32_t *row = canvas->pixels + (size_t) y * canvas->pitch;

		for (int x = x0; x < x1; x++) {
			uint32_t p = row[x];
			uint32_t prb = (p & 0xff00ff) * (255 - a) + rb;
			uint32_t pg = (p >> 8 & 255) * (255 - a) + g;

			row[x] = 0xff000000 | (prb >> 8 & 0xff00ff) |
			    (pg & 0xff00);
		}
	}
}

/** Create context for drawing inside of the clipping rectangle. */
static errno_t begin(canvas_t *canvas, vgfx_context_t **ctx)
{
	const vgfx_surface_t surface = {
		canvas->pixels + (size_t) canvas->y0 * canvas->pitch +
		    canvas->x0,
		canvas->x1 - canvas->x0, canvas->y1 - canvas->y0,
		canvas->pitch
	};
	const vgfx_matrix_t m = {
		vgfx_fix_one, 0, 0, vgfx_fix_one, -VGFX_FIX(canvas->x0),
		-VGFX_FIX(canvas->y0)
	};

	if (surface.width <= 0 || surface.height <= 0)
		return ENOENT;
	return vgfx_bitmap_context_create(&surface, &m, ctx);
}

/** Draw rectangle with round corners.
 *
 * @param color Color inside
 * @param border Color of the border or the same color
 */
void canvas_round(canvas_t *canvas, int x, int y, int w, int h, int radius,
    uint32_t color, uint32_t border)
{
	const vgfx_fix_t half = vgfx_fix_one / 2;
	vgfx_context_t *ctx;
	vgfx_path_t *path;

	if (begin(canvas, &ctx) != EOK)
		return;
	if (vgfx_path_create(&path) == EOK) {
		(void) vgfx_path_round_rect(path, VGFX_FIX(x) + half,
		    VGFX_FIX(y) + half, VGFX_FIX(w - 1), VGFX_FIX(h - 1),
		    VGFX_FIX(radius));
		vgfx_set_fill_color(ctx, THEME_OPAQUE(color));
		(void) vgfx_fill(ctx, path, vgfx_fill_nonzero);
		vgfx_set_stroke_color(ctx, THEME_OPAQUE(border));
		(void) vgfx_set_line_width(ctx, vgfx_fix_one);
		(void) vgfx_stroke(ctx, path);
		vgfx_path_destroy(path);
	}
	vgfx_context_destroy(ctx);
}

void canvas_line(canvas_t *canvas, double x0, double y0, double x1, double y1,
    double width, uint32_t color)
{
	vgfx_stroke_style_t style;
	vgfx_context_t *ctx;
	vgfx_path_t *path;

	if (begin(canvas, &ctx) != EOK)
		return;
	if (vgfx_path_create(&path) == EOK) {
		(void) vgfx_path_move_to(path, x0 * vgfx_fix_one, y0 *
		    vgfx_fix_one);
		(void) vgfx_path_line_to(path, x1 * vgfx_fix_one, y1 *
		    vgfx_fix_one);
		vgfx_stroke_style_init(&style);
		style.width = width * vgfx_fix_one;
		style.cap = vgfx_cap_round;
		(void) vgfx_set_stroke_style(ctx, &style);
		vgfx_set_stroke_color(ctx, THEME_OPAQUE(color));
		(void) vgfx_stroke(ctx, path);
		vgfx_path_destroy(path);
	}
	vgfx_context_destroy(ctx);
}

/** Draw frame that is visible on any background. */
void canvas_dashed(canvas_t *canvas, int x0, int y0, int x1, int y1)
{
	for (int x = x0; x < x1; x++) {
		uint32_t color = (x - x0) / 4 % 2 == 0 ? 0xffffff : 0x202020;

		canvas_fill(canvas, x, y0, x + 1, y0 + 1, color);
		canvas_fill(canvas, x, y1 - 1, x + 1, y1, color);
	}
	for (int y = y0; y < y1; y++) {
		uint32_t color = (y - y0) / 4 % 2 == 0 ? 0xffffff : 0x202020;

		canvas_fill(canvas, x0, y, x0 + 1, y + 1, color);
		canvas_fill(canvas, x1 - 1, y, x1, y + 1, color);
	}
}

/** Get glyphs of a text that fit to a width.
 *
 * Text that is too long is shortened in the middle.
 */
static size_t map_text(vgfx_font_t *font, int size, int width,
    const char *text, vgfx_glyph_t **rglyphs)
{
	const vgfx_fix_t limit = VGFX_FIX(width);
	vgfx_glyph_t *glyphs, dots;
	vgfx_fix_t w;
	size_t n, left = 0, right;

	if (vgfx_font_map_str(font, text, str_size(text), &glyphs, &n) != EOK)
		return 0;
	*rglyphs = glyphs;
	if (width <= 0 || vgfx_glyphs_width(glyphs, n, VGFX_FIX(size)) <=
	    limit)
		return n;
	if (vgfx_font_map(font, 0x2026, &dots) != EOK)
		return n;
	w = vgfx_glyphs_width(&dots, 1, VGFX_FIX(size));
	right = n;
	while (left < right) {
		/* The start is more important */
		vgfx_glyph_t *g = n - right < left / 2 ? &glyphs[right - 1] :
		    &glyphs[left];

		w += vgfx_glyphs_width(g, 1, VGFX_FIX(size));
		if (w > limit)
			break;
		if (g == &glyphs[left])
			left++;
		else
			right--;
	}
	if (left >= right)
		return n;
	glyphs[left] = dots;
	memmove(&glyphs[left + 1], &glyphs[right], (n - right) *
	    sizeof(vgfx_glyph_t));
	return left + 1 + n - right;
}

static vgfx_font_t *get_font(bool bold)
{
	vgfx_font_t *font;

	return doc_font_get(bold ? doc_font_bold : doc_font_sans, &font) ==
	    EOK ? font : NULL;
}

/** Draw text.
 *
 * @param y Position of the middle of the line
 * @param width Space for the text or zero
 * @return Width of the text
 */
int canvas_text(canvas_t *canvas, int x, int y, int width, int size, bool bold,
    uint32_t color, const char *text)
{
	vgfx_font_t *font = get_font(bold);
	vgfx_glyph_t *glyphs = NULL;
	vgfx_context_t *ctx;
	vgfx_run_t run;
	int w;

	if (font == NULL || text[0] == '\0')
		return 0;
	run = (vgfx_run_t) {
		.font = font,
		.pos = { VGFX_FIX(x), VGFX_FIX(y) + VGFX_FIX(size) * 36 /
		    100 },
		.size = VGFX_FIX(size)
	};
	run.count = map_text(font, size, width, text, &glyphs);
	run.glyphs = glyphs;
	w = vgfx_glyphs_width(glyphs, run.count, run.size) / vgfx_fix_one;
	if (run.count > 0 && begin(canvas, &ctx) == EOK) {
		vgfx_set_fill_color(ctx, THEME_OPAQUE(color));
		(void) vgfx_draw_glyphs(ctx, &run);
		vgfx_context_destroy(ctx);
	}
	free(glyphs);
	return w;
}

int text_width(int size, bool bold, const char *text)
{
	vgfx_font_t *font = get_font(bold);
	vgfx_glyph_t *glyphs;
	size_t n;
	int w;

	if (font == NULL || vgfx_font_map_str(font, text, str_size(text),
	    &glyphs, &n) != EOK)
		return 0;
	w = vgfx_glyphs_width(glyphs, n, VGFX_FIX(size)) / vgfx_fix_one;
	free(glyphs);
	return w;
}

/** Copy picture, it is resized without smoothing if sizes differ. */
void canvas_blit(canvas_t *canvas, int x, int y, int w, int h,
    const uint32_t *pixels, int width, int height)
{
	int x0 = max(x, canvas->x0);
	int x1 = min(x + w, canvas->x1);
	int y1 = min(y + h, canvas->y1);

	if (x0 >= x1 || w <= 0 || h <= 0)
		return;
	for (int j = max(y, canvas->y0); j < y1; j++) {
		uint32_t *row = canvas->pixels + (size_t) j * canvas->pitch;
		const uint32_t *src;

		if (w == width && h == height) {
			src = pixels + (size_t) (j - y) * width;
			memcpy(row + x0, src + x0 - x, (x1 - x0) *
			    sizeof(uint32_t));
			continue;
		}
		src = pixels + (size_t) ((int64_t) (j - y) * height / h) *
		    width;
		for (int i = x0; i < x1; i++)
			row[i] = src[(int64_t) (i - x) * width / w];
	}
}

/** Draw icon, it is not clipped. */
void canvas_icon(canvas_t *canvas, const char *name, int x, int y, int size,
    uint32_t color)
{
	if (x < 0 || y < 0 || x + size > canvas->width ||
	    y + size > canvas->height)
		return;
	/* Rows of the bitmap always follow each other */
	icon_draw(canvas->pixels, canvas->width, canvas->height, name, x, y,
	    size, THEME_OPAQUE(color));
}

/** @}
 */
