/*
 * Copyright (c) 2011 Jiri Svoboda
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

/** @addtogroup libclui
 * @{
 */

#include <errno.h>
#include <io/style.h>
#include <macros.h>
#include <stdio.h>
#include <stdlib.h>
#include "../private/tinput.h"

/* A prompt and command, or a search string and its preview, plus labels. */
#define TI_CELLS (2 * INPUT_MAX_SIZE + 128)

enum {
	ti_normal = 0,
	/* Values 1 through 7 are indexed foreground colors. */
	ti_muted = 8,
	ti_selected,
	ti_emphasis
};

struct ti_frame {
	char32_t chars[TI_CELLS];
	uint8_t style[TI_CELLS];
	size_t length;
};

tinput_t *tinput_new(void)
{
	tinput_t *ti = calloc(1, sizeof(tinput_t));
	if (ti != NULL) {
		ti->console = console_init(stdin, stdout);
		if (!ti->console) {
			free(ti);
			return NULL;
		}
	}
	return ti;
}

/** Return the editor's console. Ownership stays with the editor. */
console_ctrl_t *tinput_console(tinput_t *ti)
{
	return ti->console;
}

void tinput_destroy(tinput_t *ti)
{
	if (!ti)
		return;
	ti_edit_reset(ti);
	tinput_history_clear(ti);
	console_done(ti->console);
	free(ti->killed);
	free(ti->prompt);
	free(ti);
}

errno_t tinput_set_prompt(tinput_t *ti, const char *prompt)
{
	char *copy = str_dup(prompt);
	if (!copy)
		return ENOMEM;
	free(ti->prompt);
	ti->prompt = copy;
	return EOK;
}

void tinput_set_compl_ops(tinput_t *ti, tinput_compl_ops_t *ops)
{
	ti->compl_ops = ops;
}

/** Pass NULL to disable colors. Never insert escape sequences into text. */
void tinput_set_highlighter(tinput_t *ti, console_color_t prompt_color,
    tinput_highlight_fn highlight)
{
	sysarg_t caps;
	ti->highlight = highlight;
	ti->prompt_color = prompt_color;
	ti->colors = highlight && console_get_color_cap(ti->console, &caps) == EOK &&
	    (caps & CONSOLE_CAP_INDEXED);
}

static void set_style(tinput_t *ti, uint8_t style)
{
	switch (style) {
	case ti_normal:
		console_set_style(ti->console, STYLE_NORMAL);
		break;
	case ti_selected:
		console_set_style(ti->console, STYLE_SELECTED);
		break;
	case ti_emphasis:
		console_set_style(ti->console, STYLE_EMPHASIS);
		break;
	case ti_muted:
		console_set_color(ti->console, COLOR_BLACK, COLOR_BLACK, CATTR_BRIGHT);
		break;
	default:
		console_set_color(ti->console, COLOR_BLACK, style, CATTR_BRIGHT);
		break;
	}
}

static void append(ti_frame_t *frame, const char *text, uint8_t style, size_t limit)
{
	size_t off = 0;
	while (frame->length < min(limit, TI_CELLS)) {
		char32_t c = str_decode(text, &off, STR_NO_LIMIT);
		if (!c)
			break;
		frame->chars[frame->length] = c < ' ' ? ' ' : c;
		frame->style[frame->length++] = style;
	}
}

static size_t render_search(tinput_t *ti, ti_frame_t *f)
{
	ti_search_t *s = &ti->search;
	append(f, s->match ? "search: " : "no match: ",
	    ti->colors ? (s->match ? COLOR_CYAN : COLOR_RED) : ti_normal, TI_CELLS);
	append(f, s->query, ti_normal, TI_CELLS);
	size_t caret = f->length;
	if (s->match) {
		const char *line = ti->history[s->match];
		append(f, "  >  ", ti->colors ? COLOR_YELLOW : ti_normal, TI_CELLS);
		size_t start = f->length;
		append(f, line, ti_normal, TI_CELLS);
		if (s->bytes) {
			const char *hit = str_str(line, s->query);
			size_t offset = str_nlength(line, hit - line);
			memset(f->style + start + offset, ti_selected, str_length(s->query));
		}
	}
	return caret;
}

/** Show one page of alternatives below the input, without filling scrollback. */
static void render_menu(tinput_t *ti, ti_frame_t *f)
{
	ti_completions_t *list = &ti->compl;
	size_t cols = ti->con_cols;
	size_t next = f->length + cols - (ti->origin + f->length) % cols;
	size_t end = min(next + cols - 1, TI_CELLS);
	if (end >= cols * ti->con_rows || next >= end)
		return;
	while (f->length < next) {
		f->chars[f->length] = ' ';
		f->style[f->length++] = ti_normal;
	}
	char label[48];
	if (list->index)
		snprintf(label, sizeof(label), "[%zu/%zu] ", list->index, list->count);
	else
		snprintf(label, sizeof(label), "[%zu] ", list->count);
	append(f, label, ti->colors ? COLOR_CYAN : ti_normal, end);

	size_t index = list->index ? list->index - 1 : 0;
	for (size_t i = 0; i < list->count && f->length < end; i++) {
		const char *item = list->items[(index + i) % list->count];
		if (i && f->length + str_length(item) > end)
			break;
		append(f, item, !i && list->index ? ti_selected : ti_normal, end);
		append(f, "  ", ti_normal, end);
	}
}

static size_t render_line(tinput_t *ti, ti_frame_t *f)
{
	uint8_t prompt = ti->shell ? ti_normal : ti_emphasis;
	if (ti->colors)
		prompt = ti->prompt_color;
	append(f, ti->prompt ? ti->prompt : "", prompt, INPUT_MAX_SIZE);
	ti->text_start = f->length;
	memcpy(f->chars + f->length, ti->buffer, ti->nc * sizeof(char32_t));
	uint8_t *style = f->style + f->length;
	memset(style, ti_normal, ti->nc);
	if (ti->colors)
		ti->highlight(ti->buffer, style);
	if (!ti->done) {
		size_t a = min(ti->pos, ti->sel_start);
		size_t b = max(ti->pos, ti->sel_start);
		memset(style + a, ti_selected, b - a);
	}
	f->length += ti->nc;
	const char *hint = ti_hint(ti);
	if (hint)
		append(f, hint, ti_muted, TI_CELLS);
	if (ti->compl.count)
		render_menu(ti, f);
	if (ti->cancelled)
		append(f, "^C", ti->colors ? COLOR_RED : ti_normal, TI_CELLS);
	return ti->done ? f->length : ti->text_start + ti->pos;
}

static void position(tinput_t *ti, size_t offset)
{
	size_t p = ti->origin + offset;
	console_set_pos(ti->console, p % ti->con_cols, p / ti->con_cols);
}

/** Paint only changed cells. A small or resized window scrolls the view,
 * never the editor buffer. Keep one cell available for the caret.
 */
static void redraw(tinput_t *ti)
{
	ti_frame_t *old = ti->frame;
	ti_frame_t *f = old + 1;
	f->length = 0;
	size_t caret = ti->search.active ? render_search(ti, f) : render_line(ti, f);
	size_t screen = ti->con_cols * ti->con_rows;
	size_t capacity = screen - ti->origin % ti->con_cols - 1;
	ti->first = caret > capacity ? caret - capacity : 0;
	ti->caret = caret - ti->first;
	f->length = min(f->length - ti->first, capacity);
	char32_t *chars = f->chars + ti->first;
	uint8_t *style = f->style + ti->first;

	size_t start = 0;
	size_t end = max(old->length, f->length);
	while (start < min(old->length, f->length) &&
	    chars[start] == old->chars[start] && style[start] == old->style[start])
		start++;
	if (old->length == f->length) {
		while (end > start && chars[end - 1] == old->chars[end - 1] &&
		    style[end - 1] == old->style[end - 1])
			end--;
	}

	if (start < end) {
		position(ti, start);
		uint8_t current = ti_normal;
		for (size_t i = start; i < end; i++) {
			uint8_t color = i < f->length ? style[i] : ti_normal;
			if (color != current) {
				console_flush(ti->console);
				set_style(ti, color);
				current = color;
			}
			putuchar(i < f->length ? chars[i] : ' ');
		}
		console_flush(ti->console);
		if (current != ti_normal)
			set_style(ti, ti_normal);

		/* Automatic wrapping may have scrolled the console. */
		size_t row = (ti->origin + end) / ti->con_cols;
		if (row >= ti->con_rows)
			ti->origin -= (row + 1 - ti->con_rows) * ti->con_cols;
		memcpy(old->chars, chars, f->length * sizeof(char32_t));
		memcpy(old->style, style, f->length);
		old->length = f->length;
	}
	position(ti, ti->caret);
}

static errno_t update_size(tinput_t *ti)
{
	sysarg_t x, y;
	if (console_get_size(ti->console, &ti->con_cols, &ti->con_rows) != EOK ||
	    !ti->con_cols || !ti->con_rows ||
	    console_get_pos(ti->console, &x, &y) != EOK)
		return EIO;

	size_t cursor = y * ti->con_cols + x;
	ti->origin = cursor >= ti->caret ? cursor - ti->caret : 0;
	/* On resize the terminal reflows existing content around the caret. */
	ti->frame->length = min(ti->frame->length,
	    ti->con_cols * ti->con_rows - ti->origin - 1);
	for (size_t i = 0; i < ti->frame->length; i++)
		ti->frame->chars[i] = 0;
	return EOK;
}

static errno_t read_events(tinput_t *ti)
{
	console_flush(ti->console);
	set_style(ti, ti_normal);
	ti->caret = 0;
	if (update_size(ti) != EOK)
		return EIO;
	redraw(ti);

	while (!ti->done) {
		cons_event_t ev;
		if (console_get_event(ti->console, &ev) != EOK)
			return EIO;
		switch (ev.type) {
		case CEV_KEY:
			if (ev.ev.key.key == KC_LSHIFT)
				ti->lshift_held = ev.ev.key.type == KEY_PRESS;
			if (ev.ev.key.key == KC_RSHIFT)
				ti->rshift_held = ev.ev.key.type == KEY_PRESS;
			if (ev.ev.key.type != KEY_PRESS)
				continue;
			ti_key_press(ti, &ev.ev.key);
			break;
		case CEV_POS:
			if (ev.ev.pos.type != POS_PRESS || ti->search.active)
				continue;
			ti_complete_end(ti, false);
			size_t p = ev.ev.pos.vpos * ti->con_cols + ev.ev.pos.hpos + ti->first;
			size_t base = ti->origin + ti->text_start;
			ti_move(ti, p > base ? p - base : 0,
			    ti->lshift_held || ti->rshift_held);
			break;
		case CEV_MENU:
			continue;
		case CEV_RESIZE:
			if (update_size(ti) != EOK)
				return EIO;
			break;
		}
		if (ti->clear) {
			console_clear(ti->console);
			ti->origin = ti->frame->length = 0;
			ti->clear = false;
		}
		redraw(ti);
	}
	return ti->exit_clui ? ENOENT : EOK;
}

/** Read one line, initially selecting the supplied text. */
errno_t tinput_read_i(tinput_t *ti, const char *istr, char **dstr)
{
	ti_edit_reset(ti);
	ti_set_line(ti, istr);
	ti->sel_start = 0;
	ti->frame = calloc(2, sizeof(ti_frame_t));
	if (ti->frame == NULL)
		return ENOMEM;
	errno_t rc = read_events(ti);
	free(ti->frame);
	ti->frame = NULL;
	if (rc != EOK)
		return rc;

	putchar('\n');
	char *str = ti->cancelled ? str_dup("") : wstr_to_astr(ti->buffer);
	if (str == NULL)
		return ENOMEM;
	(void) tinput_history_append(ti, str);
	*dstr = str;
	return EOK;
}

errno_t tinput_read(tinput_t *ti, char **dstr)
{
	return tinput_read_i(ti, "", dstr);
}

/** @}
 */
