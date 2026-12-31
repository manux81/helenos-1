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
/** @file
 * @brief Prompt of the desktop and window with agents
 *
 * The prompt lies on the desktop and is always there. The window shows
 * conversations, questions of agents and accounts.
 */

#include <ctype.h>
#include <port.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>
#include <toaru/decorations.h>
#include <toaru/helenos.h>
#include <toaru/kbd.h>
#include <toaru/text.h>
#include <toaru/yutani.h>
#include "agent.h"
#include "search.h"
#include "service.h"
#include "sheet.h"
#include "ui.h"

enum {
	window_w = 430,
	window_h = 600,
	header_h = 42,
	footer_h = 54,
	pad = 16,

	max_hits = 64,
	max_shown_models = 1000,
	row_h = 36
};

typedef enum {
	view_list,
	view_chat,
	view_accounts,
	view_models,
	view_key
} view_t;

/** What happens when something is clicked */
typedef enum {
	act_none,
	act_back,
	act_accounts,
	act_open,
	act_send,
	act_copy,
	act_stop,
	act_allow,
	act_always,
	act_deny,
	act_connect,
	act_cancel,
	act_forget,
	act_use,
	act_models,
	act_model,
	act_key,
	act_show,
	act_save,
	act_new
} action_t;

/** Place which can be clicked */
typedef struct {
	int x;
	int y;
	int w;
	int h;
	action_t action;
	void *arg;
} hit_t;

/** Window with its places */
typedef struct {
	yutani_window_t *window;
	gfx_context_t *ctx;
	hit_t hits[max_hits];
	int nhits;
	int hover;
	field_t field;
} surface_t;

static yutani_t *yctx;
static struct TT_Font *bold;
static surface_t prompt;
static surface_t panel;

static view_t view = view_list;
static chat_t *shown;
static acct_id_t models_of;
/** Account whose key is being entered */
static acct_id_t key_of;
static bool key_visible;
/** Address of the server is being entered, the key comes after it */
static bool key_server;
static bool key_wrong;
/** Distance from the end of the conversation or from the start of a list */
static int scroll;
static int scroll_max;
/** When the question was shown, to ignore clicks meant for something else */
static struct timeval asked;
static chat_t *asked_by;

static void add_hit(surface_t *s, int x, int y, int w, int h, action_t action,
    void *arg)
{
	if (s->nhits < max_hits)
		s->hits[s->nhits++] = (hit_t) { x, y, w, h, action, arg };
}

/** Determine if the mouse is over the place which is going to be added. */
static bool hovered(surface_t *s)
{
	return s->hover == s->nhits;
}

static void title_text(gfx_context_t *ctx, int size, int x, int y, int width,
    const char *text, uint32_t color)
{
	char *s = tt_ellipsify(text, size, bold, width, NULL);

	tt_set_size(bold, size);
	(void) tt_draw_string(ctx, bold, x, y, s, color);
	free(s);
}

static void button(surface_t *s, int x, int y, int w, const char *label,
    bool main, action_t action, void *arg)
{
	uint32_t top = hovered(s) ? COLOR(SELECT) : COLOR(BUTTON_TOP);

	toaru_vec_box(s->ctx, x + 0.5f, y + 0.5f, w - 1, 29, 6, top,
	    COLOR(BUTTON_BOTTOM));
	toaru_vec_outline(s->ctx, x + 0.5f, y + 0.5f, w - 1, 29, 6, 1,
	    main ? COLOR(ACCENT) : COLOR(BUTTON_BORDER));
	(void) toaru_text_draw(s->ctx, toaru_font_sans, 13, x + (w -
	    toaru_text_width(toaru_font_sans, 13, label, -1)) / 2, y + 20, label, -1,
	    COLOR(TEXT));
	add_hit(s, x, y, w, 30, action, arg);
}

static void icon_button(surface_t *s, const char *icon, int x, int y,
    uint32_t color, action_t action, void *arg)
{
	if (hovered(s)) {
		toaru_vec_box(s->ctx, x - 6, y - 6, 32, 32, 6, THEME_ALPHA(THEME_HOVER, 0x20),
		    THEME_ALPHA(THEME_HOVER, 0x20));
	}
	(void) toaru_vec_icon(s->ctx, icon, x, y, 20, color);
	add_hit(s, x - 6, y - 6, 32, 32, action, arg);
}

/*
 * Prompt
 */

static void prompt_draw(void)
{
	gfx_context_t *ctx = prompt.ctx;
	const char *hint = "Search, or ask an agent";
	const char *label = accounts[account_current].label;
	bool ready = account_ready(account_current);
	bool focused = prompt.window->focused;
	const char *shortcut = "Alt-Space";
	int right;
	int w;

	prompt.nhits = 0;
	draw_fill(ctx, rgba(0, 0, 0, 0));
	toaru_vec_box(ctx, 0.5f, 0.5f, prompt_w - 1, prompt_h - 1, 10,
	    COLOR(TITLE), COLOR(PANEL));
	toaru_vec_outline(ctx, 0.5f, 0.5f, prompt_w - 1, prompt_h - 1, 10, 1,
	    focused ? COLOR(ACCENT) : COLOR(BORDER));

	(void) toaru_vec_icon(ctx, "star", 16, 13, 22, COLOR(ACCENT));
	draw_rectangle(ctx, 52, 12, 1, prompt_h - 24, COLOR(BORDER));

	/* The key which opens the sheet from anywhere */
	w = toaru_text_width(toaru_font_sans, 11, shortcut, -1);
	right = prompt_w - 16 - w;
	(void) toaru_text_draw(ctx, toaru_font_sans, 11, right, 28, shortcut, -1,
	    COLOR(TEXT_DIM));
	right -= 12;

	/* Account in use, opens the list of accounts */
	if (ready) {
		w = toaru_text_width(toaru_font_sans, 12, label, -1) + 20;
		right -= w;
		toaru_vec_box(ctx, right, 12, w, 24, 6, hovered(&prompt) ?
		    COLOR(SELECT) : COLOR(RAISED), hovered(&prompt) ?
		    COLOR(SELECT) : COLOR(RAISED));
		(void) toaru_text_draw(ctx, toaru_font_sans, 12, right + 10, 28,
		    label, -1, COLOR(TEXT_DIM));
		add_hit(&prompt, right, 12, w, 24, act_accounts, NULL);
	}

	field_draw(ctx, &prompt.field, 66, 29, right - 80, hint, false);

	flip(ctx);
	yutani_flip(yctx, prompt.window);
}

/*
 * Window
 */

/** Area of the window for its contents */
typedef struct {
	int x;
	int y;
	int w;
	int h;
} area_t;

static uint32_t state_color(const chat_t *chat)
{
	switch (chat->state) {
	case chat_working:
		return COLOR_INFO;
	case chat_asking:
		return COLOR(ACCENT);
	case chat_failed:
		return COLOR_BAD;
	default:
		return COLOR_GOOD;
	}
}

static void draw_header(area_t *a, const char *title, bool back)
{
	int x = a->x + pad;

	/* Things scrolled below the header cannot be clicked */
	add_hit(&panel, a->x, a->y, a->w, header_h, act_none, NULL);
	draw_rectangle(panel.ctx, a->x, a->y, a->w, header_h, COLOR(FACE));
	draw_rectangle(panel.ctx, a->x, a->y + header_h - 1, a->w, 1,
	    COLOR(LINE));
	if (back) {
		icon_button(&panel, "back", x - 4, a->y + 11, COLOR(TEXT),
		    act_back, NULL);
		x += 28;
	}
	title_text(panel.ctx, 14, x, a->y + 26, a->w - (x - a->x) - 56, title,
	    COLOR(TEXT));
}

static void draw_progress(const chat_t *chat, int x, int y, int w)
{
	char text[16];
	int percent;

	if (chat->steps == 0)
		return;
	/* Steps of the plan which the agent has marked as finished */
	percent = chat->steps_done * 100 / chat->steps;
	snprintf(text, sizeof(text), "%d/%d", chat->steps_done, chat->steps);
	w -= 44;
	toaru_vec_box(panel.ctx, x, y, w, 5, 2.5f, COLOR(BUTTON_TOP),
	    COLOR(BUTTON_TOP));
	if (percent > 0) {
		toaru_vec_box(panel.ctx, x, y, w * percent / 100, 5, 2.5f,
		    COLOR_GOOD, COLOR_GOOD);
	}
	(void) toaru_text_draw(panel.ctx, toaru_font_sans, 12, x + w + 12, y + 7,
	    text, -1, COLOR(TEXT));
}

/** Start drawing of things which can be scrolled. */
static void clip_body(area_t *a, int top, int height)
{
	gfx_add_clip(panel.ctx, a->x, top, a->w, height);
}

static void draw_list(area_t *a)
{
	int y = a->y + header_h - scroll;
	int bottom = a->y + a->h - footer_h;
	int height = 0;
	chat_t *chat;

	clip_body(a, a->y + header_h, bottom - a->y - header_h);
	for (chat = chat_list(); chat != NULL; chat = chat->next) {
		int h = chat->steps > 0 ? 74 : 60;

		if (y + h > a->y + header_h && y < bottom) {
			if (hovered(&panel)) {
				draw_rectangle(panel.ctx, a->x, y, a->w, h,
				    COLOR(RAISED));
			}
			toaru_vec_box(panel.ctx, a->x + pad, y + 11, 36, 36, 7,
			    COLOR(RAISED), COLOR(RAISED));
			toaru_vec_outline(panel.ctx, a->x + pad + 0.5f,
			    y + 11.5f, 35, 35, 7, 1, COLOR(LINE));
			(void) toaru_vec_icon(panel.ctx, chat->account ==
			    acct_claude ? "star" : "logo", a->x + pad + 8,
			    y + 19, 20, COLOR(ACCENT));

			int x = a->x + pad + 48;
			int w = a->w - pad - 48 - pad;

			title_text(panel.ctx, 13, x, y + 25, w - 24,
			    chat->title, COLOR(TEXT));
			toaru_text_draw_fit(panel.ctx, toaru_font_sans, 12, x,
			    y + 43, w - 8, chat->status, COLOR(TEXT_DIM));
			toaru_vec_box(panel.ctx, a->x + a->w - pad - 9, y + 16,
			    9, 9, 4.5f, state_color(chat), state_color(chat));
			draw_progress(chat, x, y + 54, w);
			draw_rectangle(panel.ctx, a->x + pad, y + h - 1,
			    a->w - 2 * pad, 1, COLOR(LINE));
			/* Hidden parts must not be clicked */
			int from = y < a->y + header_h ? a->y + header_h : y;
			int to = y + h > bottom ? bottom : y + h;
			add_hit(&panel, a->x, from, a->w, to - from, act_open,
			    chat);
		}
		y += h;
		height += h;
	}
	if (chat_list() == NULL) {
		(void) toaru_text_draw(panel.ctx, toaru_font_sans, 13, a->x + pad,
		    y + 34, account_any() ? "Write what you need to the prompt."
		    : "Connect an account to start.", -1, COLOR(TEXT_DIM));
	}
	gfx_no_clip(panel.ctx);
	scroll_max = height - (bottom - a->y - header_h);

	draw_header(a, "Agents", false);
	button(&panel, a->x + pad, bottom + 12, a->w - 2 * pad, "Accounts",
	    !account_any(), act_accounts, NULL);
}

/** Get lines of a part of the conversation. */
static lines_t *item_lines(item_t *item, int font, float size, int width)
{
	lines_t *lines = item->layout;

	if (lines == NULL || lines->version != item->version ||
	    lines->width != width) {
		free(lines);
		lines = text_wrap(font, size, item->text, width);
		if (lines != NULL)
			lines->version = item->version;
		item->layout = lines;
	}
	return lines;
}

static uint32_t diff_color(const char *line, uint32_t other)
{
	return line[0] == '+' && line[1] == ' ' ? COLOR_GOOD :
	    line[0] == '-' && line[1] == ' ' ? COLOR_BAD : other;
}

/** Draw text which was already divided to lines. */
static void draw_lines(const char *text, const lines_t *lines, int font,
    float size, int x, int y, int step, uint32_t color, bool diff)
{
	uint32_t c = color;

	for (int i = 0; i < lines->count; i++, y += step) {
		const line_t *l = &lines->lines[i];

		/* The rest of a long line has the same color */
		if (diff && (l->start == 0 || text[l->start - 1] == '\n'))
			c = diff_color(text + l->start, color);
		if (y + step < 0 || y - step > panel.ctx->height)
			continue;
		(void) toaru_text_draw(panel.ctx, font, size, x, y,
		    text + l->start, l->len, c);
	}
}

/** Draw a part of the conversation.
 *
 * @param draw Only its height is needed if it is @c false
 * @return Height
 */
static int draw_item(area_t *a, item_t *item, int y, bool draw)
{
	int x = a->x + pad;
	int w = a->w - 2 * pad;
	lines_t *lines;
	int h;

	switch (item->role) {
	case role_user:
		lines = item_lines(item, toaru_font_sans, 14, w - 40 - 24);
		if (lines == NULL)
			return 0;
		h = lines->count * 20 + 14;
		if (draw) {
			toaru_vec_box(panel.ctx, x + 40, y + 6, w - 40, h, 8,
			    COLOR(SELECT), COLOR(SELECT));
			draw_lines(item->text, lines, toaru_font_sans, 14,
			    x + 52, y + 27, 20, COLOR(TEXT), false);
		}
		return h + 16;
	case role_tool:
		lines = item_lines(item, toaru_font_mono, 11.5f, w - 20);
		if (lines == NULL)
			return 0;
		/* Changes which were allowed stay visible, but not whole */
		h = lines->count > 9 ? 9 : lines->count;
		if (draw) {
			int count = lines->count;

			toaru_vec_box(panel.ctx, x + 2, y + 5, 2, h * 16, 1,
			    COLOR(BORDER), COLOR(BORDER));
			lines->count = h;
			draw_lines(item->text, lines, toaru_font_mono, 11.5f,
			    x + 14, y + 17, 16, COLOR(TEXT_DIM), true);
			lines->count = count;
		}
		return h * 16 + 10;
	default:
		lines = item_lines(item, toaru_font_sans, 14, w);
		if (lines == NULL)
			return 0;
		if (draw) {
			draw_lines(item->text, lines, toaru_font_sans, 14, x,
			    y + 19, 20, item->role == role_error ? COLOR_BAD :
			    item->role == role_note ? COLOR(TEXT_DIM) :
			    COLOR(TEXT), false);
		}
		/* Answers can be copied */
		if (item->role != role_agent)
			return lines->count * 20 + 12;
		if (draw) {
			icon_button(&panel, "copy", x, y + lines->count * 20 +
			    8, COLOR(TEXT_DIM), act_copy, item);
		}
		return lines->count * 20 + 40;
	}
}

/** Draw what the agent wants to do. */
static int draw_detail(area_t *a, const char *text, int y, bool draw)
{
	int w = a->w - 2 * pad;
	lines_t *lines = text_wrap(toaru_font_mono, 12, text, w - 24);
	int h;

	if (lines == NULL)
		return 0;
	h = lines->count * 17 + 16;
	if (draw) {
		toaru_vec_box(panel.ctx, a->x + pad, y + 6, w, h, 6,
		    COLOR(RAISED), COLOR(RAISED));
		toaru_vec_outline(panel.ctx, a->x + pad + 0.5f, y + 6.5f,
		    w - 1, h - 1, 6, 1, COLOR(ACCENT));
		draw_lines(text, lines, toaru_font_mono, 12, a->x + pad + 12,
		    y + 26, 17, COLOR(TEXT), true);
	}
	free(lines);
	return h + 14;
}

static void draw_chat(area_t *a)
{
	bool asking = shown->state == chat_asking && shown->question != NULL;
	bool busy = shown->state == chat_working;
	int top = a->y + header_h;
	int bottom = a->y + a->h - footer_h - (asking ? 32 : 0);
	int extra = busy ? 26 : 0;
	int height = extra;
	int y;

	for (item_t *item = shown->items; item != NULL; item = item->next)
		height += draw_item(a, item, 0, false);
	if (asking && shown->detail != NULL)
		height += draw_detail(a, shown->detail, 0, false);

	scroll_max = height + 12 - (bottom - top);
	if (scroll_max < 0)
		scroll_max = 0;
	if (scroll > scroll_max)
		scroll = scroll_max;

	clip_body(a, top, bottom - top);
	y = top + 6 - scroll_max + scroll;
	for (item_t *item = shown->items; item != NULL; item = item->next) {
		int h = draw_item(a, item, y, false);

		if (y + h > top && y < bottom)
			(void) draw_item(a, item, y, true);
		y += h;
	}
	if (asking && shown->detail != NULL)
		(void) draw_detail(a, shown->detail, y, true);
	if (busy) {
		toaru_text_draw_fit(panel.ctx, toaru_font_sans, 13, a->x + pad,
		    y + 17, a->w - 2 * pad, shown->status, COLOR_INFO);
	}
	gfx_no_clip(panel.ctx);

	draw_header(a, shown->title, true);
	if (busy || asking) {
		icon_button(&panel, "stop", a->x + a->w - pad - 20, a->y + 11,
		    COLOR(TEXT), act_stop, NULL);
	} else {
		toaru_vec_box(panel.ctx, a->x + a->w - pad - 14, a->y + 16, 9,
		    9, 4.5f, state_color(shown), state_color(shown));
	}

	draw_rectangle(panel.ctx, a->x, bottom, a->w, 1, COLOR(LINE));
	if (asking) {
		int w = (a->w - 2 * pad - 16) / 3;

		/* The whole path must be visible */
		if (toaru_text_width(toaru_font_sans, 13, shown->question, -1) >
		    a->w - 2 * pad) {
			toaru_text_draw_fit(panel.ctx, toaru_font_mono, 10,
			    a->x + pad, bottom + 24, a->w - 2 * pad,
			    shown->question, COLOR(ACCENT));
		} else {
			(void) toaru_text_draw(panel.ctx, toaru_font_sans, 13,
			    a->x + pad, bottom + 24, shown->question, -1,
			    COLOR(ACCENT));
		}
		button(&panel, a->x + pad, bottom + 42, w, "Allow", true,
		    act_allow, NULL);
		button(&panel, a->x + pad + w + 8, bottom + 42, w,
		    "Always here", false, act_always, NULL);
		button(&panel, a->x + pad + 2 * (w + 8), bottom + 42, w,
		    "Deny", false, act_deny, NULL);
		return;
	}

	toaru_vec_box(panel.ctx, a->x + 10, bottom + 8, a->w - 20, 38, 8,
	    COLOR(PAPER), COLOR(PAPER));
	toaru_vec_outline(panel.ctx, a->x + 10.5f, bottom + 8.5f, a->w - 21,
	    37, 8, 1, panel.window->focused && !busy ? COLOR(ACCENT) :
	    COLOR(BUTTON_BORDER));
	field_draw(panel.ctx, &panel.field, a->x + 22, bottom + 32,
	    a->w - 76, busy ? "Working..." : "Reply", panel.window->focused &&
	    !busy);
	icon_button(&panel, "send", a->x + a->w - 42, bottom + 17,
	    panel.field.len > 0 && !busy ? COLOR(ACCENT) : COLOR(TEXT_OFF),
	    act_send, NULL);
}

/** Draw state of signing in.
 *
 * @return Height
 */
static int draw_login(int x, int y, int w)
{
	int start = y;

	if (login.active) {
		(void) toaru_text_draw(panel.ctx, toaru_font_sans, 13, x, y + 28,
		    "HelenOS has no browser yet, so open this", -1,
		    COLOR(TEXT));
		(void) toaru_text_draw(panel.ctx, toaru_font_sans, 13, x, y + 46,
		    "address on the computer which runs it:", -1, COLOR(TEXT));
		toaru_vec_box(panel.ctx, x, y + 60, w, 36, 6, COLOR(PAPER),
		    COLOR(PAPER));
		toaru_vec_outline(panel.ctx, x + 0.5f, y + 60.5f, w - 1, 35, 6,
		    1, COLOR(ACCENT));
		(void) toaru_text_draw(panel.ctx, toaru_font_mono, 14, x + 12,
		    y + 83, login.url, -1, COLOR(ACCENT));
		y += 104;
	}
	if (login.message[0] != '\0') {
		lines_t *lines = text_wrap(toaru_font_sans, 13, login.message,
		    w);

		if (lines != NULL) {
			draw_lines(login.message, lines, toaru_font_sans, 13,
			    x, y + 24, 18, login.failed ? COLOR_BAD :
			    COLOR_GOOD, false);
			y += lines->count * 18 + 14;
			free(lines);
		}
	}
	if (y > start) {
		y += 6;
		draw_rectangle(panel.ctx, x, y - 1, w, 1, COLOR(LINE));
	}
	return y - start;
}

static void draw_accounts(area_t *a)
{
	static const char *const about[acct_count] = {
		[acct_chatgpt] = "Uses your subscription",
		[acct_openai] = "API key, paid by use",
		[acct_claude] = "API key, paid by use",
		[acct_zen] = "Models of many companies, paid by use",
		[acct_go] = "Open models, uses your subscription",
		[acct_openrouter] = "Many models, some of them are free",
		[acct_orcarouter] = "Many models, some of them are free",
		[acct_other] = "Ollama, LM Studio and others"
	};
	int x = a->x + pad;
	int w = a->w - 2 * pad;
	int top = a->y + header_h;
	int bottom = a->y + a->h - (login.active ? footer_h : 0);
	int y = top - scroll;

	clip_body(a, top, bottom - top);
	y += draw_login(x, y, w);
	for (int i = 0; i < acct_count; i++) {
		account_t *acct = &accounts[i];
		bool ready = account_ready(i);
		bool current = ready && (int) account_current == i;
		bool wrong = ready && acct->model.name == NULL &&
		    models_error(i)[0] != '\0';
		const char *text = !ready ? about[i] : wrong ?
		    models_error(i) : acct->model.name != NULL ?
		    acct->model.name : models_get(i) != NULL ?
		    "Choose a model" : "Checking the account...";

		title_text(panel.ctx, 13, x, y + 26, w - 110, acct->label,
		    COLOR(TEXT));
		toaru_text_draw_fit(panel.ctx, toaru_font_sans, 12, x, y + 45,
		    ready ? w : w - 110, text, wrong ? COLOR_BAD :
		    COLOR(TEXT_DIM));
		if (current) {
			(void) toaru_text_draw(panel.ctx, toaru_font_sans, 12,
			    x + w - toaru_text_width(toaru_font_sans, 12, "In use",
			    -1), y + 26, "In use", -1, COLOR(ACCENT));
		}
		if (ready) {
			int bx = x;

			if (!current) {
				button(&panel, bx, y + 56, 70, "Use", false,
				    act_use, (void *) (long) i);
				bx += 78;
			}
			button(&panel, bx, y + 56, 80, "Model", false,
			    act_models, (void *) (long) i);
			button(&panel, bx + 88, y + 56, 90, "Disconnect",
			    false, act_forget, (void *) (long) i);
		} else {
			button(&panel, x + w - 100, y + 16, 100, i ==
			    acct_chatgpt ? "Sign in" : i == acct_other ?
			    "Connect" : "Enter key", false,
			    i == acct_chatgpt ? act_connect : act_key,
			    (void *) (long) i);
		}
		y += ready ? 100 : 60;
		draw_rectangle(panel.ctx, x, y - 1, w, 1, COLOR(LINE));
	}

	if (!accounts_persistent()) {
		(void) toaru_text_draw(panel.ctx, toaru_font_sans, 12, x, y + 24,
		    "No disk is mounted: accounts will be", -1, COLOR(TEXT_DIM));
		(void) toaru_text_draw(panel.ctx, toaru_font_sans, 12, x, y + 40,
		    "forgotten when the system restarts.", -1, COLOR(TEXT_DIM));
		y += 52;
	}
	gfx_no_clip(panel.ctx);
	scroll_max = y + scroll - bottom;

	draw_header(a, "Accounts", true);
	if (login.active) {
		add_hit(&panel, a->x, bottom, a->w, footer_h, act_none, NULL);
		draw_rectangle(panel.ctx, a->x, bottom, a->w, footer_h,
		    COLOR(FACE));
		button(&panel, x, bottom + 12, w, "Cancel", false, act_cancel,
		    NULL);
	}
}

/** Entering of a key without any other computer. */
static void draw_key(area_t *a)
{
	static const char *const where[acct_count] = {
		[acct_openai] = "platform.openai.com",
		[acct_claude] = "platform.claude.com",
		[acct_zen] = "opencode.ai/console",
		[acct_go] = "opencode.ai/console",
		[acct_openrouter] = "openrouter.ai",
		[acct_orcarouter] = "orcarouter.ai"
	};
	static field_t hidden;
	char text[96];
	const char *first = text;
	const char *second = "and type it here. Ctrl+V pastes a text.";
	int x = a->x + pad;
	int w = a->w - 2 * pad;
	int y = a->y + header_h;
	bool visible = key_visible || key_server;

	scroll_max = 0;
	if (key_server) {
		first = "Address of a server compatible with OpenAI";
		second = "10.0.2.2 is the computer which runs QEMU.";
	} else if (key_of == acct_other) {
		first = "Key, leave it empty if the server wants none";
		second = "Ctrl+V pastes a text.";
	} else {
		snprintf(text, sizeof(text), "Get a key at %s", where[key_of]);
	}
	(void) toaru_text_draw(panel.ctx, toaru_font_sans, 13, x, y + 30, first, -1,
	    COLOR(TEXT));
	(void) toaru_text_draw(panel.ctx, toaru_font_sans, 13, x, y + 50, second, -1,
	    COLOR(TEXT_DIM));

	toaru_vec_box(panel.ctx, x, y + 66, w, 38, 8, COLOR(PAPER),
	    COLOR(PAPER));
	toaru_vec_outline(panel.ctx, x + 0.5f, y + 66.5f, w - 1, 37, 8, 1,
	    panel.window->focused ? COLOR(ACCENT) : COLOR(BUTTON_BORDER));
	if (!visible) {
		hidden.selecting = false;
		hidden.len = panel.field.len < 1200 ? panel.field.len : 1200;
		hidden.cursor = panel.field.cursor < hidden.len ?
		    panel.field.cursor : hidden.len;
		memset(hidden.text, '*', hidden.len);
		hidden.text[hidden.len] = '\0';
	}
	field_draw(panel.ctx, visible ? &panel.field : &hidden, x + 12,
	    y + 90, w - 24, key_server ? "http://10.0.2.2:11434/v1" : "Key",
	    panel.window->focused);

	if (key_server) {
		(void) toaru_text_draw(panel.ctx, toaru_font_sans, 12, x, y + 124,
		    key_wrong ? "The address is not valid" :
		    "http works only in the local network", -1, key_wrong ?
		    COLOR_BAD : COLOR(TEXT_DIM));
		button(&panel, x, y + 142, w, "Next", true, act_save, NULL);
		draw_header(a, accounts[key_of].label, true);
		return;
	}
	snprintf(text, sizeof(text), "%d characters", panel.field.len);
	(void) toaru_text_draw(panel.ctx, toaru_font_sans, 12, x, y + 124, text, -1,
	    COLOR(TEXT_DIM));
	button(&panel, x, y + 142, (w - 8) / 2, key_visible ? "Hide" : "Show",
	    false, act_show, NULL);
	button(&panel, x + (w + 8) / 2, y + 142, (w - 8) / 2, "Save", true,
	    act_save, NULL);
	(void) toaru_text_draw(panel.ctx, toaru_font_sans, 13, x, y + 214,
	    "Keys are long. To paste it, use the browser of", -1,
	    COLOR(TEXT_DIM));
	(void) toaru_text_draw(panel.ctx, toaru_font_sans, 13, x, y + 232,
	    "the computer which runs QEMU.", -1, COLOR(TEXT_DIM));
	button(&panel, x, y + 246, w, "Paste it in a browser", false,
	    act_connect, NULL);
	draw_header(a, accounts[key_of].label, true);
}

/** Determine if the name contains the text, case does not matter. */
static bool matches(const char *name, const char *text)
{
	do {
		const char *a = name;
		const char *b = text;

		while (*b != '\0' && tolower((unsigned char) *a) ==
		    tolower((unsigned char) *b)) {
			a++;
			b++;
		}
		if (*b == '\0')
			return true;
	} while (*name++ != '\0');
	return false;
}

static void draw_models(area_t *a)
{
	const account_t *acct = &accounts[models_of];
	model_t *list = models_get(models_of);
	int top = a->y + header_h + 54;
	int height = a->h - header_h - 54;
	int y = top - scroll;
	int count = 0;

	clip_body(a, top, height);
	for (int i = 0; list != NULL && list[i].name != NULL &&
	    count < max_shown_models; i++) {
		bool current = acct->model.name != NULL &&
		    strcmp(acct->model.name, list[i].name) == 0;

		if (!matches(list[i].name, panel.field.text))
			continue;
		count++;
		y += row_h;
		if (y <= top || y - row_h >= top + height)
			continue;
		if (hovered(&panel)) {
			draw_rectangle(panel.ctx, a->x, y - row_h, a->w, row_h,
			    COLOR(RAISED));
		}
		toaru_text_draw_fit(panel.ctx, toaru_font_sans, 13, a->x + pad,
		    y - 13, a->w - 2 * pad - 24, list[i].name, COLOR(TEXT));
		if (current) {
			(void) toaru_vec_icon(panel.ctx, "check", a->x + a->w -
			    pad - 18, y - 27, 18, COLOR(ACCENT));
		}
		add_hit(&panel, a->x, y - row_h, a->w, row_h, act_model,
		    (void *) (long) i);
	}
	if (count == 0) {
		toaru_text_draw_fit(panel.ctx, toaru_font_sans, 13, a->x + pad,
		    top + 24, a->w - 2 * pad, list != NULL ?
		    "No model has this in its name" :
		    models_error(models_of)[0] != '\0' ?
		    models_error(models_of) : "Loading...", COLOR(TEXT_DIM));
	}
	gfx_no_clip(panel.ctx);
	scroll_max = count * row_h - height;

	/* Lists of some services have hundreds of models */
	add_hit(&panel, a->x, a->y + header_h, a->w, 54, act_none, NULL);
	toaru_vec_box(panel.ctx, a->x + 10, a->y + header_h + 8, a->w - 20, 38,
	    8, COLOR(PAPER), COLOR(PAPER));
	toaru_vec_outline(panel.ctx, a->x + 10.5f, a->y + header_h + 8.5f,
	    a->w - 21, 37, 8, 1, panel.window->focused ? COLOR(ACCENT) :
	    COLOR(BUTTON_BORDER));
	field_draw(panel.ctx, &panel.field, a->x + 22, a->y + header_h + 32,
	    a->w - 44, "Search", panel.window->focused);
	draw_header(a, acct->label, true);
}

static void panel_draw(void)
{
	struct decor_bounds bounds;
	area_t a;

	if (panel.window == NULL)
		return;

	decor_get_bounds(panel.window, &bounds);
	a.x = bounds.left_width;
	a.y = bounds.top_height;
	a.w = panel.window->width - bounds.width;
	a.h = panel.window->height - bounds.height;

	/* Ignore clicks for a moment after a new question appears */
	if (view == view_chat && shown->state == chat_asking) {
		if (asked_by != shown) {
			gettimeofday(&asked, NULL);
			asked_by = shown;
			scroll = 0;
		}
	} else {
		asked_by = NULL;
	}

	panel.nhits = 0;
	draw_rectangle(panel.ctx, a.x, a.y, a.w, a.h, COLOR(FACE));
	switch (view) {
	case view_list:
		draw_list(&a);
		break;
	case view_chat:
		draw_chat(&a);
		break;
	case view_accounts:
		draw_accounts(&a);
		break;
	case view_models:
		draw_models(&a);
		break;
	case view_key:
		draw_key(&a);
		break;
	}
	if (scroll_max < 0)
		scroll_max = 0;

	render_decorations(panel.window, panel.ctx, (char *) "Agents");
	flip(panel.ctx);
	yutani_flip(yctx, panel.window);
}

static void panel_open(void)
{
	int width = window_w;
	int height = window_h;

	if (panel.window != NULL) {
		yutani_focus_window(yctx, panel.window->wid);
		return;
	}

	if (height > (int) yctx->display_height - 120)
		height = yctx->display_height - 120;
	panel.window = yutani_window_create(yctx, width, height);
	yutani_window_move(yctx, panel.window, yctx->display_width - width - 16,
	    42);
	yutani_window_advertise_icon(yctx, panel.window, (char *) "Agents",
	    (char *) "star");
	panel.ctx = init_graphics_yutani_double_buffer(panel.window);
	panel.hover = -1;
}

static void panel_close(void)
{
	yutani_close(yctx, panel.window);
	release_graphics_yutani(panel.ctx);
	panel.window = NULL;
	panel.ctx = NULL;
	login_stop();
}

static void show(view_t next)
{
	if (next != view)
		scroll = 0;
	/* Do not leave a key in the field for replies */
	if ((view == view_key || next == view_models) && next != view)
		field_clear(&panel.field);
	if (view == view_models && next != view)
		field_clear(&panel.field);
	view = next;
	if (next != view_accounts && login.active)
		login_stop();
}

/** Start a conversation.
 *
 * @return @c false if it is not possible, there may be no account
 */
bool ask(const char *text)
{
	chat_t *chat;

	if (!account_any()) {
		panel_open();
		show(view_accounts);
		return false;
	}
	account_select_ready();
	chat = chat_start(account_current, text);
	if (chat == NULL)
		return false;
	field_clear(&panel.field);
	shown = chat;
	panel_open();
	show(view_chat);
	scroll = 0;
	return true;
}

/** Ask what another program wants. */
static void send_service_prompt(void)
{
	char *text = service_prompt;

	service_prompt = NULL;
	if (!ask(text)) {
		/* It waits there until there is an account */
		sheet_open(yctx, text);
	}
	free(text);
}

/** Previous view for the arrow and the Escape key. */
static view_t view_back(void)
{
	return view == view_models || view == view_key ? view_accounts :
	    view_list;
}

static void save_key(void)
{
	char *key = panel.field.text;

	while (*key == ' ')
		key++;
	while (panel.field.len > 0 &&
	    panel.field.text[panel.field.len - 1] == ' ')
		panel.field.text[--panel.field.len] = '\0';
	if (key_server) {
		key_wrong = !account_set_server(key);
		if (!key_wrong) {
			key_server = false;
			field_clear(&panel.field);
		}
		return;
	}
	if (*key == '\0' && key_of != acct_other)
		return;
	account_set_key(key_of, key);
	/* These services have too many models to choose one for the user */
	if (key_of >= acct_zen) {
		models_of = key_of;
		show(view_models);
	} else {
		show(view_accounts);
	}
}

static void send_reply(void)
{
	if (view == view_chat && panel.field.len > 0 &&
	    chat_continue(shown, panel.field.text)) {
		field_clear(&panel.field);
		scroll = 0;
	}
}

/** Allow or deny, but not by a click which was meant for something else. */
static void answer(answer_t what)
{
	struct timeval now;
	long ms;

	gettimeofday(&now, NULL);
	ms = (now.tv_sec - asked.tv_sec) * 1000 +
	    (now.tv_usec - asked.tv_usec) / 1000;
	if (view == view_chat && asked_by == shown && (what == answer_deny ||
	    ms > 600 || ms < 0))
		chat_answer(shown, what);
}

/** Use a model from the list, which may have been loaded again meanwhile. */
static void select_model(long index)
{
	const model_t *list = models_get(models_of);

	for (long i = 0; list != NULL && list[i].name != NULL; i++) {
		if (i == index) {
			model_select(models_of, &list[i]);
			show(view_accounts);
			return;
		}
	}
}

void show_accounts(void)
{
	panel_open();
	login.message[0] = '\0';
	show(view_accounts);
}

static void do_action(surface_t *s, const hit_t *hit)
{
	acct_id_t id = (acct_id_t) (long) hit->arg;

	switch (hit->action) {
	case act_back:
		show(view_back());
		break;
	case act_accounts:
		show_accounts();
		break;
	case act_open:
		shown = hit->arg;
		show(view_chat);
		break;
	case act_send:
		send_reply();
		break;
	case act_copy:
		(void) search_copy(((item_t *) hit->arg)->text);
		break;
	case act_stop:
		chat_stop(shown);
		break;
	case act_allow:
		answer(answer_allow);
		break;
	case act_always:
		answer(answer_always);
		break;
	case act_deny:
		answer(answer_deny);
		break;
	case act_key:
		login.message[0] = '\0';
		show(view_key);
		key_of = id;
		key_visible = false;
		key_server = id == acct_other;
		key_wrong = false;
		field_clear(&panel.field);
		break;
	case act_show:
		key_visible = !key_visible;
		break;
	case act_save:
		save_key();
		break;
	case act_connect:
		show(view_accounts);
		(void) login_start();
		scroll = 0;
		break;
	case act_cancel:
		login.message[0] = '\0';
		login_stop();
		break;
	case act_forget:
		account_forget(id);
		break;
	case act_use:
		account_select(id);
		break;
	case act_models:
		models_of = id;
		models_request(id);
		show(view_models);
		break;
	case act_model:
		select_model((long) hit->arg);
		break;
	default:
		break;
	}
	agent_changes++;
}

static int hit_at(surface_t *s, int x, int y)
{
	/* The last one is on the top */
	for (int i = s->nhits - 1; i >= 0; i--) {
		hit_t *hit = &s->hits[i];

		if (x >= hit->x && x < hit->x + hit->w && y >= hit->y &&
		    y < hit->y + hit->h)
			return i;
	}
	return -1;
}

/** Process an event of the mouse.
 *
 * @return @c true if something visible has changed
 */
static bool on_mouse(surface_t *s, struct yutani_msg_window_mouse_event *me)
{
	bool leave = me->command == YUTANI_MOUSE_EVENT_LEAVE;
	int hover = leave ? -1 : hit_at(s, me->new_x, me->new_y);
	bool changed = hover != s->hover;

	s->hover = hover;
	if (me->command == YUTANI_MOUSE_EVENT_DOWN && hover >= 0) {
		hit_t hit = s->hits[hover];

		do_action(s, &hit);
		s->hover = -1;
		changed = true;
	} else if (me->command == YUTANI_MOUSE_EVENT_DOWN && s == &prompt) {
		sheet_open(yctx, NULL);
		changed = true;
	}
	return changed;
}

static void scroll_by(int amount)
{
	/* The conversation is measured from its end */
	if (view == view_chat)
		amount = -amount;
	scroll += amount;
	if (scroll > scroll_max)
		scroll = scroll_max;
	if (scroll < 0)
		scroll = 0;
}

static bool on_key(surface_t *s, key_event_t *ke)
{
	if (ke->action != KEY_ACTION_DOWN)
		return false;

	if (s == &prompt) {
		/* Whatever is written goes to the sheet */
		sheet_open(yctx, NULL);
		return sheet_key(ke);
	}
	if (ke->keycode == '\n') {
		if (view == view_key)
			save_key();
		else
			send_reply();
		return true;
	}
	if (s == &panel) {
		switch (ke->keycode) {
		case KEY_PAGE_UP:
			scroll_by(-300);
			return true;
		case KEY_PAGE_DOWN:
			scroll_by(300);
			return true;
		case KEY_ARROW_UP:
			scroll_by(-40);
			return true;
		case KEY_ARROW_DOWN:
			scroll_by(40);
			return true;
		case KEY_ESCAPE:
			if (view != view_list)
				show(view_back());
			return true;
		default:
			break;
		}
		if (view == view_models)
			scroll = 0;
		if (view != view_key && view != view_models &&
		    (view != view_chat ||
		    shown->state == chat_asking))
			return false;
	}
	/* What is hidden stays hidden */
	if (view == view_key && !key_visible && !key_server &&
	    (ke->modifiers & (KEY_MOD_LEFT_CTRL | KEY_MOD_RIGHT_CTRL)) != 0 &&
	    (ke->keycode == 'c' || ke->keycode == 'x'))
		return false;
	return field_key(&s->field, ke->keycode, ke->key, ke->modifiers);
}

static void resize(int width, int height)
{
	if (width < 340)
		width = 340;
	if (height < 380)
		height = 380;
	yutani_window_resize_accept(yctx, panel.window, width, height);
	reinit_graphics_yutani(panel.ctx, panel.window);
	panel_draw();
	yutani_window_resize_done(yctx, panel.window);
}

static surface_t *surface_of(yutani_wid_t wid)
{
	return wid == prompt.window->wid ? &prompt :
	    panel.window != NULL && wid == panel.window->wid ? &panel : NULL;
}

/** Process a message.
 *
 * @return @c true if something visible has changed
 */
static bool on_message(yutani_msg_t *m)
{
	surface_t *s;

	switch (m->type) {
	case YUTANI_MSG_KEY_EVENT: {
		struct yutani_msg_key_event *ke = (void *) m->data;

		s = surface_of(ke->wid);
		return s != NULL && on_key(s, &ke->event);
	}
	case YUTANI_MSG_WINDOW_FOCUS_CHANGE: {
		struct yutani_msg_window_focus_change *wf = (void *) m->data;

		s = surface_of(wf->wid);
		if (s == NULL)
			return false;
		s->window->focused = wf->focused;
		return true;
	}
	case YUTANI_MSG_WINDOW_MOUSE_EVENT: {
		struct yutani_msg_window_mouse_event *me = (void *) m->data;

		s = surface_of(me->wid);
		if (s == NULL)
			return false;
		if (s == &panel) {
			int result = decor_handle_event(yctx, m);

			if (result == DECOR_CLOSE) {
				panel_close();
				return true;
			}
			if (me->buttons & YUTANI_MOUSE_SCROLL_UP) {
				scroll_by(-60);
				return true;
			}
			if (me->buttons & YUTANI_MOUSE_SCROLL_DOWN) {
				scroll_by(60);
				return true;
			}
			if (result != 0)
				return true;
		}
		return on_mouse(s, me);
	}
	case YUTANI_MSG_RESIZE_OFFER: {
		struct yutani_msg_window_resize *wr = (void *) m->data;

		if (panel.window != NULL && wr->wid == panel.window->wid)
			resize(wr->width, wr->height);
		/* It is also sent when the theme is changed */
		return true;
	}
	case YUTANI_MSG_WINDOW_CLOSE: {
		struct yutani_msg_window_close *wc = (void *) m->data;

		if (panel.window != NULL && wc->wid == panel.window->wid)
			panel_close();
		return true;
	}
	default:
		return false;
	}
}

int main(int argc, char *argv[])
{
	unsigned seen = 0;
	const char *text = argc > 2 && strcmp(argv[1], "-p") == 0 ? argv[2] :
	    NULL;

	/* The dock and the menu just want to see the window */
	if (service_call(text))
		return 0;

	yctx = yutani_init();
	if (yctx == NULL) {
		printf("agents: cannot connect to display server\n");
		return 1;
	}
	init_decorations();
	bold = tt_font_from_shm("sans-serif.bold");
	if (bold == NULL) {
		printf("agents: cannot load font\n");
		return 1;
	}

	/* An agent must not allow something to itself */
	(void) port_refuse();
	service_start();
	accounts_load();
	(void) toaru_wm_open();
	search_start();

	prompt.hover = -1;
	prompt.window = yutani_window_create(yctx, prompt_w, prompt_h);
	yutani_set_stack(yctx, prompt.window, YUTANI_ZORDER_DESKTOP);
	yutani_window_advertise(yctx, prompt.window, (char *) "Prompt");
	yutani_window_move(yctx, prompt.window, ((int) yctx->display_width -
	    prompt_w) / 2, yctx->display_height - prompt_h - prompt_gap);
	prompt.ctx = init_graphics_yutani_double_buffer(prompt.window);
	prompt_draw();

	for (int i = 0; i < acct_count; i++) {
		if (account_ready(i) && accounts[i].model.name == NULL)
			models_request(i);
	}

	/* Started from the dock when the prompt was not running */
	service_show = argc > 1 && strcmp(argv[1], "-w") == 0;
	if (text != NULL)
		service_prompt = strdup(text);

	while (true) {
		bool redraw = false;

		if (toaru_wait(60)) {
			yutani_msg_t *m = yutani_poll(yctx);

			while (m != NULL) {
				if (!sheet_message(m))
					redraw |= on_message(m);
				free(m);
				m = yutani_poll_async(yctx);
			}
		}

		if (toaru_wm_prompt()) {
			sheet_toggle(yctx);
			redraw = true;
		}

		if (service_show) {
			service_show = false;
			if (panel.window == NULL)
				show(account_any() ? view_list : view_accounts);
			panel_open();
			redraw = true;
		}

		if (service_accounts) {
			service_accounts = false;
			panel_open();
			show(view_accounts);
			redraw = true;
		}

		if (service_prompt != NULL) {
			send_service_prompt();
			redraw = true;
		}

		if (redraw || seen != agent_changes) {
			seen = agent_changes;
			prompt_draw();
			panel_draw();
			sheet_draw();
		}
	}
}

/** @}
 */
