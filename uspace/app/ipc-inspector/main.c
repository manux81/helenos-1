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

/** Native IPC topology and diagnostic snapshot viewer. */
#include "snapshot.h"
#include <ctype.h>
#include <errno.h>
#include <fibril.h>
#include <gfx/color.h>
#include <gfx/render.h>
#include <gfx/text.h>
#include <inttypes.h>
#include <io/kbd_event.h>
#include <io/keycode.h>
#include <io/pos_event.h>
#include <stdio.h>
#include <stdlib.h>
#include <str.h>
#include <toaru/theme.h>
#include <ui/control.h>
#include <ui/entry.h>
#include <ui/fixed.h>
#include <ui/resource.h>
#include <ui/ui.h>
#include <ui/wdecor.h>
#include <ui/window.h>

enum {
	W = 880, H = 582, list_x = 8, list_w = 260,
	list_y = 84, row_h = 25, list_rows = 16,
	graph_x = 278, graph_w = 594, graph_y = 60,
	graph_rows = 7, graph_row_h = 32, graph_first = 101,
	details_y = 356, period = 2000000
};

typedef enum { node_none, node_task, node_service } node_kind_t;
typedef struct { node_kind_t kind; uint64_t id; } node_t;
typedef enum { rel_in, rel_out, rel_owner, rel_service } relation_kind_t;
typedef struct {
	node_t node;
	relation_kind_t kind;
	size_t count;
	stats_latency_bucket_t tsc_ns, ticks;
	uint64_t tick_us;
} relation_t;

typedef enum {
	bg, panel, ink, muted, line, accent, white, soft, incoming,
	outgoing, registration, ncolors
} color_t;

static uint32_t color_rgb(color_t c)
{
	const uint32_t colors[] = {
		[bg] = THEME_FACE, [panel] = THEME_PAPER, [ink] = THEME_TEXT,
		[muted] = THEME_TEXT_DIM, [line] = THEME_LINE, [accent] = THEME_SELECT,
		[white] = THEME_SELECT_TEXT, [soft] = THEME_RAISED,
		[incoming] = 0x72aefc, [outgoing] = 0x62d2b0, [registration] = 0xf0b95a
	};

	return colors[c];
}

typedef struct {
	ui_t *ui;
	ui_window_t *window;
	ui_resource_t *res;
	gfx_context_t *gc;
	ui_entry_t *search;
	gfx_rect_t rect;
	gfx_color_t *c[ncolors];
	snapshot_t *s;
	node_kind_t tab;
	node_t selected;
	node_t list_hits[list_rows], graph_hits[graph_rows];
	size_t page, graph_page, list_count, graph_count;
	char filter[128];
	bool export_pending;
	char status[128];
	const char *export_path;
} inspector_t;

static bool equal(node_t a, node_t b)
{
	return a.kind == b.kind && a.id == b.id;
}

static void fill(inspector_t *a, color_t c, int x, int y, int w, int h)
{
	gfx_rect_t r = {
		{ a->rect.p0.x + x, a->rect.p0.y + y },
		{ a->rect.p0.x + x + w, a->rect.p0.y + y + h }
	};
	(void) gfx_set_color(a->gc, a->c[c]);
	(void) gfx_fill_rect(a->gc, &r);
}

static void text(inspector_t *a, color_t c, int x, int y, int w,
    const char *s)
{
	gfx_text_fmt_t fmt;
	gfx_text_fmt_init(&fmt);
	fmt.font = ui_resource_get_font(a->res);
	fmt.color = a->c[c];
	fmt.halign = gfx_halign_left;
	fmt.valign = gfx_valign_center;
	fmt.abbreviate = gfx_abbrev_end;
	fmt.width = w;
	gfx_coord2_t p = { a->rect.p0.x + x, a->rect.p0.y + y };
	(void) gfx_puttext(&p, &fmt, s);
}

static void button(inspector_t *a, int x, int y, int w, const char *label,
    bool active)
{
	fill(a, active ? accent : line, x, y, w, 24);
	fill(a, active ? accent : panel, x + 1, y + 1, w - 2, 22);
	text(a, active ? white : ink, x + 7, y + 12, w - 14, label);
}

static bool contains(const char *s, const char *needle)
{
	if (*needle == '\0')
		return true;
	if (s == NULL)
		return false;
	for (; *s; ++s) {
		size_t i = 0;
		while (needle[i] && s[i] &&
		    tolower((unsigned char) s[i]) == tolower((unsigned char) needle[i]))
			++i;
		if (!needle[i])
			return true;
	}
	return false;
}

static const char *node_name(inspector_t *a, node_t n)
{
	if (n.kind == node_task) {
		const stats_task_t *t = snapshot_task(a->s, n.id);
		return t != NULL ? t->name : "(task not in snapshot)";
	}
	if (n.kind == node_service) {
		const service_t *s = snapshot_service(a->s, n.id);
		return s != NULL ? s->name : "(service not in snapshot)";
	}
	return "Select a task or service";
}

static void select_node(inspector_t *a, node_t n)
{
	a->selected = n;
	a->graph_page = 0;
}

static bool matches(inspector_t *a, node_t n)
{
	char id[32];
	snprintf(id, sizeof(id), "%" PRIu64, n.id);
	if (contains(node_name(a, n), a->filter) ||
	    contains(id, a->filter))
		return true;
	if (n.kind == node_service) {
		const service_t *s = snapshot_service(a->s, n.id);
		if (s != NULL && contains(s->server, a->filter))
			return true;
		if (s != NULL && s->owner_known) {
			snprintf(id, sizeof(id), "%" PRIu64, s->owner);
			return contains(id, a->filter) ||
			    contains(node_name(a, (node_t) { node_task, s->owner }),
			    a->filter);
		}
	}
	return false;
}

static void page_label(inspector_t *a, int x, int y, int w, size_t page,
    size_t count, size_t rows)
{
	char buf[64];
	snprintf(buf, sizeof(buf), "%zu-%zu / %zu",
	    count ? page * rows + 1 : 0,
	    (page + 1) * rows < count ? (page + 1) * rows : count, count);
	text(a, muted, x, y, w, buf);
}

static void paint_list(inspector_t *a)
{
	char buf[64];
	fill(a, panel, list_x, graph_y, list_w, 450);
	fill(a, soft, list_x, graph_y, list_w, 22);
	text(a, ink, list_x + 7, graph_y + 11, 177,
	    a->tab == node_task ? "Task name" : "Registered service");
	text(a, muted, list_x + 188, graph_y + 11, 68, "ID");
	for (size_t i = 0; i < list_rows; ++i)
		a->list_hits[i] = (node_t) { node_none, 0 };
	a->list_count = 0;
	if (a->s != NULL) {
		size_t total = a->tab == node_task ? a->s->ntasks : a->s->nservices;
		for (size_t i = 0; i < total; ++i) {
			node_t n = { a->tab, a->tab == node_task ?
			    a->s->tasks[i].task_id : a->s->services[i].id };
			if (matches(a, n))
				++a->list_count;
		}
		if (a->page > 0 && a->page * list_rows >= a->list_count)
			a->page = a->list_count == 0 ? 0 :
			    (a->list_count - 1) / list_rows;
		size_t matched = 0;
		for (size_t i = 0; i < total; ++i) {
			node_t n = { a->tab, a->tab == node_task ?
			    a->s->tasks[i].task_id : a->s->services[i].id };
			if (!matches(a, n))
				continue;
			size_t j = matched++;
			if (j < a->page * list_rows)
				continue;
			j -= a->page * list_rows;
			if (j >= list_rows)
				break;
			a->list_hits[j] = n;
			int y = list_y + j * row_h;
			bool sel = equal(n, a->selected);
			fill(a, sel ? accent : j % 2 ? soft : panel,
			    list_x, y, list_w, row_h);
			text(a, sel ? white : ink, list_x + 7, y + row_h / 2,
			    175, node_name(a, n));
			snprintf(buf, sizeof(buf), "%" PRIu64, n.id);
			text(a, sel ? white : muted, list_x + 188,
			    y + row_h / 2, 68, buf);
		}
	}
	if (a->list_count == 0) {
		const char *msg = a->s == NULL ? "Collecting snapshot..." :
		    a->tab == node_task && a->s->tasks == NULL ?
		    "Task statistics unavailable" :
		    a->tab == node_service && !a->s->services_complete ?
		    "Service list unavailable / partial" : "No matching entries";
		text(a, muted, list_x + 7, list_y + 14, list_w - 14, msg);
	}
	button(a, list_x, 486, 58, "Prev", false);
	button(a, list_x + 202, 486, 58, "Next", false);
	page_label(a, list_x + 65, 498, 130, a->page, a->list_count, list_rows);
}

/* Aggregate parallel connected phones, but never turn a supplier
 * registration into an IPC connection. Keep their relation types distinct. */
static void merge_bucket(stats_latency_bucket_t *out,
    const stats_latency_bucket_t *in)
{
	if (out->count <= UINT64_MAX - in->count &&
	    out->sum <= UINT64_MAX - in->sum) {
		out->count += in->count;
		out->sum += in->sum;
	}
}

static void add_relation(relation_t *r, size_t *n, node_t node,
    relation_kind_t kind, const stats_ipc_latency_t *latency)
{
	size_t i;
	for (i = 0; i < *n; ++i) {
		if (r[i].kind == kind && equal(r[i].node, node))
			break;
	}
	if (i == *n) {
		r[i] = (relation_t) { .node = node, .kind = kind };
		++*n;
	}
	++r[i].count;
	if (latency != NULL) {
		merge_bucket(&r[i].tsc_ns, &latency->tsc_ns);
		merge_bucket(&r[i].ticks, &latency->ticks);
		r[i].tick_us = latency->tick_us;
	}
}

static relation_t *relations(inspector_t *a, size_t *n)
{
	*n = 0;
	snapshot_t *s = a->s;
	if (s == NULL || a->selected.kind == node_none)
		return NULL;
	relation_t *r = calloc(s->nedges * 2 + s->nservices + 1,
	    sizeof(relation_t));
	if (r == NULL)
		return NULL;
	if (a->selected.kind == node_task) {
		for (size_t i = 0; i < s->nedges; ++i) {
			const stats_ipcc_t *e = &s->edges[i];
			if (e->caller == a->selected.id)
				add_relation(r, n, (node_t) { node_task, e->callee }, rel_out, &e->latency);
			if (e->callee == a->selected.id && e->caller != e->callee)
				add_relation(r, n, (node_t) { node_task, e->caller }, rel_in, &e->latency);
		}
		for (size_t i = 0; i < s->nservices; ++i) {
			const service_t *v = &s->services[i];
			if (v->owner_known && v->owner == a->selected.id)
				add_relation(r, n, (node_t) { node_service, v->id }, rel_service, NULL);
		}
	} else {
		const service_t *v = snapshot_service(s, a->selected.id);
		if (v != NULL && v->owner_known)
			add_relation(r, n, (node_t) { node_task, v->owner }, rel_owner, NULL);
	}
	return r;
}

static void paint_graph(inspector_t *a)
{
	const int x = graph_x;
	const int right = x + 313;
	const int center_y = graph_first + 3 * graph_row_h + 14;
	const int focus_x = x + 12, focus_w = 205;
	char buf[128];
	fill(a, panel, x, graph_y, graph_w, 288);
	fill(a, soft, x, graph_y, graph_w, 30);
	text(a, ink, x + 10, graph_y + 15, 310, "IPC topology - selected node");
	button(a, x + 389, graph_y + 3, 54, "Prev", false);
	button(a, x + 532, graph_y + 3, 54, "Next", false);
	for (size_t i = 0; i < graph_rows; ++i)
		a->graph_hits[i] = (node_t) { node_none, 0 };
	size_t n = 0;
	relation_t *r = relations(a, &n);
	a->graph_count = n;
	if (a->graph_page > 0 && a->graph_page * graph_rows >= n)
		a->graph_page = n ? (n - 1) / graph_rows : 0;
	page_label(a, x + 450, graph_y + 15, 80, a->graph_page, n, graph_rows);
	if (a->s == NULL || a->selected.kind == node_none) {
		text(a, muted, x + 12, center_y, graph_w - 24, "Select a task or service in the list.");
		free(r);
		return;
	}

	for (size_t j = 0; j < graph_rows && a->graph_page * graph_rows + j < n; ++j) {
		relation_t *v = &r[a->graph_page * graph_rows + j];
		int y = graph_first + j * graph_row_h;
		int cy = y + 14;
		color_t c = v->kind == rel_in ? incoming :
		    v->kind == rel_out ? outgoing : registration;
		const char *label = v->kind == rel_in ? "IN" :
		    v->kind == rel_out ? "OUT" :
		    v->kind == rel_service ? "REG" : "OWNER";
		int bend = focus_x + focus_w + 12 + j * 9;
		fill(a, c, focus_x + focus_w, center_y, bend - (focus_x + focus_w), 1);
		fill(a, c, bend, cy < center_y ? cy : center_y, 1,
		    abs(cy - center_y) + 1);
		fill(a, c, bend, cy, right - bend, 1);
		if (v->kind == rel_out) {
			for (int k = 1; k <= 4; ++k)
				fill(a, c, right - k, cy - k, 1, 2 * k + 1);
		} else if (v->kind == rel_in) {
			/* Arrow enters the focus at its right edge. */
			for (int k = 1; k <= 4; ++k)
				fill(a, c, focus_x + focus_w + k, center_y - k,
				    1, 2 * k + 1);
		}
		/* The endpoint caption identifies IPC direction (from the focus).
		 * Brown lines are registrations, not observed traffic. */
		fill(a, c, right, y, graph_w - (right - x) - 10, 28);
		fill(a, panel, right + 3, y + 1, graph_w - (right - x) - 14, 26);
		snprintf(buf, sizeof(buf), "%s %zu", label, v->count);
		text(a, c, right + 7, cy, 60, buf);
		if (v->kind == rel_in || v->kind == rel_out) {
			text(a, ink, right + 69, cy - 6, graph_w - (right - x) - 82,
			    node_name(a, v->node));
			if (v->tsc_ns.count != 0) {
				uint64_t ns = v->tsc_ns.sum / v->tsc_ns.count;
				snprintf(buf, sizeof(buf), "Avg ~%" PRIu64 ".%03" PRIu64
				    " us (TSC)", ns / 1000, ns % 1000);
			} else if (v->ticks.count != 0) {
				snprintf(buf, sizeof(buf), "Avg %" PRIu64 " ticks (%" PRIu64
				    " us/tick)", v->ticks.sum / v->ticks.count, v->tick_us);
			} else {
				snprintf(buf, sizeof(buf), "%s", v->tick_us ?
				    "RTT: no samples" : "RTT: disabled");
			}
			text(a, muted, right + 69, cy + 7, graph_w - (right - x) - 82, buf);
		} else {
			text(a, ink, right + 69, cy, graph_w - (right - x) - 82,
			    node_name(a, v->node));
		}
		a->graph_hits[j] = v->node;
	}

	fill(a, accent, focus_x, center_y - 28, focus_w, 56);
	snprintf(buf, sizeof(buf), "%s  #%" PRIu64,
	    a->selected.kind == node_task ? "Task" : "Service", a->selected.id);
	text(a, white, focus_x + 8, center_y - 13, focus_w - 16, buf);
	text(a, white, focus_x + 8, center_y + 11, focus_w - 16,
	    node_name(a, a->selected));
	if (n == 0) {
		const char *message = r == NULL ? "Relations unavailable" :
		    a->selected.kind == node_service ? "Supplier unavailable" :
		    a->s->edges == NULL ? "IPC topology unavailable" : "No observed relations";
		text(a, muted, right, center_y, 260, message);
	}
	text(a, muted, x + 10, graph_y + 276, graph_w - 20,
	    "IN / OUT: connected IPC phones   REG / OWNER: service registration (not traffic)");
	free(r);
}

static void paint_details(inspector_t *a)
{
	const int x = graph_x + 10;
	const int col2 = graph_x + 305;
	char b[256];
	fill(a, panel, graph_x, details_y, graph_w, 192);
	fill(a, soft, graph_x, details_y, graph_w, 24);
	text(a, ink, x, details_y + 12, graph_w - 20, "Selected node details");
	if (a->s == NULL || a->selected.kind == node_none) {
		text(a, muted, x, details_y + 40, graph_w - 20, "No node selected.");
		return;
	}
	if (a->selected.kind == node_task) {
		const stats_task_t *t = snapshot_task(a->s, a->selected.id);
		if (t == NULL) {
			text(a, muted, x, details_y + 40, graph_w - 20,
			    "Task no longer present in this snapshot.");
			return;
		}
		snprintf(b, sizeof(b), "#%" PRIu64 "  %s", t->task_id, t->name);
		text(a, ink, x, details_y + 40, 285, b);
		snprintf(b, sizeof(b), "Threads: %zu", t->threads);
		text(a, ink, x, details_y + 59, 285, b);
		snprintf(b, sizeof(b), "Resident: %zu KiB", t->resmem / 1024);
		text(a, ink, x, details_y + 78, 285, b);
		snprintf(b, sizeof(b), "Virtual: %zu KiB", t->virtmem / 1024);
		text(a, ink, x, details_y + 97, 285, b);
		snprintf(b, sizeof(b), "User cycles: %" PRIu64, t->ucycles);
		text(a, ink, x, details_y + 116, 285, b);
		snprintf(b, sizeof(b), "Kernel cycles: %" PRIu64, t->kcycles);
		text(a, ink, x, details_y + 135, 285, b);

		const stats_ipc_t *p = &t->ipc_info;
		snprintf(b, sizeof(b), "Calls sent / received: %" PRIu64 " / %" PRIu64,
		    p->call_sent, p->call_received);
		text(a, ink, col2, details_y + 40, 282, b);
		snprintf(b, sizeof(b), "Answers sent / received: %" PRIu64 " / %" PRIu64,
		    p->answer_sent, p->answer_received);
		text(a, ink, col2, details_y + 59, 282, b);
		snprintf(b, sizeof(b), "IRQ notifications: %" PRIu64, p->irq_notif_received);
		text(a, ink, col2, details_y + 78, 282, b);
		snprintf(b, sizeof(b), "Forwarded messages: %" PRIu64, p->forwarded);
		text(a, ink, col2, details_y + 97, 282, b);
		const stats_ipc_latency_t *l = &p->latency;
		const stats_latency_bucket_t *h = &l->tsc_ns;
		const stats_latency_bucket_t *k = &l->ticks;
		if (h->count) {
			snprintf(b, sizeof(b), "RTT TSC estimate: %" PRIu64 " samples", h->count);
			text(a, ink, col2, details_y + 116, 282, b);
			snprintf(b, sizeof(b), "Min/avg/max: %" PRIu64 "/%" PRIu64 "/%" PRIu64
			    " ns", h->min, h->sum / h->count, h->max);
			text(a, ink, col2, details_y + 135, 282, b);
		} else {
			text(a, muted, col2, details_y + 116, 282, l->tick_us ?
			    "RTT TSC: no samples" : "IPC latency: disabled");
		}
		if (k->count) {
			snprintf(b, sizeof(b), "RTT coarse: %" PRIu64 " samples (%" PRIu64
			    " us/tick)", k->count, l->tick_us);
			text(a, ink, col2, details_y + 154, 282, b);
			snprintf(b, sizeof(b), "Min/avg/max: %" PRIu64 "/%" PRIu64 "/%" PRIu64
			    " ticks", k->min, k->sum / k->count, k->max);
			text(a, ink, col2, details_y + 173, 282, b);
		} else if (l->tick_us) {
			text(a, muted, col2, details_y + 154, 282, "RTT coarse: no samples");
		}
		text(a, muted, x, details_y + 154, 285, "RTT: enqueue to answer dequeue");
		text(a, muted, x, details_y + 173, 285, "Phone message counters: unavailable");
	} else {
		const service_t *s = snapshot_service(a->s, a->selected.id);
		if (s == NULL) {
			text(a, muted, x, details_y + 40, graph_w - 20,
			    "Service no longer present in this snapshot.");
			return;
		}
		snprintf(b, sizeof(b), "Service #%" PRIun ": %s", s->id, s->name);
		text(a, ink, x, details_y + 40, graph_w - 20, b);
		snprintf(b, sizeof(b), "Registered server: %s", s->server ?
		    s->server : "unavailable");
		text(a, ink, x, details_y + 59, graph_w - 20, b);
		if (s->owner_known)
			snprintf(b, sizeof(b), "Supplier task: #%" PRIu64 " (%s)",
			    s->owner, node_name(a, (node_t) { node_task, s->owner }));
		else
			snprintf(b, sizeof(b), "Supplier task: unavailable");
		text(a, ink, x, details_y + 78, graph_w - 20, b);
		text(a, muted, x, details_y + 97, graph_w - 20,
		    "Choose OWNER to inspect task-level IPC counters and connections.");
		text(a, muted, x, details_y + 116, graph_w - 20,
		    "Service-specific message counters and latency: unavailable");
	}
}

static void paint_content(inspector_t *a)
{
	char buf[160];
	button(a, 8, 8, 82, "Tasks", a->tab == node_task);
	button(a, 94, 8, 90, "Services", a->tab == node_service);
	text(a, ink, 200, 20, 45, "Filter");
	button(a, 712, 8, 160, "Export JSON", false);
	fill(a, bg, 0, 36, W, H - 36);
	if (a->s == NULL)
		snprintf(buf, sizeof(buf), "Waiting for first snapshot...");
	else
		snprintf(buf, sizeof(buf), "%zu tasks%s  |  %zu services%s  |  %zu connected phones%s  |  "
		    "Uptime %lld s",
		    a->s->ntasks, a->s->tasks == NULL ? " (unavailable)" : "",
		    a->s->nservices,
		    a->s->services_complete ? "" : " (partial)",
		    a->s->nedges, a->s->edges == NULL ? " (unavailable)" : "",
		    (long long) a->s->uptime.tv_sec);
	text(a, muted, 8, 46, W - 16, buf);
	paint_list(a);
	paint_graph(a);
	paint_details(a);
	text(a, muted, 8, H - 16, W - 16, a->status[0] ? a->status :
	    "Auto-refresh every 2 s after sampling. Counters are cumulative; snapshots may race task exits.");
}

static errno_t paint(void *arg)
{
	inspector_t *a = arg;
	fill(a, bg, 0, 0, W, H);
	paint_content(a);
	return gfx_update(a->gc);
}

static void repaint(inspector_t *a)
{
	ui_window_begin_paint(a->window);
	paint_content(a);
	(void) gfx_update(a->gc);
	ui_window_end_paint(a->window);
}

static void read_filter(inspector_t *a)
{
	char tmp[sizeof(a->filter)];
	str_cpy(tmp, sizeof(tmp), ui_entry_get_text(a->search));
	if (str_cmp(tmp, a->filter) != 0) {
		str_cpy(a->filter, sizeof(a->filter), tmp);
		a->page = 0;
	}
}

static ui_evclaim_t pos_event(void *arg, pos_event_t *event)
{
	inspector_t *a = arg;
	int x = event->hpos - a->rect.p0.x;
	int y = event->vpos - a->rect.p0.y;
	if (event->type != POS_PRESS)
		return ui_unclaimed;

	if (y >= 8 && y < 32 && x >= 8 && x < 184) {
		a->tab = x < 92 ? node_task : node_service;
		a->page = 0;
	} else if (y >= 8 && y < 32 && x >= 712 && x < 872) {
		if (a->s != NULL) {
			a->export_pending = true;
			str_cpy(a->status, sizeof(a->status), "Export queued...");
		}
	} else if (x >= list_x && x < list_x + list_w &&
	    y >= list_y && y < list_y + list_rows * row_h) {
		node_t n = a->list_hits[(y - list_y) / row_h];
		if (n.kind != node_none)
			select_node(a, n);
	} else if (y >= 486 && y < 510 && x >= list_x && x < list_x + list_w) {
		if (x < list_x + 58 && a->page > 0)
			--a->page;
		else if (x >= list_x + 202 && (a->page + 1) * list_rows < a->list_count)
			++a->page;
	} else if (y >= graph_y + 3 && y < graph_y + 27 && x >= graph_x + 389) {
		if (x < graph_x + 443 && a->graph_page > 0)
			--a->graph_page;
		else if (x >= graph_x + 532 && x < W &&
		    (a->graph_page + 1) * graph_rows < a->graph_count)
			++a->graph_page;
	} else if (x >= graph_x + 313 && x < W - 8 && y >= graph_first &&
	    y < graph_first + graph_rows * graph_row_h) {
		node_t n = a->graph_hits[(y - graph_first) / graph_row_h];
		if (n.kind != node_none)
			select_node(a, n);
	} else {
		return ui_unclaimed;
	}
	read_filter(a);
	repaint(a);
	return ui_claimed;
}

static ui_control_ops_t ctl_ops = { .paint = paint, .pos_event = pos_event };

static void close_window(ui_window_t *window, void *arg)
{
	inspector_t *a = arg;
	ui_quit(a->ui);
}

static void keyboard(ui_window_t *window, void *arg, kbd_event_t *event)
{
	inspector_t *a = arg;
	ui_entry_activate(a->search);
	ui_window_def_kbd(window, event);
	read_filter(a);
	repaint(a);
}

static void theme_changed(ui_window_t *window, void *arg)
{
	inspector_t *a = arg;

	for (size_t i = 0; i < ncolors; ++i)
		ui_color_set(a->c[i], color_rgb(i));
}

static ui_window_cb_t win_cb = {
	.close = close_window,
	.kbd = keyboard,
	.theme = theme_changed
};

/* The worker is the sole owner of the snapshots and export I/O. It
 * holds the UI lock only while handing off a completed snapshot/painting. */
static errno_t worker(void *arg)
{
	inspector_t *a = arg;
	while (true) {
		ui_lock(a->ui);
		bool do_export = a->export_pending;
		a->export_pending = false;
		snapshot_t *old = a->s;
		ui_unlock(a->ui);
		if (do_export && old != NULL) {
			errno_t rc = snapshot_export(old, a->export_path);
			ui_lock(a->ui);
			snprintf(a->status, sizeof(a->status), rc == EOK ?
			    "Saved %s" : "Cannot write %s", a->export_path);
			repaint(a);
			ui_unlock(a->ui);
		}
		snapshot_t *next = snapshot_read();
		if (next != NULL) {
			ui_lock(a->ui);
			a->s = next;
			if (a->selected.kind == node_none && next->ntasks > 0)
				select_node(a, (node_t) { node_task, next->tasks[0].task_id });
			read_filter(a);
			repaint(a);
			ui_unlock(a->ui);
			snapshot_destroy(old);
		}
		fibril_usleep(period);
	}
	return EOK;
}

int main(int argc, char **argv)
{
	static inspector_t a;
	const char *display = UI_ANY_DEFAULT;
	a.export_path = "/tmp/ipc-inspector.json";
	a.tab = node_task;
	for (int i = 1; i < argc; ++i) {
		if (str_cmp(argv[i], "-d") == 0 && i + 1 < argc)
			display = argv[++i];
		else if (str_cmp(argv[i], "-o") == 0 && i + 1 < argc)
			a.export_path = argv[++i];
		else {
			printf("Usage: ipc-inspector [-d display] [-o JSON-path]\n");
			return 1;
		}
	}
	if (ui_create(display, &a.ui) != EOK || ui_is_textmode(a.ui)) {
		printf("IPC Inspector requires a graphical display.\n");
		return 1;
	}

	gfx_rect_t r = { {0, 0}, {W, H} }, wr;
	ui_wnd_params_t params;
	ui_wnd_params_init(&params);
	params.caption = "IPC Inspector";
	ui_wdecor_rect_from_app(a.ui, params.style, &r, &wr);
	gfx_coord2_t off = wr.p0;
	gfx_rect_rtranslate(&off, &wr, &params.rect);
	if (ui_window_create(a.ui, &params, &a.window) != EOK)
		goto fail;
	a.res = ui_window_get_res(a.window);
	a.gc = ui_window_get_gc(a.window);
	ui_window_get_app_rect(a.window, &a.rect);
	ui_window_set_cb(a.window, &win_cb, &a);
	for (size_t i = 0; i < ncolors; ++i) {
		if (gfx_color_new_rgb_i16(0, 0, 0, &a.c[i]) != EOK)
			goto fail;
	}
	theme_changed(a.window, &a);

	ui_fixed_t *fixed;
	ui_control_t *ctl;
	if (ui_fixed_create(&fixed) != EOK ||
	    ui_control_new(&ctl_ops, &a, &ctl) != EOK ||
	    ui_entry_create(a.window, "", &a.search) != EOK)
		goto fail;
	gfx_rect_t search_rect = {
		{a.rect.p0.x + 246, a.rect.p0.y + 8},
		{a.rect.p0.x + 700, a.rect.p0.y + 32}
	};
	ui_entry_set_rect(a.search, &search_rect);
	if (ui_fixed_add(fixed, ctl) != EOK ||
	    ui_fixed_add(fixed, ui_entry_ctl(a.search)) != EOK)
		goto fail;
	ui_window_add(a.window, ui_fixed_ctl(fixed));
	ui_entry_activate(a.search);
	if (ui_window_paint(a.window) != EOK)
		goto fail;
	fid_t fid = fibril_create(worker, &a);
	if (fid == 0)
		goto fail;
	fibril_add_ready(fid);
	ui_run(a.ui);
	/* As in taskmgr, terminating the task releases UI and worker resources. */
	return 0;

fail:
	printf("IPC Inspector: could not initialize the window.\n");
	return 1;
}
