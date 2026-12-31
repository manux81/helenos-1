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
#include "search.h"
#include "ui.h"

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
			int n = toaru_text_decode(s + i, len - i, &c);
			int cw = toaru_text_advance(font, size, c);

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
	int cursor = toaru_text_width(toaru_font_sans, size, f->text, f->cursor);
	int shift = cursor > width - 4 ? cursor - (width - 4) : 0;
	gfx_context_t *sub;

	sub = init_graphics_subregion(ctx, x, y - 16, width, 24);
	if (f->selecting && f->anchor != f->cursor && focused) {
		int other = toaru_text_width(toaru_font_sans, size, f->text,
		    f->anchor);

		draw_rectangle(sub, (other < cursor ? other : cursor) - shift,
		    2, abs(other - cursor), 20, COLOR(SELECT));
	}
	if (f->len == 0) {
		toaru_text_draw_fit(sub, toaru_font_sans, size, focused ? 5 : 0, 16,
		    width - 5, hint, COLOR(TEXT_DIM));
	} else {
		(void) toaru_text_draw(sub, toaru_font_sans, size, -shift, 16,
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

/** Remove the selected text.
 *
 * @return @c false if nothing is selected
 */
static bool erase_selection(field_t *f)
{
	int from = f->anchor < f->cursor ? f->anchor : f->cursor;
	int to = f->anchor < f->cursor ? f->cursor : f->anchor;
	bool selected = f->selecting && from != to;

	f->selecting = false;
	if (selected)
		erase(f, from, to);
	return selected;
}

/** Put the selected text to the clipboard.
 *
 * @return @c false if nothing is selected
 */
static bool copy_selection(const field_t *f)
{
	int from = f->anchor < f->cursor ? f->anchor : f->cursor;
	int to = f->anchor < f->cursor ? f->cursor : f->anchor;
	char *text;

	if (!f->selecting || from == to)
		return false;
	text = strndup(f->text + from, to - from);
	if (text != NULL)
		(void) search_copy(text);
	free(text);
	return true;
}

/** Insert a text, line ends become spaces. */
void field_insert(field_t *f, const char *text)
{
	(void) erase_selection(f);
	for (; *text != '\0'; text++) {
		char c = *text == '\n' || *text == '\t' ? ' ' : *text;

		if ((unsigned char) c < 0x20 || c == 0x7f)
			continue;
		if (f->len + 1 >= (int) sizeof(f->text))
			return;
		memmove(f->text + f->cursor + 1, f->text + f->cursor,
		    f->len - f->cursor + 1);
		f->text[f->cursor++] = c;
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
	bool ctrl = (mods & (KEY_MOD_LEFT_CTRL | KEY_MOD_RIGHT_CTRL)) != 0;
	bool shift = (mods & (KEY_MOD_LEFT_SHIFT | KEY_MOD_RIGHT_SHIFT)) != 0;

	if (ctrl && (keycode == 'a' || keycode == 'A')) {
		f->selecting = true;
		f->anchor = 0;
		f->cursor = f->len;
		return true;
	}
	if (ctrl && (keycode == 'c' || keycode == 'C'))
		return copy_selection(f);
	if (ctrl && (keycode == 'x' || keycode == 'X'))
		return copy_selection(f) && erase_selection(f);

	switch (keycode) {
	case KEY_ARROW_LEFT:
	case KEY_ARROW_RIGHT:
	case KEY_HOME:
	case KEY_END:
		if (shift && !f->selecting)
			f->anchor = f->cursor;
		f->selecting = shift;
		break;
	case KEY_BACKSPACE:
	case KEY_DEL:
		if (erase_selection(f))
			return true;
		break;
	default:
		break;
	}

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

	(void) erase_selection(f);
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
