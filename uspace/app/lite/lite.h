/*
 * Copyright (c) 2026 HelenOS contributors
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

/** @addtogroup lite
 * @{
 */
/**
 * @file Lite text editor
 */

#ifndef LITE_H
#define LITE_H

#include <gfx/bitmap.h>
#include <ui/entry.h>
#include <ui/menubar.h>
#include <ui/ui.h>
#include <ui/window.h>
#include "view.h"

#define NAME "Lite Text Editor"

typedef enum {
	cmd_new,
	cmd_open,
	cmd_folder,
	cmd_save,
	cmd_save_as,
	cmd_close,
	cmd_settings,
	cmd_quit,
	cmd_undo,
	cmd_redo,
	cmd_cut,
	cmd_copy,
	cmd_paste,
	cmd_all,
	cmd_find,
	cmd_next,
	cmd_previous,
	cmd_replace,
	cmd_line,
	cmd_files,
	cmd_commands,
	cmd_sidebar,
	cmd_refresh,
	cmd_wrap,
	cmd_numbers,
	cmd_status,
	cmd_tab_next,
	cmd_tab_prev,
	cmd_count
} command_t;

typedef enum {
	ask_none,
	ask_open,
	ask_save,
	ask_replace,
	ask_close,
	ask_quit,
	ask_error,
	ask_settings
} ask_t;

typedef enum {
	drag_none,
	drag_text,
	drag_scroll
} drag_t;

typedef struct {
	view_t view;
	ui_t *ui;
	ui_window_t *window;
	ui_menu_bar_t *menu;
	gfx_rect_t rect;
	gfx_bitmap_t *bitmap;
	ui_entry_t *query;
	/** Used by Find Next and Replace All */
	char *needle;
	/** Destination awaiting confirmation */
	char *target;
	ask_t ask;
	drag_t drag;
	int grab;
	bool over_side;
	bool dirty;
	document_t *caption_doc;
} editor_t;

extern errno_t window_create(editor_t *);
extern void window_destroy(editor_t *);
extern void window_update(editor_t *, bool);
extern void window_message(editor_t *, const char *);
extern void editor_open(editor_t *, const char *);
extern void editor_command(editor_t *, command_t);
extern void editor_file_command(editor_t *, command_t);
extern void editor_close(editor_t *, document_t *);
extern void editor_error(editor_t *, errno_t);
extern errno_t editor_menus(editor_t *);
extern bool editor_key(editor_t *, kbd_event_t *);
extern void editor_panel(editor_t *, panel_t);
extern void editor_choose(editor_t *);
extern bool editor_shortcut(editor_t *, kbd_event_t *);
extern bool editor_panel_key(editor_t *, kbd_event_t *);
extern void editor_word(document_t *, size_t);
extern void settings_load(settings_t *);
extern errno_t settings_open(editor_t *);
extern void settings_saved(editor_t *, const char *);
extern void port_commands(editor_t *);
extern void restart_start(editor_t *);
extern void restart_open(editor_t *, int, char **);

#endif

/** @}
 */
