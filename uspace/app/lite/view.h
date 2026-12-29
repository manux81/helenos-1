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
 * @file Layout and drawing of the editor
 */

#ifndef LITE_VIEW_H
#define LITE_VIEW_H

#include <stdint.h>
#include "document.h"
#include "project.h"

enum {
	tab_height = 40,
	add_width = 42,
	status_height = 26,
	item_height = 25,
	side_width = 210,
	scroll_width = 12,
	panel_top = tab_height + 6,
	panel_head = 46,
	panel_label = 116,
	max_results = 64
};

typedef enum {
	panel_none,
	panel_commands,
	panel_files,
	panel_find,
	panel_replace_find,
	panel_replace,
	panel_line,
	panel_folder
} panel_t;

typedef struct {
	const char *label;
	const char *shortcut;
	size_t index;
	int score;
} result_t;

typedef struct {
	unsigned width;
	unsigned height;
	unsigned font;
	unsigned tab;
	bool wrap;
	bool numbers;
	bool status;
	bool indent;
	bool highlight;
	bool crlf;
	bool bom;
	bool extension;
} settings_t;

/** Only basic types cross the boundary between libgfx and libtoaru. */
typedef struct {
	list_t documents;
	document_t *doc;
	settings_t settings;
	project_t project;
	bool sidebar;
	bool numbers;
	bool status;
	bool wrap;
	uint32_t *pixels;
	int stride;
	int width;
	int height;
	int cell;
	int line;
	int x;
	int y;
	int side;
	int bottom;
	size_t columns;
	size_t rows;
	size_t first_tab;
	int tab_width;
	int hover;
	int thumb_top;
	int thumb_height;
	panel_t panel;
	int panel_x;
	int panel_width;
	size_t page;
	result_t results[max_results];
	size_t nresults;
	size_t selected;
	const char *message;
} view_t;

extern int view_cell(unsigned);
extern void view_layout(view_t *, bool);
extern void view_draw(view_t *);
extern size_t view_position(view_t *, int, int);
extern size_t view_column(view_t *);
extern size_t view_first_result(view_t *);

#endif

/** @}
 */
