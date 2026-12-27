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

/** @addtogroup libui
 * @{
 */
/**
 * @file Choice
 */

#include <errno.h>
#include <gfx/context.h>
#include <gfx/render.h>
#include <gfx/text.h>
#include <stdlib.h>
#include <str.h>
#include <toaru/theme.h>
#include <ui/choice.h>
#include <ui/control.h>
#include <ui/menu.h>
#include <ui/menuentry.h>
#include <ui/paint.h>
#include <ui/vector.h>
#include <ui/window.h>
#include "../private/choice.h"
#include "../private/resource.h"

enum {
	ui_choice_pad_x = 8,
	ui_choice_pad_x_text = 1,
	/** Space for the arrow */
	ui_choice_arrow_w = 20,
	ui_choice_arrow_w_text = 2,
	ui_choice_arrow_n = 4
};

static void ui_choice_ctl_destroy(void *);
static errno_t ui_choice_ctl_paint(void *);
static ui_evclaim_t ui_choice_ctl_pos_event(void *, pos_event_t *);
static void ui_choice_menu_left(ui_menu_t *, void *, sysarg_t);
static void ui_choice_menu_close_req(ui_menu_t *, void *);
static void ui_choice_menu_accel(ui_menu_t *, void *, char32_t, sysarg_t);

/** Choice control ops */
static ui_control_ops_t ui_choice_ops = {
	.destroy = ui_choice_ctl_destroy,
	.paint = ui_choice_ctl_paint,
	.pos_event = ui_choice_ctl_pos_event
};

static ui_menu_cb_t ui_choice_menu_cb = {
	.left = ui_choice_menu_left,
	.right = ui_choice_menu_left,
	.close_req = ui_choice_menu_close_req,
	.press_accel = ui_choice_menu_accel
};

/** Create new choice without options.
 *
 * @param window Containing window
 * @param rchoice Place to store pointer to new choice
 * @return EOK on success, ENOMEM if out of memory
 */
errno_t ui_choice_create(ui_window_t *window, ui_choice_t **rchoice)
{
	ui_choice_t *choice;
	errno_t rc;

	choice = calloc(1, sizeof(ui_choice_t));
	if (choice == NULL)
		return ENOMEM;

	rc = ui_control_new(&ui_choice_ops, choice, &choice->control);
	if (rc != EOK) {
		free(choice);
		return rc;
	}

	choice->window = window;
	*rchoice = choice;
	return EOK;
}

/** Close and destroy the menu. */
static void ui_choice_menu_destroy(ui_choice_t *choice)
{
	if (choice->menu == NULL)
		return;

	if (ui_menu_is_open(choice->menu))
		ui_menu_close(choice->menu);
	ui_menu_destroy(choice->menu);
	choice->menu = NULL;
	for (size_t i = 0; i < choice->noptions; i++)
		choice->options[i]->entry = NULL;
}

/** Destroy choice.
 *
 * @param choice Choice or @c NULL
 */
void ui_choice_destroy(ui_choice_t *choice)
{
	if (choice == NULL)
		return;

	ui_choice_clear(choice);
	free(choice->options);
	ui_control_delete(choice->control);
	free(choice);
}

/** Get base control from choice. */
ui_control_t *ui_choice_ctl(ui_choice_t *choice)
{
	return choice->control;
}

/** Set choice callback. */
void ui_choice_set_cb(ui_choice_t *choice, ui_choice_cb_t *cb, void *arg)
{
	choice->cb = cb;
	choice->arg = arg;
}

/** Set choice rectangle. */
void ui_choice_set_rect(ui_choice_t *choice, gfx_rect_t *rect)
{
	choice->rect = *rect;
}

/** Add option to the end.
 *
 * The first option is selected.
 */
errno_t ui_choice_append(ui_choice_t *choice, const char *caption)
{
	ui_choice_option_t **options;
	ui_choice_option_t *option;

	options = realloc(choice->options, (choice->noptions + 1) *
	    sizeof(ui_choice_option_t *));
	if (options == NULL)
		return ENOMEM;
	choice->options = options;

	option = calloc(1, sizeof(ui_choice_option_t));
	if (option == NULL)
		return ENOMEM;
	option->choice = choice;
	option->caption = str_dup(caption);
	if (option->caption == NULL) {
		free(option);
		return ENOMEM;
	}

	/* An open menu would not have it */
	ui_choice_menu_destroy(choice);
	choice->options[choice->noptions++] = option;
	return EOK;
}

/** Remove all options. */
void ui_choice_clear(ui_choice_t *choice)
{
	ui_choice_menu_destroy(choice);
	for (size_t i = 0; i < choice->noptions; i++) {
		free(choice->options[i]->caption);
		free(choice->options[i]);
	}
	choice->noptions = 0;
	choice->selected = 0;
}

/** Get number of options. */
size_t ui_choice_count(ui_choice_t *choice)
{
	return choice->noptions;
}

/** Get index of the selected option. */
size_t ui_choice_get_selected(ui_choice_t *choice)
{
	return choice->selected;
}

/** Select option without calling back. The choice is not repainted. */
void ui_choice_set_selected(ui_choice_t *choice, size_t selected)
{
	if (selected < choice->noptions)
		choice->selected = selected;
}

/** Select option as if the user did it. */
void ui_choice_select(ui_choice_t *choice, size_t selected)
{
	if (selected >= choice->noptions || selected == choice->selected)
		return;

	choice->selected = selected;
	(void) ui_choice_paint(choice);
	if (choice->cb != NULL && choice->cb->selected != NULL)
		choice->cb->selected(choice, choice->arg, selected);
}

/** Paint choice. */
errno_t ui_choice_paint(ui_choice_t *choice)
{
	ui_resource_t *res = ui_window_get_res(choice->window);
	gfx_coord_t pad = res->textmode ? ui_choice_pad_x_text :
	    ui_choice_pad_x;
	gfx_coord_t arrow = res->textmode ? ui_choice_arrow_w_text :
	    ui_choice_arrow_w;
	gfx_text_fmt_t fmt;
	gfx_coord2_t pos;
	errno_t rc;

	if (res->themed) {
		const ui_round_box_t box = {
			.radius = 4,
			.background = THEME_FACE,
			.top = THEME_BUTTON_TOP,
			.bottom = THEME_BUTTON_BOTTOM,
			.border = THEME_BUTTON_BORDER
		};

		rc = ui_paint_round_box(res->gc, &choice->rect, &box);
	} else {
		gfx_rect_t inside = choice->rect;

		rc = EOK;
		if (!res->textmode)
			rc = ui_paint_outset_frame(res, &choice->rect, &inside);
		if (rc == EOK)
			rc = gfx_set_color(res->gc, res->btn_face_color);
		if (rc == EOK)
			rc = gfx_fill_rect(res->gc, &inside);
	}
	if (rc != EOK)
		return rc;

	gfx_text_fmt_init(&fmt);
	fmt.font = res->font;
	fmt.color = res->btn_text_color;
	fmt.halign = gfx_halign_left;
	fmt.valign = gfx_valign_center;
	fmt.abbreviate = gfx_abbrev_end;
	fmt.width = choice->rect.p1.x - choice->rect.p0.x - pad - arrow;

	pos.x = choice->rect.p0.x + pad;
	pos.y = (choice->rect.p0.y + choice->rect.p1.y) / 2;
	if (choice->selected < choice->noptions) {
		rc = gfx_puttext(&pos, &fmt,
		    choice->options[choice->selected]->caption);
		if (rc != EOK)
			return rc;
	}

	pos.x = choice->rect.p1.x - arrow / 2;
	if (res->textmode) {
		fmt.halign = gfx_halign_right;
		pos.x = choice->rect.p1.x;
		rc = gfx_puttext(&pos, &fmt, "v");
	} else {
		rc = gfx_set_color(res->gc, res->btn_text_color);
		if (rc == EOK)
			rc = ui_paint_down_triangle(res->gc, &pos,
			    ui_choice_arrow_n);
	}
	if (rc != EOK)
		return rc;
	return gfx_update(res->gc);
}

/** Menu entry was selected. */
static void ui_choice_entry_selected(ui_menu_entry_t *entry, void *arg)
{
	ui_choice_option_t *option = (ui_choice_option_t *) arg;
	ui_choice_t *choice = option->choice;

	(void) entry;

	for (size_t i = 0; i < choice->noptions; i++) {
		if (choice->options[i] == option) {
			ui_choice_select(choice, i);
			break;
		}
	}
}

/** Open menu with options. */
static errno_t ui_choice_open(ui_choice_t *choice, sysarg_t idev_id)
{
	errno_t rc = EOK;

	if (choice->menu == NULL) {
		rc = ui_menu_create(choice->window, &choice->menu);
		if (rc != EOK)
			return rc;
		ui_menu_set_cb(choice->menu, &ui_choice_menu_cb, choice);
	}

	for (size_t i = 0; i < choice->noptions && rc == EOK; i++) {
		ui_choice_option_t *option = choice->options[i];

		if (option->entry != NULL)
			continue;
		rc = ui_menu_entry_create(choice->menu, option->caption, "",
		    &option->entry);
		if (rc == EOK)
			ui_menu_entry_set_cb(option->entry,
			    ui_choice_entry_selected, option);
	}
	if (rc != EOK)
		return rc;
	return ui_menu_open(choice->menu, &choice->rect, idev_id);
}

/** Handle choice position event. */
ui_evclaim_t ui_choice_pos_event(ui_choice_t *choice, pos_event_t *event)
{
	gfx_coord2_t pos;

	pos.x = event->hpos;
	pos.y = event->vpos;
	if (event->type != POS_PRESS ||
	    !gfx_pix_inside_rect(&pos, &choice->rect))
		return ui_unclaimed;

	if (choice->menu != NULL && ui_menu_is_open(choice->menu))
		ui_menu_close(choice->menu);
	else if (choice->noptions > 0)
		(void) ui_choice_open(choice, event->pos_id);
	return ui_claimed;
}

static void ui_choice_menu_left(ui_menu_t *menu, void *arg, sysarg_t idev_id)
{
	(void) menu;
	(void) arg;
	(void) idev_id;
}

static void ui_choice_menu_close_req(ui_menu_t *menu, void *arg)
{
	(void) arg;
	ui_menu_close(menu);
}

static void ui_choice_menu_accel(ui_menu_t *menu, void *arg, char32_t c,
    sysarg_t idev_id)
{
	(void) menu;
	(void) arg;
	(void) c;
	(void) idev_id;
}

/** Destroy choice control. */
static void ui_choice_ctl_destroy(void *arg)
{
	ui_choice_destroy((ui_choice_t *) arg);
}

/** Paint choice control. */
static errno_t ui_choice_ctl_paint(void *arg)
{
	return ui_choice_paint((ui_choice_t *) arg);
}

/** Handle choice control position event. */
static ui_evclaim_t ui_choice_ctl_pos_event(void *arg, pos_event_t *event)
{
	return ui_choice_pos_event((ui_choice_t *) arg, event);
}

/** @}
 */
