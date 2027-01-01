/*
 * Copyright (c) 2026 Jiri Svoboda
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

/** @file Directory view shared by the desktop and the file dialogs.
 *
 * Only plain types cross the boundary between libgfx and Toaru graphics.
 */

#ifndef _UI_FILEVIEW_H
#define _UI_FILEVIEW_H

#include <errno.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum {
	ui_fv_grid,
	ui_fv_tiles,
	ui_fv_list
} ui_file_view_mode_t;

typedef struct {
	char name[256];
	const char *icon;
	const char *kind;
	uint64_t size;
	bool directory;
	bool hidden;
	bool selected;
} ui_file_item_t;

enum {
	ui_fv_max_places = 12,
	ui_fv_max_crumbs = 12,
	ui_fv_history = 32
};

/** Hit targets. Non-negative values index visible files. */
enum {
	ui_fv_none = -100,
	ui_fv_back,
	ui_fv_forward,
	ui_fv_up,
	ui_fv_location,
	ui_fv_search,
	ui_fv_icons,
	ui_fv_details,
	ui_fv_scrollbar,
	ui_fv_space,
	ui_fv_place,
	ui_fv_crumb = ui_fv_place + ui_fv_max_places
};

typedef struct {
	char *path;
	const char *title;
	const char *icon;
	int y;
} ui_file_place_t;

typedef struct {
	char *history[ui_fv_history];
	int current;
	int last;
	const char *dir;
	ui_file_place_t places[ui_fv_max_places];
	int nplaces;
	int storage;
	/** Sorted directory and pointers to the visible subset. */
	ui_file_item_t *files;
	int count;
	ui_file_item_t **items;
	int visible;
	int cursor;
	int hover;
	bool hidden;
	char *extensions;
	const char *error;
	ui_file_view_mode_t mode;
	/** Location / local search editor, offsets in UTF-8 bytes. */
	int editing;
	char input[4096];
	size_t caret;
	bool select_all;
	/** Geometry in pixels, relative to the application area. */
	int width, height, side, top, left, field, field_width;
	int columns, cell, row, scroll, maximum, thumb, thumb_y;
	int ncrumbs;
	struct {
		int x, width;
		size_t start, end;
	} crumbs[ui_fv_max_crumbs];
} ui_file_view_t;

extern errno_t ui_file_view_init(ui_file_view_t *, const char *, const char *);
extern void ui_file_view_fini(ui_file_view_t *);
extern char *ui_file_view_path(const char *, const char *);
extern bool ui_file_view_allowed(ui_file_view_t *, const char *);
extern errno_t ui_file_view_go(ui_file_view_t *, const char *);
extern void ui_file_view_action(ui_file_view_t *, int);
extern bool ui_file_view_key(ui_file_view_t *, int, uint32_t, bool, bool);
extern void ui_file_view_filter(ui_file_view_t *);
extern void ui_file_view_select(ui_file_view_t *, int, bool);
extern void ui_file_view_move(ui_file_view_t *, int);
extern void ui_file_view_layout(ui_file_view_t *, int, int);
extern int ui_file_view_hit(ui_file_view_t *, int, int);
extern void ui_file_view_scroll(ui_file_view_t *, int);
extern void ui_file_view_draw(ui_file_view_t *, void *, int);
extern void ui_file_view_size(char *, size_t, uint64_t);

#endif
