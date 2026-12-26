/*
 * Copyright (c) 2025 Jiri Svoboda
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

#include <errno.h>
#include <loc.h>
#include <stats.h>
#include <stdlib.h>
#include <task.h>
#include <pcut/pcut.h>

PCUT_INIT;

PCUT_TEST_SUITE(loc);

/** loc_server_register() can be called multiple times */
PCUT_TEST(server_register)
{
	errno_t rc;
	loc_srv_t *sa, *sb;
	service_id_t svca, svcb;
	char *na, *nb;
	char *sna, *snb;
	task_id_t owner;

	rc = loc_server_register("test-a", &sa);
	PCUT_ASSERT_ERRNO_VAL(EOK, rc);

	rc = loc_server_register("test-b", &sb);
	PCUT_ASSERT_ERRNO_VAL(EOK, rc);

	// XXX Without a unique name this is not reentrant
	rc = loc_service_register(sa, "test/libc-service-a",
	    fallback_port_id, &svca);
	PCUT_ASSERT_ERRNO_VAL(EOK, rc);

	// XXX Without a unique name this is not reentrant
	rc = loc_service_register(sb, "test/libc-service-b",
	    fallback_port_id, &svcb);
	PCUT_ASSERT_ERRNO_VAL(EOK, rc);

	rc = loc_service_get_name(svca, &na);
	PCUT_ASSERT_ERRNO_VAL(EOK, rc);
	PCUT_ASSERT_STR_EQUALS("test/libc-service-a", na);

	rc = loc_service_get_server_name(svca, &sna);
	PCUT_ASSERT_ERRNO_VAL(EOK, rc);
	PCUT_ASSERT_STR_EQUALS("test-a", sna);

	rc = loc_service_get_name(svcb, &nb);
	PCUT_ASSERT_ERRNO_VAL(EOK, rc);
	PCUT_ASSERT_STR_EQUALS("test/libc-service-b", nb);

	rc = loc_service_get_server_name(svcb, &snb);
	PCUT_ASSERT_ERRNO_VAL(EOK, rc);
	PCUT_ASSERT_STR_EQUALS("test-b", snb);

	/* Both services must resolve to the actual registering task. */
	stats_task_t *before = stats_get_task(task_get_id());
	PCUT_ASSERT_NOT_NULL(before);
	rc = loc_service_get_server_task(svca, &owner);
	PCUT_ASSERT_ERRNO_VAL(EOK, rc);
	PCUT_ASSERT_TRUE(owner == task_get_id());

	rc = loc_service_get_server_task(svcb, &owner);
	PCUT_ASSERT_ERRNO_VAL(EOK, rc);
	PCUT_ASSERT_TRUE(owner == task_get_id());

	stats_task_t *after = stats_get_task(task_get_id());
	PCUT_ASSERT_NOT_NULL(after);
	const stats_ipc_latency_t *a = &after->ipc_info.latency;
	const stats_ipc_latency_t *b = &before->ipc_info.latency;
	bool measuring = a->tick_us != 0;
	uint64_t old_count = b->tsc_ns.count + b->ticks.count;
	uint64_t new_count = a->tsc_ns.count + a->ticks.count;
	if (measuring)
		PCUT_ASSERT_TRUE(new_count >= old_count + 2);
	else
		PCUT_ASSERT_TRUE(new_count == 0);
	const stats_latency_bucket_t *buckets[] = { &a->tsc_ns, &a->ticks };
	for (size_t i = 0; i < 2; ++i) {
		const stats_latency_bucket_t *v = buckets[i];
		if (v->count) {
			PCUT_ASSERT_TRUE(v->min <= v->last && v->last <= v->max);
			PCUT_ASSERT_TRUE(v->min <= v->sum / v->count);
			PCUT_ASSERT_TRUE(v->sum / v->count <= v->max);
		}
	}
	free(before);
	free(after);

	/* In particular, IPC enumeration may not return uninitialized
	 * phone slots. All connected phones have nonzero task IDs. */
	size_t count;
	stats_ipcc_t *edges = stats_get_ipccs(&count);
	PCUT_ASSERT_NOT_NULL(edges);
	bool self_seen = false;
	bool measured_phone = false;
	for (size_t i = 0; i < count; ++i) {
		PCUT_ASSERT_TRUE(edges[i].caller != 0 && edges[i].callee != 0);
		if (edges[i].caller == owner || edges[i].callee == owner)
			self_seen = true;
		if (edges[i].caller == owner &&
		    (edges[i].latency.tsc_ns.count || edges[i].latency.ticks.count))
			measured_phone = true;
	}
	free(edges);
	PCUT_ASSERT_TRUE(self_seen);
	PCUT_ASSERT_TRUE(measured_phone == measuring);

	rc = loc_service_unregister(sa, svca);
	PCUT_ASSERT_ERRNO_VAL(EOK, rc);
	rc = loc_service_get_server_task(svca, &owner);
	PCUT_ASSERT_ERRNO_VAL(ENOENT, rc);

	rc = loc_service_unregister(sb, svcb);
	PCUT_ASSERT_ERRNO_VAL(EOK, rc);

	loc_server_unregister(sa);
	loc_server_unregister(sb);
}

PCUT_EXPORT(loc);
