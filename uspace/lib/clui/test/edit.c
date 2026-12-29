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

#include <errno.h>
#include <pcut/pcut.h>
#include <stdlib.h>
#include "../private/tinput.h"

PCUT_INIT;
PCUT_TEST_SUITE(line_editing);

static tinput_t *ti;

PCUT_TEST_BEFORE
{
	ti = calloc(1, sizeof(*ti));
	PCUT_ASSERT_NOT_NULL(ti);
	ti->con_cols = 80;
	tinput_set_shell_mode(ti);
}

PCUT_TEST_AFTER
{
	tinput_destroy(ti);
}

static void key(keycode_t k, keymod_t mods)
{
	kbd_event_t ev = { .key = k, .mods = mods };
	ti_key_press(ti, &ev);
}

static void type_text(const char *text)
{
	size_t off = 0;
	kbd_event_t ev = { 0 };
	while ((ev.c = str_decode(text, &off, STR_NO_LIMIT)) != 0)
		ti_key_press(ti, &ev);
}

static void check(const char *expected)
{
	char *line = wstr_to_astr(ti->buffer);
	PCUT_ASSERT_NOT_NULL(line);
	PCUT_ASSERT_STR_EQUALS(expected, line);
	PCUT_ASSERT_INT_EQUALS(str_length(line), ti->nc);
	PCUT_ASSERT_TRUE(ti->pos <= ti->nc && ti->sel_start <= ti->nc);
	free(line);
}

PCUT_TEST(history_filters_without_mutating_commands)
{
	tinput_history_append(ti, "ls /app");
	tinput_history_append(ti, "echo hello");
	tinput_history_append(ti, "ls /tmp");
	type_text("ls later");
	key(KC_LEFT, KM_CTRL);
	key(KC_UP, 0);
	check("ls /tmp");
	type_text("X");
	key(KC_UP, 0);
	check("ls /app");
	key(KC_DOWN, 0);
	check("ls /tmp");
	key(KC_DOWN, 0);
	check("ls later");
	PCUT_ASSERT_INT_EQUALS(3, ti->pos);
	key(KC_P, KM_CTRL);
	key(KC_P, KM_CTRL);
	check("echo hello");
}

PCUT_TEST(history_bounds)
{
	tinput_history_append(ti, "  ");
	for (size_t i = 0; i <= TI_HISTORY_SIZE; i++) {
		char cmd[32];
		snprintf(cmd, sizeof(cmd), "echo %zu", i);
		tinput_history_append(ti, cmd);
		tinput_history_append(ti, cmd);
	}
	PCUT_ASSERT_INT_EQUALS(TI_HISTORY_SIZE, tinput_history_size(ti));
	PCUT_ASSERT_STR_EQUALS("echo 1", tinput_history_get(ti, 1));
	PCUT_ASSERT_NULL(tinput_history_get(ti, 0));
	tinput_history_clear(ti);
	PCUT_ASSERT_INT_EQUALS(0, tinput_history_size(ti));
}

PCUT_TEST(search_preserves_draft)
{
	tinput_history_append(ti, "echo città");
	tinput_history_append(ti, "echo già");
	type_text("draft");
	key(KC_LEFT, KM_SHIFT);
	key(KC_R, KM_CTRL);
	type_text("à");
	key(KC_R, KM_CTRL);
	PCUT_ASSERT_INT_EQUALS(2, ti->search.match);
	key(KC_S, KM_CTRL);
	PCUT_ASSERT_INT_EQUALS(1, ti->search.match);
	type_text("xyz");
	key(KC_ENTER, 0);
	PCUT_ASSERT_TRUE(ti->search.active && !ti->done);
	key(KC_ESCAPE, 0);
	check("draft");
	PCUT_ASSERT_INT_EQUALS(4, ti->pos);
	PCUT_ASSERT_INT_EQUALS(5, ti->sel_start);
	key(KC_R, KM_CTRL);
	type_text("città");
	key(KC_BACKSPACE, 0);
	PCUT_ASSERT_STR_EQUALS("citt", ti->search.query);
	key(KC_TAB, 0);
	check("echo città");
	PCUT_ASSERT_TRUE(!ti->done && !ti->search.active);
	key(KC_R, KM_CTRL);
	key(KC_ENTER, 0);
	PCUT_ASSERT_TRUE(ti->done);
	check("echo già");
}

PCUT_TEST(hint_needs_explicit_acceptance)
{
	ti->colors = true;
	tinput_history_append(ti, "echo abcd");
	type_text("echo a");
	PCUT_ASSERT_STR_EQUALS("bcd", ti_hint(ti));
	key(KC_ENTER, 0);
	check("echo a");
	ti_edit_reset(ti);
	key(KC_RIGHT, 0);
	check("echo abcd");
	key(KC_Z, KM_CTRL);
	check("echo a");
}

PCUT_TEST(kill_yank_undo_redo)
{
	type_text("echo caffè");
	key(KC_W, KM_CTRL);
	check("echo ");
	key(KC_A, KM_CTRL);
	key(KC_Y, KM_CTRL);
	check("caffèecho ");
	key(KC_Z, KM_CTRL);
	check("echo ");
	key(KC_Z, KM_CTRL | KM_SHIFT);
	check("caffèecho ");
	key(KC_K, KM_CTRL);
	check("caffè");
	key(KC_T, KM_CTRL);
	check("cafèf");
	key(KC_U, KM_CTRL);
	check("");
	key(KC_D, KM_CTRL);
	PCUT_ASSERT_TRUE(ti->done && ti->exit_clui);
}

PCUT_TEST(generic_input_keeps_select_all)
{
	ti->shell = false;
	type_text("text");
	key(KC_A, KM_CTRL);
	type_text("replacement");
	check("replacement");
	key(KC_D, KM_CTRL);
	PCUT_ASSERT_TRUE(!ti->done);
}

PCUT_TEST(altgr_and_cancel)
{
	kbd_event_t ev = { .key = KC_SEMICOLON, .mods = KM_RALT, .c = '@' };
	ti_key_press(ti, &ev);
	check("@");
	key(KC_C, KM_CTRL);
	PCUT_ASSERT_TRUE(ti->cancelled && ti->done && !ti->exit_clui);
}

PCUT_TEST(full_line)
{
	char line[INPUT_MAX_SIZE + 1];
	memset(line, 'z', INPUT_MAX_SIZE);
	line[INPUT_MAX_SIZE] = 0;
	ti_set_line(ti, line);
	type_text("a");
	check(line);
	key(KC_HOME, 0);
	key(KC_D, KM_CTRL);
	check(line + 1);
}

static errno_t compl_init(char32_t *buffer, size_t pos, size_t *start, void **state)
{
	static unsigned index;
	index = 0;
	*state = &index;
	*start = 0;
	return EOK;
}

static errno_t compl_next(void *state, char **item)
{
	static char first[] = "caffè ";
	static char second[] = "caffètero ";
	unsigned *i = state;
	if (*i >= 3)
		return ENOENT;
	*item = (*i)++ == 0 ? second : first;
	return EOK;
}

static void compl_fini(void *state)
{
}

PCUT_TEST(complete_utf8_and_restore)
{
	tinput_compl_ops_t ops = { compl_init, compl_next, compl_fini };
	tinput_set_compl_ops(ti, &ops);
	type_text("ca arg");
	key(KC_LEFT, KM_CTRL);
	key(KC_LEFT, 0);
	key(KC_TAB, 0);
	check("caffè arg");
	PCUT_ASSERT_INT_EQUALS(2, ti->compl.count);
	key(KC_TAB, KM_CTRL);
	check("caffètero arg");
	key(KC_TAB, 0);
	check("caffè arg");
	key(KC_ESCAPE, 0);
	check("ca arg");
	PCUT_ASSERT_INT_EQUALS(2, ti->pos);
}

PCUT_MAIN();
