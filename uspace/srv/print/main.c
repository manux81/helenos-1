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

/** @addtogroup printsrv
 * @{
 */
/**
 * @file Print service
 */

#include <async.h>
#include <errno.h>
#include <fibril.h>
#include <ipc/print.h>
#include <ipc/services.h>
#include <io/log.h>
#include <loc.h>
#include <print/print.h>
#include <stdio.h>
#include <stdlib.h>
#include <str_error.h>
#include <task.h>
#include "print.h"

/** All items have to fit to one transfer */
_Static_assert(sizeof(print_printer_info_t) * print_printers_max <=
    DATA_XFER_LIMIT, "print_printers_max");
_Static_assert(sizeof(print_job_info_t) * print_jobs_max <= DATA_XFER_LIMIT,
    "print_jobs_max");

/** Client of the service */
typedef struct {
	/** Job that is being received or zero */
	print_id_t job;
	FILE *file;
} client_t;

/** Saved printers and jobs were loaded */
static bool ready;
static FIBRIL_MUTEX_INITIALIZE(ready_lock);
static FIBRIL_CONDVAR_INITIALIZE(ready_cv);

/** Send array to the client. */
static void send_items(ipc_call_t *icall, const void *items, size_t item,
    size_t count)
{
	ipc_call_t call;
	size_t size;
	errno_t rc;

	if (!async_data_read_receive(&call, &size)) {
		async_answer_0(&call, EREFUSED);
		async_answer_0(icall, EREFUSED);
		return;
	}
	if (count > size / item)
		count = size / item;
	rc = async_data_read_finalize(&call, items, count * item);
	async_answer_1(icall, rc, count);
}

static void get_printers(ipc_call_t *icall)
{
	print_printer_info_t *items = calloc(print_printers_max,
	    sizeof(print_printer_info_t));
	size_t count = 0;

	if (items != NULL) {
		fibril_mutex_lock(&lock);
		list_foreach(printers, printers, printer_t, printer) {
			if (!printer->removed && count < print_printers_max)
				items[count++] = printer->info;
		}
		fibril_mutex_unlock(&lock);
	}
	send_items(icall, items, sizeof(print_printer_info_t), count);
	free(items);
}

static void get_jobs(ipc_call_t *icall)
{
	print_job_info_t *items = calloc(print_jobs_max,
	    sizeof(print_job_info_t));
	size_t count = 0;

	if (items != NULL) {
		fibril_mutex_lock(&lock);
		list_foreach_rev(jobs, jobs, job_t, job) {
			if (count < print_jobs_max)
				items[count++] = job->info;
		}
		fibril_mutex_unlock(&lock);
	}
	send_items(icall, items, sizeof(print_job_info_t), count);
	free(items);
}

static void add_printer(ipc_call_t *icall)
{
	print_new_printer_t *new;
	print_id_t id = 0;
	errno_t rc;

	rc = async_data_write_accept((void **) &new, false, sizeof(*new),
	    sizeof(*new), 0, NULL);
	if (rc == EOK) {
		/* Strings from a client do not have to be terminated */
		new->name[sizeof(new->name) - 1] = '\0';
		new->uri[sizeof(new->uri) - 1] = '\0';
		fibril_mutex_lock(&lock);
		rc = queue_add_printer(new, &id);
		fibril_mutex_unlock(&lock);
		free(new);
	}
	async_answer_1(icall, rc, id);
}

/** Forget job that the client has not finished. */
static void drop_job(client_t *client)
{
	if (client->job == 0)
		return;
	fibril_mutex_lock(&lock);
	(void) queue_close_job(client->job, client->file, false);
	fibril_mutex_unlock(&lock);
	client->job = 0;
	client->file = NULL;
}

static void create_job(client_t *client, ipc_call_t *icall)
{
	print_params_t *params;
	errno_t rc;

	drop_job(client);
	rc = async_data_write_accept((void **) &params, false, sizeof(*params),
	    sizeof(*params), 0, NULL);
	if (rc == EOK) {
		params->title[sizeof(params->title) - 1] = '\0';
		fibril_mutex_lock(&lock);
		rc = queue_create_job(params, &client->job, &client->file);
		fibril_mutex_unlock(&lock);
		if (rc != EOK)
			client->job = 0;
		free(params);
	}
	async_answer_1(icall, rc, client->job);
}

static void write_job(client_t *client, ipc_call_t *icall)
{
	void *data;
	size_t size;
	errno_t rc;

	rc = async_data_write_accept(&data, false, 1, 0, 0, &size);
	if (rc == EOK) {
		if (client->job == 0)
			rc = ENOENT;
		else if (fwrite(data, 1, size, client->file) != size)
			rc = ENOSPC;
		free(data);
		if (rc != EOK)
			drop_job(client);
	}
	async_answer_0(icall, rc);
}

static void close_job(client_t *client, ipc_call_t *icall)
{
	errno_t rc = ENOENT;

	if (client->job != 0) {
		fibril_mutex_lock(&lock);
		rc = queue_close_job(client->job, client->file, true);
		fibril_mutex_unlock(&lock);
		client->job = 0;
		client->file = NULL;
	}
	async_answer_0(icall, rc);
}

/** Call a function with the identifier from the call. */
static void with_id(ipc_call_t *icall, errno_t (*func)(print_id_t))
{
	errno_t rc;

	fibril_mutex_lock(&lock);
	rc = func(ipc_get_arg1(icall));
	fibril_mutex_unlock(&lock);
	async_answer_0(icall, rc);
}

static errno_t discover(print_id_t id)
{
	(void) id;
	return queue_discover();
}

static void print_connection(ipc_call_t *icall, void *arg)
{
	client_t client = { .job = 0 };

	(void) arg;
	async_accept_0(icall);

	/* Volumes may not be available yet when the system starts */
	fibril_mutex_lock(&ready_lock);
	while (!ready)
		fibril_condvar_wait(&ready_cv, &ready_lock);
	fibril_mutex_unlock(&ready_lock);

	while (true) {
		ipc_call_t call;

		async_get_call(&call);
		if (!ipc_get_imethod(&call)) {
			async_answer_0(&call, EOK);
			break;
		}

		switch (ipc_get_imethod(&call)) {
		case PRINT_GET_VERSION:
			async_answer_1(&call, EOK, version);
			break;
		case PRINT_GET_PRINTERS:
			get_printers(&call);
			break;
		case PRINT_ADD_PRINTER:
			add_printer(&call);
			break;
		case PRINT_REMOVE_PRINTER:
			with_id(&call, queue_remove_printer);
			break;
		case PRINT_SET_DEFAULT:
			with_id(&call, queue_set_default);
			break;
		case PRINT_CHECK_PRINTER:
			with_id(&call, queue_check_printer);
			break;
		case PRINT_DISCOVER:
			with_id(&call, discover);
			break;
		case PRINT_GET_JOBS:
			get_jobs(&call);
			break;
		case PRINT_CREATE_JOB:
			create_job(&client, &call);
			break;
		case PRINT_WRITE_JOB:
			write_job(&client, &call);
			break;
		case PRINT_CLOSE_JOB:
			close_job(&client, &call);
			break;
		case PRINT_CANCEL_JOB:
			with_id(&call, queue_cancel_job);
			break;
		case PRINT_RETRY_JOB:
			with_id(&call, queue_retry_job);
			break;
		case PRINT_REMOVE_JOB:
			with_id(&call, queue_remove_job);
			break;
		default:
			async_answer_0(&call, ENOTSUP);
		}
	}

	drop_job(&client);
}

static errno_t start_fibril(void *arg)
{
	(void) arg;
	(void) queue_init();
	fibril_mutex_lock(&ready_lock);
	ready = true;
	fibril_condvar_broadcast(&ready_cv);
	fibril_mutex_unlock(&ready_lock);
	return EOK;
}

int main(int argc, char *argv[])
{
	loc_srv_t *srv;
	service_id_t sid;
	fid_t fibril;
	errno_t rc;

	printf("%s: HelenOS print service\n", NAME);
	(void) log_init(NAME);
	async_set_fallback_port_handler(print_connection, NULL);

	rc = loc_server_register(NAME, &srv);
	if (rc != EOK) {
		printf("%s: Failed registering server: %s\n", NAME,
		    str_error(rc));
		return rc;
	}
	rc = loc_service_register(srv, SERVICE_NAME_PRINT, fallback_port_id,
	    &sid);
	if (rc != EOK) {
		loc_server_unregister(srv);
		printf("%s: Failed registering service: %s\n", NAME,
		    str_error(rc));
		return rc;
	}

	fibril = fibril_create(start_fibril, NULL);
	if (fibril == 0) {
		printf("%s: Out of memory\n", NAME);
		return ENOMEM;
	}
	fibril_add_ready(fibril);

	printf("%s: Accepting connections\n", NAME);
	task_retval(0);
	async_manager();
	return 0;
}

/** @}
 */
