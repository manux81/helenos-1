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
 * @file Choice structure
 */

#ifndef _UI_PRIVATE_CHOICE_H
#define _UI_PRIVATE_CHOICE_H

#include <gfx/coord.h>
#include <stdbool.h>
#include <stddef.h>
#include <types/ui/choice.h>
#include <types/ui/control.h>
#include <types/ui/menu.h>
#include <types/ui/menuentry.h>
#include <types/ui/window.h>

/** Option of a choice */
typedef struct {
	struct ui_choice *choice;
	char *caption;
	ui_menu_entry_t *entry;
} ui_choice_option_t;

/** Actual structure of choice.
 *
 * This is private to libui.
 */
struct ui_choice {
	/** Base control object */
	ui_control_t *control;
	/** Containing window */
	ui_window_t *window;
	ui_choice_cb_t *cb;
	void *arg;
	gfx_rect_t rect;
	/** Menu, exists only while it is open */
	ui_menu_t *menu;
	/** Options, allocated separately so that entries can refer to them */
	ui_choice_option_t **options;
	size_t noptions;
	size_t selected;
};

extern void ui_choice_select(ui_choice_t *, size_t);

#endif

/** @}
 */
