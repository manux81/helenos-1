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

/** @addtogroup preview
 * @{
 */
/**
 * @file Preview of documents and pictures
 */

#ifndef PREVIEW_H
#define PREVIEW_H

#include <adt/list.h>
#include <doc/doc.h>
#include <errno.h>
#include <fibril_synch.h>
#include <gfx/bitmap.h>
#include <gfx/coord.h>
#include <io/kbd_event.h>
#include <io/pos_event.h>
#include <pdf/pdf.h>
#include <preview/document.h>
#include <print/dialog.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <ui/entry.h>
#include <ui/filedialog.h>
#include <ui/fixed.h>
#include <ui/menubar.h>
#include <ui/menuentry.h>
#include <ui/msgdialog.h>
#include <ui/promptdialog.h>
#include <ui/selectdialog.h>
#include <ui/ui.h>
#include <ui/window.h>

#define NAME "Preview"

enum {
	max_undo = 50,
	max_recent = 10,
	/** Height of parts of the window */
	menu_h = 22,
	/** Title and buttons */
	head_h = 52,
	side_w = 220,
	bar_w = 14,
	/** Space between pages */
	page_gap = 14,
	thumb_w = 112,
	thumb_h = 150
};

/** What is under the pointer, buttons have numbers from zero */
enum {
	hover_none = -1,
	hover_find_prev = 100,
	hover_find_next,
	hover_document = 200,
	hover_document_close = 400,
	/** Start of the application */
	hover_open = 999,
	hover_recent = 1000
};

/** Page of the document as it is going to be saved */
typedef struct {
	/** Number of the page in the file */
	size_t source;
	/** How it was turned by the user, clockwise in degrees */
	int rotate;
} page_t;

/** Annotation */
typedef struct {
	/** Number of the page in the file */
	size_t source;
	/** The points are in coordinates of the original page */
	pdf_note_t note;
} note_t;

/** Everything that can be changed. It is copied for every change. */
typedef struct {
	page_t *pages;
	size_t npages;
	note_t *notes;
	size_t nnotes;
	/** Visible part of the picture, it is empty if it was not changed */
	double crop[4];
	/** Number of the change that made it */
	unsigned long change;
} model_t;

typedef enum {
	doc_loading,
	doc_ready,
	/** It cannot be shown, there is a reason */
	doc_failed
} doc_state_t;

typedef enum {
	zoom_fixed,
	zoom_page,
	zoom_width
} zoom_mode_t;

typedef enum {
	/** Unknown */
	links_none = 0,
	links_loaded
} links_state_t;

/** Part of the drawn page or its miniature */
typedef struct {
	link_t link;
	struct document *document;
	bool thumb;
	size_t source;
	int rotate;
	double scale;
	/** Version of the page in the document */
	unsigned version;
	int x;
	int y;
	int width;
	int height;
	uint32_t *pixels;
	unsigned missing;
} tile_t;

/** Text of a page */
typedef struct {
	bool loaded;
	pdf_text_t text;
	unsigned long used;
} page_text_t;

typedef enum {
	op_none,
	op_write,
	op_print
} op_kind_t;

/** Work that was requested by a command */
typedef struct {
	op_kind_t kind;
	preview_write_t params;
	preview_write_page_t *pages;
	size_t count;
	char *path;
	/** The file has all changes, they do not have to be saved again */
	bool complete;
} op_t;

typedef struct document {
	link_t link;
	struct app *app;
	char *path;
	doc_state_t state;
	errno_t error;
	/** Closed by the user, the worker destroys it */
	bool closed;
	preview_doc_t *doc;
	preview_kind_t kind;
	char *password;
	model_t *model;
	model_t *undo[max_undo];
	size_t nundo;
	model_t *redo[max_undo];
	size_t nredo;
	/** Number of the change that was saved and of the last one */
	unsigned long saved;
	unsigned long last_change;

	/* What is shown */
	zoom_mode_t mode;
	/** Percent */
	double zoom;
	int scroll_x;
	int scroll_y;
	size_t page;
	/** Page to which it should go after it is loaded */
	size_t first_page;
	/** It was open the last time, how it was shown then */
	bool reopened;
	zoom_mode_t first_mode;
	double first_zoom;
	/** Positions of pages, there is one more at the end */
	int *tops;
	/** Width of the widest page */
	int width;
	bool layout_valid;
	int side_scroll;

	/** Versions of pages in the file, they change with annotations */
	unsigned *versions;
	/** Versions that are known to the process of the document */
	unsigned *sent;
	/** Some versions differ */
	bool notes_changed;
	page_text_t *texts;
	preview_item_t **links;
	size_t *nlinks;
	uint8_t *links_state;
	preview_item_t *outline;
	size_t noutline;
	preview_item_t *info;
	size_t ninfo;
	bool items_loaded;

	/* Selected text or area of a page */
	bool selected;
	size_t sel_page;
	size_t sel_start;
	size_t sel_end;
	bool area_selected;
	double area[4];
	/** Selected annotation or SIZE_MAX */
	size_t sel_note;

	/* Searching */
	char *find;
	/** Occurrences on pages in the file, -1 if it is not known */
	int *found;
	size_t find_page;
	size_t find_start;
	size_t find_end;
	bool find_shown;
	/** Direction in which the next occurrence should be found or zero */
	int find_dir;
	/** Searched pages */
	unsigned find_count;

	/* Worker */
	fibril_semaphore_t work;
	/** Tile that is being drawn */
	tile_t *drawing;
	op_t op;
	bool busy;
} document_t;

typedef enum {
	tool_select,
	tool_area,
	tool_highlight,
	tool_underline,
	tool_text,
	tool_box,
	tool_ink
} tool_t;

typedef enum {
	side_pages,
	side_outline,
	side_info
} side_mode_t;

typedef enum {
	cmd_open,
	cmd_recent,
	cmd_close,
	cmd_save,
	cmd_save_as,
	cmd_export,
	cmd_print,
	cmd_quit,
	cmd_undo,
	cmd_redo,
	cmd_copy,
	cmd_select_all,
	cmd_find,
	cmd_find_next,
	cmd_find_prev,
	cmd_delete,
	cmd_zoom_in,
	cmd_zoom_out,
	cmd_zoom_100,
	cmd_fit_page,
	cmd_fit_width,
	cmd_sidebar,
	cmd_side_pages,
	cmd_side_outline,
	cmd_side_info,
	cmd_full_screen,
	cmd_page_prev,
	cmd_page_next,
	cmd_page_first,
	cmd_page_last,
	cmd_page_go,
	cmd_tab_next,
	cmd_rotate_left,
	cmd_rotate_right,
	cmd_page_up,
	cmd_page_down,
	cmd_page_delete,
	cmd_extract,
	cmd_crop,
	cmd_uncrop,
	cmd_tool_select,
	cmd_tool_area,
	cmd_tool_highlight,
	cmd_tool_underline,
	cmd_tool_text,
	cmd_tool_box,
	cmd_tool_ink,
	cmd_count
} command_t;

/** What the open dialog is for */
typedef enum {
	ask_none,
	ask_open,
	ask_save,
	ask_export,
	ask_extract_file,
	ask_password,
	ask_page,
	ask_extract,
	ask_note,
	ask_close,
	ask_quit,
	ask_message,
	ask_replace,
	ask_recent
} ask_t;

/** Pixels in memory where everything is drawn */
typedef struct {
	uint32_t *pixels;
	int width;
	int height;
	int pitch;
	/** Only this part can be changed */
	int x0;
	int y0;
	int x1;
	int y1;
} canvas_t;

typedef struct app {
	ui_t *ui;
	ui_window_t *window;
	ui_fixed_t *fixed;
	ui_menu_bar_t *menu;
	ui_menu_entry_t *entries[cmd_count];
	ui_control_t *control;
	ui_entry_t *search;
	bool search_active;
	/** Area below the menu */
	gfx_rect_t rect;
	gfx_bitmap_t *bitmap;
	canvas_t canvas;
	bool full;
	/** Changing between full screen and window */
	bool switching;

	list_t documents;
	document_t *current;
	/** Drawn parts of pages, the last used one is the first */
	list_t tiles;
	size_t tiles_size;
	unsigned long counter;

	bool side;
	side_mode_t side_mode;
	tool_t tool;
	uint32_t note_color;
	char status[160];
	/** Number of the message, old ones disappear */
	unsigned status_id;

	/* Pointer */
	int hover;
	/** The pointer is above the side panel */
	bool over_side;
	int pressed;
	enum {
		drag_none,
		drag_pan,
		drag_text,
		drag_area,
		drag_ink,
		drag_bar_v,
		drag_bar_h,
		drag_side_bar,
		drag_page
	} drag;
	gfx_coord2_t press_pos;
	gfx_coord2_t last_pos;
	bool moved;
	size_t drag_index;
	size_t drop_index;
	vgfx_point_t *ink;
	size_t nink;

	/* Dialogs, there is only one */
	ask_t ask;
	document_t *ask_document;
	ui_file_dialog_t *file_dialog;
	ui_prompt_dialog_t *prompt;
	ui_msg_dialog_t *message;
	ui_select_dialog_t *select;
	print_dialog_t *print;
	doc_t *print_doc;
	size_t *extract;
	size_t nextract;
	/** File that is going to be written and what it is */
	char *target;
	ask_t target_kind;
	char *recent[max_recent];
	size_t nrecent;
	/** Place of an annotation with text */
	size_t note_source;
	double note_x;
	double note_y;
} app_t;

/* draw.c */
extern void canvas_clip(canvas_t *, int, int, int, int);
extern void canvas_fill(canvas_t *, int, int, int, int, uint32_t);
extern void canvas_mix(canvas_t *, int, int, int, int, uint32_t);
extern void canvas_round(canvas_t *, int, int, int, int, int, uint32_t,
    uint32_t);
extern void canvas_line(canvas_t *, double, double, double, double, double,
    uint32_t);
extern void canvas_dashed(canvas_t *, int, int, int, int);
extern int canvas_text(canvas_t *, int, int, int, int, bool, uint32_t,
    const char *);
extern int text_width(int, bool, const char *);
extern void canvas_blit(canvas_t *, int, int, int, int, const uint32_t *, int,
    int);
extern void canvas_icon(canvas_t *, const char *, int, int, int, uint32_t);

/* document.c */
extern document_t *document_open(app_t *, const char *, size_t);
extern void document_close(document_t *);
extern void document_retry(document_t *, const char *);
extern void document_wake(document_t *);
extern bool document_modified(const document_t *);
extern const char *document_name(const document_t *);
extern void document_page_size(const document_t *, size_t, double *,
    double *);
extern double document_unit(const document_t *);
extern tile_t *tile_find(document_t *, bool, size_t, int, double, int, int);
extern void tiles_drop(document_t *);
extern pdf_text_t *document_text(document_t *, size_t);
extern void document_start(document_t *, op_t *);

/* edit.c */
extern model_t *model_create(size_t);
extern void model_destroy(model_t *);
extern model_t *edit_begin(document_t *);
extern void edit_done(document_t *);
extern bool edit_undo(document_t *, bool);
extern errno_t edit_add_note(document_t *, size_t, pdf_note_kind_t, uint32_t,
    const vgfx_point_t *, size_t, const char *, double);
extern void edit_text_note(document_t *, pdf_note_kind_t);
extern size_t edit_note_at(document_t *, size_t, double, double);
extern bool edit_can_pages(const document_t *);
extern errno_t edit_crop(document_t *, const double *);
extern size_t text_lines(const pdf_text_t *, size_t, size_t,
    vgfx_point_t **);

/* search.c */
extern void search_start(document_t *, const char *, int);
extern void search_clear(document_t *);
extern void search_next(document_t *, int);
extern void search_step(document_t *);
extern size_t search_job(document_t *);
extern void search_found(document_t *, size_t, const pdf_text_t *);
extern void search_status(document_t *, char *, size_t);

/* view.c */
extern void view_layout(app_t *, document_t *);
extern void view_paint(app_t *);
extern void view_rect(app_t *, gfx_rect_t *);
extern void view_scroll(app_t *, int, int);
extern void view_go(app_t *, size_t);
extern void view_show_char(app_t *, size_t, size_t);
extern void view_zoom(app_t *, zoom_mode_t, double);
extern bool view_pos_event(app_t *, pos_event_t *);
extern bool view_next_tile(document_t *, tile_t *);
extern bool view_needs(document_t *, const tile_t *);
extern size_t view_text_page(document_t *, bool);
extern size_t view_count(const document_t *);
extern void view_point(app_t *, int, int, size_t *, double *, double *);

/* side.c */
extern void side_paint(app_t *);
extern bool side_pos_event(app_t *, pos_event_t *);
extern bool side_next_tile(document_t *, tile_t *);
extern void side_show_page(app_t *);
extern void side_search_rect(app_t *, gfx_rect_t *);

/* command.c */
extern void command(app_t *, command_t);
extern void command_open(app_t *, const char *, size_t);
extern void command_update(app_t *);
extern bool command_enabled(const app_t *, command_t);
extern void ask_for(app_t *, ask_t, document_t *, const char *);
extern void print_show(document_t *, doc_t *);
extern void document_loaded(document_t *);

/* window.c */
extern errno_t window_create(app_t *);
extern void window_destroy(app_t *);
extern void window_update(app_t *);
extern void window_paint(app_t *);
extern void window_paint_part(app_t *, int, int, int, int);
extern void window_caption(app_t *);
extern void tools_paint(app_t *);
extern void clear_status(app_t *);
extern void set_status(app_t *, const char *, ...)
    __attribute__((format(printf, 2, 3)));
extern void window_select(app_t *, int, bool);
extern void window_search(app_t *, int);

/* recent.c */
extern void recent_load(app_t *);
extern void recent_add(app_t *, const char *);

/* restart.c */
extern void restart_open(app_t *, const char *const *, size_t);
extern void restart_start(app_t *);

/* remote.c */
extern errno_t remote_start(app_t *);

#endif

/** @}
 */
