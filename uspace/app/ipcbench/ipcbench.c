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

/** @addtogroup ipcbench
 * @{
 */
/** @file Benchmark of inter-process communication
 *
 * The program starts itself as a server and measures how long the server
 * needs to answer. Unlike hbench it stores duration of each call, so that it
 * can show percentiles.
 */

#include <align.h>
#include <async.h>
#include <errno.h>
#include <fibril_synch.h>
#include <inttypes.h>
#include <loc.h>
#include <macros.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <str.h>
#include <str_error.h>
#include <task.h>
#include <time.h>

#define NAME "ipcbench"
#define PATH "/app/ipcbench"
#define SERVICE "test/ipcbench"

enum {
	default_count = 20000,
	/** Calls made before a measurement */
	warm_up = 500,
	/** Messages after which a sender waits for the server */
	window = 32,
	max_clients = 8,
	max_block = 65536
};

/** Methods of the server */
typedef enum {
	/** Answer immediately, the first argument is number of the CPU */
	bench_ping = IPC_FIRST_USER_METHOD,
	/** Message whose answer is not interesting */
	bench_note,
	/** Receive a block of data */
	bench_write,
	/** Wait until the given number of clients calls this method */
	bench_barrier,
	/** Terminate the server */
	bench_quit
} bench_method_t;

/** What is being measured */
typedef enum {
	/** Call without arguments */
	test_ping,
	/** Call with five arguments, which do not fit into registers */
	test_args,
	/** Call with a block of data */
	test_write
} bench_test_t;

static FIBRIL_MUTEX_INITIALIZE(barrier_lock);
static FIBRIL_CONDVAR_INITIALIZE(barrier_cv);
static unsigned barrier_waiting;
static unsigned barrier_round;

static FILE *report;

/** Get precise time.
 *
 * @return Cycles of the CPU if it can count them, nanoseconds otherwise
 */
static uint64_t now(void)
{
#ifdef __x86_64__
	uint32_t low;
	uint32_t high;

	asm volatile ("rdtsc" : "=a" (low), "=d" (high));
	return ((uint64_t) high << 32) | low;
#else
	struct timespec ts;

	getuptime(&ts);
	return SEC2NSEC(ts.tv_sec) + ts.tv_nsec;
#endif
}

/** Get time which does not depend on frequency of the CPU, in ns. */
static uint64_t now_ns(void)
{
	struct timespec ts;

	getuptime(&ts);
	return SEC2NSEC(ts.tv_sec) + ts.tv_nsec;
}

/** Get number of the CPU which runs this program, zero if unknown. */
static unsigned cpu_number(void)
{
#ifdef __x86_64__
	uint32_t a = 1;
	uint32_t b;
	uint32_t c = 0;
	uint32_t d;

	asm volatile ("cpuid" : "+a" (a), "=b" (b), "+c" (c), "=d" (d));
	return b >> 24;
#else
	return 0;
#endif
}

/*
 * Server
 */

static void server_barrier(ipc_call_t *call)
{
	unsigned count = ipc_get_arg1(call);

	fibril_mutex_lock(&barrier_lock);
	unsigned round = barrier_round;
	if (++barrier_waiting >= count) {
		barrier_waiting = 0;
		barrier_round++;
		fibril_condvar_broadcast(&barrier_cv);
	}
	while (round == barrier_round)
		fibril_condvar_wait(&barrier_cv, &barrier_lock);
	fibril_mutex_unlock(&barrier_lock);
	async_answer_0(call, EOK);
}

static void server_write(ipc_call_t *call)
{
	static uint8_t block[max_block];
	ipc_call_t data;
	size_t size;

	if (!async_data_write_receive(&data, &size) || size > max_block) {
		async_answer_0(&data, EINVAL);
		async_answer_0(call, EINVAL);
		return;
	}
	async_answer_0(call, async_data_write_finalize(&data, block, size));
}

static void server_conn(ipc_call_t *icall, void *arg)
{
	(void) arg;

	async_accept_0(icall);
	while (true) {
		ipc_call_t call;

		async_get_call(&call);
		if (ipc_get_imethod(&call) == 0) {
			async_answer_0(&call, EOK);
			return;
		}

		switch (ipc_get_imethod(&call)) {
		case bench_ping:
			if (ipc_get_arg1(&call) != 0)
				async_answer_1(&call, EOK, cpu_number());
			else
				async_answer_0(&call, EOK);
			break;
		case bench_note:
			async_answer_0(&call, EOK);
			break;
		case bench_write:
			server_write(&call);
			break;
		case bench_barrier:
			server_barrier(&call);
			break;
		case bench_quit:
			async_answer_0(&call, EOK);
			exit(0);
		default:
			async_answer_0(&call, ENOTSUP);
			break;
		}
	}
}

static int server_main(void)
{
	loc_srv_t *srv;
	service_id_t id;
	errno_t rc;

	async_set_fallback_port_handler(server_conn, NULL);
	rc = loc_server_register(NAME, &srv);
	if (rc == EOK) {
		rc = loc_service_register(srv, SERVICE, fallback_port_id,
		    &id);
	}
	if (rc != EOK) {
		printf(NAME ": Cannot register the server: %s\n",
		    str_error(rc));
		return 1;
	}
	task_retval(0);
	async_manager();

	/* Not reached */
	return 0;
}

/*
 * Client
 */

static async_sess_t *server_connect(void)
{
	service_id_t id;

	if (loc_service_get_id(SERVICE, &id, IPC_FLAG_BLOCKING) != EOK)
		return NULL;
	return loc_service_connect(id, INTERFACE_ANY, 0);
}

/** Make one call.
 *
 * @param sess Session with the server
 * @param test Kind of the call
 * @param size Size of the block for @c test_write
 * @return EOK on success or an error code
 */
static errno_t one_call(async_sess_t *sess, bench_test_t test, size_t size)
{
	static uint8_t block[max_block];
	async_exch_t *exch = async_exchange_begin(sess);
	errno_t rc = EOK;
	aid_t req;

	switch (test) {
	case test_ping:
		rc = async_req_0_0(exch, bench_ping);
		break;
	case test_args:
		rc = async_req_5_0(exch, bench_ping, 0, 2, 3, 4, 5);
		break;
	case test_write:
		req = async_send_0(exch, bench_write, NULL);
		rc = async_data_write_start(exch, block, size);
		if (rc == EOK)
			async_wait_for(req, &rc);
		else
			async_forget(req);
		break;
	}
	async_exchange_end(exch);
	return rc;
}

static int compare(const void *a, const void *b)
{
	uint64_t x = *(const uint64_t *) a;
	uint64_t y = *(const uint64_t *) b;

	return x < y ? -1 : x > y;
}

/** Print one line of the report.
 *
 * @param name  Name of the measurement
 * @param times Durations, they will be sorted
 * @param count Number of durations
 * @param hz    Units of durations in a second
 */
static void print_times(const char *name, uint64_t *times, size_t count,
    double hz)
{
	uint64_t sum = 0;

	if (count == 0)
		return;
	qsort(times, count, sizeof(times[0]), compare);
	for (size_t i = 0; i < count; i++)
		sum += times[i];
	fprintf(report, "%-14s %7zu %9" PRIu64 " %9" PRIu64 " %9" PRIu64
	    " %9" PRIu64 " %9" PRIu64 " %8.2f %8.2f %9.0f\n", name, count,
	    times[0], times[count / 2], times[count * 95 / 100],
	    times[count * 99 / 100], sum / count, times[count / 2] * 1e6 / hz,
	    times[count * 99 / 100] * 1e6 / hz, count * hz / sum);
}

/** Measure duration of calls.
 *
 * @param sess  Session with the server
 * @param name  Name of the measurement
 * @param test  Kind of the call
 * @param size  Size of the block for @c test_write
 * @param count Number of calls
 * @return EOK on success or an error code
 */
static errno_t measure_calls(async_sess_t *sess, const char *name,
    bench_test_t test, size_t size, size_t count)
{
	uint64_t *times = calloc(count, sizeof(uint64_t));
	errno_t rc = EOK;

	if (times == NULL)
		return ENOMEM;
	for (size_t i = 0; i < warm_up && rc == EOK; i++)
		rc = one_call(sess, test, size);

	uint64_t start_ns = now_ns();
	uint64_t start = now();
	for (size_t i = 0; i < count && rc == EOK; i++) {
		uint64_t before = now();

		rc = one_call(sess, test, size);
		times[i] = now() - before;
	}
	uint64_t units = now() - start;
	uint64_t ns = now_ns() - start_ns;

	if (rc == EOK && ns > 0)
		print_times(name, times, count, units * 1e9 / ns);
	free(times);
	return rc;
}

/** Compare calls to a server on the same CPU and on another one. */
static errno_t measure_cpus(async_sess_t *sess, size_t count)
{
	uint64_t *same = calloc(count, sizeof(uint64_t));
	uint64_t *other = calloc(count, sizeof(uint64_t));
	size_t nsame = 0;
	size_t nother = 0;
	errno_t rc = EOK;

	if (same == NULL || other == NULL) {
		free(same);
		free(other);
		return ENOMEM;
	}

	uint64_t start_ns = now_ns();
	uint64_t start = now();
	for (size_t i = 0; i < count && rc == EOK; i++) {
		async_exch_t *exch = async_exchange_begin(sess);
		unsigned cpu = cpu_number();
		sysarg_t server;
		uint64_t before = now();

		rc = async_req_1_1(exch, bench_ping, 1, &server);
		uint64_t time = now() - before;
		async_exchange_end(exch);

		/* Somebody moved us to another CPU in the meantime */
		if (rc != EOK || cpu_number() != cpu)
			continue;
		if (server == cpu)
			same[nsame++] = time;
		else
			other[nother++] = time;
	}
	uint64_t units = now() - start;
	uint64_t ns = now_ns() - start_ns;

	if (rc == EOK && ns > 0) {
		print_times("same CPU", same, nsame, units * 1e9 / ns);
		print_times("other CPU", other, nother, units * 1e9 / ns);
	}
	free(same);
	free(other);
	return rc;
}

/** Measure messages whose sender does not wait for each answer. */
static errno_t measure_notes(async_sess_t *sess, size_t count)
{
	uint64_t start_ns = now_ns();
	uint64_t start = now();

	for (size_t i = 0; i < count; i += window) {
		async_exch_t *exch = async_exchange_begin(sess);

		for (size_t j = 1; j < window; j++)
			async_msg_0(exch, bench_note);
		errno_t rc = async_req_0_0(exch, bench_ping);
		async_exchange_end(exch);
		if (rc != EOK)
			return rc;
	}
	uint64_t units = now() - start;
	uint64_t ns = now_ns() - start_ns;
	size_t sent = ALIGN_UP(count, window);

	if (ns > 0) {
		fprintf(report, "%-14s %7zu messages, %" PRIu64 " units each, "
		    "%.0f in a second\n", "one way", sent, units / sent,
		    sent * 1e9 / ns);
	}
	return EOK;
}

static errno_t barrier(async_sess_t *sess, unsigned clients)
{
	async_exch_t *exch = async_exchange_begin(sess);
	errno_t rc = async_req_1_0(exch, bench_barrier, clients);

	async_exchange_end(exch);
	return rc;
}

/** Client of the test with more clients. */
static int client_main(unsigned clients, size_t count)
{
	async_sess_t *sess = server_connect();

	if (sess == NULL || barrier(sess, clients + 1) != EOK)
		return 1;
	for (size_t i = 0; i < count; i++) {
		if (one_call(sess, test_ping, 0) != EOK)
			return 1;
	}
	if (barrier(sess, clients + 1) != EOK)
		return 1;
	async_hangup(sess);
	return 0;
}

/** Measure more clients of one server. */
static errno_t measure_clients(async_sess_t *sess, unsigned clients,
    size_t count)
{
	task_wait_t waits[max_clients];
	char nclients[16];
	char ncalls[24];

	snprintf(nclients, sizeof(nclients), "%u", clients);
	snprintf(ncalls, sizeof(ncalls), "%zu", count);
	for (unsigned i = 0; i < clients; i++) {
		task_id_t id;
		errno_t rc = task_spawnl(&id, &waits[i], PATH, PATH, "client",
		    nclients, ncalls, NULL);

		if (rc != EOK)
			return rc;
	}

	errno_t rc = barrier(sess, clients + 1);
	uint64_t start_ns = now_ns();
	if (rc == EOK)
		rc = barrier(sess, clients + 1);
	uint64_t ns = now_ns() - start_ns;

	for (unsigned i = 0; i < clients; i++) {
		task_exit_t texit;
		int retval;

		(void) task_wait(&waits[i], &texit, &retval);
	}
	if (rc == EOK && ns > 0) {
		fprintf(report, "%u clients %18zu calls, %.0f in a second\n",
		    clients, clients * count, clients * count * 1e9 / ns);
	}
	return rc;
}

static errno_t measure(async_sess_t *sess, size_t count)
{
	errno_t rc;

	fprintf(report, "%-14s %7s %9s %9s %9s %9s %9s %8s %8s %9s\n", "test",
	    "calls", "min", "p50", "p95", "p99", "mean", "p50 us", "p99 us",
	    "calls/s");
	rc = measure_calls(sess, "ping", test_ping, 0, count);
	if (rc == EOK)
		rc = measure_calls(sess, "5 arguments", test_args, 0, count);
	if (rc == EOK) {
		rc = measure_calls(sess, "write 1 KiB", test_write, 1024,
		    count / 4);
	}
	if (rc == EOK) {
		rc = measure_calls(sess, "write 64 KiB", test_write, 65536,
		    count / 16);
	}
	if (rc == EOK)
		rc = measure_cpus(sess, count);
	if (rc == EOK)
		rc = measure_notes(sess, count);
	for (unsigned i = 1; i <= max_clients && rc == EOK; i *= 2)
		rc = measure_clients(sess, i, count / i);
	return rc;
}

static void print_usage(void)
{
	printf("Measure speed of inter-process communication\n"
	    "Usage: " NAME " [-n <calls>] [-o <file>]\n");
}

int main(int argc, char *argv[])
{
	const char *file = NULL;
	size_t count = default_count;
	task_wait_t wait;
	task_exit_t texit;
	task_id_t id;
	int retval;

	if (argc == 2 && str_cmp(argv[1], "server") == 0)
		return server_main();
	if (argc == 4 && str_cmp(argv[1], "client") == 0) {
		return client_main(strtoul(argv[2], NULL, 10),
		    strtoul(argv[3], NULL, 10));
	}
	for (int i = 1; i < argc; i++) {
		if (str_cmp(argv[i], "-n") == 0 && i + 1 < argc) {
			count = strtoul(argv[++i], NULL, 10);
		} else if (str_cmp(argv[i], "-o") == 0 && i + 1 < argc) {
			file = argv[++i];
		} else {
			print_usage();
			return 1;
		}
	}
	if (count < window) {
		print_usage();
		return 1;
	}

	report = file != NULL ? fopen(file, "w") : stdout;
	if (report == NULL) {
		printf(NAME ": Cannot write to '%s'.\n", file);
		return 1;
	}

	errno_t rc = task_spawnl(&id, &wait, PATH, PATH, "server", NULL);
	if (rc == EOK)
		rc = task_wait(&wait, &texit, &retval);
	if (rc != EOK || texit != TASK_EXIT_NORMAL || retval != 0) {
		printf(NAME ": Cannot start the server.\n");
		return 1;
	}

	async_sess_t *sess = server_connect();
	if (sess == NULL) {
		printf(NAME ": Cannot connect to the server.\n");
		(void) task_kill(id);
		return 1;
	}
	rc = measure(sess, count);
	if (rc != EOK)
		printf(NAME ": A call failed: %s\n", str_error(rc));

	async_exch_t *exch = async_exchange_begin(sess);
	(void) async_req_0_0(exch, bench_quit);
	async_exchange_end(exch);

	if (file != NULL)
		fclose(report);
	return rc == EOK ? 0 : 1;
}

/** @}
 */
