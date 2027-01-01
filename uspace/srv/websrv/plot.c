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
 * @file Drawing of pages with libvgfx
 */

/*
 * Most of a page are rectangles, letters and pictures. Those are drawn
 * directly to pixels, everything else is done by libvgfx. When the page is
 * exported, all of it goes to libvgfx.
 */

#include <doc/doc.h>
#include <errno.h>
#include <macros.h>
#include <math.h>
#include <mem.h>
#include <stdlib.h>
#include <str.h>
#include <vgfx/bitmap.h>
#include <vgfx/context.h>
#include <vgfx/fix.h>
#include <vgfx/font.h>
#include <vgfx/path.h>
#include <vgfx/stroke.h>
#include "server.h"
#include "webfont.h"

#include "netsurf/browser.h"
#include "netsurf_port.h"

enum {
	/** Letters are drawn at so many positions inside of a pixel */
	positions = 4,
	glyph_buckets = 1024,
	glyph_limit = 6000,
	/** Greater letters are drawn as paths */
	glyph_max = 96
};

/** Letter as levels of coverage */
typedef struct glyph {
	struct glyph *next;
	vgfx_font_t *font;
	uint32_t size;
	uint16_t number;
	uint8_t position;
	uint8_t style;
	int16_t left;
	int16_t top;
	int16_t width;
	int16_t height;
	uint8_t alpha[];
} glyph_t;

enum {
	style_slant = 1,
	style_heavy = 2
};

/** Font and how to change it, because not all styles have their files */
typedef struct {
	vgfx_font_t *font;
	vgfx_fix_t size;
	unsigned style;
	/** Glyphs for more letters or @c NULL */
	const ligatures_t *ligatures;
} face_t;

static glyph_t *glyphs[glyph_buckets];
static size_t glyph_count;

static vgfx_color_t to_color(colour c)
{
	/* The highest byte says how transparent the color is */
	uint32_t alpha = (255 - (c >> 24)) * port_opacity / 256;

	return alpha << 24 | (c & 0xff) << 16 | (c & 0xff00) |
	    (c >> 16 & 0xff);
}

/** Convert a coordinate, those far away do not have to be exact. */
static vgfx_fix_t whole(int value)
{
	return min(max(value, -16000), 16000) * vgfx_fix_one;
}

static bool get_face(const plot_font_style_t *style, face_t *face)
{
	bool bold = style->weight >= 600;
	bool mono = style->family == PLOT_FONT_FAMILY_MONOSPACE;
	bool slant = (style->flags & (FONTF_ITALIC | FONTF_OBLIQUE)) != 0;
	int weight = style->weight;
	bool italic = slant;

	face->style = 0;
	face->ligatures = NULL;
	face->font = webfont_find(style->families, &weight, &italic,
	    &face->ligatures);
	if (face->font != NULL) {
		if (slant && !italic)
			face->style |= style_slant;
		if (bold && weight < 600)
			face->style |= style_heavy;
		face->size = (int64_t) style->size * browser_get_dpi() *
		    vgfx_fix_one / (72 * PLOT_STYLE_SCALE);
		return true;
	}
	if (slant)
		face->style |= style_slant;
	if (mono && bold)
		face->style |= style_heavy;
	/* Sizes are in points, there are 72 of them in an inch */
	face->size = (int64_t) style->size * browser_get_dpi() *
	    vgfx_fix_one / (72 * PLOT_STYLE_SCALE);
	return doc_font_get(mono ? doc_font_mono : bold ? doc_font_bold :
	    doc_font_sans, &face->font) == EOK;
}

vgfx_font_t *plot_font(bool bold, bool mono)
{
	vgfx_font_t *font;

	return doc_font_get(mono ? doc_font_mono : bold ? doc_font_bold :
	    doc_font_sans, &font) == EOK ? font : NULL;
}

/** Get the next letter of a text.
 *
 * @param pos Position in the text, moved after the letter
 */
static bool next_glyph(const face_t *face, const char *text, size_t size,
    size_t *pos, vgfx_glyph_t *glyph)
{
	char32_t c = str_decode(text, pos, size);

	if (c < ' ' || c == 0x7f || c == 0xa0)
		c = ' ';
	/* Two of these are a flag, show the letters of the country */
	if (c >= 0x1f1e6 && c <= 0x1f1ff)
		c = c - 0x1f1e6 + 'A';
	/* Marks of invisible places */
	if (c == 0xad || c == 0x200b || c == 0x200c || c == 0x200d ||
	    c == 0xfeff)
		return false;
	if (vgfx_font_map(face->font, c, glyph) == EOK) {
		if (face->ligatures != NULL)
			ligatures_apply(face->ligatures, face->font, text,
			    size, pos, glyph);
		return true;
	}
	/* Pictures from a font that is not here */
	if (c >= 0xe000 && c <= 0xf8ff)
		return false;
	return vgfx_font_map(face->font, 0xfffd, glyph) == EOK ||
	    vgfx_font_map(face->font, '?', glyph) == EOK;
}

static int64_t advance(const face_t *face, const vgfx_glyph_t *glyph)
{
	return (int64_t) glyph->width * face->size / 1000;
}

static int to_pixels(int64_t x)
{
	return (x + vgfx_fix_half) >> vgfx_fix_shift;
}

static nserror layout_width(const plot_font_style_t *style, const char *text,
    size_t size, int *width)
{
	vgfx_glyph_t glyph;
	face_t face;
	int64_t x = 0;
	size_t pos = 0;

	*width = 0;
	if (!get_face(style, &face))
		return NSERROR_INVALID;
	while (pos < size) {
		if (next_glyph(&face, text, size, &pos, &glyph))
			x += advance(&face, &glyph);
	}
	*width = to_pixels(x);
	return NSERROR_OK;
}

/** Find the letter that is the nearest to a position. */
static nserror layout_position(const plot_font_style_t *style,
    const char *text, size_t size, int x, size_t *offset, int *actual)
{
	vgfx_glyph_t glyph;
	face_t face;
	int64_t at = 0;
	size_t pos = 0;

	if (!get_face(style, &face))
		return NSERROR_INVALID;
	while (pos < size) {
		size_t start = pos;
		int64_t w = 0;

		if (next_glyph(&face, text, size, &pos, &glyph))
			w = advance(&face, &glyph);
		if (to_pixels(at + w / 2) > x) {
			pos = start;
			break;
		}
		at += w;
	}
	*offset = pos;
	*actual = to_pixels(at);
	return NSERROR_OK;
}

/** Find where to divide a line.
 *
 * It is the last space before @a x, or the first one if there is none.
 */
static nserror layout_split(const plot_font_style_t *style, const char *text,
    size_t size, int x, size_t *offset, int *actual)
{
	vgfx_glyph_t glyph;
	face_t face;
	int64_t at = 0;
	size_t pos = 0;
	size_t space = 0;
	int space_x = 0;

	if (!get_face(style, &face))
		return NSERROR_INVALID;
	while (pos < size) {
		if (text[pos] == ' ') {
			if (to_pixels(at) > x && space > 0)
				break;
			space = pos;
			space_x = to_pixels(at);
			if (space_x > x)
				break;
		} else if (to_pixels(at) > x && space > 0) {
			break;
		}
		if (next_glyph(&face, text, size, &pos, &glyph))
			at += advance(&face, &glyph);
	}
	if (pos >= size && (to_pixels(at) <= x || space == 0)) {
		*offset = size;
		*actual = to_pixels(at);
	} else {
		*offset = space;
		*actual = space_x;
	}
	return NSERROR_OK;
}

struct gui_layout_table font_table = {
	.width = layout_width,
	.position = layout_position,
	.split = layout_split
};

static void forget_glyphs(void)
{
	for (size_t i = 0; i < glyph_buckets; i++) {
		while (glyphs[i] != NULL) {
			glyph_t *next = glyphs[i]->next;

			free(glyphs[i]);
			glyphs[i] = next;
		}
	}
	glyph_count = 0;
}

static void face_matrix(const face_t *face, vgfx_fix_t x, vgfx_fix_t y,
    vgfx_matrix_t *m)
{
	vgfx_fix_t scale = face->size / vgfx_font_em;

	*m = (vgfx_matrix_t) { scale, 0, 0, scale, x, y };
	/* Y goes down, so the top has to go to the right */
	if ((face->style & style_slant) != 0)
		m->c = -scale / 5;
}

/** Draw a letter to the cache. */
static glyph_t *draw_glyph(const face_t *face, uint16_t number, int position)
{
	const vgfx_path_t *outline;
	vgfx_context_t *ctx;
	vgfx_path_t *path;
	vgfx_matrix_t m;
	vgfx_rect_t box = { 0 };
	uint32_t *pixels = NULL;
	glyph_t *glyph;
	int left, top, width, height;
	size_t count;

	if (vgfx_path_create(&path) != EOK)
		return NULL;
	face_matrix(face, position * vgfx_fix_one / positions, 0, &m);
	if (vgfx_font_outline(face->font, number, &outline) == EOK)
		(void) vgfx_path_append(path, outline, &m);
	if (!vgfx_path_is_empty(path))
		vgfx_path_get_bounds(path, &box);
	left = box.p0.x >> vgfx_fix_shift;
	top = box.p0.y >> vgfx_fix_shift;
	width = ((box.p1.x + vgfx_fix_one - 1) >> vgfx_fix_shift) - left;
	height = ((box.p1.y + vgfx_fix_one - 1) >> vgfx_fix_shift) - top;
	if ((face->style & style_heavy) != 0 && width > 0)
		width++;
	width = min(max(width, 0), 4 * glyph_max);
	height = min(max(height, 0), 4 * glyph_max);
	count = (size_t) width * height;

	glyph = calloc(1, sizeof(glyph_t) + count);
	if (count > 0)
		pixels = calloc(count, sizeof(uint32_t));
	if (glyph != NULL && pixels != NULL) {
		vgfx_surface_t surface = { pixels, width, height, width };
		vgfx_matrix_t move = {
			vgfx_fix_one, 0, 0, vgfx_fix_one,
			-left * vgfx_fix_one, -top * vgfx_fix_one
		};

		if (vgfx_bitmap_context_create(&surface, &move, &ctx) == EOK) {
			vgfx_set_fill_color(ctx, 0xffffffff);
			(void) vgfx_fill(ctx, path, vgfx_fill_nonzero);
			vgfx_context_destroy(ctx);
		}
		for (size_t i = 0; i < count; i++)
			glyph->alpha[i] = pixels[i] >> 24;
		if ((face->style & style_heavy) != 0) {
			for (size_t i = count - 1; i > 0; i--) {
				if (i % width != 0)
					glyph->alpha[i] = max(glyph->alpha[i],
					    glyph->alpha[i - 1]);
			}
		}
	}
	free(pixels);
	vgfx_path_destroy(path);
	if (glyph == NULL)
		return NULL;
	glyph->font = face->font;
	glyph->size = face->size;
	glyph->number = number;
	glyph->position = position;
	glyph->style = face->style;
	glyph->left = left;
	glyph->top = top;
	glyph->width = width;
	glyph->height = height;
	return glyph;
}

static const glyph_t *get_glyph(const face_t *face, uint16_t number,
    int position)
{
	size_t hash = (number * 31u + face->size / 97 + position * 7u +
	    face->style * 131u + (uintptr_t) face->font / 64) % glyph_buckets;
	glyph_t *glyph;

	for (glyph = glyphs[hash]; glyph != NULL; glyph = glyph->next) {
		if (glyph->number == number && glyph->position == position &&
		    glyph->size == (uint32_t) face->size &&
		    glyph->font == face->font && glyph->style == face->style)
			return glyph;
	}
	if (glyph_count >= glyph_limit)
		forget_glyphs();
	glyph = draw_glyph(face, number, position);
	if (glyph != NULL) {
		glyph->next = glyphs[hash];
		glyphs[hash] = glyph;
		glyph_count++;
	}
	return glyph;
}

static uint32_t mix(uint32_t below, uint32_t color, unsigned alpha)
{
	/* 0 to 256 */
	uint32_t a = alpha + (alpha >> 7);
	uint32_t rb = (below & 0xff00ff) * (256 - a) + (color & 0xff00ff) * a;
	uint32_t g = (below & 0xff00) * (256 - a) + (color & 0xff00) * a;

	return 0xff000000 | (rb >> 8 & 0xff00ff) | (g >> 8 & 0xff00);
}

static void put_glyph(plot_target_t *t, const glyph_t *glyph, int x, int y,
    uint32_t color)
{
	int x0 = max(x + glyph->left, t->clip.x0);
	int y0 = max(y + glyph->top, t->clip.y0);
	int x1 = min(x + glyph->left + glyph->width, t->clip.x1);
	int y1 = min(y + glyph->top + glyph->height, t->clip.y1);
	unsigned opacity = color >> 24;

	color |= 0xff000000;
	for (int row = y0; row < y1; row++) {
		const uint8_t *alpha = glyph->alpha +
		    (row - y - glyph->top) * glyph->width - x - glyph->left;
		uint32_t *line = t->pixels + (size_t) row * t->width;

		for (int col = x0; col < x1; col++) {
			if (alpha[col] == 255 && opacity == 255)
				line[col] = color;
			else if (alpha[col] != 0)
				line[col] = mix(line[col], color,
				    opacity == 255 ? alpha[col] :
				    alpha[col] * opacity / 255);
		}
	}
}

static void fill(plot_target_t *t, int x0, int y0, int x1, int y1,
    uint32_t color)
{
	x0 = max(x0, t->clip.x0);
	y0 = max(y0, t->clip.y0);
	x1 = min(x1, t->clip.x1);
	y1 = min(y1, t->clip.y1);
	for (int y = y0; y < y1; y++) {
		uint32_t *line = t->pixels + (size_t) y * t->width;

		if (color >> 24 == 255) {
			for (int x = x0; x < x1; x++)
				line[x] = color;
		} else {
			for (int x = x0; x < x1; x++)
				line[x] = mix(line[x], color, color >> 24);
		}
	}
}

/** Set the clip in the context before libvgfx is used. */
static vgfx_context_t *use_context(plot_target_t *t)
{
	vgfx_path_t *path;

	if (t->clipped)
		return t->context;
	while (t->saved > 0) {
		(void) vgfx_restore(t->context);
		t->saved--;
	}
	if (vgfx_save(t->context) == EOK)
		t->saved++;
	if (vgfx_path_create(&path) == EOK) {
		(void) vgfx_path_rect(path, whole(t->clip.x0),
		    whole(t->clip.y0),
		    whole(max(t->clip.x1 - t->clip.x0, 0)),
		    whole(max(t->clip.y1 - t->clip.y0, 0)));
		(void) vgfx_clip(t->context, path, vgfx_fill_nonzero);
		vgfx_path_destroy(path);
	}
	t->clipped = true;
	return t->context;
}

errno_t plot_begin_bitmap(plot_target_t *t, uint32_t *pixels, int width,
    int height)
{
	const vgfx_surface_t surface = { pixels, width, height, width };
	vgfx_matrix_t identity = {
		vgfx_fix_one, 0, 0, vgfx_fix_one, 0, 0
	};

	*t = (plot_target_t) {
		.pixels = pixels,
		.width = width,
		.height = height,
		.clip = { 0, 0, width, height }
	};
	return vgfx_bitmap_context_create(&surface, &identity, &t->context);
}

/** Draw to a context of another kind, it still belongs to the caller. */
void plot_begin_context(plot_target_t *t, vgfx_context_t *context)
{
	*t = (plot_target_t) {
		.context = context,
		.clip = { 0, 0, 16000, 16000 }
	};
}

void plot_end(plot_target_t *t)
{
	while (t->saved > 0) {
		(void) vgfx_restore(t->context);
		t->saved--;
	}
	if (t->pixels != NULL)
		vgfx_context_destroy(t->context);
	t->context = NULL;
}

static nserror plot_clip(const struct redraw_context *ctx,
    const struct rect *clip)
{
	plot_target_t *t = ctx->priv;

	t->clip = *clip;
	if (t->pixels != NULL) {
		t->clip.x0 = max(clip->x0, 0);
		t->clip.y0 = max(clip->y0, 0);
		t->clip.x1 = min(clip->x1, t->width);
		t->clip.y1 = min(clip->y1, t->height);
	}
	t->clipped = false;
	return NSERROR_OK;
}

/** Fill and stroke a path. */
static nserror draw_path(plot_target_t *t, const plot_style_t *style,
    const vgfx_path_t *path)
{
	vgfx_context_t *ctx = use_context(t);

	if (style->fill_type != PLOT_OP_TYPE_NONE &&
	    style->fill_colour != NS_TRANSPARENT) {
		vgfx_set_fill_color(ctx, to_color(style->fill_colour));
		(void) vgfx_fill(ctx, path, vgfx_fill_nonzero);
	}
	if (style->stroke_type != PLOT_OP_TYPE_NONE &&
	    style->stroke_colour != NS_TRANSPARENT) {
		vgfx_stroke_style_t stroke;
		vgfx_fix_t width = max((vgfx_fix_t) ((int64_t)
		    style->stroke_width * vgfx_fix_one / PLOT_STYLE_SCALE),
		    vgfx_fix_one);

		vgfx_stroke_style_init(&stroke);
		stroke.width = width;
		if (style->stroke_type == PLOT_OP_TYPE_DOT) {
			stroke.dash[0] = stroke.dash[1] = width;
			stroke.ndash = 2;
		} else if (style->stroke_type == PLOT_OP_TYPE_DASH) {
			stroke.dash[0] = stroke.dash[1] = 3 * width;
			stroke.ndash = 2;
		}
		(void) vgfx_set_stroke_style(ctx, &stroke);
		vgfx_set_stroke_color(ctx, to_color(style->stroke_colour));
		(void) vgfx_stroke(ctx, path);
	}
	return NSERROR_OK;
}

static nserror plot_arc(const struct redraw_context *ctx,
    const plot_style_t *style, int x, int y, int radius, int angle1,
    int angle2)
{
	plot_style_t outline = *style;
	vgfx_path_t *path;
	int steps;

	if (angle2 <= angle1)
		angle2 += 360;
	steps = max((angle2 - angle1) / 5, 1);
	if (vgfx_path_create(&path) != EOK)
		return NSERROR_NOMEM;
	for (int i = 0; i <= steps; i++) {
		double a = (angle1 + (angle2 - angle1) * (double) i / steps) *
		    M_PI / 180;
		vgfx_fix_t px = (x + radius * cos(a)) * vgfx_fix_one;
		vgfx_fix_t py = (y - radius * sin(a)) * vgfx_fix_one;

		if (i == 0)
			(void) vgfx_path_move_to(path, px, py);
		else
			(void) vgfx_path_line_to(path, px, py);
	}
	/* Only the line is drawn */
	outline.fill_type = PLOT_OP_TYPE_NONE;
	(void) draw_path(ctx->priv, &outline, path);
	vgfx_path_destroy(path);
	return NSERROR_OK;
}

static nserror plot_disc(const struct redraw_context *ctx,
    const plot_style_t *style, int x, int y, int radius)
{
	vgfx_path_t *path;

	if (vgfx_path_create(&path) != EOK)
		return NSERROR_NOMEM;
	(void) vgfx_path_ellipse(path, whole(x), whole(y),
	    whole(radius), whole(radius));
	(void) draw_path(ctx->priv, style, path);
	vgfx_path_destroy(path);
	return NSERROR_OK;
}

static nserror plot_line(const struct redraw_context *ctx,
    const plot_style_t *style, const struct rect *line)
{
	plot_target_t *t = ctx->priv;
	int width = max(plot_style_fixed_to_int(style->stroke_width), 1);
	vgfx_path_t *path;
	/* Lines go through centers of pixels */
	vgfx_fix_t half = width % 2 != 0 ? vgfx_fix_half : 0;

	if (style->stroke_type == PLOT_OP_TYPE_NONE ||
	    style->stroke_colour == NS_TRANSPARENT)
		return NSERROR_OK;
	if (t->pixels != NULL && style->stroke_type == PLOT_OP_TYPE_SOLID) {
		uint32_t color = to_color(style->stroke_colour);

		if (line->y0 == line->y1) {
			fill(t, min(line->x0, line->x1), line->y0 - width / 2,
			    max(line->x0, line->x1), line->y0 - width / 2 +
			    width, color);
			return NSERROR_OK;
		}
		if (line->x0 == line->x1) {
			fill(t, line->x0 - width / 2, min(line->y0, line->y1),
			    line->x0 - width / 2 + width,
			    max(line->y0, line->y1), color);
			return NSERROR_OK;
		}
	}
	if (vgfx_path_create(&path) != EOK)
		return NSERROR_NOMEM;
	(void) vgfx_path_move_to(path, whole(line->x0) + half,
	    whole(line->y0) + half);
	(void) vgfx_path_line_to(path, whole(line->x1) + half,
	    whole(line->y1) + half);
	(void) draw_path(t, style, path);
	vgfx_path_destroy(path);
	return NSERROR_OK;
}

static nserror plot_rectangle(const struct redraw_context *ctx,
    const plot_style_t *style, const struct rect *r)
{
	plot_target_t *t = ctx->priv;
	plot_style_t rest = *style;
	vgfx_path_t *path;

	if (t->pixels != NULL && style->fill_type != PLOT_OP_TYPE_NONE) {
		if (style->fill_colour != NS_TRANSPARENT)
			fill(t, r->x0, r->y0, r->x1, r->y1,
			    to_color(style->fill_colour));
		rest.fill_type = PLOT_OP_TYPE_NONE;
	}
	if (rest.fill_type == PLOT_OP_TYPE_NONE &&
	    rest.stroke_type == PLOT_OP_TYPE_NONE)
		return NSERROR_OK;
	if (vgfx_path_create(&path) != EOK)
		return NSERROR_NOMEM;
	if (rest.stroke_type != PLOT_OP_TYPE_NONE &&
	    rest.fill_type == PLOT_OP_TYPE_NONE) {
		(void) vgfx_path_rect(path, whole(r->x0) + vgfx_fix_half,
		    whole(r->y0) + vgfx_fix_half, whole(r->x1 - r->x0),
		    whole(r->y1 - r->y0));
	} else {
		(void) vgfx_path_rect(path, whole(r->x0), whole(r->y0),
		    whole(r->x1 - r->x0), whole(r->y1 - r->y0));
	}
	(void) draw_path(t, &rest, path);
	vgfx_path_destroy(path);
	return NSERROR_OK;
}

static nserror plot_polygon(const struct redraw_context *ctx,
    const plot_style_t *style, const int *p, unsigned count)
{
	vgfx_path_t *path;

	if (count < 2)
		return NSERROR_OK;
	if (vgfx_path_create(&path) != EOK)
		return NSERROR_NOMEM;
	(void) vgfx_path_move_to(path, whole(p[0]), whole(p[1]));
	for (unsigned i = 1; i < count; i++)
		(void) vgfx_path_line_to(path, whole(p[2 * i]),
		    whole(p[2 * i + 1]));
	(void) vgfx_path_close(path);
	(void) draw_path(ctx->priv, style, path);
	vgfx_path_destroy(path);
	return NSERROR_OK;
}

static vgfx_fix_t to_fix(double value)
{
	return fmax(fmin(value, 32000), -32000) * vgfx_fix_one;
}

static nserror plot_path(const struct redraw_context *ctx,
    const plot_style_t *style, const float *p, unsigned count,
    const float m[6])
{
	nserror ret = NSERROR_OK;
	vgfx_path_t *path;
	unsigned i = 0;

	if (count == 0)
		return NSERROR_OK;
	if (vgfx_path_create(&path) != EOK)
		return NSERROR_NOMEM;
	while (i < count && ret == NSERROR_OK) {
		int command = (int) p[i];
		unsigned points = command == PLOTTER_PATH_BEZIER ? 3 :
		    command == PLOTTER_PATH_CLOSE ? 0 : 1;
		vgfx_fix_t q[6] = { 0 };

		if (i + 1 + 2 * points > count) {
			ret = NSERROR_INVALID;
			break;
		}
		for (unsigned k = 0; k < points; k++) {
			double x = p[i + 1 + 2 * k];
			double y = p[i + 2 + 2 * k];

			q[2 * k] = to_fix(m[0] * x + m[2] * y + m[4]);
			q[2 * k + 1] = to_fix(m[1] * x + m[3] * y + m[5]);
		}
		switch (command) {
		case PLOTTER_PATH_MOVE:
			(void) vgfx_path_move_to(path, q[0], q[1]);
			break;
		case PLOTTER_PATH_LINE:
			(void) vgfx_path_line_to(path, q[0], q[1]);
			break;
		case PLOTTER_PATH_BEZIER:
			(void) vgfx_path_curve_to(path, q[0], q[1], q[2], q[3],
			    q[4], q[5]);
			break;
		case PLOTTER_PATH_CLOSE:
			(void) vgfx_path_close(path);
			break;
		default:
			ret = NSERROR_INVALID;
			break;
		}
		i += 1 + 2 * points;
	}
	if (ret == NSERROR_OK)
		(void) draw_path(ctx->priv, style, path);
	vgfx_path_destroy(path);
	return ret;
}

/** Put a color multiplied by alpha over an opaque one. */
static uint32_t over(uint32_t below, uint32_t color)
{
	uint32_t a = 256 - ((color >> 24) + (color >> 31));

	return color + (((below & 0xff00ff) * a >> 8 & 0xff00ff) |
	    ((below >> 8 & 0xff00ff) * a & 0xff00ff00));
}

static void put_picture(plot_target_t *t, const struct bitmap *b, int x,
    int y, int width, int height)
{
	int x0 = max(x, t->clip.x0);
	int y0 = max(y, t->clip.y0);
	int x1 = min(x + width, t->clip.x1);
	int y1 = min(y + height, t->clip.y1);

	if (width == b->stored_width && height == b->stored_height &&
	    port_opacity == 256) {
		for (int row = y0; row < y1; row++) {
			const uint32_t *from = b->pixels +
			    (size_t) (row - y) * b->stored_width - x;
			uint32_t *to = t->pixels + (size_t) row * t->width;

			for (int col = x0; col < x1; col++) {
				if (from[col] >> 24 == 255)
					to[col] = from[col];
				else if (from[col] != 0)
					to[col] = over(to[col], from[col]);
			}
		}
	} else if (x0 < x1 && y0 < y1) {
		const vgfx_image_t image = {
			b->pixels, b->stored_width, b->stored_height,
			b->stored_width
		};

		vgfx_context_t *c = use_context(t);

		(void) vgfx_set_alpha(c, port_opacity * vgfx_fix_one / 256);
		(void) vgfx_draw_image(c, &image, whole(x),
		    whole(y), whole(width), whole(height));
		(void) vgfx_set_alpha(c, vgfx_fix_one);
	}
}

static nserror plot_bitmap(const struct redraw_context *ctx,
    struct bitmap *b, int x, int y, int width, int height, colour bg,
    bitmap_flags_t flags)
{
	plot_target_t *t = ctx->priv;
	bool repeat_x = (flags & BITMAPF_REPEAT_X) != 0;
	bool repeat_y = (flags & BITMAPF_REPEAT_Y) != 0;
	int x1 = t->clip.x1;
	int y1 = t->clip.y1;

	(void) bg;
	if (b == NULL || width <= 0 || height <= 0)
		return NSERROR_OK;
	/* Do not decode what is not visible */
	if ((!repeat_x && (x >= x1 || x + width <= t->clip.x0)) ||
	    (!repeat_y && (y >= y1 || y + height <= t->clip.y0)))
		return NSERROR_OK;
	if (!picture_prepare(b, width, height))
		return NSERROR_OK;
	/* Go to the first copy that can be visible */
	if (repeat_x) {
		x += (t->clip.x0 - x) / width * width;
		if (x > t->clip.x0)
			x -= width;
	}
	if (repeat_y) {
		y += (t->clip.y0 - y) / height * height;
		if (y > t->clip.y0)
			y -= height;
	}
	/* A pixel that fills an area */
	if (t->pixels != NULL && repeat_x && repeat_y && width == 1 &&
	    height == 1 && b->pixels[0] >> 24 == 255) {
		fill(t, t->clip.x0, t->clip.y0, x1, y1, b->pixels[0]);
		return NSERROR_OK;
	}
	for (int py = y; py < y1; py += height) {
		for (int px = x; px < x1; px += width) {
			if (t->pixels != NULL) {
				put_picture(t, b, px, py, width, height);
			} else {
				const vgfx_image_t image = {
					b->pixels, b->stored_width,
					b->stored_height, b->stored_width
				};

				(void) vgfx_draw_image(use_context(t), &image,
				    whole(px), whole(py),
				    whole(width), whole(height));
			}
			if (!repeat_x)
				break;
		}
		if (!repeat_y)
			break;
	}
	return NSERROR_OK;
}

static nserror plot_text(const struct redraw_context *ctx,
    const plot_font_style_t *style, int x, int y, const char *text,
    size_t size)
{
	plot_target_t *t = ctx->priv;
	uint32_t color = to_color(style->foreground);
	int64_t at = (int64_t) x * vgfx_fix_one;
	face_t face;
	size_t pos = 0;

	if (!get_face(style, &face))
		return NSERROR_INVALID;
	if (face.ligatures != NULL)
		y += (int64_t) face.size * ligatures_shift(face.ligatures) /
		    1000 >> vgfx_fix_shift;
	/* The line is not visible */
	if (t->pixels != NULL && (y + (face.size >> vgfx_fix_shift) <
	    t->clip.y0 || y - 2 * (face.size >> vgfx_fix_shift) >
	    t->clip.y1))
		return NSERROR_OK;

	while (pos < size) {
		vgfx_glyph_t glyph;

		if (!next_glyph(&face, text, size, &pos, &glyph))
			continue;
		if (at >> vgfx_fix_shift > t->clip.x1)
			break;
		if (t->pixels != NULL && face.size < VGFX_FIX(glyph_max)) {
			int64_t p = at + vgfx_fix_one / (2 * positions);
			const glyph_t *g = get_glyph(&face, glyph.glyph,
			    (p & (vgfx_fix_one - 1)) * positions >>
			    vgfx_fix_shift);

			if (g != NULL)
				put_glyph(t, g, p >> vgfx_fix_shift, y, color);
		} else {
			vgfx_context_t *c = use_context(t);
			vgfx_run_t run = {
				.font = face.font,
				.size = face.size,
				.glyphs = &glyph,
				.count = 1
			};

			vgfx_set_fill_color(c, color);
			if (vgfx_save(c) != EOK)
				return NSERROR_NOMEM;
			vgfx_translate(c, at, whole(y));
			if ((face.style & style_slant) != 0) {
				vgfx_matrix_t m = {
					vgfx_fix_one, 0, -vgfx_fix_one / 5,
					vgfx_fix_one, 0, 0
				};

				vgfx_transform(c, &m);
			}
			(void) vgfx_draw_glyphs(c, &run);
			(void) vgfx_restore(c);
		}
		at += advance(&face, &glyph);
	}
	return NSERROR_OK;
}

/** Pixels under something that is transparent */
typedef struct {
	struct rect area;
	uint32_t pixels[];
} group_t;

static void *group_start(const struct redraw_context *ctx,
    const struct rect *clip)
{
	plot_target_t *t = ctx->priv;
	group_t *group;
	struct rect r;
	size_t width;

	if (t->pixels == NULL)
		return NULL;
	r.x0 = max(clip->x0, 0);
	r.y0 = max(clip->y0, 0);
	r.x1 = max(min(clip->x1, t->width), r.x0);
	r.y1 = max(min(clip->y1, t->height), r.y0);
	width = r.x1 - r.x0;
	group = malloc(sizeof(group_t) + width * (r.y1 - r.y0) *
	    sizeof(uint32_t));
	if (group == NULL)
		return NULL;
	group->area = r;
	for (int y = r.y0; y < r.y1; y++) {
		memcpy(group->pixels + (y - r.y0) * width, t->pixels +
		    (size_t) y * t->width + r.x0, width * sizeof(uint32_t));
	}
	return group;
}

static void group_end(const struct redraw_context *ctx, void *data, int opacity)
{
	plot_target_t *t = ctx->priv;
	group_t *group = data;
	const struct rect *r = &group->area;
	const uint32_t *below = group->pixels;

	for (int y = r->y0; y < r->y1; y++) {
		uint32_t *line = t->pixels + (size_t) y * t->width;

		for (int x = r->x0; x < r->x1; x++, below++) {
			if (line[x] != *below)
				line[x] = mix(*below, line[x],
				    opacity * 255 / 256);
		}
	}
	free(group);
}

void plot_init(void)
{
	port_group_start = group_start;
	port_group_end = group_end;
	paint_init();
}

const struct plotter_table plot_table = {
	.clip = plot_clip,
	.arc = plot_arc,
	.disc = plot_disc,
	.line = plot_line,
	.rectangle = plot_rectangle,
	.polygon = plot_polygon,
	.path = plot_path,
	.bitmap = plot_bitmap,
	.text = plot_text,
	/* It expects that all colors are opaque */
	.option_knockout = false
};

/** @}
 */
