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

/** @addtogroup websrv
 * @{
 */
/**
 * @file Parts of the web engine
 */

#ifndef SERVER_H
#define SERVER_H

#include <adt/list.h>
#include <errno.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <strbuf.h>
#include <types/vgfx/context.h>
#include <types/vgfx/font.h>

#include "netsurf/browser_window.h"
#include "netsurf/content.h"
#include "netsurf/layout.h"
#include "netsurf/mouse.h"
#include "netsurf/netsurf.h"
#include "netsurf/plotters.h"
#include "netsurf/types.h"
#include "netsurf/window.h"
#include "utils/errors.h"
#include <netsurf_port.h>
#include <time.h>

struct form_control;
struct hlcache_handle;
struct nsurl;

/** Message of a page or of the engine */
typedef struct {
	/** Number of the message from the start of the view */
	unsigned number;
	/** Letter: l log, i info, w warning, e error */
	char level;
	char *text;
} console_t;

/** Start of a message with value of a script */
#define value_mark "helenos-value:"

enum {
	console_max = 200
};

/** Time of one kind of work without what was done inside it */
typedef struct {
	usec_t time;
	unsigned count;
} trace_sum_t;

/** Loading of a page */
typedef struct {
	usec_t start;
	/** Zero until it happens */
	usec_t first_drawn;
	usec_t end;
	trace_sum_t before[port_work_count];
} trace_load_t;

/** Request for a server, times are zero until it happens */
typedef struct {
	unsigned id;
	char *url;
	bool post;
	char type[64];
	int status;
	/** Used a connection which was open */
	bool reused;
	/** The answer was in the cache */
	bool kept;
	usec_t start;
	usec_t connected;
	usec_t headers;
	usec_t end;
	/** Bytes of the body before and after unpacking */
	uint64_t received;
	uint64_t size;
	char *error;
} trace_request_t;

/** View with a page, NetSurf calls it a window */
struct gui_window {
	struct gui_window *next;
	unsigned id;
	/** View whose page has opened this one or zero */
	unsigned opener;
	/** It should be shown at once */
	bool foreground;
	struct browser_window *bw;

	/** Memory shared with the client or @c NULL */
	uint32_t *pixels;
	int width;
	int height;
	/** Position of the page */
	int scroll_x;
	int scroll_y;
	/** What has to be drawn, relative to the view, empty if x0 >= x1 */
	struct rect dirty;
	/** Position of the pointer in the view */
	bool pointed;
	int pointer_x;
	int pointer_y;
	/** Pixels in the memory are at this position of the page */
	bool drawn;
	int drawn_x;
	int drawn_y;

	trace_load_t load;
	/** The page was changed and not drawn yet */
	bool fresh;

	char *title;
	char *url;
	char *status;
	bool loading;
	gui_pointer_shape pointer;
	/** Text cursor in the page */
	bool caret;
	int caret_x;
	int caret_y;
	int caret_height;

	/** Button that is pressed, or zero */
	int button;
	bool dragging;
	int press_x;
	int press_y;
	uint64_t click_time;
	int clicks;

	/** List of options that waits for the choice */
	struct form_control *menu;
	/** Field that waits for a file */
	struct form_control *file;
	struct hlcache_handle *file_page;

	/** Whether the last search has found something, -1 is unknown */
	int find_found;

	/** Scripts have failed and there is nothing to see */
	bool empty;

	console_t console[console_max];
	size_t nconsole;
	unsigned console_number;
	/** Result of a script that is being evaluated */
	char *result;
	bool want_result;
};

/** What the client allows and where the engine keeps its data */
typedef struct {
	unsigned flags;
	/** Directory for cookies or @c NULL to keep them only in memory */
	char *profile;
	/** Directory for downloaded files or @c NULL to refuse them */
	char *downloads;
} setup_t;

/** Where a request goes */
typedef struct {
	char *host;
	uint16_t port;
	bool plain;
	char *target;
	/** Lines with usual headers and cookies */
	char *headers;
} http_target_t;

extern setup_t setup;

/* engine.c */
extern errno_t engine_start(void);
extern void engine_stop(void);
extern void engine_lock(void);
extern void engine_unlock(void);
extern nserror engine_schedule(int, void (*)(void *), void *);
extern void engine_wake(void);
/** Say to the client that something has changed */
extern void engine_changed(void);
extern unsigned engine_changes;
extern char *engine_clipboard;
extern unsigned engine_copies;
extern void engine_set_clipboard(const char *);

/* view.c */
extern struct gui_window *views;
extern struct gui_window_table view_table;
extern struct gui_search_table search_table;
extern errno_t view_create(int, int, unsigned *);
extern void view_close(struct gui_window *);
extern struct gui_window *view_find(unsigned);
extern errno_t view_share(struct gui_window *, uint32_t *, int, int);
extern errno_t view_draw(struct gui_window *, struct rect *);
extern errno_t view_action(struct gui_window *, unsigned, int, int, unsigned,
    const char *);
extern void view_state(struct gui_window *, strbuf_t *);
extern void view_scroll_to(struct gui_window *, int, int);
extern void view_log(struct gui_window *, char, const char *, size_t);
extern void view_click(struct gui_window *, int, int);

/* plot.c */
/** Where it is drawn */
typedef struct {
	vgfx_context_t *context;
	/** Pixels or @c NULL if the output is not a bitmap */
	uint32_t *pixels;
	int width;
	int height;
	struct rect clip;
	/** The clip is set in the context */
	bool clipped;
	/** Number of saved states below the clip */
	int saved;
} plot_target_t;

extern void plot_init(void);
extern void paint_init(void);
extern const struct plotter_table plot_table;
extern struct gui_layout_table font_table;
extern errno_t plot_begin_bitmap(plot_target_t *, uint32_t *, int, int);
extern void plot_begin_context(plot_target_t *, vgfx_context_t *);
extern void plot_end(plot_target_t *);
/** Get a font of the system: bold, with letters of the same width */
extern vgfx_font_t *plot_font(bool, bool);

/* picture.c */
struct bitmap {
	link_t link;
	/** Pixels or @c NULL if they are not decoded now */
	uint32_t *pixels;
	/** Size for the page */
	int width;
	int height;
	/** Size of pixels in the memory, it can be smaller */
	int stored_width;
	int stored_height;
	bool opaque;
	/** File which can be decoded again or @c NULL */
	struct content *source;
	/** Picture which is drawn for every size or @c NULL */
	struct svg *svg;
	/** Size for which it was drawn */
	int asked_width;
	int asked_height;
	bool failed;
};
extern bool picture_prepare(struct bitmap *, int, int);
extern struct gui_bitmap_table picture_table;
extern nserror picture_init(void);

/* http.c */
extern nserror http_register(void);
extern bool http_prepare(struct nsurl *, http_target_t *);
extern void http_target_fini(http_target_t *);

/* socket.c */
extern void socket_register(void);
extern nserror file_register(void);

/* trace.c */
extern void trace_init(void);

extern void cache_init(void);
extern bool cache_find(const char *, strbuf_t *, uint8_t **, size_t *);
extern void cache_store(const char *, const strbuf_t *, const uint8_t *,
    size_t);
extern usec_t trace_now(void);
extern void trace_begin(port_work_t, const char *);
extern void trace_end(void);
extern unsigned trace_request_add(const char *, bool);
extern trace_request_t *trace_request(unsigned);
extern void trace_request_end(unsigned, const char *);
extern void trace_load(trace_load_t *);
extern void trace_list_requests(const trace_load_t *, strbuf_t *);
extern void trace_list_work(const trace_load_t *, strbuf_t *);

/* download.c */
extern struct gui_download_table download_table;
extern void download_list(strbuf_t *);
extern errno_t download_cancel(unsigned);

/* inspect.c */
extern bool inspect_empty(struct gui_window *);
extern errno_t inspect_text(struct gui_window *, strbuf_t *);
extern errno_t inspect_elements(struct gui_window *, bool, strbuf_t *);
extern errno_t inspect_dom(struct gui_window *, strbuf_t *);
extern errno_t inspect_context(struct gui_window *, int, int, strbuf_t *);
extern errno_t inspect_value(struct gui_window *, const char *, strbuf_t *);
extern errno_t inspect_click(struct gui_window *, unsigned);
extern errno_t inspect_fill(struct gui_window *, unsigned, const char *);

/* export.c */
extern void webfont_init(void);
struct ligatures;
extern vgfx_font_t *webfont_find(lwc_string *const *, int *, bool *,
    const struct ligatures **);

extern errno_t export_pdf(struct gui_window *, const char *);

#endif

/** @}
 */
