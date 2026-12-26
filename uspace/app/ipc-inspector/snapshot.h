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

#ifndef IPC_INSPECTOR_SNAPSHOT_H
#define IPC_INSPECTOR_SNAPSHOT_H

#include <loc.h>
#include <stats.h>
#include <stdbool.h>
#include <time.h>

typedef struct {
	service_id_t id;
	char *name;
	char *server;
	bool owner_known;
	task_id_t owner;
} service_t;

typedef struct {
	stats_task_t *tasks;
	size_t ntasks;
	stats_thread_t *threads;
	size_t nthreads;
	stats_ipcc_t *edges;
	size_t nedges;
	service_t *services;
	size_t nservices;
	bool services_complete;
	struct timespec uptime;
} snapshot_t;

extern snapshot_t *snapshot_read(void);
extern void snapshot_destroy(snapshot_t *);
extern const stats_task_t *snapshot_task(const snapshot_t *, task_id_t);
extern const service_t *snapshot_service(const snapshot_t *, service_id_t);
extern errno_t snapshot_export(const snapshot_t *, const char *);

#endif
