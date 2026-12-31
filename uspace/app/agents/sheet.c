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
 * @file Window of the prompt with results of searching
 *
 * It appears above the prompt when the user clicks on it or presses Alt-Space
 * and disappears when it is not needed. Only the part with results is drawn,
 * the rest of the window is transparent and the mouse goes through it.
 */

#include <deskcfg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <toaru/helenos.h>
#include <toaru/kbd.h>
#include "agent.h"
#include "search.h"
#include "sheet.h"
#include "ui.h"

enum {
	max_results = 8,
	max_windows = 32,
	row_h = 46,
	head_h = 28,
	sheet_h = max_results * row_h + head_h + prompt_h + 16,
	slider_w = 150,
	button_w = 84
};

static yutani_t *yctx;
static yutani_window_t *window;
static gfx_context_t *ctx;
static field_t field;
static found_t results[max_results];
static int nresults;
static int selected;
/** Version of the index the results are from */
static unsigned version;
/** Row whose slider is being moved or -1 */
static int sliding = -1;
/** The mouse is above the button */
static bool on_button;
static search_window_t windows[max_windows];
static int nwindows;

bool sheet_visible(void)
{
	return window != NULL;
}

static bool is_empty(void)
{
	return field.len == 0;
}

static void find(void)
{
	nresults = search_find(field.text, windows, nwindows, results,
	    max_results);
	version = search_version;
	sliding = -1;
	if (selected >= nresults)
		selected = nresults > 0 ? nresults - 1 : 0;
	search_load(results, nresults);
}

static void text_changed(void)
{
	selected = 0;
	find();
}

static void sheet_close(void)
{
	if (window == NULL)
		return;
	yutani_close(yctx, window);
	release_graphics_yutani(ctx);
	window = NULL;
	ctx = NULL;
	field_clear(&field);
}

/** Show the sheet.
 *
 * @param text Text for the field or @c NULL
 */
void sheet_open(yutani_t *y, const char *text)
{
	struct toaru_wm_window list[max_windows];

	yctx = y;
	if (window == NULL) {
		/* Before our window becomes the first one */
		nwindows = toaru_wm_list(list, max_windows);
		for (int i = 0; i < nwindows; i++) {
			windows[i].id = list[i].id;
			snprintf(windows[i].title, sizeof(windows[i].title),
			    "%s", list[i].title);
		}
		window = yutani_window_create(yctx, prompt_w, sheet_h);
		yutani_set_stack(yctx, window, YUTANI_ZORDER_OVERLAY);
		yutani_window_move(yctx, window, ((int) yctx->display_width -
		    prompt_w) / 2, (int) yctx->display_height - prompt_gap -
		    sheet_h);
		ctx = init_graphics_yutani_double_buffer(window);
		window->focused = 1;
		on_button = false;
		search_refresh();
	}
	if (text != NULL) {
		field_clear(&field);
		field_insert(&field, text);
	}
	text_changed();
}

void sheet_toggle(yutani_t *y)
{
	if (window != NULL)
		sheet_close();
	else
		sheet_open(y, NULL);
}

static void set_number(found_t *item, long number)
{
	char text[24];

	if (number < item->min)
		number = item->min;
	if (number > item->max)
		number = item->max;
	if (item->known && number == item->number)
		return;
	item->number = number;
	item->known = true;
	snprintf(text, sizeof(text), "%ld", number);
	search_set(item->setting, text);
}

/** Do what the user has chosen. */
static void run(int index)
{
	found_t item;
	char command[512];

	if (index < 0 || index >= nresults)
		return;
	/* Closing of the window forgets everything */
	item = results[index];

	switch (item.type) {
	case found_switch:
		if (!item.known)
			return;
		search_used(&item);
		results[index].number = !item.number;
		search_set(item.setting, item.number ? "false" : "true");
		return;
	case found_choice:
		search_used(&item);
		search_set(item.setting, item.value);
		return;
	case found_number:
		if (item.wanted) {
			char text[24];

			search_used(&item);
			snprintf(text, sizeof(text), "%ld", item.number);
			search_set(item.setting, text);
			return;
		}
		break;
	case found_ask: {
		char *text = strdup(field.text);

		sheet_close();
		if (text != NULL && !ask(text))
			show_accounts();
		free(text);
		return;
	}
	case found_result:
		(void) search_copy(item.value);
		sheet_close();
		return;
	case found_window:
		sheet_close();
		toaru_wm_activate(item.window);
		return;
	case found_arrange:
		search_used(&item);
		sheet_close();
		toaru_wm_arrange();
		return;
	case found_minimize:
		search_used(&item);
		for (int i = 0; i < nwindows; i++)
			toaru_wm_minimize(windows[i].id);
		sheet_close();
		return;
	default:
		break;
	}
	search_used(&item);
	sheet_close();
	deskcfg_resolve(item.command, command, sizeof(command));
	(void) toaru_run(command);
}

static const char *button_label(void)
{
	const found_t *item = &results[selected];

	if (nresults == 0)
		return "Open";
	switch (item->type) {
	case found_switch:
		return item->known && item->number ? "Turn off" : "Turn on";
	case found_choice:
		return "Apply";
	case found_number:
		return item->wanted ? "Apply" : "Open";
	case found_ask:
		return account_any() ? "Ask" : "Connect";
	case found_result:
		return "Copy";
	case found_window:
		return "Switch";
	case found_arrange:
		return "Arrange";
	case found_minimize:
		return "Show";
	default:
		return "Open";
	}
}

/*
 * Drawing
 */

/** Get height of the visible part. */
static int visible_height(void)
{
	return prompt_h + (nresults > 0 ? nresults * row_h + 14 +
	    (is_empty() ? head_h : 0) : 0);
}

static int rows_top(void)
{
	return sheet_h - visible_height() + 8 + (is_empty() ? head_h : 0);
}

static int slider_left(void)
{
	return prompt_w - 28 - slider_w;
}

static void draw_switch(int x, int y, bool on)
{
	uint32_t color = on ? COLOR(ACCENT) : COLOR(BUTTON_TOP);

	toaru_vec_box(ctx, x, y, 38, 20, 10, color, color);
	toaru_vec_outline(ctx, x + 0.5f, y + 0.5f, 37, 19, 9.5f, 1, on ?
	    COLOR(ACCENT) : COLOR(BORDER));
	toaru_vec_box(ctx, on ? x + 21 : x + 3, y + 3, 14, 14, 7, on ?
	    COLOR(ACCENT_TEXT) : COLOR(TEXT_DIM), on ? COLOR(ACCENT_TEXT) :
	    COLOR(TEXT_DIM));
}

static void draw_slider(const found_t *item, int y)
{
	int x = slider_left();
	long range = item->max > item->min ? item->max - item->min : 1;
	int pos = (item->number - item->min) * slider_w / range;
	char text[32];

	snprintf(text, sizeof(text), "%ld%s", item->number, item->unit);
	(void) toaru_text_draw(ctx, toaru_font_sans, 12, x - 14 -
	    toaru_text_width(toaru_font_sans, 12, text, -1), y + 4, text, -1,
	    COLOR(TEXT_DIM));
	toaru_vec_box(ctx, x, y - 2, slider_w, 4, 2, COLOR(BORDER),
	    COLOR(BORDER));
	if (pos > 0) {
		toaru_vec_box(ctx, x, y - 2, pos, 4, 2, COLOR(ACCENT),
		    COLOR(ACCENT));
	}
	toaru_vec_box(ctx, x + pos - 7, y - 7, 14, 14, 7, COLOR(ACCENT),
	    COLOR(ACCENT));
}

static void draw_row(int index, int y)
{
	const found_t *item = &results[index];
	bool on = index == selected;
	int right = prompt_w - 24;

	if (on) {
		toaru_vec_box(ctx, 8, y, prompt_w - 16, row_h - 2, 7,
		    COLOR(SELECT), COLOR(SELECT));
		toaru_vec_box(ctx, 8, y + 12, 3, row_h - 26, 1.5f,
		    COLOR(ACCENT), COLOR(ACCENT));
	}
	(void) toaru_vec_icon(ctx, item->icon, 23, y + 11, 22, item->type ==
	    found_ask ? COLOR(ACCENT) : COLOR(TEXT));

	if (item->type == found_switch && item->known) {
		draw_switch(prompt_w - 62, y + 12, item->number != 0);
		right = prompt_w - 76;
	} else if (item->type == found_number && !item->wanted && item->known) {
		draw_slider(item, y + row_h / 2 - 1);
		right = slider_left() - 60;
	} else if (item->type == found_choice && item->known && item->number) {
		(void) toaru_vec_icon(ctx, "check", prompt_w - 46, y + 13, 18,
		    COLOR(ACCENT));
		right = prompt_w - 60;
	}
	toaru_text_draw_fit(ctx, toaru_font_sans, 14, 60, y + 19, right - 60,
	    item->title, on ? COLOR(SELECT_TEXT) : COLOR(TEXT));
	toaru_text_draw_fit(ctx, toaru_font_sans, 12, 60, y + 36, right - 60,
	    item->text, COLOR(TEXT_DIM));
}

void sheet_draw(void)
{
	int height, top, y;
	const char *label;
	int x;

	if (window == NULL)
		return;
	if (version != search_version)
		find();
	search_values(results, nresults);

	height = visible_height();
	top = sheet_h - height;
	draw_fill(ctx, rgba(0, 0, 0, 0));
	toaru_vec_box(ctx, 0.5f, top + 0.5f, prompt_w - 1, height - 1, 12,
	    COLOR(TITLE), COLOR(PANEL));
	toaru_vec_outline(ctx, 0.5f, top + 0.5f, prompt_w - 1, height - 1, 12, 1,
	    COLOR(BORDER));
	if (is_empty() && nresults > 0) {
		(void) toaru_text_draw(ctx, toaru_font_sans, 12, 20, top + 25,
		    "Suggested", -1, COLOR(TEXT_DIM));
	}
	y = rows_top();
	for (int i = 0; i < nresults; i++, y += row_h)
		draw_row(i, y);

	/* The field is where the prompt is */
	y = sheet_h - prompt_h;
	if (nresults > 0) {
		draw_rectangle(ctx, 1, y, prompt_w - 2, 1, COLOR(BORDER));
	}
	(void) toaru_vec_icon(ctx, "star", 16, y + 13, 22, COLOR(ACCENT));
	draw_rectangle(ctx, 52, y + 12, 1, prompt_h - 24, COLOR(BORDER));
	field_draw(ctx, &field, 66, y + 29, prompt_w - 66 - button_w - 24,
	    "Search, or ask an agent", true);

	label = button_label();
	x = prompt_w - button_w - 10;
	toaru_vec_box(ctx, x, y + 9, button_w, 30, 6, on_button ?
	    COLOR(ACCENT_TOP) : COLOR(ACCENT), COLOR(ACCENT_BOTTOM));
	(void) toaru_text_draw(ctx, toaru_font_sans, 13, x + (button_w -
	    toaru_text_width(toaru_font_sans, 13, label, -1)) / 2, y + 29,
	    label, -1, COLOR(ACCENT_TEXT));

	flip(ctx);
	yutani_flip(yctx, window);
}

/*
 * Events
 */

/** Process a key.
 *
 * @return @c true if something visible has changed
 */
bool sheet_key(key_event_t *ke)
{
	const unsigned ctrl = KEY_MOD_LEFT_CTRL | KEY_MOD_RIGHT_CTRL;
	bool changed;

	if (ke->action != KEY_ACTION_DOWN)
		return false;
	switch (ke->keycode) {
	case '\n':
		if ((ke->modifiers & ctrl) != 0 && !is_empty()) {
			/* The agent whatever is selected */
			for (int i = 0; i < nresults; i++) {
				if (results[i].type == found_ask) {
					run(i);
					return true;
				}
			}
		}
		run(selected);
		return true;
	case KEY_ESCAPE:
		if (is_empty()) {
			sheet_close();
		} else {
			field_clear(&field);
			text_changed();
		}
		return true;
	case KEY_ARROW_UP:
		if (nresults > 0)
			selected = (selected + nresults - 1) % nresults;
		return true;
	case KEY_ARROW_DOWN:
		if (nresults > 0)
			selected = (selected + 1) % nresults;
		return true;
	default:
		break;
	}
	changed = field_key(&field, ke->keycode, ke->key, ke->modifiers);
	if (changed && ke->keycode != KEY_ARROW_LEFT &&
	    ke->keycode != KEY_ARROW_RIGHT && ke->keycode != KEY_HOME &&
	    ke->keycode != KEY_END)
		text_changed();
	return changed;
}

/** Move a slider to the position of the mouse. */
static void slide(int x)
{
	found_t *item = &results[sliding];
	long range = item->max - item->min;

	set_number(item, item->min + ((x - slider_left()) * range + slider_w /
	    2) / slider_w);
}

static bool on_mouse(struct yutani_msg_window_mouse_event *me)
{
	int x = me->new_x, y = me->new_y;
	int row = -1;
	bool button, changed;

	if (me->command == YUTANI_MOUSE_EVENT_LEAVE) {
		changed = on_button;
		on_button = false;
		return changed;
	}
	if (sliding >= 0) {
		if (me->command == YUTANI_MOUSE_EVENT_DRAG) {
			slide(x);
			return true;
		}
		if (me->command != YUTANI_MOUSE_EVENT_DOWN) {
			sliding = -1;
			return true;
		}
	}
	if (nresults > 0 && y >= rows_top() && x >= 8 && x < prompt_w - 8) {
		row = (y - rows_top()) / row_h;
		if (row >= nresults)
			row = -1;
	}
	button = y >= sheet_h - prompt_h && x >= prompt_w - button_w - 10;
	changed = button != on_button || (row >= 0 && row != selected);
	on_button = button;
	if (row >= 0)
		selected = row;

	if (me->command != YUTANI_MOUSE_EVENT_DOWN)
		return changed;
	if (button) {
		run(selected);
	} else if (row >= 0) {
		if (results[row].type == found_number && results[row].known &&
		    !results[row].wanted && x >= slider_left() - 10) {
			sliding = row;
			search_used(&results[row]);
			slide(x);
		} else {
			run(row);
		}
	}
	return true;
}

/** Process a message.
 *
 * @return @c true if it was for this window
 */
bool sheet_message(yutani_msg_t *m)
{
	switch (m->type) {
	case YUTANI_MSG_KEY_EVENT: {
		struct yutani_msg_key_event *ke = (void *) m->data;

		if (window == NULL || ke->wid != window->wid)
			return false;
		if (sheet_key(&ke->event))
			sheet_draw();
		return true;
	}
	case YUTANI_MSG_WINDOW_FOCUS_CHANGE: {
		struct yutani_msg_window_focus_change *wf = (void *) m->data;

		if (window == NULL || wf->wid != window->wid)
			return false;
		if (!wf->focused)
			sheet_close();
		return true;
	}
	case YUTANI_MSG_WINDOW_MOUSE_EVENT: {
		struct yutani_msg_window_mouse_event *me = (void *) m->data;

		if (window == NULL || me->wid != window->wid)
			return false;
		if (on_mouse(me))
			sheet_draw();
		return true;
	}
	case YUTANI_MSG_RESIZE_OFFER: {
		struct yutani_msg_window_resize *wr = (void *) m->data;

		if (window == NULL || wr->wid != window->wid)
			return false;
		/* The theme has changed */
		sheet_draw();
		return true;
	}
	case YUTANI_MSG_WINDOW_CLOSE: {
		struct yutani_msg_window_close *wc = (void *) m->data;

		if (window == NULL || wc->wid != window->wid)
			return false;
		sheet_close();
		return true;
	}
	default:
		return false;
	}
}

/** @}
 */
