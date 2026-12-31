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

#include <clipboard.h>
#include <errno.h>
#include <macros.h>
#include <stdlib.h>
#include "../private/tinput.h"

/** Enable the shell key bindings. Other clients retain e.g. Ctrl-A to select. */
void tinput_set_shell_mode(tinput_t *ti)
{
	ti->shell = true;
}

size_t tinput_history_size(const tinput_t *ti)
{
	return ti->hnum;
}

/** Return a borrowed history entry, numbered from one, oldest first. */
const char *tinput_history_get(const tinput_t *ti, size_t index)
{
	if (index == 0 || index > ti->hnum)
		return NULL;
	return ti->history[ti->hnum - index + 1];
}

void tinput_history_clear(tinput_t *ti)
{
	while (ti->hnum > 0)
		free(ti->history[ti->hnum--]);
	ti->hpos = 0;
	ti->search.active = false;
}

errno_t tinput_history_append(tinput_t *ti, const char *str)
{
	size_t limit = ti->shell ? TI_HISTORY_SIZE : HISTORY_LEN;
	const char *p = str;

	while (*p == ' ')
		p++;
	if (*p == '\0' || (ti->hnum && str_cmp(ti->history[1], str) == 0))
		return EOK;

	/* Imported commands must fit in the editor and occupy a single line. */
	if (str_length(str) > INPUT_MAX_SIZE)
		return EOVERFLOW;
	for (p = str; *p; p++) {
		if ((unsigned char) *p < ' ' || *p == 127)
			return EINVAL;
	}

	char *copy = str_dup(str);
	if (copy == NULL)
		return ENOMEM;
	if (ti->hnum == limit)
		free(ti->history[ti->hnum]);
	else
		ti->hnum++;
	memmove(ti->history + 2, ti->history + 1,
	    (ti->hnum - 1) * sizeof(char *));
	ti->history[1] = copy;
	return EOK;
}

void ti_set_line(tinput_t *ti, const char *str)
{
	str_to_wstr(ti->buffer, INPUT_MAX_SIZE + 1, str);
	ti->nc = wstr_length(ti->buffer);
	ti->pos = ti->sel_start = ti->nc;
}

bool ti_snapshot(tinput_t *ti, ti_snapshot_t *s)
{
	char *str = wstr_to_astr(ti->buffer);
	if (str == NULL)
		return false;

	free(s->str);
	*s = (ti_snapshot_t) { str, ti->pos, ti->sel_start };
	return true;
}

void ti_restore(tinput_t *ti, const ti_snapshot_t *s)
{
	ti_set_line(ti, s->str);
	ti->pos = s->pos;
	ti->sel_start = s->mark;
}

static void stack_clear(ti_stack_t *stack)
{
	while (stack->count)
		free(stack->items[--stack->count].str);
}

static bool stack_push(tinput_t *ti, ti_stack_t *stack)
{
	ti_snapshot_t s = { 0 };
	if (!ti_snapshot(ti, &s))
		return false;
	if (stack->count == TI_UNDO_SIZE) {
		free(stack->items[0].str);
		memmove(stack->items, stack->items + 1,
		    --stack->count * sizeof(s));
	}
	stack->items[stack->count++] = s;
	return true;
}

void ti_checkpoint(tinput_t *ti)
{
	if (ti->shell) {
		stack_push(ti, &ti->undo);
		stack_clear(&ti->redo);
	}
}

static void undo(tinput_t *ti, ti_stack_t *from, ti_stack_t *to)
{
	if (!from->count || !stack_push(ti, to))
		return;
	ti_snapshot_t *s = &from->items[--from->count];
	ti_restore(ti, s);
	free(s->str);
	ti->hpos = 0;
}

void ti_edit_reset(tinput_t *ti)
{
	ti_complete_end(ti, false);
	stack_clear(&ti->undo);
	stack_clear(&ti->redo);
	free(ti->draft.str);
	ti->draft.str = NULL;
	ti->hpos = 0;
	ti->search.active = false;
	ti->typing = false;
	ti->done = ti->exit_clui = ti->cancelled = ti->clear = false;
}

static void history_seek(tinput_t *ti, int dir, bool prefix)
{
	if (!ti->hpos && (dir < 0 || !ti_snapshot(ti, &ti->draft)))
		return;

	size_t len = prefix ? ti->draft.pos : 0;
	size_t i = ti->hpos;
	while (true) {
		i += dir;
		if (i > ti->hnum)
			return;
		if (!i) {
			ti_restore(ti, &ti->draft);
			break;
		}
		if (str_lcmp(ti->history[i], ti->draft.str, len) == 0) {
			ti_set_line(ti, ti->history[i]);
			break;
		}
	}
	ti->hpos = i;
}

/** A suggestion is never part of the command until explicitly accepted. */
const char *ti_hint(tinput_t *ti)
{
	if (!ti->shell || !ti->colors || !ti->nc || ti->pos != ti->nc ||
	    ti->sel_start != ti->pos || ti->compl.count || ti->search.active ||
	    ti->done || ti->hpos)
		return NULL;

	for (size_t i = 1; i <= ti->hnum; i++) {
		size_t off = 0;
		size_t j = 0;
		while (j < ti->nc && str_decode(ti->history[i], &off,
		    STR_NO_LIMIT) == ti->buffer[j])
			j++;
		if (j == ti->nc && ti->history[i][off])
			return ti->history[i] + off;
	}
	return NULL;
}

static void search_find(tinput_t *ti, int dir, bool restart)
{
	ti_search_t *s = &ti->search;
	if (restart)
		s->match = 0;
	size_t i = s->match;
	while ((dir > 0 && i < ti->hnum) || (dir < 0 && i > 1)) {
		i += dir;
		if (!s->bytes || str_str(ti->history[i], s->query)) {
			s->match = i;
			return;
		}
	}
}

/** The query and the preview leave the original text and selection intact. */
static bool search_key(tinput_t *ti, keycode_t key, bool ctrl, char32_t c)
{
	ti_search_t *s = &ti->search;
	if (key == KC_ESCAPE || (ctrl && (key == KC_G || key == KC_C))) {
		s->active = false;
	} else if (key == KC_UP || (ctrl && key == KC_R)) {
		search_find(ti, 1, false);
	} else if (key == KC_DOWN || (ctrl && key == KC_S)) {
		search_find(ti, -1, false);
	} else if (key == KC_BACKSPACE || (ctrl && key == KC_U)) {
		if (key == KC_U)
			s->bytes = 0;
		else
			str_decode_reverse(s->query, &s->bytes, sizeof(s->query));
		s->query[s->bytes] = '\0';
		search_find(ti, 1, true);
	} else if (c) {
		if (str_length(s->query) < INPUT_MAX_SIZE &&
		    chr_encode(c, s->query, &s->bytes, sizeof(s->query) - 1) == EOK) {
			s->query[s->bytes] = '\0';
			search_find(ti, 1, true);
		}
	} else if (key == KC_ENTER || key == KC_NENTER || key == KC_TAB ||
	    key == KC_LEFT || key == KC_RIGHT || key == KC_HOME ||
	    key == KC_END || (ctrl && (key == KC_A || key == KC_E))) {
		if (!s->match)
			return true;
		ti_checkpoint(ti);
		ti_set_line(ti, ti->history[s->match]);
		ti->hpos = 0;
		s->active = false;
		return key == KC_TAB || key == KC_RIGHT;
	} else if (ctrl && key == KC_L) {
		ti->clear = true;
	}
	return true;
}

void ti_move(tinput_t *ti, size_t pos, bool select)
{
	ti->pos = min(ti->nc, pos);
	if (!select)
		ti->sel_start = ti->pos;
	ti->typing = false;
}

static size_t word_pos(tinput_t *ti, bool right)
{
	size_t pos = ti->pos;
	if (right) {
		while (pos < ti->nc && ti->buffer[pos] != ' ')
			pos++;
		while (pos < ti->nc && ti->buffer[pos] == ' ')
			pos++;
	} else {
		while (pos && ti->buffer[pos - 1] == ' ')
			pos--;
		while (pos && ti->buffer[pos - 1] != ' ')
			pos--;
	}
	return pos;
}

static char *copy_range(tinput_t *ti, size_t a, size_t b)
{
	char32_t save = ti->buffer[b];
	ti->buffer[b] = 0;
	char *text = wstr_to_astr(ti->buffer + a);
	ti->buffer[b] = save;
	return text;
}

/** Replace a character range atomically, including its terminating NUL. */
static void replace(tinput_t *ti, size_t a, size_t b, const char *str)
{
	size_t len = str_length(str);
	if (len > INPUT_MAX_SIZE - (ti->nc - (b - a)) || (!len && a == b))
		return;
	if (!ti->typing)
		ti_checkpoint(ti);

	memmove(ti->buffer + a + len, ti->buffer + b,
	    (ti->nc - b + 1) * sizeof(char32_t));
	size_t off = 0;
	for (size_t i = 0; i < len; i++) {
		char32_t c = str_decode(str, &off, STR_NO_LIMIT);
		ti->buffer[a + i] = c < ' ' || c == 127 ? ' ' : c;
	}
	ti->nc = ti->nc - (b - a) + len;
	ti->pos = ti->sel_start = a + len;
}

static void kill_range(tinput_t *ti, size_t a, size_t b)
{
	if (a == b)
		return;
	char *text = copy_range(ti, a, b);
	if (text == NULL)
		return;
	free(ti->killed);
	ti->killed = text;
	replace(ti, a, b, "");
}

static void transpose(tinput_t *ti)
{
	if (ti->nc < 2 || !ti->pos || ti->sel_start != ti->pos)
		return;
	ti_checkpoint(ti);
	size_t i = min(ti->pos, ti->nc - 1);
	char32_t c = ti->buffer[i];
	ti->buffer[i] = ti->buffer[i - 1];
	ti->buffer[i - 1] = c;
	ti_move(ti, i + 1, false);
}

void ti_key_press(tinput_t *ti, const kbd_event_t *ev)
{
	keycode_t key = ev->key;
	bool shift = (ev->mods & KM_SHIFT) != 0;
	bool ctrl = (ev->mods & KM_CTRL) != 0;
	bool alt = (ev->mods & KM_ALT) != 0;
	bool selected = ti->pos != ti->sel_start;
	size_t a = min(ti->pos, ti->sel_start);
	size_t b = max(ti->pos, ti->sel_start);

	/* Modifier presses must not dismiss a search or completion list. */
	if (key == KC_LCTRL || key == KC_RCTRL || key == KC_LALT ||
	    key == KC_RALT || key == KC_LSHIFT || key == KC_RSHIFT ||
	    key == KC_LGUI || key == KC_RGUI)
		return;

	/* AltGr generates printable characters on e.g. Italian keyboards. */
	char32_t c = ev->c >= ' ' && ev->c != 127 &&
	    ((!ctrl && !alt) || (ev->mods & KM_RALT)) ? ev->c : 0;
	if (!c)
		ti->typing = false;

	if (ti->search.active && search_key(ti, key, ctrl, c))
		return;
	if (key == KC_TAB || (ctrl && key == KC_SPACE && ti->shell) ||
	    (ti->compl.count && (key == KC_UP || key == KC_DOWN))) {
		ti_complete(ti, shift || key == KC_UP || (ctrl && key == KC_TAB));
		return;
	}
	if (ti->compl.count) {
		bool cancel = key == KC_ESCAPE || (ctrl && key == KC_G);
		ti_complete_end(ti, cancel);
		if (cancel)
			return;
	}

	if (c) {
		char text[STR_BOUNDS(1) + 1] = { 0 };
		size_t off = 0;
		if (chr_encode(c, text, &off, sizeof(text) - 1) == EOK) {
			replace(ti, a, b, text);
			ti->typing = true;
		}
		return;
	}

	if (ctrl && !alt) {
		if (key == KC_A && (!ti->shell || shift ||
		    (ev->mods & KM_GUI) != 0)) {
			ti->sel_start = 0;
			ti->pos = ti->nc;
			return;
		}
		if (key == KC_X || key == KC_C) {
			if (selected) {
				char *text = copy_range(ti, a, b);
				if (text && clipboard_put_str(text) == EOK && key == KC_X)
					replace(ti, a, b, "");
				free(text);
			} else if (ti->shell && key == KC_C && !shift &&
			    (ev->mods & KM_GUI) == 0) {
				ti->cancelled = ti->done = true;
			}
			return;
		}
		if (key == KC_V) {
			char *text;
			if (clipboard_get_str(&text) == EOK && text != NULL) {
				replace(ti, a, b, text);
				free(text);
			}
			return;
		}
		if (key == KC_Q) {
			ti->exit_clui = ti->done = true;
			return;
		}
	}

	if (ti->shell && ctrl && !alt) {
		switch (key) {
		case KC_R:
			ti->search = (ti_search_t) { .active = true };
			search_find(ti, 1, true);
			return;
		case KC_P:
		case KC_N:
			history_seek(ti, key == KC_P ? 1 : -1, false);
			return;
		case KC_A:
		case KC_E:
			ti_move(ti, key == KC_A ? 0 : ti->nc, shift);
			return;
		case KC_B:
		case KC_F:
			key = key == KC_B ? KC_LEFT : KC_RIGHT;
			ctrl = false;
			break;
		case KC_L:
			ti->clear = true;
			return;
		case KC_U:
		case KC_K:
		case KC_W:
		case KC_BACKSPACE:
		case KC_DELETE:
			if (selected)
				kill_range(ti, a, b);
			else if (key == KC_K || key == KC_DELETE)
				kill_range(ti, b, key == KC_K ? ti->nc : word_pos(ti, true));
			else
				kill_range(ti, key == KC_U ? 0 : word_pos(ti, false), a);
			return;
		case KC_Y:
			if (ti->killed)
				replace(ti, a, b, ti->killed);
			return;
		case KC_T:
			transpose(ti);
			return;
		case KC_Z:
			if (shift)
				undo(ti, &ti->redo, &ti->undo);
			else
				undo(ti, &ti->undo, &ti->redo);
			return;
		case KC_D:
			if (ti->nc == 0) {
				ti->exit_clui = ti->done = true;
				return;
			}
			key = KC_DELETE;
			ctrl = false;
			break;
		default:
			break;
		}
	}

	if (alt) {
		if (!ti->shell || ctrl)
			return;
		if (key == KC_D) {
			kill_range(ti, a, selected ? b : word_pos(ti, true));
			return;
		}
		if (key == KC_B)
			key = KC_LEFT;
		if (key == KC_F)
			key = KC_RIGHT;
		if (key != KC_LEFT && key != KC_RIGHT)
			return;
	}

	switch (key) {
	case KC_LEFT:
	case KC_RIGHT:
		if (ctrl || alt) {
			ti_move(ti, word_pos(ti, key == KC_RIGHT), shift);
		} else if (key == KC_LEFT) {
			ti_move(ti, ti->pos ? ti->pos - 1 : 0, shift);
		} else {
			const char *hint = shift ? NULL : ti_hint(ti);
			if (hint)
				replace(ti, ti->nc, ti->nc, hint);
			else
				ti_move(ti, ti->pos + 1, shift);
		}
		break;
	case KC_UP:
	case KC_DOWN:
		if (!shift && !ctrl)
			history_seek(ti, key == KC_UP ? 1 : -1, ti->shell);
		else if (key == KC_UP && ti->pos >= ti->con_cols)
			ti_move(ti, ti->pos - ti->con_cols, shift);
		else if (key == KC_DOWN && ti->pos + ti->con_cols <= ti->nc)
			ti_move(ti, ti->pos + ti->con_cols, shift);
		break;
	case KC_HOME:
	case KC_END:
		ti_move(ti, key == KC_HOME ? 0 : ti->nc, shift);
		break;
	case KC_ENTER:
	case KC_NENTER:
		if (!ctrl && !shift)
			ti->done = true;
		break;
	case KC_BACKSPACE:
		if (!ctrl)
			replace(ti, selected || !a ? a : a - 1, b, "");
		break;
	case KC_DELETE:
		if (!ctrl)
			replace(ti, a, selected || b == ti->nc ? b : b + 1, "");
		break;
	case KC_ESCAPE:
		if (selected)
			ti->sel_start = ti->pos;
		else if (ti->hpos) {
			ti_restore(ti, &ti->draft);
			ti->hpos = 0;
		}
		break;
	default:
		break;
	}
}

/** @}
 */
