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

/** @addtogroup ssh
 * @{
 */
/**
 * @file Terminal like xterm
 */

#include <fibril_synch.h>
#include <io/charfield.h>
#include <io/keycode.h>
#include <macros.h>
#include <mem.h>
#include <stdio.h>
#include <stdlib.h>
#include <str.h>
#include "term.h"

enum {
	max_params = 16,
	max_title = 200,
	tab_width = 8,
	/** Special values of colors, others are 0xrrggbb */
	color_default = 0x2000000,
	color_index = 0x1000000
};

/** Background of the terminal, it is replaced by the one of the theme */
#define DEFAULT_BG 0xff0b131e
#define DEFAULT_FG 0xffdfe6f0

typedef struct {
	/** Zero is the second half of a wide character */
	char32_t ch;
	uint32_t fg;
	uint32_t bg;
	bool bold;
	bool inverse;
	bool hidden;
} cell_t;

typedef struct {
	int col;
	int row;
	cell_t style;
	bool origin;
	/** Sets of characters G0 and G1 are lines instead of small letters */
	bool lines[2];
	int set;
} cursor_t;

typedef enum {
	state_text,
	state_escape,
	/** One more character of a sequence which is ignored or a set */
	state_set,
	state_control,
	/** Text until BEL or ESC \\ */
	state_title,
	state_title_escape,
	state_ignored,
	state_ignored_escape
} state_t;

struct term {
	fibril_mutex_t lock;
	console_ctrl_t *console;
	/** Memory shared with the console */
	charfield_t *shared;
	term_reply_t reply;
	void *reply_arg;

	int cols;
	int rows;
	cell_t *cells;
	/** The other screen */
	cell_t *other;
	/** Programs using the whole screen have an own one */
	bool alternate;
	/** First and last changed column of each row, first > last if none */
	int *first;
	int *last;

	cursor_t cursor;
	cursor_t saved[2];
	/** The next character begins a new line */
	bool wrap;
	/** Rows which scroll, the last one is included */
	int top;
	int bottom;
	bool auto_wrap;
	bool insert;
	bool visible;
	bool app_cursor;
	bool app_keypad;
	char32_t last_char;

	state_t state;
	char prefix;
	char middle;
	int params[max_params];
	int param_count;
	int set_index;
	char title[max_title];
	size_t title_size;

	char32_t partial;
	int missing;
};

/*
 * Cells
 */

static cell_t *cell_at(term_t *term, int col, int row)
{
	return &term->cells[row * term->cols + col];
}

static void touch(term_t *term, int row, int first, int last)
{
	term->first[row] = min(term->first[row], first);
	term->last[row] = max(term->last[row], last);
}

static void touch_all(term_t *term)
{
	for (int row = 0; row < term->rows; row++)
		touch(term, row, 0, term->cols - 1);
}

/** Erase cells, they get the current background. */
static void erase(term_t *term, int row, int first, int last)
{
	cell_t blank = {
		.ch = ' ',
		.fg = color_default,
		.bg = term->cursor.style.bg
	};

	first = max(first, 0);
	last = min(last, term->cols - 1);
	for (int col = first; col <= last; col++)
		*cell_at(term, col, row) = blank;
	if (first <= last)
		touch(term, row, first, last);
}

static void erase_rows(term_t *term, int first, int last)
{
	for (int row = first; row <= last; row++)
		erase(term, row, 0, term->cols - 1);
}

/** Get basic color of the console from the one of the terminal. */
static uint8_t console_color(unsigned index)
{
	/* Bits of red and blue are in the other order */
	return (index & 2) | (index & 1) << 2 | (index & 4) >> 2;
}

static pixel_t get_rgb(uint32_t color, pixel_t usual)
{
	static const uint8_t levels[6] = { 0, 95, 135, 175, 215, 255 };
	static const uint32_t basic[16] = {
		0x0b131e, 0xd4505a, 0x4fb868, 0xc9964a, 0x2f62b4, 0xa070d8,
		0x48aebf, 0xb8c3d2, 0x66768e, 0xff7b7b, 0x6fe08a, 0xf5cc7a,
		0x72aefc, 0xcf9cff, 0x7be0ee, 0xf2f6fc
	};
	unsigned i;

	if (color == color_default)
		return usual;
	if ((color & color_index) == 0)
		return 0xff000000 | color;
	i = color & 0xff;
	if (i < 16)
		return 0xff000000 | basic[i];
	if (i < 232) {
		i -= 16;
		return PIXEL(255, levels[i / 36], levels[i / 6 % 6],
		    levels[i % 6]);
	}
	i = 8 + (i - 232) * 10;
	return PIXEL(255, i, i, i);
}

static bool is_basic(uint32_t color, unsigned count)
{
	return color >= color_index && color < color_index + count;
}

static void get_field(const cell_t *cell, charfield_t *field)
{
	uint32_t fg = cell->fg;
	uint32_t bg = cell->bg;

	field->ch = cell->ch == 0 || cell->hidden ? ' ' : cell->ch;
	field->flags = CHAR_FLAG_DIRTY;
	if (cell->bold && is_basic(fg, 8))
		fg += 8;
	if (fg == color_default && bg == color_default) {
		field->attrs.type = CHAR_ATTR_STYLE;
		field->attrs.val.style = cell->inverse ? STYLE_INVERTED :
		    STYLE_NORMAL;
		if (cell->bold && !cell->inverse) {
			field->attrs.type = CHAR_ATTR_INDEX;
			field->attrs.val.index.bgcolor = COLOR_BLACK;
			field->attrs.val.index.fgcolor = COLOR_WHITE;
			field->attrs.val.index.attr = CATTR_BRIGHT;
		}
	} else if (!cell->inverse && is_basic(fg, 16) && bg == color_default) {
		field->attrs.type = CHAR_ATTR_INDEX;
		field->attrs.val.index.bgcolor = COLOR_BLACK;
		field->attrs.val.index.fgcolor = console_color(fg & 7);
		field->attrs.val.index.attr = (fg & 8) != 0 ? CATTR_BRIGHT : 0;
	} else {
		pixel_t fg_rgb = get_rgb(fg, DEFAULT_FG);
		pixel_t bg_rgb = get_rgb(bg, DEFAULT_BG);

		field->attrs.type = CHAR_ATTR_RGB;
		field->attrs.val.rgb.fgcolor = cell->inverse ? bg_rgb : fg_rgb;
		field->attrs.val.rgb.bgcolor = cell->inverse ? fg_rgb : bg_rgb;
	}
}

/** Show what has changed. */
static void show(term_t *term)
{
	int row = 0;

	while (row < term->rows) {
		int first = term->cols;
		int last = -1;
		int start = row;

		/* Changed rows next to each other are sent at once */
		for (; row < term->rows && term->first[row] <= term->last[row];
		    row++) {
			first = min(first, term->first[row]);
			last = max(last, term->last[row]);
		}
		if (row == start) {
			row++;
			continue;
		}
		for (int r = start; r < row; r++) {
			for (int col = first; col <= last; col++) {
				get_field(cell_at(term, col, r),
				    &term->shared[r * term->cols + col]);
			}
			term->first[r] = term->cols;
			term->last[r] = -1;
		}
		(void) console_update(term->console, first, start, last + 1, row);
	}
	console_set_pos(term->console, min(term->cursor.col, term->cols - 1),
	    term->cursor.row);
}

/*
 * Scrolling
 */

/** Move rows up and erase those at the end. */
static void scroll_up(term_t *term, int top, int bottom, int count)
{
	count = min(count, bottom - top + 1);
	if (count <= 0)
		return;
	memmove(cell_at(term, 0, top), cell_at(term, 0, top + count),
	    (bottom - top + 1 - count) * term->cols * sizeof(cell_t));
	for (int row = top; row <= bottom; row++)
		touch(term, row, 0, term->cols - 1);
	erase_rows(term, bottom - count + 1, bottom);
}

static void scroll_down(term_t *term, int top, int bottom, int count)
{
	count = min(count, bottom - top + 1);
	if (count <= 0)
		return;
	memmove(cell_at(term, 0, top + count), cell_at(term, 0, top),
	    (bottom - top + 1 - count) * term->cols * sizeof(cell_t));
	for (int row = top; row <= bottom; row++)
		touch(term, row, 0, term->cols - 1);
	erase_rows(term, top, top + count - 1);
}

/** Go to the next line. */
static void line_feed(term_t *term)
{
	if (term->cursor.row != term->bottom) {
		if (term->cursor.row < term->rows - 1)
			term->cursor.row++;
		return;
	}
	if (term->alternate || term->top != 0 ||
	    term->bottom != term->rows - 1) {
		scroll_up(term, term->top, term->bottom, 1);
		return;
	}

	/* Let the console scroll, it keeps the lines for the user */
	show(term);
	console_set_pos(term->console, 0, term->rows - 1);
	(void) fputc('\n', stdout);
	(void) fflush(stdout);
	memmove(cell_at(term, 0, 0), cell_at(term, 0, 1),
	    (term->rows - 1) * term->cols * sizeof(cell_t));
	erase(term, term->rows - 1, 0, term->cols - 1);
}

static void reverse_line_feed(term_t *term)
{
	if (term->cursor.row == term->top)
		scroll_down(term, term->top, term->bottom, 1);
	else if (term->cursor.row > 0)
		term->cursor.row--;
}

/*
 * Text
 */

/** Get number of columns of a character. */
static int char_width(char32_t ch)
{
	if ((ch >= 0x300 && ch < 0x370) || (ch >= 0x200b && ch <= 0x200f) ||
	    (ch >= 0x20d0 && ch < 0x2100) || (ch >= 0xfe00 && ch < 0xfe10) ||
	    ch == 0xfeff)
		return 0;
	if ((ch >= 0x1100 && ch < 0x1160) || (ch >= 0x2e80 && ch < 0xa4d0 &&
	    ch != 0x303f) || (ch >= 0xac00 && ch < 0xd7a4) ||
	    (ch >= 0xf900 && ch < 0xfb00) || (ch >= 0xfe30 && ch < 0xfe70) ||
	    (ch >= 0xff00 && ch < 0xff61) || (ch >= 0xffe0 && ch < 0xffe7) ||
	    (ch >= 0x1f300 && ch < 0x1f650) || (ch >= 0x1f900 && ch < 0x1fa00) ||
	    (ch >= 0x20000 && ch < 0x3fffe))
		return 2;
	return 1;
}

static void put_char(term_t *term, char32_t ch)
{
	/* Characters from ` to ~ in the set with lines */
	static const char32_t lines[] = {
		0x25c6, 0x2592, 0x2409, 0x240c, 0x240d, 0x240a, 0xb0, 0xb1,
		0x2424, 0x240b, 0x2518, 0x2510, 0x250c, 0x2514, 0x253c, 0x23ba,
		0x23bb, 0x2500, 0x23bc, 0x23bd, 0x251c, 0x2524, 0x2534, 0x252c,
		0x2502, 0x2264, 0x2265, 0x3c0, 0x2260, 0xa3, 0xb7
	};
	cursor_t *cursor = &term->cursor;
	int width;
	cell_t *cell;

	if (cursor->lines[cursor->set] && ch >= 0x60 && ch < 0x7f)
		ch = lines[ch - 0x60];
	width = min(char_width(ch), term->cols);
	if (width == 0)
		return;
	if (term->auto_wrap && (term->wrap ||
	    cursor->col + width > term->cols)) {
		cursor->col = 0;
		line_feed(term);
	}
	term->wrap = false;
	cursor->col = min(cursor->col, term->cols - width);

	if (term->insert) {
		cell = cell_at(term, cursor->col, cursor->row);
		memmove(cell + width, cell, (term->cols - cursor->col - width) *
		    sizeof(cell_t));
		touch(term, cursor->row, cursor->col, term->cols - 1);
	}
	cell = cell_at(term, cursor->col, cursor->row);
	*cell = cursor->style;
	cell->ch = ch;
	if (width == 2) {
		cell[1] = cursor->style;
		cell[1].ch = 0;
	}
	touch(term, cursor->row, cursor->col, cursor->col + width - 1);
	term->last_char = ch;

	cursor->col += width;
	if (cursor->col >= term->cols) {
		cursor->col = term->cols - 1;
		term->wrap = true;
	}
}

static void put_control(term_t *term, char ch)
{
	switch (ch) {
	case '\b':
		if (term->cursor.col > 0)
			term->cursor.col--;
		term->wrap = false;
		break;
	case '\t':
		term->cursor.col = min((term->cursor.col / tab_width + 1) *
		    tab_width, term->cols - 1);
		break;
	case '\n':
	case '\v':
	case '\f':
		line_feed(term);
		term->wrap = false;
		break;
	case '\r':
		term->cursor.col = 0;
		term->wrap = false;
		break;
	case 0x0e:
		term->cursor.set = 1;
		break;
	case 0x0f:
		term->cursor.set = 0;
		break;
	}
}

/*
 * Control sequences
 */

static void set_pos(term_t *term, int col, int row)
{
	int top = term->cursor.origin ? term->top : 0;
	int bottom = term->cursor.origin ? term->bottom : term->rows - 1;

	term->cursor.col = max(0, min(col, term->cols - 1));
	term->cursor.row = max(top, min(row + top, bottom));
	term->wrap = false;
}

static void reset_style(cell_t *style)
{
	memset(style, 0, sizeof(*style));
	style->fg = color_default;
	style->bg = color_default;
}

/** Return to the state after the start, the screen is not changed. */
static void reset_modes(term_t *term)
{
	memset(&term->cursor, 0, sizeof(term->cursor));
	reset_style(&term->cursor.style);
	term->saved[0] = term->cursor;
	term->saved[1] = term->cursor;
	term->wrap = false;
	term->top = 0;
	term->bottom = term->rows - 1;
	term->auto_wrap = true;
	term->insert = false;
	term->app_cursor = false;
	term->app_keypad = false;
	term->last_char = 0;
	if (!term->visible)
		console_cursor_visibility(term->console, true);
	term->visible = true;
}

/** Use the other screen. */
static void set_alternate(term_t *term, bool alternate)
{
	cell_t *cells = term->cells;

	if (term->alternate == alternate)
		return;
	term->alternate = alternate;
	term->cells = term->other;
	term->other = cells;
	if (alternate)
		erase_rows(term, 0, term->rows - 1);
	touch_all(term);
}

static void save_cursor(term_t *term)
{
	term->saved[term->alternate ? 1 : 0] = term->cursor;
}

static void restore_cursor(term_t *term)
{
	term->cursor = term->saved[term->alternate ? 1 : 0];
	term->cursor.col = min(term->cursor.col, term->cols - 1);
	term->cursor.row = min(term->cursor.row, term->rows - 1);
	term->wrap = false;
}

/** Get a parameter, missing ones and zeros are replaced. */
static int param(term_t *term, int i, int usual)
{
	return i < term->param_count && term->params[i] > 0 ? term->params[i] :
	    usual;
}

/** Read a color after 38 or 48.
 *
 * @param i Index of the parameter, it is moved to the last one of the color
 */
static uint32_t read_color(term_t *term, int *i, uint32_t old)
{
	int *p = &term->params[*i + 1];
	int left = term->param_count - *i - 1;

	if (left >= 2 && p[0] == 5) {
		*i += 2;
		return color_index | (p[1] & 0xff);
	}
	if (left >= 4 && p[0] == 2) {
		*i += 4;
		return (p[1] & 0xff) << 16 | (p[2] & 0xff) << 8 | (p[3] & 0xff);
	}
	*i = term->param_count;
	return old;
}

static void set_style(term_t *term)
{
	cell_t *style = &term->cursor.style;

	if (term->param_count == 0)
		reset_style(style);
	for (int i = 0; i < term->param_count; i++) {
		int p = term->params[i];

		if (p == 0)
			reset_style(style);
		else if (p == 1)
			style->bold = true;
		else if (p == 7)
			style->inverse = true;
		else if (p == 8)
			style->hidden = true;
		else if (p == 22)
			style->bold = false;
		else if (p == 27)
			style->inverse = false;
		else if (p == 28)
			style->hidden = false;
		else if (p >= 30 && p < 38)
			style->fg = color_index | (p - 30);
		else if (p == 38)
			style->fg = read_color(term, &i, style->fg);
		else if (p == 39)
			style->fg = color_default;
		else if (p >= 40 && p < 48)
			style->bg = color_index | (p - 40);
		else if (p == 48)
			style->bg = read_color(term, &i, style->bg);
		else if (p == 49)
			style->bg = color_default;
		else if (p >= 90 && p < 98)
			style->fg = color_index | (p - 90 + 8);
		else if (p >= 100 && p < 108)
			style->bg = color_index | (p - 100 + 8);
	}
}

static void set_mode(term_t *term, int mode, bool on)
{
	if (term->prefix != '?') {
		if (mode == 4)
			term->insert = on;
		return;
	}
	switch (mode) {
	case 1:
		term->app_cursor = on;
		break;
	case 6:
		term->cursor.origin = on;
		set_pos(term, 0, 0);
		break;
	case 7:
		term->auto_wrap = on;
		break;
	case 25:
		if (term->visible != on)
			console_cursor_visibility(term->console, on);
		term->visible = on;
		break;
	case 47:
	case 1047:
		set_alternate(term, on);
		break;
	case 1048:
		if (on)
			save_cursor(term);
		else
			restore_cursor(term);
		break;
	case 1049:
		if (on && !term->alternate) {
			save_cursor(term);
			set_alternate(term, true);
		} else if (!on && term->alternate) {
			set_alternate(term, false);
			restore_cursor(term);
		}
		break;
	}
}

static void reply(term_t *term, const char *text)
{
	term->reply(term->reply_arg, text, str_size(text));
}

static void report(term_t *term, int what)
{
	char text[40];

	if (what == 5) {
		reply(term, "\033[0n");
	} else if (what == 6) {
		(void) snprintf(text, sizeof(text), "\033[%d;%dR",
		    term->cursor.row + 1 - (term->cursor.origin ? term->top : 0),
		    term->cursor.col + 1);
		reply(term, text);
	}
}

static void erase_display(term_t *term, int what)
{
	cursor_t *cursor = &term->cursor;

	if (what == 0) {
		erase(term, cursor->row, cursor->col, term->cols - 1);
		erase_rows(term, cursor->row + 1, term->rows - 1);
	} else if (what == 1) {
		erase_rows(term, 0, cursor->row - 1);
		erase(term, cursor->row, 0, cursor->col);
	} else if (what == 2) {
		erase_rows(term, 0, term->rows - 1);
	}
}

/** Insert or delete characters in the line. */
static void shift_chars(term_t *term, int count, bool insert)
{
	int col = term->cursor.col;
	int row = term->cursor.row;
	cell_t *cell = cell_at(term, col, row);

	count = min(count, term->cols - col);
	if (insert) {
		memmove(cell + count, cell, (term->cols - col - count) *
		    sizeof(cell_t));
		erase(term, row, col, col + count - 1);
	} else {
		memmove(cell, cell + count, (term->cols - col - count) *
		    sizeof(cell_t));
		erase(term, row, term->cols - count, term->cols - 1);
	}
	touch(term, row, col, term->cols - 1);
}

/** Process a sequence which begins with ESC [ */
static void control_sequence(term_t *term, char op)
{
	cursor_t *cursor = &term->cursor;
	int n = param(term, 0, 1);
	int first = term->param_count > 0 ? term->params[0] : 0;
	int origin = cursor->origin ? term->top : 0;
	bool inside = cursor->row >= term->top && cursor->row <= term->bottom;

	/* Those with other characters are for features we do not have */
	if (term->middle != '\0' || (term->prefix != '\0' && op != 'h' &&
	    op != 'l' && op != 'c')) {
		if (term->middle == '!' && op == 'p')
			reset_modes(term);
		return;
	}
	/* Nothing on the screen is so far, avoid overflows */
	n = min(n, 10000);

	switch (op) {
	case '@':
		shift_chars(term, n, true);
		break;
	case 'A':
		set_pos(term, cursor->col, max(cursor->row - n, inside ?
		    term->top : 0) - origin);
		break;
	case 'B':
	case 'e':
		set_pos(term, cursor->col, min(cursor->row + n, inside ?
		    term->bottom : term->rows - 1) - origin);
		break;
	case 'C':
	case 'a':
		set_pos(term, cursor->col + n, cursor->row - origin);
		break;
	case 'D':
		set_pos(term, cursor->col - n, cursor->row - origin);
		break;
	case 'E':
		set_pos(term, 0, cursor->row + n - origin);
		break;
	case 'F':
		set_pos(term, 0, cursor->row - n - origin);
		break;
	case 'G':
	case '`':
		set_pos(term, n - 1, cursor->row - origin);
		break;
	case 'H':
	case 'f':
		set_pos(term, param(term, 1, 1) - 1, n - 1);
		break;
	case 'I':
		for (int i = 0; i < min(n, term->cols); i++)
			put_control(term, '\t');
		break;
	case 'J':
		erase_display(term, first);
		break;
	case 'K':
		erase(term, cursor->row, first == 0 ? cursor->col : 0,
		    first == 1 ? cursor->col : term->cols - 1);
		break;
	case 'L':
		if (inside)
			scroll_down(term, cursor->row, term->bottom, n);
		break;
	case 'M':
		if (inside)
			scroll_up(term, cursor->row, term->bottom, n);
		break;
	case 'P':
		shift_chars(term, n, false);
		break;
	case 'S':
		scroll_up(term, term->top, term->bottom, n);
		break;
	case 'T':
		scroll_down(term, term->top, term->bottom, n);
		break;
	case 'X':
		erase(term, cursor->row, cursor->col, cursor->col + n - 1);
		break;
	case 'Z':
		for (int i = 0; i < min(n, term->cols); i++) {
			cursor->col = max(0, (cursor->col - 1) / tab_width *
			    tab_width);
		}
		break;
	case 'b':
		for (int i = 0; i < n && term->last_char != 0; i++)
			put_char(term, term->last_char);
		break;
	case 'c':
		if (term->prefix == '\0')
			reply(term, "\033[?6c");
		else if (term->prefix == '>')
			reply(term, "\033[>0;0;0c");
		break;
	case 'd':
		set_pos(term, cursor->col, n - 1);
		break;
	case 'h':
	case 'l':
		for (int i = 0; i < term->param_count; i++)
			set_mode(term, term->params[i], op == 'h');
		break;
	case 'm':
		set_style(term);
		break;
	case 'n':
		report(term, first);
		break;
	case 'r':
		term->top = min(n - 1, term->rows - 1);
		term->bottom = min(param(term, 1, term->rows), term->rows) - 1;
		if (term->top >= term->bottom) {
			term->top = 0;
			term->bottom = term->rows - 1;
		}
		set_pos(term, 0, 0);
		break;
	case 's':
		save_cursor(term);
		break;
	case 'u':
		restore_cursor(term);
		break;
	}
}

/** Process a character after ESC. */
static void escape_sequence(term_t *term, char ch)
{
	term->state = state_text;
	switch (ch) {
	case '[':
		term->state = state_control;
		term->prefix = '\0';
		term->middle = '\0';
		term->param_count = 0;
		memset(term->params, 0, sizeof(term->params));
		break;
	case ']':
		term->state = state_title;
		term->title_size = 0;
		break;
	case 'P':
	case 'X':
	case '^':
	case '_':
		term->state = state_ignored;
		break;
	case '(':
	case ')':
		term->state = state_set;
		term->set_index = ch - '(';
		break;
	case '*':
	case '+':
	case '#':
	case '%':
	case ' ':
		term->state = state_set;
		term->set_index = -1;
		break;
	case '7':
		save_cursor(term);
		break;
	case '8':
		restore_cursor(term);
		break;
	case '=':
		term->app_keypad = true;
		break;
	case '>':
		term->app_keypad = false;
		break;
	case 'D':
		line_feed(term);
		break;
	case 'E':
		term->cursor.col = 0;
		line_feed(term);
		break;
	case 'M':
		reverse_line_feed(term);
		break;
	case 'c':
		set_alternate(term, false);
		reset_modes(term);
		erase_rows(term, 0, term->rows - 1);
		break;
	}
}

static void control_char(term_t *term, char ch)
{
	if (ch >= '0' && ch <= '9') {
		int *value;

		if (term->param_count == 0)
			term->param_count = 1;
		value = &term->params[term->param_count - 1];
		if (*value < 100000)
			*value = *value * 10 + ch - '0';
	} else if (ch == ';' || ch == ':') {
		if (term->param_count == 0)
			term->param_count = 1;
		if (term->param_count < max_params)
			term->param_count++;
	} else if (ch >= '<' && ch <= '?') {
		term->prefix = ch;
	} else if (ch >= ' ' && ch <= '/') {
		term->middle = ch;
	} else {
		term->state = state_text;
		if (ch >= '@' && ch <= '~')
			control_sequence(term, ch);
	}
}

/** The program has set a title: "0;text" or "2;text" */
static void use_title(term_t *term)
{
	char caption[max_title + 16];

	term->title[term->title_size] = '\0';
	if (str_lcmp(term->title, "0;", 2) == 0 ||
	    str_lcmp(term->title, "2;", 2) == 0) {
		str_sanitize(term->title, term->title_size, '?');
		/* The desktop looks for the name of the application at the end */
		(void) snprintf(caption, sizeof(caption), "%s - Terminal",
		    term->title + 2);
		(void) console_set_caption(term->console, caption);
	}
}

/** Process a byte of a text in UTF-8. */
static void text_byte(term_t *term, uint8_t byte)
{
	if (byte < 0x80) {
		term->missing = 0;
		put_char(term, byte);
	} else if (byte < 0xc0) {
		if (term->missing == 0)
			return;
		term->partial = term->partial << 6 | (byte & 0x3f);
		if (--term->missing == 0 && term->partial >= 0xa0)
			put_char(term, term->partial);
	} else if (byte < 0xe0) {
		term->partial = byte & 0x1f;
		term->missing = 1;
	} else if (byte < 0xf0) {
		term->partial = byte & 0x0f;
		term->missing = 2;
	} else {
		term->partial = byte & 0x07;
		term->missing = 3;
	}
}

static void process_byte(term_t *term, uint8_t byte)
{
	switch (term->state) {
	case state_title:
	case state_ignored:
		if (byte == 0x07 || byte == 0x18 || byte == 0x1a) {
			if (term->state == state_title && byte == 0x07)
				use_title(term);
			term->state = state_text;
		} else if (byte == 0x1b) {
			term->state = term->state == state_title ?
			    state_title_escape : state_ignored_escape;
		} else if (term->state == state_title &&
		    term->title_size < max_title - 1) {
			term->title[term->title_size++] = byte;
		}
		return;
	case state_title_escape:
	case state_ignored_escape:
		if (term->state == state_title_escape && byte == '\\')
			use_title(term);
		term->state = state_text;
		if (byte != '\\')
			escape_sequence(term, byte);
		return;
	default:
		break;
	}

	/* These work also inside of sequences */
	if (byte == 0x1b) {
		term->state = state_escape;
		term->missing = 0;
	} else if (byte == 0x18 || byte == 0x1a) {
		term->state = state_text;
	} else if (byte < 0x20) {
		put_control(term, byte);
	} else if (byte == 0x7f) {
		return;
	} else if (term->state == state_text) {
		text_byte(term, byte);
	} else if (term->state == state_escape) {
		escape_sequence(term, byte);
	} else if (term->state == state_control) {
		control_char(term, byte);
	} else {
		if (term->set_index >= 0)
			term->cursor.lines[term->set_index] = byte == '0';
		term->state = state_text;
	}
}

/** Write output of the program.
 *
 * @param term Terminal
 * @param data Bytes, a sequence can be divided anywhere
 * @param size Number of bytes
 */
void term_write(term_t *term, const uint8_t *data, size_t size)
{
	fibril_mutex_lock(&term->lock);
	if (term->shared != NULL) {
		for (size_t i = 0; i < size; i++)
			process_byte(term, data[i]);
		show(term);
	}
	fibril_mutex_unlock(&term->lock);
}

/*
 * Keyboard
 */

/** Add a key which is a sequence with a letter or with a number at the end. */
static void add_sequence(buf_t *buf, const term_t *term, char letter,
    int number, int modifiers)
{
	char text[24];

	if (number != 0 && modifiers != 0) {
		(void) snprintf(text, sizeof(text), "\033[%d;%d~", number,
		    modifiers + 1);
	} else if (number != 0) {
		(void) snprintf(text, sizeof(text), "\033[%d~", number);
	} else if (modifiers != 0) {
		(void) snprintf(text, sizeof(text), "\033[1;%d%c",
		    modifiers + 1, letter);
	} else {
		bool function = letter >= 'P' && letter <= 'S';

		(void) snprintf(text, sizeof(text), "\033%c%c", function ||
		    term->app_cursor ? 'O' : '[', letter);
	}
	buf_raw(buf, text, str_size(text));
}

/** Get control character for a key with Ctrl, or -1. */
static int control_key(char32_t ch)
{
	if ((ch >= 'a' && ch <= 'z') || (ch >= '@' && ch <= '_'))
		return ch & 0x1f;
	if (ch == ' ')
		return 0;
	if (ch == '/' || ch == '-')
		return 0x1f;
	if (ch == '?')
		return 0x7f;
	return -1;
}

/** Translate a key to what programs expect.
 *
 * @param term Terminal
 * @param key Key which was pressed
 * @param buf Bytes are added here
 */
void term_key(term_t *term, const kbd_event_t *key, buf_t *buf)
{
	static const struct {
		keycode_t key;
		char letter;
		int number;
	} keys[] = {
		{ KC_UP, 'A', 0 }, { KC_DOWN, 'B', 0 }, { KC_RIGHT, 'C', 0 },
		{ KC_LEFT, 'D', 0 }, { KC_HOME, 'H', 0 }, { KC_END, 'F', 0 },
		{ KC_F1, 'P', 0 }, { KC_F2, 'Q', 0 }, { KC_F3, 'R', 0 },
		{ KC_F4, 'S', 0 }, { KC_INSERT, 0, 2 }, { KC_DELETE, 0, 3 },
		{ KC_PAGE_UP, 0, 5 }, { KC_PAGE_DOWN, 0, 6 }, { KC_F5, 0, 15 },
		{ KC_F6, 0, 17 }, { KC_F7, 0, 18 }, { KC_F8, 0, 19 },
		{ KC_F9, 0, 20 }, { KC_F10, 0, 21 }, { KC_F11, 0, 23 },
		{ KC_F12, 0, 24 }
	};
	bool shift = (key->mods & KM_SHIFT) != 0;
	bool ctrl = (key->mods & KM_CTRL) != 0;
	/* The right one chooses other characters in many layouts */
	bool alt = (key->mods & KM_LALT) != 0;
	char text[8];
	size_t size = 0;

	for (size_t i = 0; i < ARRAY_SIZE(keys); i++) {
		if (keys[i].key == key->key) {
			add_sequence(buf, term, keys[i].letter, keys[i].number,
			    (shift ? 1 : 0) + (alt ? 2 : 0) + (ctrl ? 4 : 0));
			return;
		}
	}
	if (key->key == KC_TAB && shift) {
		buf_raw(buf, "\033[Z", 3);
		return;
	}

	if (key->key == KC_ENTER || key->key == KC_NENTER) {
		text[size++] = '\r';
	} else if (key->key == KC_BACKSPACE) {
		text[size++] = ctrl ? 0x08 : 0x7f;
	} else if (key->key == KC_TAB) {
		text[size++] = '\t';
	} else if (key->key == KC_ESCAPE) {
		text[size++] = 0x1b;
	} else if (ctrl && (key->mods & KM_RALT) == 0) {
		int control = control_key(key->c);

		if (control < 0)
			return;
		text[size++] = control;
	} else if (key->c >= ' ') {
		if (chr_encode(key->c, text, &size, sizeof(text)) != EOK)
			return;
	}
	if (size > 0 && alt)
		buf_raw(buf, "\033", 1);
	buf_raw(buf, text, size);
}

/*
 * Creation and size
 */

/** Allocate everything for the current size of the console. */
static errno_t set_size(term_t *term)
{
	sysarg_t cols;
	sysarg_t rows;
	errno_t rc;

	rc = console_get_size(term->console, &cols, &rows);
	if (rc != EOK)
		return rc;
	if (cols < 2 || rows < 2 || cols > 1000 || rows > 1000)
		return ELIMIT;
	rc = console_map(term->console, cols, rows, &term->shared);
	if (rc != EOK) {
		term->shared = NULL;
		return rc;
	}
	term->cols = cols;
	term->rows = rows;
	term->cells = calloc(cols * rows, sizeof(cell_t));
	term->other = calloc(cols * rows, sizeof(cell_t));
	term->first = calloc(rows, sizeof(int));
	term->last = calloc(rows, sizeof(int));
	if (term->cells == NULL || term->other == NULL || term->first == NULL ||
	    term->last == NULL)
		return ENOMEM;
	for (sysarg_t i = 0; i < cols * rows; i++) {
		term->cells[i].ch = ' ';
		term->cells[i].fg = color_default;
		term->cells[i].bg = color_default;
		term->other[i] = term->cells[i];
	}
	term->top = 0;
	term->bottom = rows - 1;
	touch_all(term);
	return EOK;
}

static void free_cells(term_t *term)
{
	free(term->cells);
	free(term->other);
	free(term->first);
	free(term->last);
	term->cells = NULL;
	term->other = NULL;
	term->first = NULL;
	term->last = NULL;
}

/** Start to use a console as a terminal.
 *
 * @param console Console, also standard output of this program
 * @param reply Function which sends answers to the program
 * @param arg Its argument
 * @param rterm Place to store the terminal
 */
errno_t term_create(console_ctrl_t *console, term_reply_t reply, void *arg,
    term_t **rterm)
{
	term_t *term = calloc(1, sizeof(term_t));
	sysarg_t cols;
	sysarg_t rows;
	sysarg_t col;
	sysarg_t row;
	errno_t rc;

	if (term == NULL)
		return ENOMEM;
	fibril_mutex_initialize(&term->lock);
	term->console = console;
	term->reply = reply;
	term->reply_arg = arg;
	term->visible = true;

	/* What is on the screen goes to the lines the user can scroll to */
	if (console_get_size(console, &cols, &rows) == EOK &&
	    console_get_pos(console, &col, &row) == EOK && row < rows) {
		console_set_pos(console, 0, rows - 1);
		for (sysarg_t i = 0; i < row + (col > 0 ? 1 : 0); i++)
			(void) fputc('\n', stdout);
		(void) fflush(stdout);
	}

	rc = set_size(term);
	if (rc != EOK) {
		if (term->shared != NULL)
			console_unmap(console, term->shared);
		free_cells(term);
		free(term);
		return rc;
	}
	reset_modes(term);
	show(term);
	*rterm = term;
	return EOK;
}

/** Print the screen again, the console has erased it. */
static void print_screen(term_t *term)
{
	console_set_pos(term->console, 0, 0);
	for (int row = 0; row <= term->cursor.row; row++) {
		charfield_t old = {
			.attrs.type = CHAR_ATTR_STYLE,
			.attrs.val.style = STYLE_NORMAL
		};
		int end = row == term->cursor.row ? term->cursor.col :
		    term->cols;

		while (end > 0 && row != term->cursor.row &&
		    cell_at(term, end - 1, row)->ch == ' ' &&
		    cell_at(term, end - 1, row)->bg == color_default)
			end--;
		for (int col = 0; col < end; col++) {
			charfield_t field;

			get_field(cell_at(term, col, row), &field);
			if (!attrs_same(field.attrs, old.attrs)) {
				(void) fflush(stdout);
				if (field.attrs.type == CHAR_ATTR_STYLE) {
					console_set_style(term->console,
					    field.attrs.val.style);
				} else if (field.attrs.type == CHAR_ATTR_INDEX) {
					console_set_color(term->console,
					    field.attrs.val.index.bgcolor,
					    field.attrs.val.index.fgcolor,
					    field.attrs.val.index.attr);
				} else {
					console_set_rgb_color(term->console,
					    field.attrs.val.rgb.bgcolor,
					    field.attrs.val.rgb.fgcolor);
				}
				old = field;
			}
			(void) printf("%lc", (wint_t) field.ch);
		}
		(void) fflush(stdout);
		console_set_style(term->console, STYLE_NORMAL);
		/* A full line has already moved the cursor */
		if (row != term->cursor.row && end < term->cols)
			(void) fputc('\n', stdout);
	}
	(void) fflush(stdout);
}

/** Give the console back. */
void term_destroy(term_t *term)
{
	fibril_mutex_lock(&term->lock);
	set_alternate(term, false);
	if (!term->visible)
		console_cursor_visibility(term->console, true);
	console_unmap(term->console, term->shared);
	term->shared = NULL;
	print_screen(term);
	(void) console_set_caption(term->console, "");
	free_cells(term);
	fibril_mutex_unlock(&term->lock);
	/* The other fibril can still wait for a key */
}

void term_size(term_t *term, unsigned *cols, unsigned *rows)
{
	fibril_mutex_lock(&term->lock);
	*cols = term->cols;
	*rows = term->rows;
	fibril_mutex_unlock(&term->lock);
}

/** The window has another size. */
errno_t term_resize(term_t *term)
{
	term_t old;
	errno_t rc;
	int skip;

	fibril_mutex_lock(&term->lock);
	if (term->shared == NULL) {
		fibril_mutex_unlock(&term->lock);
		return EOK;
	}
	console_unmap(term->console, term->shared);
	old = *term;
	rc = set_size(term);
	if (rc != EOK) {
		if (term->shared != NULL)
			console_unmap(term->console, term->shared);
		term->shared = NULL;
		free_cells(&old);
		fibril_mutex_unlock(&term->lock);
		return rc;
	}

	/* The line with the cursor has to stay visible */
	skip = max(0, old.cursor.row - term->rows + 1);
	for (int row = 0; row < min(old.rows - skip, term->rows); row++) {
		size_t size = min(old.cols, term->cols) * sizeof(cell_t);

		memcpy(term->cells + row * term->cols, old.cells +
		    (row + skip) * old.cols, size);
		memcpy(term->other + row * term->cols, old.other +
		    (row + skip) * old.cols, size);
	}
	free_cells(&old);
	term->cursor.row -= skip;
	term->cursor.col = min(term->cursor.col, term->cols - 1);
	term->wrap = false;
	show(term);
	fibril_mutex_unlock(&term->lock);
	return EOK;
}

/** @}
 */
