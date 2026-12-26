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

/** @addtogroup agents
 * @{
 */
/**
 * @file Drawing and text fields
 */

#include <stdlib.h>
#include <string.h>
#include <toaru/kbd.h>
#include "agent.h"
#include "ui.h"

/** Decode a character, invalid bytes are characters of their own. */
static int decode(const char *s, int len, uint32_t *c)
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

static int advance(int font, float size, uint32_t c)
{
	const struct toaru_glyph *g;

	if (c == '\t')
		return 4 * advance(font, size, ' ');
	g = glyph(font, size, c);
	return g != NULL ? g->advance : 0;
}

/** Get width of a text.
 *
 * @param len Length in bytes, negative for the whole string
 */
int text_width(int font, float size, const char *s, int len)
{
	int width = 0;
	uint32_t c;

	if (len < 0)
		len = strlen(s);
	for (int i = 0; i < len; ) {
		i += decode(s + i, len - i, &c);
		width += advance(font, size, c);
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

			/* Our windows are opaque below any text */
			for (int shift = 0; shift < 24; shift += 8) {
				unsigned from = (*dst >> shift) & 0xff;
				unsigned to = (color >> shift) & 0xff;

				out |= ((from * (255 - a) + to * a + 127) /
				    255) << shift;
			}
			*dst = (*dst & 0xff000000) | out;
		}
	}
}

/** Draw a text.
 *
 * @param y Base line
 * @return Position after the text
 */
int text_draw(gfx_context_t *ctx, int font, float size, int x, int y,
    const char *s, int len, uint32_t color)
{
	uint32_t c;

	if (len < 0)
		len = strlen(s);
	for (int i = 0; i < len; ) {
		i += decode(s + i, len - i, &c);
		if (c > ' ') {
			const struct toaru_glyph *g = glyph(font, size, c);

			if (g != NULL && g->coverage != NULL)
				glyph_draw(ctx, g, x, y, color);
		}
		x += advance(font, size, c);
	}
	return x;
}

/** Draw a text on one line, shorten it if it does not fit. */
void text_draw_fit(gfx_context_t *ctx, int font, float size, int x, int y,
    int width, const char *s, uint32_t color)
{
	int dots = text_width(font, size, "…", -1);
	int len = strcspn(s, "\n");
	int total = 0;
	int fit = 0;
	uint32_t c;

	if (text_width(font, size, s, len) <= width) {
		(void) text_draw(ctx, font, size, x, y, s, len, color);
		return;
	}

	while (fit < len) {
		int n = decode(s + fit, len - fit, &c);
		int w = advance(font, size, c);

		if (total + w + dots > width)
			break;
		total += w;
		fit += n;
	}
	x = text_draw(ctx, font, size, x, y, s, fit, color);
	(void) text_draw(ctx, font, size, x, y, "…", -1, color);
}

/** Divide a text to lines, preferably between words.
 *
 * @return Lines, freed by free(), or NULL if out of memory
 */
lines_t *text_wrap(int font, float size, const char *s, int width)
{
	int len = strlen(s);
	int room = 16;
	int i = 0;
	lines_t *l = malloc(sizeof(lines_t) + room * sizeof(line_t));

	if (l == NULL)
		return NULL;
	l->count = 0;
	l->width = width;

	while (i < len || l->count == 0) {
		int start = i;
		int space = -1;
		int w = 0;
		int end;

		while (i < len && s[i] != '\n') {
			uint32_t c;
			int n = decode(s + i, len - i, &c);
			int cw = advance(font, size, c);

			if (w + cw > width && i > start)
				break;
			if (c == ' ')
				space = i;
			w += cw;
			i += n;
		}

		if (i >= len || s[i] == '\n') {
			end = i;
			i++;
		} else if (s[i] == ' ') {
			end = i++;
		} else if (space > start) {
			end = space;
			i = space + 1;
		} else {
			end = i;
		}

		if (l->count == room) {
			lines_t *bigger;

			room *= 2;
			bigger = realloc(l, sizeof(lines_t) +
			    room * sizeof(line_t));
			if (bigger == NULL)
				return l;
			l = bigger;
		}
		l->lines[l->count].start = start;
		l->lines[l->count].len = end - start;
		l->count++;
	}

	return l;
}

/** Draw a text field.
 *
 * @param y Base line
 * @param hint Text shown if the field is empty
 * @param focused Show the cursor
 */
void field_draw(gfx_context_t *ctx, const field_t *f, int x, int y, int width,
    const char *hint, bool focused)
{
	const float size = 14;
	int cursor = text_width(toaru_font_sans, size, f->text, f->cursor);
	int shift = cursor > width - 4 ? cursor - (width - 4) : 0;
	gfx_context_t *sub;

	sub = init_graphics_subregion(ctx, x, y - 16, width, 24);
	if (f->len == 0) {
		text_draw_fit(sub, toaru_font_sans, size, focused ? 5 : 0, 16,
		    width - 5, hint, COLOR(TEXT_DIM));
	} else {
		(void) text_draw(sub, toaru_font_sans, size, -shift, 16,
		    f->text, f->len, COLOR(TEXT));
	}
	if (focused) {
		draw_rectangle(sub, cursor - shift, 3, 2, 17, COLOR(ACCENT));
	}
	free(sub);
}

static int prev_char(const field_t *f, int pos)
{
	if (pos > 0)
		pos--;
	while (pos > 0 && (f->text[pos] & 0xc0) == 0x80)
		pos--;
	return pos;
}

static int next_char(const field_t *f, int pos)
{
	if (pos < f->len)
		pos++;
	while (pos < f->len && (f->text[pos] & 0xc0) == 0x80)
		pos++;
	return pos;
}

static void erase(field_t *f, int from, int to)
{
	memmove(f->text + from, f->text + to, f->len - to + 1);
	f->len -= to - from;
	f->cursor = from;
}

/** Insert a text, line ends and other control characters are left out. */
void field_insert(field_t *f, const char *text)
{
	for (; *text != '\0'; text++) {
		if ((unsigned char) *text < 0x20 || *text == 0x7f)
			continue;
		if (f->len + 1 >= (int) sizeof(f->text))
			return;
		memmove(f->text + f->cursor + 1, f->text + f->cursor,
		    f->len - f->cursor + 1);
		f->text[f->cursor++] = *text;
		f->len++;
	}
}

/** Process a pressed key.
 *
 * @param keycode Code of the key
 * @param c Character (Latin 1)
 * @param mods Modifiers
 * @return @c true if the field has changed
 */
bool field_key(field_t *f, unsigned keycode, unsigned c, unsigned mods)
{
	char enc[2];
	int n;
	int pos;

	switch (keycode) {
	case KEY_BACKSPACE:
		pos = prev_char(f, f->cursor);
		if (mods & (KEY_MOD_LEFT_CTRL | KEY_MOD_RIGHT_CTRL)) {
			while (pos > 0 && f->text[pos - 1] != ' ')
				pos--;
		}
		erase(f, pos, f->cursor);
		return true;
	case KEY_DEL:
		pos = f->cursor;
		erase(f, pos, next_char(f, pos));
		return true;
	case KEY_ARROW_LEFT:
		f->cursor = prev_char(f, f->cursor);
		return true;
	case KEY_ARROW_RIGHT:
		f->cursor = next_char(f, f->cursor);
		return true;
	case KEY_HOME:
		f->cursor = 0;
		return true;
	case KEY_END:
		f->cursor = f->len;
		return true;
	default:
		break;
	}

	/* Paste, the character is a letter or a control character */
	if ((mods & (KEY_MOD_LEFT_CTRL | KEY_MOD_RIGHT_CTRL)) &&
	    (keycode == 'v' || keycode == 'V' || keycode == KEY_CTRL_V)) {
		char *text = clipboard_text();

		if (text != NULL)
			field_insert(f, text);
		free(text);
		return text != NULL;
	}

	if (c < 0x20 || c == 0x7f || c > 0xff ||
	    (mods & (KEY_MOD_LEFT_CTRL | KEY_MOD_RIGHT_CTRL | KEY_MOD_LEFT_ALT)))
		return false;

	n = c < 0x80 ? 1 : 2;
	enc[0] = n == 1 ? c : 0xc0 | (c >> 6);
	enc[1] = 0x80 | (c & 0x3f);
	if (f->len + n >= (int) sizeof(f->text))
		return false;
	memmove(f->text + f->cursor + n, f->text + f->cursor,
	    f->len - f->cursor + 1);
	memcpy(f->text + f->cursor, enc, n);
	f->len += n;
	f->cursor += n;
	return true;
}

/** Make the field empty. */
void field_clear(field_t *f)
{
	memset(f, 0, sizeof(*f));
}

/** @}
 */
