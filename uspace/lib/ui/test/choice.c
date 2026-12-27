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
 * @file Tests of choice
 */

#include <errno.h>
#include <pcut/pcut.h>
#include <ui/choice.h>
#include <ui/control.h>
#include <ui/ui.h>
#include <ui/window.h>
#include "../private/choice.h"

PCUT_INIT;

PCUT_TEST_SUITE(choice);

static size_t last_selected;
static unsigned calls;

static void test_selected(ui_choice_t *choice, void *arg, size_t selected)
{
	(void) choice;
	(void) arg;
	last_selected = selected;
	++calls;
}

static ui_choice_cb_t test_cb = {
	.selected = test_selected
};

/** The first option is selected, options can be removed */
PCUT_TEST(options)
{
	ui_choice_t *choice;

	PCUT_ASSERT_ERRNO_VAL(EOK, ui_choice_create(NULL, &choice));
	PCUT_ASSERT_INT_EQUALS(0, ui_choice_count(choice));
	PCUT_ASSERT_ERRNO_VAL(EOK, ui_choice_append(choice, "A"));
	PCUT_ASSERT_ERRNO_VAL(EOK, ui_choice_append(choice, "B"));
	PCUT_ASSERT_INT_EQUALS(2, ui_choice_count(choice));
	PCUT_ASSERT_INT_EQUALS(0, ui_choice_get_selected(choice));
	ui_choice_set_selected(choice, 1);
	PCUT_ASSERT_INT_EQUALS(1, ui_choice_get_selected(choice));
	ui_choice_set_selected(choice, 2);
	PCUT_ASSERT_INT_EQUALS(1, ui_choice_get_selected(choice));
	ui_choice_clear(choice);
	PCUT_ASSERT_INT_EQUALS(0, ui_choice_count(choice));
	PCUT_ASSERT_INT_EQUALS(0, ui_choice_get_selected(choice));
	ui_control_destroy(ui_choice_ctl(choice));
}

/** Destroying NULL does nothing */
PCUT_TEST(destroy_null)
{
	ui_choice_destroy(NULL);
}

/** Selecting calls back only if it is a different option */
PCUT_TEST(select)
{
	ui_t *ui;
	ui_window_t *window;
	ui_wnd_params_t params;
	ui_choice_t *choice;
	gfx_rect_t rect = { { 10, 10 }, { 100, 30 } };

	PCUT_ASSERT_ERRNO_VAL(EOK, ui_create_disp(NULL, &ui));
	ui_wnd_params_init(&params);
	params.caption = "Choice";
	PCUT_ASSERT_ERRNO_VAL(EOK, ui_window_create(ui, &params, &window));
	PCUT_ASSERT_ERRNO_VAL(EOK, ui_choice_create(window, &choice));
	ui_choice_set_rect(choice, &rect);
	ui_choice_set_cb(choice, &test_cb, NULL);
	PCUT_ASSERT_ERRNO_VAL(EOK, ui_choice_append(choice, "A"));
	PCUT_ASSERT_ERRNO_VAL(EOK, ui_choice_append(choice, "B"));

	calls = 0;
	ui_choice_select(choice, 0);
	PCUT_ASSERT_INT_EQUALS(0, calls);
	ui_choice_select(choice, 1);
	PCUT_ASSERT_INT_EQUALS(1, calls);
	PCUT_ASSERT_INT_EQUALS(1, last_selected);

	ui_choice_destroy(choice);
	ui_window_destroy(window);
	ui_destroy(ui);
}

PCUT_EXPORT(choice);

/** @}
 */
