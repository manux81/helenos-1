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
 * @file What takes time: requests for servers and work with pages
 *
 * It is always recorded, so that it can be shown also for a page which was
 * loaded before somebody has asked. Times are from the clock of the system.
 */

#include <macros.h>
#include <mem.h>
#include <netsurf_port.h>
#include <stdlib.h>
#include <str.h>
#include <strbuf.h>
#include <time.h>
#include "server.h"

enum {
	max_requests = 400,
	max_slices = 1024,
	max_depth = 16,
	/** Shorter pieces of work are only in sums, in microseconds */
	min_slice = 1000,
	/** Pieces of the same work which are so close are one */
	join_time = 500,
	max_label = 100
};

/** Piece of work without what was done inside it */
typedef struct {
	port_work_t work;
	usec_t start;
	usec_t end;
	char *label;
} slice_t;

/** Work that is not finished */
typedef struct {
	port_work_t work;
	/** Start of its last piece */
	usec_t start;
	usec_t spent;
	char label[max_label];
} open_work_t;

/** Names for the client */
static const char *const names[port_work_count] = {
	[port_work_html] = "html",
	[port_work_css] = "css",
	[port_work_compile] = "compile",
	[port_work_script] = "scripts",
	[port_work_boxes] = "boxes",
	[port_work_layout] = "layout",
	[port_work_picture] = "pictures",
	[port_work_font] = "fonts",
	[port_work_unpack] = "unpack",
	[port_work_draw] = "draw"
};

static trace_request_t requests[max_requests];
static unsigned last_request;

static slice_t slices[max_slices];
static size_t last_slice;
static bool have_slice;
static open_work_t stack[max_depth];
static size_t depth;
static trace_sum_t sums[port_work_count];

usec_t trace_now(void)
{
	struct timespec ts;

	getuptime(&ts);
	return SEC2USEC(ts.tv_sec) + NSEC2USEC(ts.tv_nsec);
}

/** Add a piece of work to the history. */
static void add_slice(const open_work_t *work, usec_t end)
{
	slice_t *s = &slices[last_slice];

	if (have_slice && s->work == work->work &&
	    work->start - s->end < join_time && ((s->label == NULL &&
	    work->label[0] == '\0') || (s->label != NULL &&
	    str_cmp(s->label, work->label) == 0))) {
		s->end = end;
		return;
	}
	/* The last one can still grow, now it cannot */
	if (have_slice && s->end - s->start >= min_slice)
		last_slice = (last_slice + 1) % max_slices;
	s = &slices[last_slice];
	free(s->label);
	*s = (slice_t) {
		.work = work->work,
		.start = work->start,
		.end = end,
		.label = work->label[0] != '\0' ? str_dup(work->label) : NULL
	};
	have_slice = true;
}

void trace_begin(port_work_t work, const char *label)
{
	usec_t now = trace_now();
	open_work_t *w;

	/* What is inside is not a part of the outer work */
	if (depth > 0 && depth <= max_depth) {
		w = &stack[depth - 1];
		w->spent += now - w->start;
		add_slice(w, now);
	}
	if (depth < max_depth) {
		w = &stack[depth];
		w->work = work;
		w->start = now;
		w->spent = 0;
		str_cpy(w->label, sizeof(w->label), label != NULL ? label :
		    "");
	}
	depth++;
}

void trace_end(void)
{
	usec_t now = trace_now();
	open_work_t *w;
	trace_sum_t *sum;

	if (depth == 0)
		return;
	depth--;
	if (depth < max_depth) {
		w = &stack[depth];
		w->spent += now - w->start;
		add_slice(w, now);
		sum = &sums[w->work];
		sum->count++;
		sum->time += w->spent;
	}
	if (depth > 0 && depth <= max_depth)
		stack[depth - 1].start = now;
}

unsigned trace_request_add(const char *url, bool post)
{
	trace_request_t *r;

	last_request++;
	r = &requests[last_request % max_requests];
	free(r->url);
	free(r->error);
	memset(r, 0, sizeof(*r));
	r->id = last_request;
	r->url = str_dup(url);
	r->post = post;
	r->start = trace_now();
	return r->id;
}

trace_request_t *trace_request(unsigned id)
{
	trace_request_t *r = &requests[id % max_requests];

	/* There is always a place to write */
	static trace_request_t none;

	return r->id == id ? r : &none;
}

void trace_request_end(unsigned id, const char *error)
{
	trace_request_t *r = trace_request(id);

	r->end = trace_now();
	if (r->id != 0 && error != NULL)
		r->error = str_dup(error);
}

/** A view starts to load another page. */
void trace_load(trace_load_t *load)
{
	*load = (trace_load_t) { .start = trace_now() };
	memcpy(load->before, sums, sizeof(sums));
}

/** Write time relative to the start of the page. */
static void put_time(strbuf_t *out, const char *name, usec_t time,
    usec_t start)
{
	if (time != 0)
		strbuf_printf(out, ",\"%s\":%lld", name,
		    (long long) (time - start));
}

void trace_list_requests(const trace_load_t *load, strbuf_t *out)
{
	unsigned first = last_request >= max_requests ?
	    last_request - max_requests + 1 : 1;
	bool comma = false;

	strbuf_printf(out, "{\"now\":%lld,\"requests\":[",
	    (long long) (trace_now() - load->start));
	for (unsigned id = first; id <= last_request; id++) {
		const trace_request_t *r = trace_request(id);

		if (r->start < load->start || r->url == NULL)
			continue;
		strbuf_printf(out, "%s{\"id\":%u,\"method\":\"%s\","
		    "\"status\":%d,\"received\":%llu,\"size\":%llu,"
		    "\"reused\":%s,\"kept\":%s,\"url\":", comma ? "," : "", r->id,
		    r->post ? "POST" : "GET", r->status,
		    (unsigned long long) r->received,
		    (unsigned long long) r->size,
		    r->reused ? "true" : "false",
		    r->kept ? "true" : "false");
		strbuf_json(out, r->url);
		strbuf_add(out, ",\"type\":");
		strbuf_json(out, r->type);
		if (r->error != NULL) {
			strbuf_add(out, ",\"error\":");
			strbuf_json(out, r->error);
		}
		strbuf_printf(out, ",\"start\":%lld",
		    (long long) (r->start - load->start));
		put_time(out, "connected", r->connected, load->start);
		put_time(out, "headers", r->headers, load->start);
		put_time(out, "end", r->end, load->start);
		strbuf_add(out, "}");
		comma = true;
	}
	strbuf_add(out, "]}");
}

void trace_list_work(const trace_load_t *load, strbuf_t *out)
{
	bool comma = false;

	strbuf_printf(out, "{\"now\":%lld",
	    (long long) (trace_now() - load->start));
	put_time(out, "first_drawn", load->first_drawn, load->start);
	put_time(out, "loaded", load->end, load->start);
	strbuf_add(out, ",\"sums\":[");
	for (int i = 0; i < port_work_count; i++) {
		strbuf_printf(out, "%s{\"work\":\"%s\",\"time\":%lld,"
		    "\"count\":%u}", i > 0 ? "," : "", names[i],
		    (long long) (sums[i].time - load->before[i].time),
		    sums[i].count - load->before[i].count);
	}
	/* From the oldest one */
	strbuf_add(out, "],\"slices\":[");
	for (size_t i = 1; i <= max_slices; i++) {
		const slice_t *s = &slices[(last_slice + i) % max_slices];

		if (s->end - s->start < min_slice || s->start < load->start)
			continue;
		strbuf_printf(out, "%s[%d,%lld,%lld", comma ? "," : "",
		    s->work, (long long) (s->start - load->start),
		    (long long) (s->end - s->start));
		if (s->label != NULL) {
			strbuf_add(out, ",");
			strbuf_json(out, s->label);
		}
		strbuf_add(out, "]");
		comma = true;
	}
	strbuf_add(out, "]}");
}

void trace_init(void)
{
	port_trace_begin = trace_begin;
	port_trace_end = trace_end;
}

/** @}
 */
