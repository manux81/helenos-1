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

#ifndef LIBCLUI_PRIVATE_TINPUT_H_
#define LIBCLUI_PRIVATE_TINPUT_H_

#include <tinput.h>
#include <str.h>

#define TI_HISTORY_SIZE 128
#define TI_UNDO_SIZE 32

/** A snapshot owns its UTF-8 string. Indices always count characters. */
typedef struct {
	char *str;
	size_t pos;
	size_t mark;
} ti_snapshot_t;

typedef struct {
	ti_snapshot_t items[TI_UNDO_SIZE];
	size_t count;
} ti_stack_t;

typedef struct {
	char **items;
	size_t count;
	size_t start;
	size_t index;
	ti_snapshot_t original;
} ti_completions_t;

typedef struct {
	char query[STR_BOUNDS(INPUT_MAX_SIZE) + 1];
	size_t bytes;
	size_t match;
	bool active;
} ti_search_t;

typedef struct ti_frame ti_frame_t;

struct tinput {
	console_ctrl_t *console;
	char *prompt;
	tinput_compl_ops_t *compl_ops;
	tinput_highlight_fn highlight;
	console_color_t prompt_color;
	bool shell;
	bool colors;

	char32_t buffer[INPUT_MAX_SIZE + 1];
	size_t nc;
	size_t pos;
	size_t sel_start;

	/* History is immutable while browsing. Zero denotes the draft. */
	char *history[TI_HISTORY_SIZE + 1];
	size_t hnum;
	size_t hpos;
	ti_snapshot_t draft;
	ti_search_t search;
	ti_completions_t compl;
	ti_stack_t undo;
	ti_stack_t redo;
	bool typing;
	char *killed;

	sysarg_t con_cols;
	sysarg_t con_rows;
	size_t origin;
	size_t caret;
	size_t text_start;
	size_t first;
	ti_frame_t *frame;

	bool done;
	bool exit_clui;
	bool cancelled;
	bool clear;
	bool lshift_held;
	bool rshift_held;
};

extern void ti_set_line(tinput_t *, const char *);
extern void ti_edit_reset(tinput_t *);
extern void ti_key_press(tinput_t *, const kbd_event_t *);
extern void ti_move(tinput_t *, size_t, bool);
extern void ti_checkpoint(tinput_t *);
extern bool ti_snapshot(tinput_t *, ti_snapshot_t *);
extern void ti_restore(tinput_t *, const ti_snapshot_t *);
extern const char *ti_hint(tinput_t *);
extern void ti_complete(tinput_t *, bool);
extern void ti_complete_end(tinput_t *, bool);

#endif

/** @}
 */
