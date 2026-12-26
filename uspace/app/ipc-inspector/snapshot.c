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

#include "snapshot.h"
#include <errno.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <str.h>

const stats_task_t *snapshot_task(const snapshot_t *s, task_id_t id)
{
	for (size_t i = 0; i < s->ntasks; ++i)
		if (s->tasks[i].task_id == id)
			return &s->tasks[i];
	return NULL;
}

const service_t *snapshot_service(const snapshot_t *s, service_id_t id)
{
	for (size_t i = 0; i < s->nservices; ++i)
		if (s->services[i].id == id)
			return &s->services[i];
	return NULL;
}

void snapshot_destroy(snapshot_t *s)
{
	if (s == NULL)
		return;
	for (size_t i = 0; i < s->nservices; ++i) {
		free(s->services[i].name);
		free(s->services[i].server);
	}
	free(s->services);
	free(s->tasks);
	free(s->threads);
	free(s->edges);
	free(s);
}

/* Enumerate namespaces, including services outside any category. The
 * location API can return zero on errors, so mark ambiguous reads partial. */
static void read_services(snapshot_t *s)
{
	loc_sdesc_t *ns = NULL;
	size_t nns = loc_get_namespaces(&ns);
	s->services_complete = nns != 0;
	for (size_t i = 0; i < nns; ++i) {
		loc_sdesc_t *svcs = NULL;
		size_t expected = loc_count_services(ns[i].id);
		size_t n = loc_get_services(ns[i].id, &svcs);
		if (expected != n)
			s->services_complete = false;
		for (size_t j = 0; j < n; ++j) {
			service_t svc = { .id = svcs[j].id };
			if (snapshot_service(s, svc.id) != NULL)
				continue;
			if (loc_service_get_name(svc.id, &svc.name) != EOK) {
				s->services_complete = false;
				continue;
			}
			if (loc_service_get_server_name(svc.id, &svc.server) != EOK)
				svc.server = NULL;
			svc.owner_known =
			    loc_service_get_server_task(svc.id, &svc.owner) == EOK;
			service_t *p = realloc(s->services,
			    (s->nservices + 1) * sizeof(service_t));
			if (p == NULL) {
				free(svc.name);
				free(svc.server);
				s->services_complete = false;
				break;
			}
			s->services = p;
			s->services[s->nservices++] = svc;
		}
		free(svcs);
	}
	free(ns);
}

snapshot_t *snapshot_read(void)
{
	snapshot_t *s = calloc(1, sizeof(snapshot_t));
	if (s == NULL)
		return NULL;

	s->tasks = stats_get_tasks(&s->ntasks);
	s->threads = stats_get_threads(&s->nthreads);
	s->edges = stats_get_ipccs(&s->nedges);
	read_services(s);
	getuptime(&s->uptime);
	return s;
}

/* JSON strings are UTF-8. Escape quotation marks, backslashes and all
 * control bytes regardless of where a task/service name came from. */
static void json_string(FILE *f, const char *str)
{
	if (str == NULL) {
		fputs("null", f);
		return;
	}
	fputc('"', f);
	for (const unsigned char *p = (const unsigned char *) str; *p; ++p) {
		if (*p == '"' || *p == '\\')
			fprintf(f, "\\%c", *p);
		else if (*p < 0x20)
			fprintf(f, "\\u%04x", (unsigned) *p);
		else
			fputc(*p, f);
	}
	fputc('"', f);
}

static void json_bucket(FILE *f, const stats_latency_bucket_t *b)
{
	if (!b->count) {
		fputs("null", f);
		return;
	}
	fprintf(f, "{\"samples\": %" PRIu64 ", \"sum\": %" PRIu64
	    ", \"min\": %" PRIu64 ", \"mean_floor\": %" PRIu64
	    ", \"max\": %" PRIu64 ", \"last\": %" PRIu64 "}",
	    b->count, b->sum, b->min, b->sum / b->count, b->max, b->last);
}

static void json_latency(FILE *f, const stats_ipc_latency_t *l)
{
	fprintf(f, "{\"enabled\": %s, \"tick_period_us\": ",
	    l->tick_us ? "true" : "false");
	if (l->tick_us)
		fprintf(f, "%" PRIu64, l->tick_us);
	else
		fputs("null", f);
	fputs(", \"same_cpu_tsc_estimate_ns\": ", f);
	json_bucket(f, &l->tsc_ns);
	fputs(", \"clock_ticks\": ", f);
	json_bucket(f, &l->ticks);
	fputc('}', f);
}

errno_t snapshot_export(const snapshot_t *s, const char *path)
{
	FILE *f = fopen(path, "w");
	if (f == NULL)
		return EIO;

	fprintf(f, "{\n  \"schema_version\": 2,\n"
	    "  \"uptime_seconds\": %lld,\n"
	    "  \"services_complete_best_effort\": %s,\n"
	    "  \"latency_definition\": \"original enqueue to caller answer dequeue\",\n"
	    "  \"per_connection_message_counters\": null,\n",
	    (long long) s->uptime.tv_sec,
	    s->services_complete ? "true" : "false");

	fputs("  \"tasks\": ", f);
	if (s->tasks == NULL) {
		fputs("null", f);
	} else {
		fputs("[", f);
		for (size_t i = 0; i < s->ntasks; ++i) {
			const stats_task_t *t = &s->tasks[i];
			fprintf(f, "%s\n    {\"id\": \"%" PRIu64 "\", \"name\": ",
			    i ? "," : "", t->task_id);
			json_string(f, t->name);
			fprintf(f, ", \"threads\": %zu, \"resident_bytes\": %zu,"
			    " \"virtual_bytes\": %zu, \"user_cycles\": %" PRIu64
			    ", \"kernel_cycles\": %" PRIu64 ", \"ipc\": {"
			    "\"call_sent\": %" PRIu64 ", \"call_received\": %" PRIu64
			    ", \"answer_sent\": %" PRIu64 ", \"answer_received\": %" PRIu64
			    ", \"irq_notif_received\": %" PRIu64 ", \"forwarded\": %" PRIu64 ", \"round_trip_latency\": ",
			    t->threads, t->resmem, t->virtmem, t->ucycles, t->kcycles,
			    t->ipc_info.call_sent, t->ipc_info.call_received,
			    t->ipc_info.answer_sent, t->ipc_info.answer_received,
			    t->ipc_info.irq_notif_received, t->ipc_info.forwarded);
			json_latency(f, &t->ipc_info.latency);
			fputs("}}", f);
		}
		fputs("\n  ]", f);
	}
	fputs(",\n  \"threads\": ", f);
	if (s->threads == NULL)
		fputs("null", f);
	else {
		fputs("[", f);
		for (size_t i = 0; i < s->nthreads; ++i) {
			const stats_thread_t *t = &s->threads[i];
			fprintf(f, "%s\n    {\"id\": \"%" PRIu64 "\", \"task_id\": \"%" PRIu64
			    "\", \"state\": ", i ? "," : "", t->thread_id, t->task_id);
			json_string(f, thread_get_state(t->state));
			fprintf(f, ", \"priority\": %d, \"user_cycles\": %" PRIu64
			    ", \"kernel_cycles\": %" PRIu64 ", \"cpu\": ",
			    t->priority, t->ucycles, t->kcycles);
			if (t->on_cpu)
				fprintf(f, "%u", t->cpu);
			else
				fputs("null", f);
			fputs("}", f);
		}
		fputs("\n  ]", f);
	}

	fputs(",\n  \"connections\": ", f);
	if (s->edges == NULL)
		fputs("null", f);
	else {
		fputs("[", f);
		for (size_t i = 0; i < s->nedges; ++i) {
			fprintf(f, "%s\n    {\"caller\": \"%" PRIu64 "\", \"callee\": \"%" PRIu64 "\", \"round_trip_latency\": ",
			    i ? "," : "", s->edges[i].caller, s->edges[i].callee);
			json_latency(f, &s->edges[i].latency);
			fputc('}', f);
		}
		fputs("\n  ]", f);
	}
	fputs(",\n  \"services\": [", f);
	for (size_t i = 0; i < s->nservices; ++i) {
		const service_t *v = &s->services[i];
		fprintf(f, "%s\n    {\"id\": \"%" PRIun "\", \"name\": ",
		    i ? "," : "", v->id);
		json_string(f, v->name);
		fputs(", \"server\": ", f);
		json_string(f, v->server);
		fputs(", \"registered_supplier_task_id\": ", f);
		if (v->owner_known)
			fprintf(f, "\"%" PRIu64 "\"", v->owner);
		else
			fputs("null", f);
		fputs("}", f);
	}
	fputs("\n  ]\n}\n", f);

	bool failed = ferror(f) != 0;
	if (fclose(f) != 0)
		failed = true;
	return failed ? EIO : EOK;
}
