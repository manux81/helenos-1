/*
 * Copyright (c) 2026 Jiri Svoboda
 * Copyright (c) 2012 Petr Koupy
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

/** @addtogroup terminal
 * @{
 */
/**
 * @file Terminal application
 */

#include <adt/list.h>
#include <adt/list.h>
#include <as.h>
#include <clipboard.h>
#include <errno.h>
#include <fbfont/font-8x16.h>
#include <toaru/frame.h>
#include <fibril.h>
#include <gfx/bitmap.h>
#include <gfx/context.h>
#include <gfx/render.h>
#include <io/con_srv.h>
#include <io/concaps.h>
#include <io/console.h>
#include <io/pixelmap.h>
#include <macros.h>
#include <mem.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <str_error.h>
#include <str.h>
#include <task.h>
#include <toaru/theme.h>
#include <ui/menubar.h>
#include <ui/menudd.h>
#include <ui/menuentry.h>
#include <ui/resource.h>
#include <ui/ui.h>
#include <ui/wdecor.h>
#include <ui/window.h>

#include "terminal.h"

/** Size of TrueType font that fits in a cell */
#define SMOOTH_FONT_SIZE 13
/** Position of base line in a cell */
#define SMOOTH_FONT_BASELINE 12

/** Minimum time between updates of the window by a program, in us. */
#define SHOW_PERIOD 20000

#define NAME       "terminal"
#define NAMESPACE  "terminal"

#define LOCFS_MOUNT_POINT  "/loc"

#define APP_GETTERM  "/app/getterm"

#define TERM_CAPS \
	(CONSOLE_CAP_CURSORCTL | CONSOLE_CAP_STYLE | CONSOLE_CAP_INDEXED | \
	CONSOLE_CAP_RGB)

#define SCROLLBACK_MAX_LINES 1000
#define MIN_WINDOW_COLS 8
#define MIN_WINDOW_ROWS 4

static LIST_INITIALIZE(terms);

#define COLOR_BRIGHT 8

/*
 * Cells keep colors of the dark theme, they are replaced when text is drawn.
 * Therefore text that is already there follows changes of the theme.
 */
#define DARK_PAPER       0xff0b131e
#define DARK_TEXT        0xffdfe6f0
#define DARK_SELECT      0xff274066
#define DARK_BUTTON_TOP  0xff22334a
#define DARK_ACCENT      0xfff0b95a

/** Colors which can be read on dark background */
static const pixel_t _basic_colors[16] = {
	[COLOR_BLACK]       = DARK_PAPER,
	[COLOR_RED]         = 0xffd4505a,
	[COLOR_GREEN]       = 0xff4fb868,
	[COLOR_YELLOW]      = 0xffc9964a,
	[COLOR_BLUE]        = 0xff2f62b4,
	[COLOR_MAGENTA]     = 0xffa070d8,
	[COLOR_CYAN]        = 0xff48aebf,
	[COLOR_WHITE]       = 0xffb8c3d2,

	[COLOR_BLACK   | COLOR_BRIGHT] = 0xff66768e,
	[COLOR_RED     | COLOR_BRIGHT] = 0xffff7b7b,
	[COLOR_GREEN   | COLOR_BRIGHT] = 0xff6fe08a,
	[COLOR_YELLOW  | COLOR_BRIGHT] = 0xfff5cc7a,
	[COLOR_BLUE    | COLOR_BRIGHT] = 0xff72aefc,
	[COLOR_MAGENTA | COLOR_BRIGHT] = 0xffcf9cff,
	[COLOR_CYAN    | COLOR_BRIGHT] = 0xff7be0ee,
	[COLOR_WHITE   | COLOR_BRIGHT] = 0xfff2f6fc,
};

/** The same colors for light background */
static const pixel_t _light_colors[16] = {
	[COLOR_BLACK]       = 0xffffffff,
	[COLOR_RED]         = 0xffb8323a,
	[COLOR_GREEN]       = 0xff23803c,
	[COLOR_YELLOW]      = 0xff94650e,
	[COLOR_BLUE]        = 0xff2f62b4,
	[COLOR_MAGENTA]     = 0xff7d46b8,
	[COLOR_CYAN]        = 0xff16788a,
	[COLOR_WHITE]       = 0xff46525f,

	[COLOR_BLACK   | COLOR_BRIGHT] = 0xff7f8c9c,
	[COLOR_RED     | COLOR_BRIGHT] = 0xffd3303a,
	[COLOR_GREEN   | COLOR_BRIGHT] = 0xff1c8f40,
	[COLOR_YELLOW  | COLOR_BRIGHT] = 0xffa86a00,
	[COLOR_BLUE    | COLOR_BRIGHT] = 0xff2060cc,
	[COLOR_MAGENTA | COLOR_BRIGHT] = 0xff8f45d6,
	[COLOR_CYAN    | COLOR_BRIGHT] = 0xff0b7f95,
	[COLOR_WHITE   | COLOR_BRIGHT] = 0xff10161e,
};

static errno_t term_open(con_srvs_t *, con_srv_t *);
static errno_t term_close(con_srv_t *);
static errno_t term_read(con_srv_t *, void *, size_t, size_t *);
static errno_t term_write(con_srv_t *, void *, size_t, size_t *);
static void term_sync(con_srv_t *);
static void term_clear(con_srv_t *);
static void term_set_pos(con_srv_t *, sysarg_t col, sysarg_t row);
static errno_t term_get_pos(con_srv_t *, sysarg_t *, sysarg_t *);
static errno_t term_get_size(con_srv_t *, sysarg_t *, sysarg_t *);
static errno_t term_get_color_cap(con_srv_t *, console_caps_t *);
static void term_set_style(con_srv_t *, console_style_t);
static void term_set_color(con_srv_t *, console_color_t, console_color_t,
    console_color_attr_t);
static void term_set_rgb_color(con_srv_t *, pixel_t, pixel_t);
static void term_set_cursor_visibility(con_srv_t *, bool);
static errno_t term_set_caption(con_srv_t *, const char *);
static errno_t term_set_menu(con_srv_t *, const char *);
static errno_t term_get_event(con_srv_t *, cons_event_t *);
static errno_t term_map(con_srv_t *, sysarg_t, sysarg_t, charfield_t **);
static void term_unmap(con_srv_t *);
static void term_buf_update(con_srv_t *, sysarg_t, sysarg_t, sysarg_t,
    sysarg_t);

static con_ops_t con_ops = {
	.open = term_open,
	.close = term_close,
	.read = term_read,
	.write = term_write,
	.sync = term_sync,
	.clear = term_clear,
	.set_pos = term_set_pos,
	.get_pos = term_get_pos,
	.get_size = term_get_size,
	.get_color_cap = term_get_color_cap,
	.set_style = term_set_style,
	.set_color = term_set_color,
	.set_rgb_color = term_set_rgb_color,
	.set_cursor_visibility = term_set_cursor_visibility,
	.set_caption = term_set_caption,
	.set_menu = term_set_menu,
	.get_event = term_get_event,
	.map = term_map,
	.unmap = term_unmap,
	.update = term_buf_update
};

static void terminal_close_event(ui_window_t *, void *);
static void terminal_focus_event(ui_window_t *, void *, unsigned);
static void terminal_resize_event(ui_window_t *, void *);
static errno_t terminal_paint_event(ui_window_t *, void *);
static void terminal_kbd_event(ui_window_t *, void *, kbd_event_t *);
static void terminal_pos_event(ui_window_t *, void *, pos_event_t *);
static void terminal_unfocus_event(ui_window_t *, void *, unsigned);
static void terminal_maximize_event(ui_window_t *, void *);
static void terminal_unmaximize_event(ui_window_t *, void *);
static void terminal_theme_event(ui_window_t *, void *);

static ui_window_cb_t terminal_window_cb = {
	.close = terminal_close_event,
	.focus = terminal_focus_event,
	.paint = terminal_paint_event,
	.resize = terminal_resize_event,
	.kbd = terminal_kbd_event,
	.pos = terminal_pos_event,
	.unfocus = terminal_unfocus_event,
	.maximize = terminal_maximize_event,
	.unmaximize = terminal_unmaximize_event,
	.theme = terminal_theme_event,
};

static errno_t terminal_wait_fibril(void *);

static terminal_t *srv_to_terminal(con_srv_t *srv)
{
	return srv->srvs->sarg;
}

static errno_t getterm(task_wait_t *wait, const char *svc, const char *app,
    const char *arg)
{
	return task_spawnl(NULL, wait, APP_GETTERM, APP_GETTERM, svc,
	    LOCFS_MOUNT_POINT, "--msg", "--wait", "--", app, arg, NULL);
}

static termui_color_t termui_color_from_pixel(pixel_t pixel)
{
	return termui_color_from_rgb(RED(pixel), GREEN(pixel), BLUE(pixel));
}

/** Get color of a cell in the current theme. */
static pixel_t termui_color_to_pixel(termui_color_t c)
{
	uint8_t r, g, b;

	if (theme_appearance() != 0) {
		if (c == termui_color_from_pixel(DARK_TEXT))
			return THEME_OPAQUE(THEME_TEXT);
		if (c == termui_color_from_pixel(DARK_SELECT))
			return THEME_OPAQUE(THEME_SELECT);
		if (c == termui_color_from_pixel(DARK_BUTTON_TOP))
			return THEME_OPAQUE(THEME_BUTTON_DOWN);
		if (c == termui_color_from_pixel(DARK_ACCENT))
			return THEME_OPAQUE(THEME_ACCENT);
		for (int i = 0; theme_is_light() && i < 16; i++) {
			if (c == termui_color_from_pixel(_basic_colors[i]))
				return _light_colors[i];
		}
	}

	termui_color_to_rgb(c, &r, &g, &b);
	return PIXEL(255, r, g, b);
}

/** Get colors for a pair of console colors.
 *
 * Full screen applications have bars with dark text on light background.
 * Light bars do not fit the rest of the desktop, so swap their shades.
 */
static void term_index_colors(unsigned bgcolor, unsigned fgcolor, pixel_t *bg,
    pixel_t *fg)
{
	*bg = _basic_colors[bgcolor];
	*fg = _basic_colors[fgcolor];

	if (bgcolor != COLOR_WHITE)
		return;

	*bg = DARK_BUTTON_TOP;
	if (fgcolor == COLOR_BLACK)
		*fg = DARK_TEXT;
	else if (fgcolor == COLOR_RED)
		*fg = DARK_ACCENT;
}

static termui_cell_t charfield_to_termui_cell(terminal_t *term, const charfield_t *cf)
{
	termui_cell_t cell = { };

	/* The glyph is looked up when the cell is drawn */
	cell.glyph_idx = cf->ch;

	switch (cf->attrs.type) {
	case CHAR_ATTR_STYLE:
		switch (cf->attrs.val.style) {
		case STYLE_NORMAL:
			cell.bgcolor = term->default_bgcolor;
			cell.fgcolor = term->default_fgcolor;
			break;
		case STYLE_EMPHASIS:
			cell.bgcolor = term->emphasis_bgcolor;
			cell.fgcolor = term->emphasis_fgcolor;
			break;
		case STYLE_INVERTED:
			cell.bgcolor = term->default_bgcolor;
			cell.fgcolor = term->default_fgcolor;
			cell.inverted = 1;
			break;
		case STYLE_SELECTED:
			cell.bgcolor = term->selection_bgcolor;
			cell.fgcolor = term->selection_fgcolor;
			break;
		}
		break;

	case CHAR_ATTR_INDEX:
		char_attr_index_t index = cf->attrs.val.index;

		int bright = (index.attr & CATTR_BRIGHT) ? COLOR_BRIGHT : 0;
		pixel_t bgcolor;
		pixel_t fgcolor;
		term_index_colors(index.bgcolor, index.fgcolor | bright,
		    &bgcolor, &fgcolor);
		cell.bgcolor = termui_color_from_pixel(bgcolor);
		cell.fgcolor = termui_color_from_pixel(fgcolor);

		if (index.attr & CATTR_BLINK)
			cell.blink = 1;

		break;

	case CHAR_ATTR_RGB:
		cell.bgcolor = termui_color_from_pixel(cf->attrs.val.rgb.bgcolor);
		cell.fgcolor = termui_color_from_pixel(cf->attrs.val.rgb.fgcolor);
		break;
	}

	return cell;
}

static void term_update_region(terminal_t *term, sysarg_t x, sysarg_t y,
    sysarg_t w, sysarg_t h)
{
	gfx_rect_t rect;
	gfx_rect_t nupdate;

	rect.p0.x = x;
	rect.p0.y = y;
	rect.p1.x = x + w;
	rect.p1.y = y + h;

	gfx_rect_envelope(&term->update, &rect, &nupdate);
	term->update = nupdate;
}

/** Draw character using TrueType font.
 *
 * @return @c false if the bitmap font needs to be used
 */
static bool term_draw_smooth(pixelmap_t *pixelmap, int bx, int by, char32_t ch,
    pixel_t fgcolor, pixel_t bgcolor)
{
	/* Lines and blocks need to fill the cell exactly */
	if (ch >= 0x2500 && ch < 0x25a0)
		return false;

	const struct toaru_glyph *g = toaru_glyph_get(toaru_font_mono,
	    SMOOTH_FONT_SIZE, ch);
	if (g == NULL)
		return false;

	/* Most pixels are empty */
	const pixel_t background = PIXEL(255, RED(bgcolor), GREEN(bgcolor),
	    BLUE(bgcolor));
	int x0 = max(g->x, 0);
	int x1 = min(g->x + g->width, FONT_WIDTH);

	for (int y = 0; y < FONT_SCANLINES; y++) {
		pixel_t *dst = pixelmap_pixel_at(pixelmap, bx, by + y);
		if (!dst || !pixelmap_pixel_at(pixelmap, bx + FONT_WIDTH - 1,
		    by + y))
			continue;

		for (int x = 0; x < FONT_WIDTH; x++)
			dst[x] = background;

		int gy = y - SMOOTH_FONT_BASELINE - g->y;
		if (gy < 0 || gy >= g->height)
			continue;

		for (int x = x0; x < x1; x++) {
			unsigned c = g->coverage[gy * g->width + x - g->x];

			if (c == 0)
				continue;
			dst[x] = PIXEL(255,
			    (RED(fgcolor) * c + RED(bgcolor) * (255 - c)) / 255,
			    (GREEN(fgcolor) * c + GREEN(bgcolor) * (255 - c)) / 255,
			    (BLUE(fgcolor) * c + BLUE(bgcolor) * (255 - c)) / 255);
		}
	}

	return true;
}

/** Get cells of the selection from the first one. */
static void term_get_selection(const terminal_t *term, int *c0, int *r0,
    int *c1, int *r1)
{
	int first = term->sel_row[1] < term->sel_row[0] ||
	    (term->sel_row[1] == term->sel_row[0] &&
	    term->sel_col[1] < term->sel_col[0]) ? 1 : 0;

	*c0 = term->sel_col[first];
	*r0 = term->sel_row[first];
	*c1 = term->sel_col[1 - first];
	*r1 = term->sel_row[1 - first];
}

static bool term_is_selected(const terminal_t *term, int col, int row)
{
	int c0, r0, c1, r1;

	if (!term->selected)
		return false;
	term_get_selection(term, &c0, &r0, &c1, &r1);
	return (row > r0 || (row == r0 && col >= c0)) &&
	    (row < r1 || (row == r1 && col <= c1));
}

/** Draw rows of the selection again. */
static void term_mark_selection(terminal_t *term)
{
	int r0 = min(term->sel_row[0], term->sel_row[1]);
	int r1 = max(term->sel_row[0], term->sel_row[1]);

	for (int row = max(r0, 0); row <= r1 && row < term->dirty_rows; row++)
		term->dirty[row] = true;
}

/** Nothing is selected any more. */
static void term_unselect(terminal_t *term)
{
	if (term->selected)
		term_mark_selection(term);
	term->selected = false;
}

/** Remember what is shown in a cell. */
static void term_note_char(terminal_t *term, int col, int row, char32_t ch)
{
	int cols = termui_get_cols(term->termui);
	int rows = termui_get_rows(term->termui);

	if (term->shown_cols != cols || term->shown_rows != rows) {
		free(term->shown_text);
		term->shown_text = calloc(cols * rows, sizeof(char32_t));
		term->shown_cols = cols;
		term->shown_rows = rows;
	}
	if (term->shown_text != NULL && col < cols && row < rows)
		term->shown_text[row * cols + col] = ch;
}

/** Put the selected text to the clipboard. */
static errno_t term_copy_selection(terminal_t *term)
{
	int c0, r0, c1, r1;
	char *text;
	size_t size, pos = 0;
	errno_t rc;

	if (!term->selected || term->shown_text == NULL)
		return ENOENT;
	term_get_selection(term, &c0, &r0, &c1, &r1);
	r0 = max(r0, 0);
	r1 = min(r1, term->shown_rows - 1);
	size = (r1 - r0 + 1) * (STR_BOUNDS(term->shown_cols) + 1) + 1;
	text = malloc(size);
	if (text == NULL)
		return ENOMEM;

	for (int row = r0; row <= r1; row++) {
		const char32_t *line = term->shown_text +
		    row * term->shown_cols;
		int from = row == r0 ? c0 : 0;
		int to = row == r1 ? min(c1, term->shown_cols - 1) :
		    term->shown_cols - 1;

		/* Nobody wants spaces up to the edge of the window */
		while (to >= from && (line[to] == 0 || line[to] == ' '))
			to--;
		for (int col = from; col <= to; col++)
			(void) chr_encode(line[col] != 0 ? line[col] : ' ',
			    text, &pos, size - 1);
		if (row < r1)
			text[pos++] = '\n';
	}
	text[pos] = '\0';
	rc = clipboard_put_str(text);
	free(text);
	return rc;
}

static void term_draw_cell(terminal_t *term, pixelmap_t *pixelmap, int col, int row, const termui_cell_t *cell)
{
	termui_color_t bg = cell->bgcolor;
	if (bg == TERMUI_COLOR_DEFAULT)
		bg = term->default_bgcolor;

	termui_color_t fg = cell->fgcolor;
	if (fg == TERMUI_COLOR_DEFAULT)
		fg = term->default_fgcolor;

	pixel_t bgcolor = termui_color_to_pixel(bg);
	pixel_t fgcolor = termui_color_to_pixel(fg);

	int bx = col * FONT_WIDTH;
	int by = row * FONT_SCANLINES;

	// TODO: support bold/italic/underline/strike/blink styling

	if (cell->inverted ^ cell->cursor) {
		pixel_t tmp = bgcolor;
		bgcolor = fgcolor;
		fgcolor = tmp;
	}

	char32_t ch = cell->glyph_idx != 0 ? cell->glyph_idx : U' ';

	term_note_char(term, col, row, ch);
	if (term_is_selected(term, col, row)) {
		bgcolor = termui_color_to_pixel(term->selection_bgcolor);
		fgcolor = termui_color_to_pixel(term->selection_fgcolor);
	}

	if (term_draw_smooth(pixelmap, bx, by, ch, fgcolor, bgcolor)) {
		term_update_region(term, bx, by, FONT_WIDTH, FONT_SCANLINES);
		return;
	}

	uint32_t glyph = fb_font_glyph(ch, NULL);
	assert(glyph < FONT_GLYPHS);

	for (unsigned int y = 0; y < FONT_SCANLINES; y++) {
		pixel_t *dst = pixelmap_pixel_at(pixelmap, bx, by + y);
		pixel_t *dst_max = pixelmap_pixel_at(pixelmap, bx + FONT_WIDTH - 1, by + y);
		if (!dst || !dst_max)
			continue;
		int count = FONT_WIDTH;
		while (count-- != 0) {
			*dst++ = (fb_font[glyph][y] & (1 << count)) ? fgcolor : bgcolor;
		}
	}

	term_update_region(term, bx, by, FONT_WIDTH, FONT_SCANLINES);
}

static pixelmap_t term_get_pixelmap(terminal_t *term)
{
	pixelmap_t pixelmap = { };
	gfx_bitmap_alloc_t alloc;

	errno_t rc = gfx_bitmap_get_alloc(term->bmp, &alloc);
	if (rc != EOK)
		return pixelmap;

	pixelmap.width = term->w;
	pixelmap.height = term->h;
	pixelmap.data = alloc.pixels;
	return pixelmap;
}

/** Draw text which has changed since the last time.
 *
 * A row can change many times and scroll away before anybody sees it, so
 * changes only mark rows and everything is drawn at once.
 */
static void term_draw_dirty(terminal_t *term)
{
	int rows = termui_get_rows(term->termui);
	pixelmap_t pixelmap = term_get_pixelmap(term);

	if (pixelmap.data == NULL)
		return;

	if (term->dirty_rows != rows) {
		free(term->dirty);
		term->dirty = calloc(rows, sizeof(bool));
		term->dirty_rows = term->dirty != NULL ? rows : 0;
		term->dirty_all = true;
	}
	if (term->scroll >= rows)
		term->dirty_all = true;

	if (term->scroll > 0 && !term->dirty_all) {
		size_t line = FONT_SCANLINES * pixelmap.width;

		memmove(pixelmap.data, pixelmap.data + term->scroll * line,
		    (rows - term->scroll) * line * sizeof(pixel_t));
		term_update_region(term, 0, 0, pixelmap.width,
		    rows * FONT_SCANLINES);
	}

	term->drawing = true;
	for (int row = 0; row < rows; row++) {
		if (term->dirty_all || term->dirty[row])
			termui_force_viewport_update(term->termui, row, 1);
		if (term->dirty != NULL)
			term->dirty[row] = false;
	}
	term->drawing = false;
	term->dirty_all = false;
	term->scroll = 0;
}

static void term_render(terminal_t *term)
{
	gfx_rect_t rect;

	if (term->termui != NULL)
		term_draw_dirty(term);
	rect = term->update;

	if (gfx_rect_is_empty(&rect))
		return;

	/* Somebody may draw something else before the rendering finishes. */
	term->update = (gfx_rect_t) { 0 };
	(void) gfx_bitmap_render(term->bmp, &rect, &term->off);
}

static void term_show_now(terminal_t *term)
{
	term_render(term);
	(void) gfx_update(term->gc);
	getuptime(&term->shown);
}

static void term_show_timer(void *arg)
{
	terminal_t *term = arg;

	term->show_planned = false;
	term_show_now(term);
}

/** Show output of the program.
 *
 * Programs write lines, colors and positions of the cursor one by one. Show
 * the first change immediately, but if they are too frequent, show more of
 * them at once.
 */
static void term_show(terminal_t *term)
{
	struct timespec now;

	if (term->show_planned)
		return;

	getuptime(&now);
	if (ts_sub_diff(&now, &term->shown) >= USEC2NSEC(SHOW_PERIOD)) {
		term_show_now(term);
		return;
	}

	term->show_planned = true;
	fibril_timer_set(term->show_timer, SHOW_PERIOD, term_show_timer, term);
}

static void termui_refresh_cb(void *userdata)
{
	terminal_t *term = userdata;

	term_unselect(term);
	term->dirty_all = true;
}

static void termui_scroll_cb(void *userdata, int delta)
{
	terminal_t *term = userdata;

	/* The selection moves with its text */
	if (term->selected) {
		term->sel_row[0] -= delta;
		term->sel_row[1] -= delta;
		if (min(term->sel_row[0], term->sel_row[1]) < 0)
			term_unselect(term);
	}
	if (delta <= 0 || delta >= term->dirty_rows) {
		term->dirty_all = true;
		return;
	}

	term->scroll += delta;
	memmove(term->dirty, term->dirty + delta,
	    (term->dirty_rows - delta) * sizeof(bool));
	for (int row = term->dirty_rows - delta; row < term->dirty_rows; row++)
		term->dirty[row] = true;
}

static void term_clear_bitmap(terminal_t *term, pixel_t color)
{
	pixelmap_t pixelmap = term_get_pixelmap(term);
	if (pixelmap.data == NULL)
		return;

	sysarg_t pixels = pixelmap.height * pixelmap.width;
	for (sysarg_t i = 0; i < pixels; i++)
		pixelmap.data[i] = color;

	term->dirty_all = true;
	term_update_region(term, 0, 0, pixelmap.width, pixelmap.height);
}

static void termui_update_cb(void *userdata, int col, int row, const termui_cell_t *cell, int len)
{
	terminal_t *term = userdata;

	if (!term->drawing) {
		if (row < term->dirty_rows)
			term->dirty[row] = true;
		else
			term->dirty_all = true;
		return;
	}

	pixelmap_t pixelmap = term_get_pixelmap(term);
	if (pixelmap.data == NULL)
		return;

	for (int i = 0; i < len; i++)
		term_draw_cell(term, &pixelmap, col + i, row, &cell[i]);
}

static errno_t term_open(con_srvs_t *srvs, con_srv_t *srv)
{
	return EOK;
}

static errno_t term_close(con_srv_t *srv)
{
	terminal_t *term = srv_to_terminal(srv);

	/* The program could have ended without removing its menu */
	fibril_mutex_lock(&term->mtx);
	if (term->menu_owner == srv) {
		term->menu_owner = NULL;
		(void) ui_menu_bar_set_text(term->mbar, NULL);
	}
	fibril_mutex_unlock(&term->mtx);
	return EOK;
}

/** Program waiting for a key */
typedef struct {
	link_t link;
} term_waiter_t;

/** Wait for the next event.
 *
 * The program which has asked as the last one gets it. A program which has
 * ended while it was waiting would take a key from the shell otherwise.
 */
static terminal_event_t *term_next_event(terminal_t *term)
{
	term_waiter_t waiter;
	link_t *link;

	link_initialize(&waiter.link);
	fibril_mutex_lock(&term->input_lock);
	list_prepend(&waiter.link, &term->input_waiters);
	while (list_empty(&term->input) ||
	    list_first(&term->input_waiters) != &waiter.link)
		fibril_condvar_wait(&term->input_cv, &term->input_lock);
	list_remove(&waiter.link);
	link = list_first(&term->input);
	list_remove(link);
	/* There can be more events for those who wait longer */
	fibril_condvar_broadcast(&term->input_cv);
	fibril_mutex_unlock(&term->input_lock);
	return list_get_instance(link, terminal_event_t, link);
}

static errno_t term_read(con_srv_t *srv, void *buf, size_t size, size_t *nread)
{
	terminal_t *term = srv_to_terminal(srv);
	uint8_t *bbuf = buf;
	size_t pos = 0;

	/*
	 * Read input from keyboard and copy it to the buffer.
	 * We need to handle situation when wchar is split by 2 following
	 * reads.
	 */
	while (pos < size) {
		/* Copy to the buffer remaining characters. */
		while ((pos < size) && (term->char_remains_len > 0)) {
			bbuf[pos] = term->char_remains[0];
			pos++;

			/* Unshift the array. */
			for (size_t i = 1; i < term->char_remains_len; i++)
				term->char_remains[i - 1] = term->char_remains[i];

			term->char_remains_len--;
		}

		/* Still not enough? Then get another key from the queue. */
		if (pos < size) {
			terminal_event_t *qevent = term_next_event(term);
			cons_event_t *event = &qevent->ev;

			/* Accept key presses of printable chars only. */
			if (event->type == CEV_KEY && event->ev.key.type == KEY_PRESS &&
			    event->ev.key.c != 0) {
				char32_t tmp[2] = {
					event->ev.key.c,
					0
				};

				wstr_to_str(term->char_remains, UTF8_CHAR_BUFFER_SIZE, tmp);
				term->char_remains_len = str_size(term->char_remains);
			}

			free(qevent);
		}
	}

	*nread = size;
	return EOK;
}

static void term_write_char(terminal_t *term, wchar_t ch)
{
	switch (ch) {
	case L'\n':
		termui_put_crlf(term->termui);
		break;
	case L'\r':
		termui_put_cr(term->termui);
		break;
	case L'\t':
		termui_put_tab(term->termui);
		break;
	case L'\b':
		termui_put_backspace(term->termui);
		break;
	default:
		// TODO: For some languages, we might need support for combining
		//       characters. Currently, we assume every unicode code point is
		//       an individual printed character, which is not always the case.
		termui_put_glyph(term->termui, ch, 1);
		break;
	}
}

static errno_t term_write(con_srv_t *srv, void *data, size_t size, size_t *nwritten)
{
	terminal_t *term = srv_to_terminal(srv);

	fibril_mutex_lock(&term->mtx);

	size_t off = 0;
	while (off < size)
		term_write_char(term, str_decode(data, &off, size));

	fibril_mutex_unlock(&term->mtx);

	term_show(term);
	*nwritten = size;

	return EOK;
}

static void term_sync(con_srv_t *srv)
{
	terminal_t *term = srv_to_terminal(srv);

	term_show(term);
}

static void term_clear(con_srv_t *srv)
{
	terminal_t *term = srv_to_terminal(srv);

	fibril_mutex_lock(&term->mtx);
	termui_clear_screen(term->termui);
	fibril_mutex_unlock(&term->mtx);

	term_show(term);
}

static void term_set_pos(con_srv_t *srv, sysarg_t col, sysarg_t row)
{
	terminal_t *term = srv_to_terminal(srv);

	fibril_mutex_lock(&term->mtx);
	termui_set_pos(term->termui, col, row);
	fibril_mutex_unlock(&term->mtx);

	term_show(term);
}

static errno_t term_get_pos(con_srv_t *srv, sysarg_t *col, sysarg_t *row)
{
	terminal_t *term = srv_to_terminal(srv);

	fibril_mutex_lock(&term->mtx);
	int irow, icol;
	termui_get_pos(term->termui, &icol, &irow);
	fibril_mutex_unlock(&term->mtx);

	*col = icol;
	*row = irow;

	return EOK;
}

static errno_t term_get_size(con_srv_t *srv, sysarg_t *cols, sysarg_t *rows)
{
	terminal_t *term = srv_to_terminal(srv);

	fibril_mutex_lock(&term->mtx);
	*cols = termui_get_cols(term->termui);
	*rows = termui_get_rows(term->termui);
	fibril_mutex_unlock(&term->mtx);

	return EOK;
}

static errno_t term_get_color_cap(con_srv_t *srv, console_caps_t *caps)
{
	*caps = TERM_CAPS;
	if (srv_to_terminal(srv)->mbar != NULL)
		*caps |= CONSOLE_CAP_MENUS;

	return EOK;
}

static void term_set_style(con_srv_t *srv, console_style_t style)
{
	terminal_t *term = srv_to_terminal(srv);

	termui_cell_t cellstyle = { };

	switch (style) {
	case STYLE_NORMAL:
		cellstyle.bgcolor = term->default_bgcolor;
		cellstyle.fgcolor = term->default_fgcolor;
		break;
	case STYLE_EMPHASIS:
		cellstyle.bgcolor = term->emphasis_bgcolor;
		cellstyle.fgcolor = term->emphasis_fgcolor;
		break;
	case STYLE_INVERTED:
		cellstyle.bgcolor = term->default_bgcolor;
		cellstyle.fgcolor = term->default_fgcolor;
		cellstyle.inverted = 1;
		break;
	case STYLE_SELECTED:
		cellstyle.bgcolor = term->selection_bgcolor;
		cellstyle.fgcolor = term->selection_fgcolor;
		break;
	}

	fibril_mutex_lock(&term->mtx);
	termui_set_style(term->termui, cellstyle);
	fibril_mutex_unlock(&term->mtx);
}

static void term_set_color(con_srv_t *srv, console_color_t bgcolor,
    console_color_t fgcolor, console_color_attr_t attr)
{
	terminal_t *term = srv_to_terminal(srv);

	int bright = (attr & CATTR_BRIGHT) ? COLOR_BRIGHT : 0;

	pixel_t bg;
	pixel_t fg;
	term_index_colors(bgcolor, fgcolor | bright, &bg, &fg);

	termui_cell_t cellstyle = { };
	cellstyle.bgcolor = termui_color_from_pixel(bg);
	cellstyle.fgcolor = termui_color_from_pixel(fg);

	if (attr & CATTR_BLINK)
		cellstyle.blink = 1;

	fibril_mutex_lock(&term->mtx);
	termui_set_style(term->termui, cellstyle);
	fibril_mutex_unlock(&term->mtx);
}

static void term_set_rgb_color(con_srv_t *srv, pixel_t bgcolor,
    pixel_t fgcolor)
{
	terminal_t *term = srv_to_terminal(srv);
	termui_cell_t cellstyle = {
		.bgcolor = termui_color_from_pixel(bgcolor),
		.fgcolor = termui_color_from_pixel(fgcolor),
	};

	fibril_mutex_lock(&term->mtx);
	termui_set_style(term->termui, cellstyle);
	fibril_mutex_unlock(&term->mtx);
}

static void term_set_cursor_visibility(con_srv_t *srv, bool visible)
{
	terminal_t *term = srv_to_terminal(srv);

	fibril_mutex_lock(&term->mtx);
	termui_set_cursor_visibility(term->termui, visible);
	fibril_mutex_unlock(&term->mtx);

	term_show(term);
}

static errno_t term_set_caption(con_srv_t *srv, const char *caption)
{
	terminal_t *term = srv_to_terminal(srv);
	const char *cap;

	fibril_mutex_lock(&term->mtx);

	if (str_size(caption) > 0)
		cap = caption;
	else
		cap = "Terminal";

	ui_window_set_caption(term->window, cap);
	fibril_mutex_unlock(&term->mtx);

	term_show(term);
	return EOK;
}

/** Show menu of the program which runs in the terminal. */
static errno_t term_set_menu(con_srv_t *srv, const char *text)
{
	terminal_t *term = srv_to_terminal(srv);
	bool empty = *text == '\0';
	errno_t rc;

	if (term->mbar == NULL)
		return ENOTSUP;

	fibril_mutex_lock(&term->mtx);
	term->menu_owner = empty ? NULL : srv;
	rc = ui_menu_bar_set_text(term->mbar, empty ? NULL : text);
	fibril_mutex_unlock(&term->mtx);
	return rc;
}

static errno_t term_get_event(con_srv_t *srv, cons_event_t *event)
{
	terminal_t *term = srv_to_terminal(srv);
	terminal_event_t *ev = term_next_event(term);

	*event = ev->ev;
	free(ev);
	return EOK;
}

/** Create shared buffer for efficient rendering.
 *
 * @param srv Console server
 * @param cols Number of columns in buffer
 * @param rows Number of rows in buffer
 * @param rbuf Place to store pointer to new sharable buffer
 *
 * @return EOK on sucess or an error code
 */
static errno_t term_map(con_srv_t *srv, sysarg_t cols, sysarg_t rows,
    charfield_t **rbuf)
{
	terminal_t *term = srv_to_terminal(srv);
	void *buf;

	fibril_mutex_lock(&term->mtx);

	if (term->ubuf != NULL) {
		fibril_mutex_unlock(&term->mtx);
		return EBUSY;
	}

	buf = as_area_create(AS_AREA_ANY, cols * rows * sizeof(charfield_t),
	    AS_AREA_READ | AS_AREA_WRITE | AS_AREA_CACHEABLE, AS_AREA_UNPAGED);
	if (buf == AS_MAP_FAILED) {
		fibril_mutex_unlock(&term->mtx);
		return ENOMEM;
	}

	term->ucols = cols;
	term->urows = rows;
	term->ubuf = buf;

	/* Scroll back to active screen. */
	termui_history_scroll(term->termui, INT_MAX);

	fibril_mutex_unlock(&term->mtx);

	*rbuf = buf;
	return EOK;
}

/** Delete shared buffer.
 *
 * @param srv Console server
 */
static void term_unmap(con_srv_t *srv)
{
	terminal_t *term = srv_to_terminal(srv);
	void *buf;

	fibril_mutex_lock(&term->mtx);

	buf = term->ubuf;
	term->ubuf = NULL;

	termui_wipe_screen(term->termui, 0);

	fibril_mutex_unlock(&term->mtx);

	/* Update terminal */
	term_show(term);

	if (buf != NULL)
		as_area_destroy(buf);
}

/** Update area of terminal from shared buffer.
 *
 * @param srv Console server
 * @param c0 Column coordinate of top-left corner (inclusive)
 * @param r0 Row coordinate of top-left corner (inclusive)
 * @param c1 Column coordinate of bottom-right corner (exclusive)
 * @param r1 Row coordinate of bottom-right corner (exclusive)
 */
static void term_buf_update(con_srv_t *srv, sysarg_t c0, sysarg_t r0,
    sysarg_t c1, sysarg_t r1)
{
	terminal_t *term = srv_to_terminal(srv);
	bool cursor;

	fibril_mutex_lock(&term->mtx);

	if (term->ubuf == NULL) {
		fibril_mutex_unlock(&term->mtx);
		return;
	}

	/* Make sure we have meaningful coordinates, within bounds */
	c1 = min(c1, term->ucols);
	c1 = min(c1, (sysarg_t) termui_get_cols(term->termui));
	r1 = min(r1, term->urows);
	r1 = min(r1, (sysarg_t) termui_get_rows(term->termui));

	if (c0 >= c1 || r0 >= r1) {
		fibril_mutex_unlock(&term->mtx);
		return;
	}

	/* Update front buffer from user buffer */

	for (sysarg_t row = r0; row < r1; row++) {
		termui_cell_t *cells = termui_get_active_row(term->termui, row);

		for (sysarg_t col = c0; col < c1; col++) {
			cursor = cells[col].cursor;
			cells[col] = charfield_to_termui_cell(term, &term->ubuf[row * term->ucols + col]);
			cells[col].cursor = cursor;
		}

		termui_update_cb(term, c0, row, &cells[c0], c1 - c0);
	}

	fibril_mutex_unlock(&term->mtx);

	/* Update terminal */
	term_show(term);
}

static errno_t terminal_window_resize(terminal_t *term)
{
	gfx_rect_t rect;
	ui_window_get_app_rect(term->window, &rect);

	int width = rect.p1.x - rect.p0.x;
	int height = rect.p1.y - rect.p0.y;

	if (!term->gc)
		term->gc = ui_window_get_gc(term->window);
	else
		assert(term->gc == ui_window_get_gc(term->window));

	if (!term->ui_res)
		term->ui_res = ui_window_get_res(term->window);
	else
		assert(term->ui_res == ui_window_get_res(term->window));

	gfx_bitmap_t *new_bmp;
	gfx_bitmap_params_t params;
	gfx_bitmap_params_init(&params);
	params.rect.p0.x = 0;
	params.rect.p0.y = 0;
	params.rect.p1.x = width;
	params.rect.p1.y = height;

	errno_t rc = gfx_bitmap_create(term->gc, &params, NULL, &new_bmp);
	if (rc != EOK) {
		fprintf(stderr, "Error allocating new screen bitmap: %s\n", str_error(rc));
		return rc;
	}

	if (term->bmp) {
		rc = gfx_bitmap_destroy(term->bmp);
		if (rc != EOK)
			fprintf(stderr, "Error deallocating old screen bitmap: %s\n", str_error(rc));
	}

	term->bmp = new_bmp;
	term->w = width;
	term->h = height;

	term_clear_bitmap(term, termui_color_to_pixel(term->default_bgcolor));
	term_update_region(term, 0, 0, width, height);

	return EOK;
}

void terminal_destroy(terminal_t *term)
{
	list_remove(&term->link);

	(void) fibril_timer_clear(term->show_timer);
	fibril_timer_destroy(term->show_timer);
	free(term->dirty);
	free(term->shown_text);
	termui_destroy(term->termui);

	if (term->ubuf)
		as_area_destroy(term->ubuf);

	ui_destroy(term->ui);
	free(term);
}

static void terminal_queue_cons_event(terminal_t *term, cons_event_t *ev)
{
	/* Got key press/release event */
	terminal_event_t *event =
	    (terminal_event_t *) malloc(sizeof(terminal_event_t));
	if (event == NULL)
		return;

	event->ev = *ev;
	link_initialize(&event->link);

	fibril_mutex_lock(&term->input_lock);
	list_append(&event->link, &term->input);
	fibril_condvar_broadcast(&term->input_cv);
	fibril_mutex_unlock(&term->input_lock);
}

/** Handle window close event. */
static void terminal_close_event(ui_window_t *window, void *arg)
{
	terminal_t *term = (terminal_t *) arg;

	ui_quit(term->ui);
}

/** Handle window focus event. */
static void terminal_focus_event(ui_window_t *window, void *arg,
    unsigned nfocus)
{
	terminal_t *term = (terminal_t *) arg;

	(void)nfocus;
	term->is_focused = true;
	term_render(term);
	gfx_update(term->gc);
}

static void terminal_resize_handler(ui_window_t *window, void *arg)
{
	terminal_t *term = (terminal_t *) arg;

	fibril_mutex_lock(&term->mtx);

	int old_cols = termui_get_cols(term->termui);
	int old_rows = termui_get_rows(term->termui);

	gfx_rect_t rect;
	ui_window_get_app_rect(term->window, &rect);

	int width = rect.p1.x - rect.p0.x;
	int height = rect.p1.y - rect.p0.y;

	int new_cols = width / FONT_WIDTH;
	int new_rows = height / FONT_SCANLINES;

	if (new_cols == old_cols && new_rows == old_rows) {
		term_update_region(term, 0, 0, width, height);
		term_render(term);
		gfx_update(term->gc);
		fibril_mutex_unlock(&term->mtx);
		return;
	}

	errno_t rc = terminal_window_resize(term);
	if (rc == EOK) {
		(void) termui_resize(term->termui, new_cols, new_rows,
		    SCROLLBACK_MAX_LINES);
		termui_refresh_cb(term);
		term_render(term);
		gfx_update(term->gc);

		cons_event_t event = { .type = CEV_RESIZE };
		terminal_queue_cons_event(term, &event);
	}

	fibril_mutex_unlock(&term->mtx);
}

/** Paint entire window. */
static errno_t terminal_paint_event(ui_window_t *window, void *arg)
{
	terminal_t *term = (terminal_t *) arg;
	errno_t rc;

	/* Text might not cover the entire window */
	rc = ui_window_def_paint(window);
	if (rc != EOK)
		return rc;

	if (term->bmp != NULL) {
		term_update_region(term, 0, 0, term->w, term->h);
		term_render(term);
	}

	return gfx_update(term->gc);
}

/** Draw all text with new colors. */
static void terminal_theme_event(ui_window_t *window, void *arg)
{
	terminal_t *term = (terminal_t *) arg;

	if (term->bmp == NULL)
		return;
	term_clear_bitmap(term, termui_color_to_pixel(term->default_bgcolor));
	termui_force_viewport_update(term->termui, 0,
	    termui_get_rows(term->termui));
}

static void terminal_resize_event(ui_window_t *window, void *arg)
{
	ui_window_def_resize(window);
	terminal_resize_handler(window, arg);
}

static void terminal_maximize_event(ui_window_t *window, void *arg)
{
	/* This will also call terminal_resize_event(). */
	ui_window_def_maximize(window);
}

static void terminal_unmaximize_event(ui_window_t *window, void *arg)
{
	/* This will also call terminal_resize_event(). */
	ui_window_def_unmaximize(window);
}

static bool is_modifier(keycode_t key)
{
	return key == KC_LSHIFT || key == KC_RSHIFT || key == KC_LCTRL ||
	    key == KC_RCTRL || key == KC_LALT || key == KC_RALT ||
	    key == KC_LGUI || key == KC_RGUI;
}

/** Handle window keyboard event */
static void terminal_kbd_event(ui_window_t *window, void *arg,
    kbd_event_t *kbd_event)
{
	terminal_t *term = (terminal_t *) arg;
	cons_event_t event;

	event.type = CEV_KEY;
	event.ev.key = *kbd_event;

	const int PAGE_ROWS = (termui_get_rows(term->termui) * 2) / 3;

	fibril_mutex_lock(&term->mtx);

	if (!term->ubuf && kbd_event->type == KEY_PRESS &&
	    (kbd_event->key == KC_PAGE_UP || kbd_event->key == KC_PAGE_DOWN)) {

		termui_history_scroll(term->termui,
		    (kbd_event->key == KC_PAGE_UP) ? -PAGE_ROWS : PAGE_ROWS);

		term_render(term);
		gfx_update(term->gc);
	} else if (term->selected && kbd_event->type == KEY_PRESS &&
	    kbd_event->key == KC_C && (kbd_event->mods & KM_CTRL) != 0) {
		(void) term_copy_selection(term);
		term_unselect(term);
		term_show_now(term);
	} else {
		if (term->selected && kbd_event->type == KEY_PRESS &&
		    !is_modifier(kbd_event->key)) {
			term_unselect(term);
			term_show_now(term);
		}
		terminal_queue_cons_event(term, &event);
	}

	fibril_mutex_unlock(&term->mtx);
}

/** Select text with the mouse.
 *
 * Programs which draw the whole window use the mouse themselves.
 *
 * @return @c true if the program should not get the event
 */
static bool terminal_select(terminal_t *term, const pos_event_t *event)
{
	int col = (gfx_coord_t) event->hpos < term->off.x ? 0 :
	    (event->hpos - term->off.x) / FONT_WIDTH;
	int row = (gfx_coord_t) event->vpos < term->off.y ? 0 :
	    (event->vpos - term->off.y) / FONT_SCANLINES;

	col = min(col, termui_get_cols(term->termui) - 1);
	row = min(row, termui_get_rows(term->termui) - 1);

	switch (event->type) {
	case POS_PRESS:
		if (term->selected) {
			term_unselect(term);
			term_show_now(term);
		}
		term->pressed = event->btn_num == 1 && term->ubuf == NULL;
		term->sel_col[0] = term->sel_col[1] = col;
		term->sel_row[0] = term->sel_row[1] = row;
		return false;
	case POS_UPDATE:
		if (!term->pressed || (col == term->sel_col[1] &&
		    row == term->sel_row[1]))
			return true;
		if (term->selected)
			term_mark_selection(term);
		term->sel_col[1] = col;
		term->sel_row[1] = row;
		term->selected = true;
		term_mark_selection(term);
		term_show_now(term);
		return true;
	case POS_RELEASE:
		if (!term->pressed)
			return false;
		term->pressed = false;
		if (term->selected) {
			/* The program should not select anything too */
			cons_event_t release = term->press;

			release.ev.pos.type = POS_RELEASE;
			if (term->press.type == CEV_POS)
				terminal_queue_cons_event(term, &release);
			return true;
		}
		return false;
	default:
		return false;
	}
}

/** Handle window position event */
static void terminal_pos_event(ui_window_t *window, void *arg, pos_event_t *event)
{
	cons_event_t cevent;
	terminal_t *term = (terminal_t *) arg;

	bool done;

	fibril_mutex_lock(&term->mtx);
	if (event->type == POS_PRESS)
		term->press.type = CEV_KEY;
	done = terminal_select(term, event);
	fibril_mutex_unlock(&term->mtx);
	if (done || event->type == POS_UPDATE)
		return;

	/* Ignore mouse events when we're in scrollback mode. */
	if (termui_scrollback_is_active(term->termui))
		return;

	sysarg_t sx = term->off.x;
	sysarg_t sy = term->off.y;

	if (event->hpos < sx || event->vpos < sy)
		return;

	cevent.type = CEV_POS;
	cevent.ev.pos.type = event->type;
	cevent.ev.pos.pos_id = event->pos_id;
	cevent.ev.pos.btn_num = event->btn_num;

	cevent.ev.pos.hpos = (event->hpos - sx) / FONT_WIDTH;
	cevent.ev.pos.vpos = (event->vpos - sy) / FONT_SCANLINES;

	/* Filter out events outside the terminal area. */
	int cols = termui_get_cols(term->termui);
	int rows = termui_get_rows(term->termui);

	if (cevent.ev.pos.hpos < (sysarg_t) cols && cevent.ev.pos.vpos < (sysarg_t) rows) {
		if (event->type == POS_PRESS)
			term->press = cevent;
		terminal_queue_cons_event(term, &cevent);
	}
}

/** Handle window unfocus event. */
static void terminal_unfocus_event(ui_window_t *window, void *arg,
    unsigned nfocus)
{
	terminal_t *term = (terminal_t *) arg;

	if (nfocus == 0) {
		term->is_focused = false;
		term_render(term);
		gfx_update(term->gc);
	}
}

static void term_connection(ipc_call_t *icall, void *arg)
{
	terminal_t *term = NULL;

	list_foreach(terms, link, terminal_t, cur) {
		if (cur->dsid == (service_id_t) ipc_get_arg2(icall)) {
			term = cur;
			break;
		}
	}

	if (term == NULL) {
		async_answer_0(icall, ENOENT);
		return;
	}

	if (!atomic_flag_test_and_set(&term->refcnt))
		termui_set_cursor_visibility(term->termui, true);

	con_conn(icall, &term->srvs);
}

/** Start another terminal. */
static void terminal_new(ui_menu_entry_t *entry, void *arg)
{
	task_id_t id;

	(void) task_spawnl(&id, NULL, "/app/terminal", "/app/terminal", NULL);
}

/** Press Ctrl and a letter instead of the user. */
static void terminal_press_ctrl(terminal_t *term, keycode_t key)
{
	cons_event_t event = {
		.type = CEV_KEY,
		.ev.key = { .type = KEY_PRESS, .key = key,
		    .mods = KM_LCTRL | KM_LGUI }
	};

	fibril_mutex_lock(&term->mtx);
	terminal_queue_cons_event(term, &event);
	event.ev.key.type = KEY_RELEASE;
	terminal_queue_cons_event(term, &event);
	fibril_mutex_unlock(&term->mtx);
}

static void terminal_copy(ui_menu_entry_t *entry, void *arg)
{
	terminal_t *term = (terminal_t *) arg;
	bool selected;

	fibril_mutex_lock(&term->mtx);
	selected = term->selected;
	if (selected)
		(void) term_copy_selection(term);
	fibril_mutex_unlock(&term->mtx);
	if (!selected)
		terminal_press_ctrl(term, KC_C);
}

static void terminal_paste(ui_menu_entry_t *entry, void *arg)
{
	terminal_press_ctrl((terminal_t *) arg, KC_V);
}

/** Pass the selected entry to the program which runs in the terminal. */
static void terminal_menu_select(ui_menu_bar_t *mbar, void *arg, unsigned item)
{
	terminal_t *term = (terminal_t *) arg;
	cons_event_t event = { .type = CEV_MENU, .ev.menu = item };

	fibril_mutex_lock(&term->mtx);
	terminal_queue_cons_event(term, &event);
	fibril_mutex_unlock(&term->mtx);
}

static ui_menu_bar_cb_t terminal_menu_cb = {
	.select = terminal_menu_select
};

/** Create menus shown by the panel of the desktop.
 *
 * There is no menu bar in the window, it would take space from the text.
 */
static errno_t terminal_menu_create(terminal_t *term)
{
	static const struct {
		const char *caption;
		const char *shortcut;
		ui_menu_entry_cb_t cb;
	} entries[] = {
		{ "~N~ew Window", "", terminal_new },
		{ "~C~opy", "Ctrl-C", terminal_copy },
		{ "~P~aste", "Ctrl-V", terminal_paste }
	};
	ui_menu_bar_t *mbar;
	ui_menu_t *menu;
	ui_menu_entry_t *entry;
	errno_t rc;

	if (!ui_has_shared_menus(term->ui))
		return EOK;

	rc = ui_menu_bar_create(term->ui, term->window, &mbar);
	if (rc != EOK)
		return rc;

	rc = ui_menu_dd_create(mbar, "~S~hell", NULL, &menu);
	for (size_t i = 0; rc == EOK && i < ARRAY_SIZE(entries); i++) {
		if (i == 1)
			rc = ui_menu_dd_create(mbar, "~E~dit", NULL, &menu);
		if (rc != EOK)
			break;
		rc = ui_menu_entry_create(menu, entries[i].caption,
		    entries[i].shortcut, &entry);
		if (rc == EOK)
			ui_menu_entry_set_cb(entry, entries[i].cb, term);
	}
	if (rc == EOK) {
		ui_menu_bar_set_cb(mbar, &terminal_menu_cb, term);
		term->mbar = mbar;
	}
	return rc;
}

static errno_t term_init_window(terminal_t *term, const char *display_spec,
    gfx_coord_t width, gfx_coord_t height,
    gfx_coord_t min_width, gfx_coord_t min_height,
    terminal_flags_t flags)
{
	gfx_rect_t min_rect = { { 0, 0 }, { min_width, min_height } };
	gfx_rect_t wmin_rect;
	gfx_rect_t wrect;

	errno_t rc = ui_create(display_spec, &term->ui);
	if (rc != EOK) {
		printf("Error creating UI on %s.\n", display_spec);
		return rc;
	}

	ui_wnd_params_t wparams;
	ui_wnd_params_init(&wparams);
	wparams.caption = "Terminal";
	wparams.style |= ui_wds_maximize_btn | ui_wds_resizable;

	if ((flags & tf_topleft) != 0)
		wparams.placement = ui_wnd_place_top_left;

	if (ui_is_fullscreen(term->ui)) {
		wparams.placement = ui_wnd_place_full_screen;
		wparams.style &= ~ui_wds_decorated;
	}

	/* Compute wrect such that application area corresponds to rect. */
	ui_wdecor_rect_from_app(term->ui, wparams.style, &min_rect, &wrect);
	gfx_rect_rtranslate(&wrect.p0, &wrect, &wmin_rect);
	wparams.min_size = wmin_rect.p1;

	gfx_rect_t rect = { { 0, 0 }, { width, height } };
	ui_wdecor_rect_from_app(term->ui, wparams.style, &rect, &rect);
	term->off.x = -rect.p0.x;
	term->off.y = -rect.p0.y;
	gfx_rect_translate(&term->off, &rect, &wparams.rect);

	rc = ui_window_create(term->ui, &wparams, &term->window);
	if (rc != EOK)
		return rc;

	ui_window_set_cb(term->window, &terminal_window_cb, (void *) term);
	rc = terminal_menu_create(term);
	if (rc != EOK)
		return rc;

	rc = terminal_window_resize(term);
	if (rc != EOK)
		return rc;

	/* Show the window before the first text arrives */
	return ui_window_paint(term->window);
}

errno_t terminal_create(const char *display_spec, sysarg_t width,
    sysarg_t height, terminal_flags_t flags, const char *command,
    const char *arg,
    terminal_t **rterm)
{
	errno_t rc;

	terminal_t *term = calloc(1, sizeof(terminal_t));
	if (term == NULL) {
		printf("Out of memory.\n");
		return ENOMEM;
	}

	term->show_timer = fibril_timer_create(NULL);
	if (term->show_timer == NULL) {
		printf("Out of memory.\n");
		free(term);
		return ENOMEM;
	}

	link_initialize(&term->link);
	fibril_mutex_initialize(&term->mtx);
	atomic_flag_clear(&term->refcnt);

	fibril_mutex_initialize(&term->input_lock);
	fibril_condvar_initialize(&term->input_cv);
	list_initialize(&term->input);
	list_initialize(&term->input_waiters);
	term->char_remains_len = 0;

	term->default_bgcolor = termui_color_from_pixel(_basic_colors[COLOR_BLACK]);
	term->default_fgcolor = termui_color_from_pixel(DARK_TEXT);

	term->emphasis_bgcolor = termui_color_from_pixel(_basic_colors[COLOR_BLACK]);
	term->emphasis_fgcolor = termui_color_from_pixel(_basic_colors[COLOR_YELLOW | COLOR_BRIGHT]);

	term->selection_bgcolor = termui_color_from_pixel(DARK_SELECT);
	term->selection_fgcolor = termui_color_from_pixel(_basic_colors[COLOR_WHITE | COLOR_BRIGHT]);

	/*
	 * Load the font now. Otherwise text that arrives meanwhile would be
	 * drawn using the bitmap font.
	 */
	(void) toaru_glyph_get(toaru_font_mono, SMOOTH_FONT_SIZE, ' ');

	rc = term_init_window(term, display_spec, width, height,
	    MIN_WINDOW_COLS * FONT_WIDTH, MIN_WINDOW_ROWS * FONT_SCANLINES, flags);
	if (rc != EOK) {
		printf("Error creating window (%s).\n", str_error(rc));
		goto error;
	}

	term->termui = termui_create(term->w / FONT_WIDTH,
	    term->h / FONT_SCANLINES, SCROLLBACK_MAX_LINES);
	if (!term->termui) {
		printf("Error creating terminal UI.\n");
		rc = ENOMEM;
		goto error;
	}

	termui_set_refresh_cb(term->termui, termui_refresh_cb, term);
	termui_set_scroll_cb(term->termui, termui_scroll_cb, term);
	termui_set_update_cb(term->termui, termui_update_cb, term);

	async_set_fallback_port_handler(term_connection, NULL);
	con_srvs_init(&term->srvs);
	term->srvs.ops = &con_ops;
	term->srvs.sarg = term;

	rc = loc_server_register(NAME, &term->srv);
	if (rc != EOK) {
		printf("Error registering server.\n");
		rc = EIO;
		goto error;
	}

	char vc[LOC_NAME_MAXLEN + 1];
	snprintf(vc, LOC_NAME_MAXLEN, "%s/%" PRIu64, NAMESPACE,
	    task_get_id());

	rc = loc_service_register(term->srv, vc, fallback_port_id, &term->dsid);
	if (rc != EOK) {
		printf("Error registering service.\n");
		rc = EIO;
		goto error;
	}

	list_append(&term->link, &terms);
	rc = getterm(&term->wait, vc, command, arg);
	if (rc != EOK)
		goto error;

	term->wfid = fibril_create(terminal_wait_fibril, term);
	if (term->wfid == 0)
		goto error;

	fibril_add_ready(term->wfid);

	term->is_focused = true;

	termui_refresh_cb(term);

	*rterm = term;
	return EOK;
error:
	(void) fibril_timer_clear(term->show_timer);
	fibril_timer_destroy(term->show_timer);
	if (term->dsid != 0)
		loc_service_unregister(term->srv, term->dsid);
	if (term->srv != NULL)
		loc_server_unregister(term->srv);
	if (term->window != NULL)
		ui_window_destroy(term->window);
	if (term->ui != NULL)
		ui_destroy(term->ui);
	if (term->termui != NULL)
		termui_destroy(term->termui);
	free(term->dirty);
	free(term->shown_text);
	free(term);
	return rc;
}

static errno_t terminal_wait_fibril(void *arg)
{
	terminal_t *term = (terminal_t *)arg;
	task_exit_t texit;
	int retval;

	/*
	 * XXX There is no way to break the sleep if the task does not
	 * exit.
	 */
	(void) task_wait(&term->wait, &texit, &retval);
	ui_quit(term->ui);
	return EOK;
}

/** @}
 */
