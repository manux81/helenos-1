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

/** @addtogroup taskmgr
 * @{
 */
/** @file Task Manager
 *
 * Shows CPU and memory usage and a list of tasks that can be sorted and
 * searched. Allows to end a task.
 */

#include <ctype.h>
#include <errno.h>
#include <fibril.h>
#include <gfx/color.h>
#include <gfx/render.h>
#include <gfx/text.h>
#include <inttypes.h>
#include <macros.h>
#include <io/kbd_event.h>
#include <io/keycode.h>
#include <io/pos_event.h>
#include <stats.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <str.h>
#include <toaru/theme.h>
#include <str_error.h>
#include <task.h>
#include <time.h>
#include <ui/command.h>
#include <ui/control.h>
#include <ui/entry.h>
#include <ui/fixed.h>
#include <ui/msgdialog.h>
#include <ui/paint.h>
#include <ui/pbutton.h>
#include <ui/resource.h>
#include <ui/scrollbar.h>
#include <ui/ui.h>
#include <ui/wdecor.h>
#include <ui/window.h>

#define NAME "taskmgr"

enum {
	/** Dimensions of application area */
	app_width = 620,
	app_height = 478,
	margin = 8,
	/** Tabs and search */
	toolbar_y = 8,
	toolbar_h = 24,
	tab_w = 76,
	search_w = 190,
	/** Graphs */
	graph_y = 62,
	graph_h = 76,
	/** Each sample is this wide */
	sample_w = 4,
	samples_max = 74,
	/** Task list */
	list_y = 150,
	header_h = 20,
	row_h = 18,
	rows = 15,
	sbar_w = 20,
	/** Refresh period in microseconds */
	refresh_period = 1000000
};

typedef enum {
	col_name,
	col_kind,
	col_id,
	col_cpu,
	col_user,
	col_system,
	col_time,
	col_threads,
	col_mem,
	col_mem_perc,
	col_virt,
	col_rate,
	col_sent,
	col_received,
	col_irqs
} column_t;

/** Column of the task list */
typedef struct {
	column_t col;
	const char *caption;
	/** Edges of text relative to the list */
	gfx_coord_t x0;
	gfx_coord_t x1;
	/** Align to the left */
	bool left;
} column_desc_t;

enum {
	cols_max = 8
};

/** Set of columns */
typedef struct {
	const char *caption;
	column_t sort;
	size_t ncols;
	column_desc_t cols[cols_max];
} tab_t;

static const tab_t tabs[] = {
	{
		"CPU", col_cpu, 8, {
			{ col_name, "Task", 6, 170, true },
			{ col_kind, "Kind", 178, 246, true },
			{ col_id, "ID", 246, 284, false },
			{ col_cpu, "CPU", 284, 340, false },
			{ col_user, "User", 340, 396, false },
			{ col_system, "System", 396, 456, false },
			{ col_time, "CPU Time", 456, 522, false },
			{ col_threads, "Thr.", 522, 566, false }
		}
	},
	{
		"Memory", col_mem, 6, {
			{ col_name, "Task", 6, 170, true },
			{ col_kind, "Kind", 178, 246, true },
			{ col_id, "ID", 246, 284, false },
			{ col_mem, "Memory", 284, 380, false },
			{ col_mem_perc, "% of RAM", 380, 470, false },
			{ col_virt, "Virtual", 470, 566, false }
		}
	},
	{
		"IPC", col_rate, 7, {
			{ col_name, "Task", 6, 170, true },
			{ col_kind, "Kind", 178, 246, true },
			{ col_id, "ID", 246, 284, false },
			{ col_rate, "Msgs/s", 284, 350, false },
			{ col_sent, "Sent", 350, 422, false },
			{ col_received, "Received", 422, 500, false },
			{ col_irqs, "IRQs", 500, 566, false }
		}
	}
};

enum {
	tabs_count = sizeof(tabs) / sizeof(tabs[0])
};

typedef enum {
	clr_face,
	clr_text,
	clr_dim,
	clr_paper,
	clr_stripe,
	clr_sel,
	clr_sel_text,
	clr_header,
	clr_line,
	clr_graph_bg,
	clr_graph_grid,
	clr_graph_text,
	clr_tab,
	clr_user,
	clr_user_fill,
	clr_system,
	clr_system_fill,
	clr_mem,
	clr_mem_fill,
	clr_count
} color_id_t;

/** Get color in the current theme. */
static uint32_t color_rgb(color_id_t id)
{
	const uint32_t rgb[clr_count] = {
		[clr_face] = THEME_FACE,
		[clr_text] = THEME_TEXT,
		[clr_dim] = THEME_TEXT_DIM,
		[clr_paper] = THEME_PAPER,
		[clr_stripe] = THEME_STRIPE,
		[clr_sel] = THEME_SELECT,
		[clr_sel_text] = THEME_SELECT_TEXT,
		[clr_header] = THEME_RAISED,
		[clr_line] = THEME_LINE,
		[clr_graph_bg] = THEME_PAPER,
		[clr_graph_grid] = theme_mix(THEME_LINE, THEME_PAPER, 100),
		[clr_graph_text] = THEME_TEXT_DIM,
		[clr_tab] = THEME_RAISED,
		[clr_user] = 0x62d26f,
		[clr_user_fill] = theme_mix(0x62d26f, THEME_PAPER, 160),
		[clr_system] = 0xf07f5a,
		[clr_system_fill] = theme_mix(0xf07f5a, THEME_PAPER, 160),
		[clr_mem] = 0x5aa9f5,
		[clr_mem_fill] = theme_mix(0x5aa9f5, THEME_PAPER, 160)
	};

	return rgb[id];
}

/** Task as displayed in the list */
typedef struct {
	task_id_t id;
	char name[TASK_NAME_BUFLEN];
	const char *kind;
	size_t resmem;
	size_t virtmem;
	size_t threads;
	uint64_t ucycles;
	uint64_t kcycles;
	/** CPU usage in tenths of percent */
	unsigned user;
	unsigned system;
	/** Calls sent and received */
	uint64_t sent;
	uint64_t received;
	uint64_t irqs;
	/** Calls since the last sample */
	uint64_t rate;
} row_t;

typedef struct {
	ui_t *ui;
	ui_window_t *window;
	ui_resource_t *res;
	gfx_context_t *gc;
	ui_control_t *ctl;
	ui_scrollbar_t *sbar;
	ui_pbutton_t *end_btn;
	ui_entry_t *search;
	ui_msg_dialog_t *dialog;
	gfx_color_t *color[clr_count];
	/** Application area */
	gfx_rect_t rect;

	/** All tasks */
	row_t *tasks;
	size_t ntasks;
	/** Tasks that match the search, sorted */
	row_t **vis;
	size_t nvis;
	char filter[32];
	size_t tab;
	size_t nthreads;
	size_t top;
	column_t sort;
	bool descending;
	/** Selected task or zero */
	task_id_t selected;
	/** Task that the confirmation dialog is about */
	task_id_t victim;
	char message[128];

	uint64_t idle;
	uint64_t busy;
	uint64_t mem_used;
	uint64_t mem_total;
	/** Processor frequency */
	uint64_t mhz;
	/** CPU usage history in permille, the newest sample is the last one */
	unsigned user_hist[samples_max];
	unsigned system_hist[samples_max];
	/** Memory usage history in KiB */
	unsigned mem_hist[samples_max];
	size_t nsamples;
} taskmgr_t;

static void wnd_close(ui_window_t *, void *);
static void wnd_kbd(ui_window_t *, void *, kbd_event_t *);
static void wnd_theme(ui_window_t *, void *);

static ui_window_cb_t window_cb = {
	.close = wnd_close,
	.kbd = wnd_kbd,
	.theme = wnd_theme
};

static errno_t tm_paint(void *);
static ui_evclaim_t tm_pos_event(void *, pos_event_t *);

static ui_control_ops_t tm_ctl_ops = {
	.paint = tm_paint,
	.pos_event = tm_pos_event
};

static void end_clicked(ui_pbutton_t *, void *);

static ui_pbutton_cb_t end_btn_cb = {
	.clicked = end_clicked
};

static void dialog_button(ui_msg_dialog_t *, void *, unsigned);
static void dialog_close(ui_msg_dialog_t *, void *);

static ui_msg_dialog_cb_t dialog_cb = {
	.button = dialog_button,
	.close = dialog_close
};

static void sbar_up(ui_scrollbar_t *, void *);
static void sbar_down(ui_scrollbar_t *, void *);
static void sbar_page_up(ui_scrollbar_t *, void *);
static void sbar_page_down(ui_scrollbar_t *, void *);
static void sbar_moved(ui_scrollbar_t *, void *, gfx_coord_t);

static ui_scrollbar_cb_t sbar_cb = {
	.up = sbar_up,
	.down = sbar_down,
	.page_up = sbar_page_up,
	.page_down = sbar_page_down,
	.moved = sbar_moved
};

/** Fill rectangle given by coordinates relative to application area. */
static void fill(taskmgr_t *tm, color_id_t color, gfx_coord_t x, gfx_coord_t y,
    gfx_coord_t w, gfx_coord_t h)
{
	gfx_rect_t rect;

	rect.p0.x = tm->rect.p0.x + x;
	rect.p0.y = tm->rect.p0.y + y;
	rect.p1.x = rect.p0.x + w;
	rect.p1.y = rect.p0.y + h;

	(void) gfx_set_color(tm->gc, tm->color[color]);
	(void) gfx_fill_rect(tm->gc, &rect);
}

/** Draw text vertically centered around y. */
static void text(taskmgr_t *tm, color_id_t color, gfx_coord_t x, gfx_coord_t y,
    gfx_coord_t width, gfx_halign_t halign, const char *str)
{
	gfx_text_fmt_t fmt;
	gfx_coord2_t pos;

	gfx_text_fmt_init(&fmt);
	fmt.font = ui_resource_get_font(tm->res);
	fmt.color = tm->color[color];
	fmt.halign = halign;
	fmt.valign = gfx_valign_center;
	fmt.abbreviate = gfx_abbrev_end;
	fmt.width = width;

	pos.x = tm->rect.p0.x + x;
	pos.y = tm->rect.p0.y + y;
	(void) gfx_puttext(&pos, &fmt, str);
}

/** Sort order of tasks.
 *
 * There is no qsort() with an argument in libc, hence the insertion sort
 * below. The list is almost sorted most of the time.
 */
static int row_cmp(taskmgr_t *tm, row_t *a, row_t *b)
{
	int64_t d = 0;

	switch (tm->sort) {
	case col_name:
		d = str_casecmp(a->name, b->name);
		break;
	case col_kind:
		d = str_cmp(a->kind, b->kind);
		break;
	case col_id:
		break;
	case col_cpu:
		d = (int64_t) (a->user + a->system) -
		    (int64_t) (b->user + b->system);
		break;
	case col_user:
		d = (int64_t) a->user - (int64_t) b->user;
		break;
	case col_system:
		d = (int64_t) a->system - (int64_t) b->system;
		break;
	case col_time:
		d = (int64_t) (a->ucycles + a->kcycles) -
		    (int64_t) (b->ucycles + b->kcycles);
		break;
	case col_threads:
		d = (int64_t) a->threads - (int64_t) b->threads;
		break;
	case col_mem:
	case col_mem_perc:
		d = (int64_t) a->resmem - (int64_t) b->resmem;
		break;
	case col_virt:
		d = (int64_t) a->virtmem - (int64_t) b->virtmem;
		break;
	case col_rate:
		d = (int64_t) a->rate - (int64_t) b->rate;
		break;
	case col_sent:
		d = (int64_t) a->sent - (int64_t) b->sent;
		break;
	case col_received:
		d = (int64_t) a->received - (int64_t) b->received;
		break;
	case col_irqs:
		d = (int64_t) a->irqs - (int64_t) b->irqs;
		break;
	}

	if (d == 0)
		d = (int64_t) a->id - (int64_t) b->id;
	if (tm->descending)
		d = -d;
	return d < 0 ? -1 : d > 0;
}

/** Determine whether a string contains another one, ignoring case. */
static bool contains(const char *str, const char *what)
{
	for (; *str != '\0'; str++) {
		size_t i = 0;

		while (what[i] != '\0' && tolower(str[i]) == tolower(what[i]))
			++i;
		if (what[i] == '\0')
			return true;
	}

	return what[0] == '\0';
}

static bool matches(taskmgr_t *tm, row_t *row)
{
	char id[24];

	snprintf(id, sizeof(id), "%" PRIu64, row->id);
	return contains(row->name, tm->filter) ||
	    contains(row->kind, tm->filter) || str_cmp(id, tm->filter) == 0;
}

/** Choose and sort tasks that should be displayed. */
static void sort_tasks(taskmgr_t *tm)
{
	tm->nvis = 0;

	for (size_t i = 0; i < tm->ntasks; i++) {
		row_t *row = &tm->tasks[i];
		size_t j = tm->nvis;

		if (!matches(tm, row))
			continue;

		while (j > 0 && row_cmp(tm, row, tm->vis[j - 1]) < 0) {
			tm->vis[j] = tm->vis[j - 1];
			--j;
		}
		tm->vis[j] = row;
		++tm->nvis;
	}
}

static size_t max_top(taskmgr_t *tm)
{
	return tm->nvis > rows ? tm->nvis - rows : 0;
}

/** Update scrollbar after number of tasks or scroll position changed. */
static void update_scrollbar(taskmgr_t *tm)
{
	gfx_coord_t trough = ui_scrollbar_trough_length(tm->sbar);
	gfx_coord_t len = trough;
	size_t mtop = max_top(tm);

	if (tm->nvis > rows)
		len = trough * rows / tm->nvis;
	ui_scrollbar_set_thumb_length(tm->sbar, len);

	if (tm->top > mtop)
		tm->top = mtop;
	ui_scrollbar_set_pos(tm->sbar, mtop > 0 ?
	    ui_scrollbar_move_length(tm->sbar) * tm->top / mtop : 0);
}

static void add_sample(unsigned *hist, size_t count, unsigned value)
{
	if (count == samples_max) {
		for (size_t i = 1; i < samples_max; i++)
			hist[i - 1] = hist[i];
		--count;
	}

	hist[count] = value;
}

/** Tell what the task is according to its path. */
static const char *task_kind(const char *name)
{
	if (str_test_prefix(name, "/app/"))
		return "App";
	if (str_test_prefix(name, "/drv/"))
		return "Driver";
	if (str_test_prefix(name, "/srv/fs/"))
		return "File system";
	if (str_test_prefix(name, "/srv/") || str_test_prefix(name, "init:"))
		return "Server";
	if (str_cmp(name, "kernel") == 0)
		return "Kernel";
	return "Other";
}

/** Read statistics from the kernel. */
static void sample(taskmgr_t *tm)
{
	stats_task_t *tasks;
	stats_cpu_t *cpus;
	stats_physmem_t *mem;
	row_t *nrows = NULL;
	row_t **nvis = NULL;
	size_t count;
	uint64_t idle = 0;
	uint64_t busy = 0;
	uint64_t total;
	uint64_t ucycles = 0;
	uint64_t kcycles = 0;
	unsigned user = 0;
	unsigned system = 0;

	cpus = stats_get_cpus(&count);
	if (cpus != NULL) {
		for (size_t i = 0; i < count; i++) {
			if (cpus[i].active) {
				idle += cpus[i].idle_cycles;
				busy += cpus[i].busy_cycles;
				tm->mhz = cpus[i].frequency_mhz;
			}
		}
		free(cpus);
	}

	total = (idle - tm->idle) + (busy - tm->busy);
	mem = stats_get_physmem();
	if (mem != NULL) {
		tm->mem_used = mem->used;
		tm->mem_total = mem->used + mem->free;
		free(mem);
	}

	tasks = stats_get_tasks(&count);
	if (tasks != NULL) {
		nrows = calloc(count, sizeof(row_t));
		nvis = calloc(count, sizeof(row_t *));
	}

	if (nrows != NULL && nvis != NULL) {
		tm->nthreads = 0;

		for (size_t i = 0; i < count; i++) {
			stats_task_t *task = &tasks[i];
			row_t *row = &nrows[i];

			row->id = task->task_id;
			str_cpy(row->name, sizeof(row->name), task->name);
			row->kind = task_kind(row->name);
			row->resmem = task->resmem;
			row->virtmem = task->virtmem;
			row->threads = task->threads;
			row->ucycles = task->ucycles;
			row->kcycles = task->kcycles;
			row->sent = task->ipc_info.call_sent;
			row->received = task->ipc_info.call_received;
			row->irqs = task->ipc_info.irq_notif_received;
			tm->nthreads += row->threads;

			for (size_t j = 0; j < tm->ntasks; j++) {
				row_t *old = &tm->tasks[j];

				if (old->id != row->id)
					continue;

				if (total > 0 && row->ucycles > old->ucycles) {
					ucycles += row->ucycles - old->ucycles;
					row->user = (row->ucycles -
					    old->ucycles) * 1000 / total;
				}
				if (total > 0 && row->kcycles > old->kcycles) {
					kcycles += row->kcycles - old->kcycles;
					row->system = (row->kcycles -
					    old->kcycles) * 1000 / total;
				}
				row->rate = row->sent + row->received -
				    old->sent - old->received;
				break;
			}
		}

		free(tm->tasks);
		free(tm->vis);
		tm->tasks = nrows;
		tm->vis = nvis;
		tm->ntasks = count;
		sort_tasks(tm);
	} else {
		free(nrows);
		free(nvis);
	}
	free(tasks);

	/* Usage is not known until the second sample is taken */
	if (tm->idle + tm->busy != 0) {
		if (total > 0) {
			user = min(ucycles * 1000 / total, 1000);
			system = min(kcycles * 1000 / total, 1000 - user);
		}

		add_sample(tm->user_hist, tm->nsamples, user);
		add_sample(tm->system_hist, tm->nsamples, system);
		add_sample(tm->mem_hist, tm->nsamples, tm->mem_used / 1024);
		if (tm->nsamples < samples_max)
			++tm->nsamples;
	}

	tm->idle = idle;
	tm->busy = busy;
	update_scrollbar(tm);
}

/** Find selected task.
 *
 * @return Index or number of displayed tasks if it is not displayed
 */
static size_t selected_index(taskmgr_t *tm)
{
	size_t i;

	for (i = 0; i < tm->nvis; i++) {
		if (tm->vis[i]->id == tm->selected)
			break;
	}

	return i;
}

/** Choose scale of the memory graph.
 *
 * HelenOS needs just a small part of memory. If the graph was relative to
 * all of it, the line would stay at the bottom.
 *
 * @return Value at the top of the graph in KiB
 */
static unsigned mem_graph_max(taskmgr_t *tm)
{
	unsigned max = 64 * 1024;

	for (size_t i = 0; i < tm->nsamples; i++) {
		while (tm->mem_hist[i] > max / 10 * 9)
			max *= 2;
	}

	return max;
}

/** Part of a graph */
typedef struct {
	unsigned *hist;
	color_id_t line;
	color_id_t area;
} series_t;

/** Paint graph.
 *
 * Series are stacked, that is each one starts where the previous one ends.
 */
static void paint_graph(taskmgr_t *tm, gfx_coord_t x, const char *caption,
    const char *value, const char *scale, unsigned max, series_t *series,
    size_t nseries)
{
	const gfx_coord_t w = samples_max * sample_w;

	text(tm, clr_text, x, graph_y - 11, w, gfx_halign_left, caption);
	text(tm, clr_text, x + w, graph_y - 11, w, gfx_halign_right, value);

	fill(tm, clr_line, x - 1, graph_y - 1, w + 2, graph_h + 2);
	fill(tm, clr_graph_bg, x, graph_y, w, graph_h);
	for (int i = 1; i < 4; i++)
		fill(tm, clr_graph_grid, x, graph_y + graph_h * i / 4, w, 1);
	for (int i = 1; i < 8; i++)
		fill(tm, clr_graph_grid, x + w * i / 8, graph_y, 1, graph_h);

	/* Start with the topmost series, the others are painted over it */
	for (size_t s = nseries; s-- > 0;) {
		gfx_coord_t prev = -1;

		for (size_t i = 0; i < tm->nsamples; i++) {
			gfx_coord_t sx = x + w - (tm->nsamples - i) * sample_w;
			uint64_t v = 0;

			for (size_t k = 0; k <= s; k++)
				v += series[k].hist[i];
			if (v > max)
				v = max;

			gfx_coord_t h = 1 + v * (graph_h - 3) / max;
			gfx_coord_t y = graph_y + graph_h - h;
			gfx_coord_t lo = y;
			gfx_coord_t hi = y;

			/* Connect with the previous sample */
			if (prev >= 0 && prev < y)
				lo = prev;
			if (prev >= 0 && prev > y)
				hi = prev;

			fill(tm, series[s].area, sx, y, sample_w, h);
			fill(tm, series[s].line, sx, lo, 1, hi - lo + 1);
			fill(tm, series[s].line, sx, y, sample_w, 1);
			prev = y;
		}
	}

	text(tm, clr_graph_text, x + 4, graph_y + 9, w, gfx_halign_left, scale);
}

/** Format value of a column. */
static void format_cell(taskmgr_t *tm, row_t *row, column_t col, char *buf,
    size_t size)
{
	unsigned perc;
	uint64_t t;

	switch (col) {
	case col_name:
		str_cpy(buf, size, row->name);
		break;
	case col_kind:
		str_cpy(buf, size, row->kind);
		break;
	case col_id:
		snprintf(buf, size, "%" PRIu64, row->id);
		break;
	case col_cpu:
	case col_user:
	case col_system:
		perc = (col != col_system ? row->user : 0) +
		    (col != col_user ? row->system : 0);
		snprintf(buf, size, "%u.%u%%", perc / 10, perc % 10);
		break;
	case col_time:
		/* Hundredths of a second */
		t = tm->mhz > 0 ? (row->ucycles + row->kcycles) /
		    (tm->mhz * 10000) : 0;
		snprintf(buf, size, "%" PRIu64 ":%02u.%02u", t / 6000,
		    (unsigned) (t / 100 % 60), (unsigned) (t % 100));
		break;
	case col_threads:
		snprintf(buf, size, "%zu", row->threads);
		break;
	case col_mem:
		snprintf(buf, size, "%zu KiB", row->resmem / 1024);
		break;
	case col_mem_perc:
		perc = tm->mem_total > 0 ?
		    (uint64_t) row->resmem * 1000 / tm->mem_total : 0;
		snprintf(buf, size, "%u.%u%%", perc / 10, perc % 10);
		break;
	case col_virt:
		snprintf(buf, size, "%zu KiB", row->virtmem / 1024);
		break;
	case col_rate:
		snprintf(buf, size, "%" PRIu64, row->rate);
		break;
	case col_sent:
		snprintf(buf, size, "%" PRIu64, row->sent);
		break;
	case col_received:
		snprintf(buf, size, "%" PRIu64, row->received);
		break;
	case col_irqs:
		snprintf(buf, size, "%" PRIu64, row->irqs);
		break;
	}
}

static void paint_header(taskmgr_t *tm)
{
	const tab_t *tab = &tabs[tm->tab];
	const gfx_coord_t cy = list_y + header_h / 2;

	fill(tm, clr_header, margin, list_y, app_width - 2 * margin,
	    header_h - 1);

	for (size_t c = 0; c < tab->ncols; c++) {
		const column_desc_t *d = &tab->cols[c];
		gfx_coord_t w = ui_text_width(ui_resource_get_font(tm->res),
		    d->caption);
		gfx_coord2_t pos;

		text(tm, clr_text, margin + (d->left ? d->x0 : d->x1), cy,
		    d->x1 - d->x0, d->left ? gfx_halign_left :
		    gfx_halign_right, d->caption);

		if (d->col != tm->sort)
			continue;

		pos.x = tm->rect.p0.x + margin +
		    (d->left ? d->x0 + w : d->x1) + 7;
		pos.y = tm->rect.p0.y + cy - 1;
		(void) gfx_set_color(tm->gc, tm->color[clr_dim]);
		if (tm->descending)
			(void) ui_paint_down_triangle(tm->gc, &pos, 4);
		else
			(void) ui_paint_up_triangle(tm->gc, &pos, 4);
	}
}

static void paint_list(taskmgr_t *tm)
{
	const gfx_coord_t w = app_width - 2 * margin - sbar_w;
	const tab_t *tab = &tabs[tm->tab];
	char buf[TASK_NAME_BUFLEN];

	fill(tm, clr_line, margin - 1, list_y - 1, w + sbar_w + 2,
	    header_h + rows * row_h + 2);
	paint_header(tm);

	for (size_t r = 0; r < rows; r++) {
		gfx_coord_t y = list_y + header_h + r * row_h;
		size_t i = tm->top + r;

		if (i >= tm->nvis) {
			fill(tm, clr_paper, margin, y, w, row_h);
			continue;
		}

		row_t *row = tm->vis[i];
		bool sel = row->id == tm->selected;

		fill(tm, sel ? clr_sel : (i & 1) != 0 ? clr_stripe : clr_paper,
		    margin, y, w, row_h);

		for (size_t c = 0; c < tab->ncols; c++) {
			const column_desc_t *d = &tab->cols[c];
			color_id_t color = clr_text;

			format_cell(tm, row, d->col, buf, sizeof(buf));

			/* Make tasks that do something stand out */
			if (str_cmp(buf, "0.0%") == 0 || str_cmp(buf, "0") == 0 ||
			    d->col == col_kind)
				color = clr_dim;
			if (sel)
				color = clr_sel_text;

			text(tm, color, margin + (d->left ? d->x0 : d->x1),
			    y + row_h / 2, d->x1 - d->x0, d->left ?
			    gfx_halign_left : gfx_halign_right, buf);
		}
	}

	if (tm->nvis == 0) {
		text(tm, clr_dim, margin + w / 2, list_y + header_h +
		    3 * row_h, w, gfx_halign_center, "No matching tasks");
	}
}

static void paint_tabs(taskmgr_t *tm)
{
	fill(tm, clr_line, margin, toolbar_y, tabs_count * tab_w + 1,
	    toolbar_h);

	for (size_t i = 0; i < tabs_count; i++) {
		gfx_coord_t x = margin + i * tab_w;

		fill(tm, i == tm->tab ? clr_sel : clr_tab, x + 1, toolbar_y + 1,
		    tab_w - 1, toolbar_h - 2);
		text(tm, i == tm->tab ? clr_sel_text : clr_text, x + tab_w / 2,
		    toolbar_y + toolbar_h / 2, tab_w, gfx_halign_center,
		    tabs[i].caption);
	}
}

/** Paint everything that changes, except of the scrollbar. */
static void paint_contents(taskmgr_t *tm)
{
	const gfx_coord_t gw = samples_max * sample_w;
	const gfx_coord_t toolbar_end = toolbar_y + toolbar_h + 4;
	const gfx_coord_t list_end = list_y + header_h + rows * row_h;
	struct timespec uptime;
	char buf[128];
	char scale[32];
	unsigned mem_max;
	unsigned user = 0;
	unsigned system = 0;

	series_t cpu_series[] = {
		{ tm->system_hist, clr_system, clr_system_fill },
		{ tm->user_hist, clr_user, clr_user_fill }
	};
	series_t mem_series[] = {
		{ tm->mem_hist, clr_mem, clr_mem_fill }
	};

	fill(tm, clr_face, 0, toolbar_end, app_width, list_y - toolbar_end);
	fill(tm, clr_face, 0, list_end, app_width - margin - 100,
	    app_height - list_end);
	paint_tabs(tm);

	if (tm->nsamples > 0) {
		user = tm->user_hist[tm->nsamples - 1];
		system = tm->system_hist[tm->nsamples - 1];
	}

	snprintf(buf, sizeof(buf), "User %u.%u%%   System %u.%u%%   "
	    "Idle %u.%u%%", user / 10, user % 10, system / 10, system % 10,
	    (1000 - user - system) / 10, (1000 - user - system) % 10);
	paint_graph(tm, margin + 1, "CPU", buf, "100%", 1000, cpu_series, 2);
	/* Legend */
	fill(tm, clr_user, margin + 44, graph_y + 6, 7, 7);
	text(tm, clr_graph_text, margin + 55, graph_y + 9, 60, gfx_halign_left,
	    "User");
	fill(tm, clr_system, margin + 92, graph_y + 6, 7, 7);
	text(tm, clr_graph_text, margin + 103, graph_y + 9, 60,
	    gfx_halign_left, "System");

	snprintf(buf, sizeof(buf), "%" PRIu64 " of %" PRIu64 " MiB",
	    tm->mem_used >> 20, tm->mem_total >> 20);
	mem_max = mem_graph_max(tm);
	snprintf(scale, sizeof(scale), "%u MiB", mem_max / 1024);
	paint_graph(tm, app_width - margin - 1 - gw, "Memory", buf, scale,
	    mem_max, mem_series, 1);

	paint_list(tm);

	if (tm->message[0] != '\0') {
		str_cpy(buf, sizeof(buf), tm->message);
	} else if (tm->filter[0] != '\0') {
		snprintf(buf, sizeof(buf), "%zu of %zu tasks match \"%s\"",
		    tm->nvis, tm->ntasks, tm->filter);
	} else {
		getuptime(&uptime);
		snprintf(buf, sizeof(buf), "%zu tasks, %zu threads, up "
		    "%lld:%02lld:%02lld", tm->ntasks, tm->nthreads,
		    (long long) uptime.tv_sec / 3600,
		    (long long) uptime.tv_sec / 60 % 60,
		    (long long) uptime.tv_sec % 60);
	}
	text(tm, clr_text, margin, app_height - 19, app_width - 2 * margin - 110,
	    gfx_halign_left, buf);
}

/** Paint control. Scrollbar, button and search paint themselves later. */
static errno_t tm_paint(void *arg)
{
	taskmgr_t *tm = (taskmgr_t *) arg;

	fill(tm, clr_face, 0, 0, app_width, app_height);
	text(tm, clr_text, app_width - margin - search_w - 8, toolbar_y +
	    toolbar_h / 2, 80, gfx_halign_right, "Search");
	paint_contents(tm);
	return gfx_update(tm->gc);
}

static void repaint(taskmgr_t *tm)
{
	ui_window_begin_paint(tm->window);
	paint_contents(tm);
	(void) ui_scrollbar_paint(tm->sbar);
	(void) gfx_update(tm->gc);
	ui_window_end_paint(tm->window);
}

static void scroll_to(taskmgr_t *tm, int64_t top)
{
	if (top < 0)
		top = 0;
	tm->top = top;
	update_scrollbar(tm);
	repaint(tm);
}

static void select_index(taskmgr_t *tm, int64_t i)
{
	if (tm->nvis == 0)
		return;
	if (i < 0)
		i = 0;
	if (i >= (int64_t) tm->nvis)
		i = tm->nvis - 1;

	tm->selected = tm->vis[i]->id;
	tm->message[0] = '\0';
	if (i < (int64_t) tm->top)
		tm->top = i;
	if (i >= (int64_t) tm->top + rows)
		tm->top = i - rows + 1;
	update_scrollbar(tm);
	repaint(tm);
}

/** Sort by column, reverse the order if it is already sorted by it. */
static void sort_by(taskmgr_t *tm, column_t col)
{
	if (tm->sort == col) {
		tm->descending = !tm->descending;
	} else {
		tm->sort = col;
		/* The biggest consumers go first */
		tm->descending = col != col_name && col != col_kind &&
		    col != col_id;
	}

	sort_tasks(tm);
	scroll_to(tm, 0);
}

static void set_tab(taskmgr_t *tm, size_t tab)
{
	if (tab == tm->tab)
		return;

	tm->tab = tab;
	tm->sort = tabs[tab].sort;
	tm->descending = true;
	sort_tasks(tm);
	scroll_to(tm, 0);
}

/** Search again if the text was changed. */
static void update_filter(taskmgr_t *tm)
{
	char filter[sizeof(tm->filter)];

	str_cpy(filter, sizeof(filter), ui_entry_get_text(tm->search));
	if (str_cmp(filter, tm->filter) == 0)
		return;

	str_cpy(tm->filter, sizeof(tm->filter), filter);
	tm->message[0] = '\0';
	sort_tasks(tm);
	scroll_to(tm, 0);
}

static ui_evclaim_t tm_pos_event(void *arg, pos_event_t *event)
{
	taskmgr_t *tm = (taskmgr_t *) arg;
	const tab_t *tab = &tabs[tm->tab];
	gfx_coord_t x = event->hpos - tm->rect.p0.x - margin;
	gfx_coord_t y = event->vpos - tm->rect.p0.y;

	if (event->type != POS_PRESS || x < 0)
		return ui_unclaimed;

	if (y >= toolbar_y && y < toolbar_y + toolbar_h &&
	    x < tabs_count * tab_w) {
		set_tab(tm, x / tab_w);
		return ui_claimed;
	}

	y -= list_y;
	if (x >= app_width - 2 * margin - sbar_w || y < 0 ||
	    y >= header_h + rows * row_h)
		return ui_unclaimed;

	if (y >= header_h) {
		size_t i = tm->top + (y - header_h) / row_h;

		if (i < tm->nvis)
			select_index(tm, i);
		return ui_claimed;
	}

	for (size_t c = 0; c < tab->ncols; c++) {
		if (x < tab->cols[c].x1 + (tab->cols[c].left ? 0 : 12)) {
			sort_by(tm, tab->cols[c].col);
			break;
		}
	}

	return ui_claimed;
}

/** Determine whether the desktop would stop working without the task. */
static bool is_system_task(row_t *row)
{
	return !str_test_prefix(row->name, "/app/") ||
	    str_cmp(row->name, "/app/toarudesk") == 0;
}

/** Ask whether to end the selected task. */
static void end_selected(taskmgr_t *tm)
{
	ui_msg_dialog_params_t params;
	size_t i = selected_index(tm);
	char buf[160];
	errno_t rc;

	if (tm->dialog != NULL)
		return;

	if (i >= tm->nvis) {
		str_cpy(tm->message, sizeof(tm->message),
		    "Select a task first.");
		repaint(tm);
		return;
	}

	row_t *row = tm->vis[i];

	if (row->id == task_get_id()) {
		ui_quit(tm->ui);
		return;
	}

	/* The dialog is not wide enough for the entire path */
	const char *name = str_rchr(row->name, '/');
	name = name != NULL ? name + 1 : row->name;

	if (is_system_task(row)) {
		snprintf(buf, sizeof(buf), "%s is a system task. "
		    "End it anyway?", name);
	} else {
		snprintf(buf, sizeof(buf), "End %s? Unsaved data will be lost.",
		    name);
	}

	ui_msg_dialog_params_init(&params);
	params.caption = "End Task";
	params.text = buf;
	params.choice = umdc_ok_cancel;
	params.flags = umdf_center;

	rc = ui_msg_dialog_create(tm->ui, &params, &tm->dialog);
	if (rc != EOK) {
		tm->dialog = NULL;
		return;
	}

	tm->victim = row->id;
	ui_msg_dialog_set_cb(tm->dialog, &dialog_cb, tm);
}

static void dialog_close(ui_msg_dialog_t *dialog, void *arg)
{
	taskmgr_t *tm = (taskmgr_t *) arg;

	tm->dialog = NULL;
	ui_msg_dialog_destroy(dialog);
}

static void dialog_button(ui_msg_dialog_t *dialog, void *arg, unsigned bnum)
{
	taskmgr_t *tm = (taskmgr_t *) arg;
	errno_t rc;

	dialog_close(dialog, arg);
	if (bnum != 0)
		return;

	rc = task_kill(tm->victim);
	if (rc == EOK) {
		snprintf(tm->message, sizeof(tm->message),
		    "Task %" PRIu64 " was ended.", tm->victim);
	} else {
		snprintf(tm->message, sizeof(tm->message),
		    "Cannot end task %" PRIu64 ": %s", tm->victim,
		    str_error(rc));
	}

	repaint(tm);
}

static void end_clicked(ui_pbutton_t *button, void *arg)
{
	end_selected((taskmgr_t *) arg);
}

static void sbar_up(ui_scrollbar_t *sbar, void *arg)
{
	taskmgr_t *tm = (taskmgr_t *) arg;
	scroll_to(tm, (int64_t) tm->top - 1);
}

static void sbar_down(ui_scrollbar_t *sbar, void *arg)
{
	taskmgr_t *tm = (taskmgr_t *) arg;
	scroll_to(tm, tm->top + 1);
}

static void sbar_page_up(ui_scrollbar_t *sbar, void *arg)
{
	taskmgr_t *tm = (taskmgr_t *) arg;
	scroll_to(tm, (int64_t) tm->top - rows);
}

static void sbar_page_down(ui_scrollbar_t *sbar, void *arg)
{
	taskmgr_t *tm = (taskmgr_t *) arg;
	scroll_to(tm, tm->top + rows);
}

static void sbar_moved(ui_scrollbar_t *sbar, void *arg, gfx_coord_t pos)
{
	taskmgr_t *tm = (taskmgr_t *) arg;
	gfx_coord_t len = ui_scrollbar_move_length(sbar);

	/* Do not adjust the scrollbar while it is being dragged */
	tm->top = len > 0 ? (pos * max_top(tm) + len / 2) / len : 0;
	paint_contents(tm);
	(void) gfx_update(tm->gc);
}

static void wnd_close(ui_window_t *window, void *arg)
{
	taskmgr_t *tm = (taskmgr_t *) arg;
	ui_quit(tm->ui);
}

static void wnd_theme(ui_window_t *window, void *arg)
{
	taskmgr_t *tm = (taskmgr_t *) arg;

	for (int i = 0; i < clr_count; i++)
		ui_color_set(tm->color[i], color_rgb(i));
}

static void wnd_kbd(ui_window_t *window, void *arg, kbd_event_t *event)
{
	taskmgr_t *tm = (taskmgr_t *) arg;
	size_t i = selected_index(tm);
	int64_t cur = i < tm->nvis ? (int64_t) i : -1;
	bool searching = tm->filter[0] != '\0';

	if (event->type == KEY_PRESS &&
	    (event->mods & (KM_CTRL | KM_ALT | KM_SHIFT)) == 0) {
		switch (event->key) {
		case KC_UP:
			select_index(tm, cur - 1);
			return;
		case KC_DOWN:
			select_index(tm, cur + 1);
			return;
		case KC_PAGE_UP:
			select_index(tm, cur - rows);
			return;
		case KC_PAGE_DOWN:
			select_index(tm, cur + rows);
			return;
		case KC_TAB:
			set_tab(tm, (tm->tab + 1) % tabs_count);
			return;
		case KC_ESCAPE:
			(void) ui_entry_set_text(tm->search, "");
			(void) ui_entry_paint(tm->search);
			update_filter(tm);
			return;
		case KC_HOME:
			/* These edit the text if there is some */
			if (searching)
				break;
			select_index(tm, 0);
			return;
		case KC_END:
			if (searching)
				break;
			select_index(tm, tm->nvis);
			return;
		case KC_DELETE:
			if (searching)
				break;
			end_selected(tm);
			return;
		default:
			break;
		}
	}

	if (event->type == KEY_PRESS && event->key == KC_Q &&
	    (event->mods & KM_CTRL) != 0) {
		ui_quit(tm->ui);
		return;
	}

	/* Anything else that is typed goes to the search */
	ui_entry_activate(tm->search);
	ui_window_def_kbd(window, event);
	update_filter(tm);
}

/** Fibril that periodically updates the window. */
static errno_t refresh_fibril(void *arg)
{
	taskmgr_t *tm = (taskmgr_t *) arg;

	while (true) {
		fibril_usleep(refresh_period);

		ui_lock(tm->ui);
		/* Text could have been changed using mouse */
		update_filter(tm);
		sample(tm);
		repaint(tm);
		ui_unlock(tm->ui);
	}

	return EOK;
}

static errno_t create_controls(taskmgr_t *tm)
{
	ui_fixed_t *fixed;
	gfx_rect_t rect;
	errno_t rc;

	rc = ui_fixed_create(&fixed);
	if (rc != EOK)
		return rc;

	rc = ui_control_new(&tm_ctl_ops, tm, &tm->ctl);
	if (rc != EOK)
		return rc;

	rc = ui_scrollbar_create(tm->ui, tm->window, ui_sbd_vert, &tm->sbar);
	if (rc != EOK)
		return rc;

	rect.p0.x = tm->rect.p0.x + app_width - margin - sbar_w;
	rect.p0.y = tm->rect.p0.y + list_y + header_h;
	rect.p1.x = rect.p0.x + sbar_w;
	rect.p1.y = rect.p0.y + rows * row_h;
	ui_scrollbar_set_rect(tm->sbar, &rect);
	ui_scrollbar_set_cb(tm->sbar, &sbar_cb, tm);

	rc = ui_pbutton_create(tm->res, "End Task", &tm->end_btn);
	if (rc != EOK)
		return rc;

	rect.p1.x = tm->rect.p0.x + app_width - margin;
	rect.p0.x = rect.p1.x - 96;
	rect.p1.y = tm->rect.p0.y + app_height - 6;
	rect.p0.y = rect.p1.y - 26;
	ui_pbutton_set_rect(tm->end_btn, &rect);
	ui_pbutton_set_cb(tm->end_btn, &end_btn_cb, tm);

	rc = ui_entry_create(tm->window, "", &tm->search);
	if (rc != EOK)
		return rc;

	rect.p1.x = tm->rect.p0.x + app_width - margin;
	rect.p0.x = rect.p1.x - search_w;
	rect.p0.y = tm->rect.p0.y + toolbar_y;
	rect.p1.y = rect.p0.y + toolbar_h;
	ui_entry_set_rect(tm->search, &rect);

	rc = ui_fixed_add(fixed, tm->ctl);
	if (rc == EOK)
		rc = ui_fixed_add(fixed, ui_entry_ctl(tm->search));
	if (rc == EOK)
		rc = ui_fixed_add(fixed, ui_scrollbar_ctl(tm->sbar));
	if (rc == EOK)
		rc = ui_fixed_add(fixed, ui_pbutton_ctl(tm->end_btn));
	if (rc != EOK)
		return rc;

	ui_window_add(tm->window, ui_fixed_ctl(fixed));
	return EOK;
}

/** Tell which parts of the window can be used by other programs. */
static errno_t cmd_parts(void *arg, const port_request_t *request,
    char **answer)
{
	taskmgr_t *tm = arg;
	const gfx_coord_t gw = samples_max * sample_w;
	unsigned user = 0;
	unsigned system = 0;
	gfx_rect_t rect;
	char value[64];
	char *text;

	(void) request;
	if (tm->nsamples > 0) {
		user = tm->user_hist[tm->nsamples - 1];
		system = tm->system_hist[tm->nsamples - 1];
	}
	text = ui_port_add_window(NULL, tm->window);

	/* Graphs with their titles */
	rect.p0.x = tm->rect.p0.x + margin;
	rect.p0.y = tm->rect.p0.y + graph_y - 21;
	rect.p1.x = rect.p0.x + gw + 2;
	rect.p1.y = tm->rect.p0.y + graph_y + graph_h + 1;
	snprintf(value, sizeof(value), "%u.%u%%", (user + system) / 10,
	    (user + system) % 10);
	text = ui_port_add_part(text, &rect, "CPU", value);

	rect.p0.x = tm->rect.p0.x + app_width - margin - 2 - gw;
	rect.p1.x = rect.p0.x + gw + 2;
	snprintf(value, sizeof(value), "%" PRIu64 " MiB", tm->mem_used >> 20);
	text = ui_port_add_part(text, &rect, "Memory", value);

	rect.p0.x = tm->rect.p0.x + margin - 1;
	rect.p0.y = tm->rect.p0.y + list_y - 1;
	rect.p1.x = tm->rect.p0.x + app_width - margin - sbar_w;
	rect.p1.y = rect.p0.y + header_h + rows * row_h + 2;
	snprintf(value, sizeof(value), "%zu tasks", tm->ntasks);
	text = ui_port_add_part(text, &rect, "Tasks", value);

	*answer = text;
	return text != NULL ? EOK : ENOMEM;
}

static const ui_command_t commands[] = {
	{
		.name = "parts",
		.args = "",
		.text = "Get x, y, width, height, name and value of graphs and "
		    "the list of tasks",
		.read = true,
		.run = cmd_parts
	}
};

int main(int argc, char *argv[])
{
	const char *display_spec = UI_ANY_DEFAULT;
	static taskmgr_t tm;
	ui_wnd_params_t params;
	gfx_rect_t rect;
	gfx_rect_t wrect;
	gfx_coord2_t off;
	fid_t fid;
	errno_t rc;

	if (argc == 3 && str_cmp(argv[1], "-d") == 0) {
		display_spec = argv[2];
	} else if (argc != 1) {
		printf("Syntax: %s [-d <display>]\n", NAME);
		return 1;
	}

	rc = ui_create(display_spec, &tm.ui);
	if (rc != EOK) {
		printf("Error creating UI on display %s.\n", display_spec);
		return 1;
	}

	if (ui_is_textmode(tm.ui)) {
		printf("%s needs graphics, use 'top' instead.\n", NAME);
		ui_destroy(tm.ui);
		return 1;
	}

	rect.p0.x = 0;
	rect.p0.y = 0;
	rect.p1.x = app_width;
	rect.p1.y = app_height;

	ui_wnd_params_init(&params);
	params.caption = "Task Manager";
	ui_wdecor_rect_from_app(tm.ui, params.style, &rect, &wrect);
	off = wrect.p0;
	gfx_rect_rtranslate(&off, &wrect, &params.rect);

	rc = ui_window_create(tm.ui, &params, &tm.window);
	if (rc != EOK) {
		printf("Error creating window.\n");
		return 1;
	}

	tm.res = ui_window_get_res(tm.window);
	tm.gc = ui_window_get_gc(tm.window);
	tm.sort = tabs[0].sort;
	tm.descending = true;
	ui_window_get_app_rect(tm.window, &tm.rect);
	ui_window_set_cb(tm.window, &window_cb, &tm);

	for (int i = 0; i < clr_count; i++) {
		rc = gfx_color_new_rgb_i16(0, 0, 0, &tm.color[i]);
		if (rc != EOK) {
			printf("Out of memory.\n");
			return 1;
		}
	}
	wnd_theme(tm.window, &tm);

	rc = create_controls(&tm);
	if (rc != EOK) {
		printf("Error creating controls.\n");
		return 1;
	}

	ui_set_commands(tm.ui, commands, 1, &tm);
	sample(&tm);
	ui_entry_activate(tm.search);

	rc = ui_window_paint(tm.window);
	if (rc != EOK) {
		printf("Error painting window.\n");
		return 1;
	}

	fid = fibril_create(refresh_fibril, &tm);
	if (fid == 0) {
		printf("Out of memory.\n");
		return 1;
	}
	fibril_add_ready(fid);

	ui_run(tm.ui);

	/* Controls and colors are released together with the task */
	return 0;
}

/** @}
 */
