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

/** @addtogroup libtoaru
 * @{
 */
/**
 * @file Texts in UTF-8 on one line
 */

#include <stdint.h>
#include <string.h>
#include <toaru/frame.h>
#include <toaru/graphics.h>
#include <toaru/label.h>

/** Decode a character, invalid bytes are characters of their own.
 *
 * @return Number of bytes
 */
int toaru_text_decode(const char *s, int len, uint32_t *c)
{
	const unsigned char *u = (const unsigned char *) s;
	int n = u[0] < 0x80 ? 1 : (u[0] & 0xe0) == 0xc0 ? 2 :
	    (u[0] & 0xf0) == 0xe0 ? 3 : (u[0] & 0xf8) == 0xf0 ? 4 : 0;

	if (n == 0 || n > len) {
		*c = 0xfffd;
		return 1;
	}
	*c = n == 1 ? u[0] : u[0] & (0x7f >> n);
	for (int i = 1; i < n; i++) {
		if ((u[i] & 0xc0) != 0x80) {
			*c = 0xfffd;
			return 1;
		}
		*c = (*c << 6) | (u[i] & 0x3f);
	}
	return n;
}

static const struct toaru_glyph *glyph(int font, float size, uint32_t c)
{
	const struct toaru_glyph *g = toaru_glyph_get(font, size, c);

	return g != NULL ? g : toaru_glyph_get(font, size, 0xfffd);
}

/** Get width of a character. */
int toaru_text_advance(int font, float size, uint32_t c)
{
	const struct toaru_glyph *g;

	if (c == '\t')
		return 4 * toaru_text_advance(font, size, ' ');
	g = glyph(font, size, c);
	return g != NULL ? g->advance : 0;
}

/** Get width of a text.
 *
 * @param len Length in bytes, negative for the whole string
 */
int toaru_text_width(int font, float size, const char *s, int len)
{
	int width = 0;
	uint32_t c;

	if (len < 0)
		len = strlen(s);
	for (int i = 0; i < len; ) {
		i += toaru_text_decode(s + i, len - i, &c);
		width += toaru_text_advance(font, size, c);
	}
	return width;
}

static void glyph_draw(gfx_context_t *ctx, const struct toaru_glyph *g, int x,
    int y, uint32_t color)
{
	for (int row = 0; row < g->height; row++) {
		int py = y + g->y + row;

		if (py < 0 || py >= ctx->height || (ctx->clips != NULL &&
		    (py >= ctx->clips_size || !ctx->clips[py])))
			continue;
		for (int col = 0; col < g->width; col++) {
			int px = x + g->x + col;
			unsigned a = g->coverage[row * g->width + col];

			if (px < 0 || px >= ctx->width || a == 0)
				continue;

			uint32_t *dst = &GFX(ctx, px, py);
			uint32_t out = 0;

			/* The color is multiplied by alpha in the window */
			for (int shift = 0; shift < 24; shift += 8) {
				unsigned from = (*dst >> shift) & 0xff;
				unsigned to = (color >> shift) & 0xff;

				out |= ((from * (255 - a) + to * a + 127) /
				    255) << shift;
			}
			/* Text on a transparent window is opaque */
			uint32_t alpha = *dst >> 24;
			alpha += ((255 - alpha) * a + 254) / 255;
			*dst = alpha << 24 | out;
		}
	}
}

/** Draw a text.
 *
 * @param y Base line
 * @return Position after the text
 */
int toaru_text_draw(gfx_context_t *ctx, int font, float size, int x, int y,
    const char *s, int len, uint32_t color)
{
	uint32_t c;

	if (len < 0)
		len = strlen(s);
	for (int i = 0; i < len; ) {
		i += toaru_text_decode(s + i, len - i, &c);
		if (c > ' ') {
			const struct toaru_glyph *g = glyph(font, size, c);

			if (g != NULL && g->coverage != NULL)
				glyph_draw(ctx, g, x, y, color);
		}
		x += toaru_text_advance(font, size, c);
	}
	return x;
}

/** Draw a text on one line, shorten it if it does not fit. */
void toaru_text_draw_fit(gfx_context_t *ctx, int font, float size, int x, int y,
    int width, const char *s, uint32_t color)
{
	int dots = toaru_text_width(font, size, "…", -1);
	int len = strcspn(s, "\n");
	int total = 0;
	int fit = 0;
	uint32_t c;

	if (toaru_text_width(font, size, s, len) <= width) {
		(void) toaru_text_draw(ctx, font, size, x, y, s, len, color);
		return;
	}

	while (fit < len) {
		int n = toaru_text_decode(s + fit, len - fit, &c);
		int w = toaru_text_advance(font, size, c);

		if (total + w + dots > width)
			break;
		total += w;
		fit += n;
	}
	x = toaru_text_draw(ctx, font, size, x, y, s, fit, color);
	(void) toaru_text_draw(ctx, font, size, x, y, "…", -1, color);
}

/** @}
 */
