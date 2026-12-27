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
 * @file Printers and queue of jobs
 *
 * Every printer has a fibril which prints its jobs one after another. All
 * lists are protected by a lock, which is never held while a backend works.
 */

#include <errno.h>
#include <fibril.h>
#include <inttypes.h>
#include <io/log.h>
#include <mem.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <str.h>
#include <str_error.h>
#include <time.h>
#include <vfs/vfs.h>
#include <print/print.h>
#include "mdns.h"
#include "print.h"

enum {
	/** Seconds before another attempt when a printer is not available */
	retry_seconds = 20,
	/** Finished jobs that are remembered */
	history_max = 40
};

FIBRIL_MUTEX_INITIALIZE(lock);
LIST_INITIALIZE(printers);
/** From the oldest one */
LIST_INITIALIZE(jobs);
sysarg_t version = 1;

static print_id_t last_id;

static const backend_t *const backends[] = {
	&file_backend,
	&ipp_backend
};

static errno_t printer_fibril(void *);

/** Tell clients that something has changed. */
void queue_changed(void)
{
	++version;
}

printer_t *find_printer(print_id_t id)
{
	list_foreach(printers, printers, printer_t, printer) {
		if (printer->info.id == id && !printer->removed)
			return printer;
	}
	return NULL;
}

job_t *find_job(print_id_t id)
{
	list_foreach(jobs, jobs, job_t, job) {
		if (job->info.id == id)
			return job;
	}
	return NULL;
}

static time_t uptime(void)
{
	struct timespec now;

	getuptime(&now);
	return now.tv_sec;
}

static void save_printers(void)
{
	(void) store_save_printers(&printers, last_id);
}

/** Set state of a job and save it.
 *
 * It is not saved while it only waits for the printer, after a restart it would
 * be sent again anyway.
 */
static void set_state(job_t *job, print_job_state_t state, const char *message)
{
	bool save = !((job->info.state == print_job_waiting &&
	    state == print_job_sending) ||
	    (job->info.state == print_job_sending &&
	    state == print_job_waiting));

	job->info.state = state;
	str_cpy(job->info.message, sizeof(job->info.message), message);
	if (!print_job_active(&job->info))
		job->info.finished = time(NULL);
	if (save)
		(void) store_save_job(job);
	if (state == print_job_done)
		store_remove_data(job->info.id);
	queue_changed();
}

/** Forget the oldest finished jobs if there are too many of them. */
static void limit_history(void)
{
	size_t count = 0;

	list_foreach(jobs, jobs, job_t, job)
		count += !print_job_active(&job->info);
	list_foreach_safe(jobs, cur, next) {
		job_t *job = list_get_instance(cur, job_t, jobs);

		if (count <= history_max)
			break;
		if (print_job_active(&job->info) || job->busy)
			continue;
		store_remove_job(job->info.id);
		list_remove(&job->jobs);
		free(job);
		--count;
	}
}

/*
 * Printers
 */

/** Add printer to the list.
 *
 * @return Printer or @c NULL if no driver can use it or out of memory
 */
static printer_t *add_printer(const print_printer_info_t *info, errno_t *rc)
{
	char uri[print_uri_size];
	const backend_t *backend = NULL;
	printer_t *printer;

	str_cpy(uri, sizeof(uri), info->uri);
	for (size_t i = 0; i < sizeof(backends) / sizeof(backends[0]) &&
	    backend == NULL; i++) {
		if (backends[i]->match(uri, sizeof(uri)))
			backend = backends[i];
	}
	if (backend == NULL) {
		*rc = ENOTSUP;
		return NULL;
	}
	if (list_count(&printers) >= print_printers_max) {
		*rc = ELIMIT;
		return NULL;
	}

	printer = calloc(1, sizeof(printer_t));
	if (printer == NULL) {
		*rc = ENOMEM;
		return NULL;
	}
	link_initialize(&printer->printers);
	printer->info = *info;
	str_cpy(printer->info.uri, sizeof(printer->info.uri), uri);
	printer->backend = backend;
	list_append(&printer->printers, &printers);
	return printer;
}

/** Free printer if it was removed and nothing uses it. */
static void release_printer(printer_t *printer)
{
	if (printer->removed && !printer->working && !printer->checking) {
		list_remove(&printer->printers);
		free(printer);
	}
}

/** Ask the printer about its state. */
static errno_t check_fibril(void *arg)
{
	printer_t *printer = arg;
	print_printer_info_t info;
	errno_t rc;

	fibril_mutex_lock(&lock);
	info = printer->info;
	fibril_mutex_unlock(&lock);

	info.message[0] = '\0';
	rc = printer->backend->check(info.uri, &info);
	if (rc != EOK) {
		info.state = print_printer_offline;
		if (info.message[0] == '\0')
			str_cpy(info.message, sizeof(info.message),
			    str_error(rc));
	}

	fibril_mutex_lock(&lock);
	/* The user could have changed these in the meantime */
	info.is_default = printer->info.is_default;
	info.found = printer->info.found;
	str_cpy(info.name, sizeof(info.name), printer->info.name);
	printer->info = info;
	printer->checking = false;
	release_printer(printer);
	queue_changed();
	fibril_mutex_unlock(&lock);
	return EOK;
}

static void start_check(printer_t *printer)
{
	fid_t fibril;

	if (printer->checking)
		return;
	printer->checking = true;
	fibril = fibril_create(check_fibril, printer);
	if (fibril == 0) {
		printer->checking = false;
		return;
	}
	fibril_add_ready(fibril);
}

/** Add printer chosen by the user. */
errno_t queue_add_printer(const print_new_printer_t *new, print_id_t *rid)
{
	print_printer_info_t info;
	printer_t *printer;
	bool first = true;
	errno_t rc = EOK;

	memset(&info, 0, sizeof(info));
	str_cpy(info.uri, sizeof(info.uri), new->uri);
	str_cpy(info.name, sizeof(info.name), new->name[0] != '\0' ?
	    new->name : new->uri);

	printer = add_printer(&info, &rc);
	if (printer == NULL)
		return rc;

	/* The complete address is known now */
	list_foreach_safe(printers, cur, next) {
		printer_t *other = list_get_instance(cur, printer_t, printers);

		if (other == printer || other->removed)
			continue;
		if (str_cmp(other->info.uri, printer->info.uri) != 0) {
			first &= other->info.found;
			continue;
		}
		if (!other->info.found) {
			list_remove(&printer->printers);
			free(printer);
			return EEXIST;
		}
		/* It is not only a found printer any more */
		other->removed = true;
		release_printer(other);
	}

	printer->info.id = ++last_id;
	printer->info.is_default = first;
	save_printers();
	start_check(printer);
	queue_changed();
	*rid = printer->info.id;
	return EOK;
}

errno_t queue_remove_printer(print_id_t id)
{
	printer_t *printer = find_printer(id);

	if (printer == NULL)
		return ENOENT;

	list_foreach(jobs, jobs, job_t, job) {
		if (job->info.params.printer != id ||
		    !print_job_active(&job->info))
			continue;
		if (job->busy)
			job->cancel = true;
		else if (job->info.state != print_job_receiving)
			set_state(job, print_job_failed,
			    "The printer was removed.");
	}

	printer->removed = true;
	if (printer->info.is_default) {
		list_foreach(printers, printers, printer_t, other) {
			if (!other->removed && !other->info.found) {
				other->info.is_default = true;
				break;
			}
		}
	}
	save_printers();
	release_printer(printer);
	queue_changed();
	return EOK;
}

errno_t queue_set_default(print_id_t id)
{
	printer_t *printer = find_printer(id);

	if (printer == NULL || printer->info.found)
		return ENOENT;
	list_foreach(printers, printers, printer_t, other)
		other->info.is_default = other == printer;
	save_printers();
	queue_changed();
	return EOK;
}

errno_t queue_check_printer(print_id_t id)
{
	printer_t *printer = find_printer(id);

	if (printer == NULL)
		return ENOENT;
	start_check(printer);
	return EOK;
}

/** Add printer found in the network. Called with the lock held. */
static void add_found(const print_printer_info_t *found)
{
	print_printer_info_t info = *found;
	printer_t *printer;
	errno_t rc;

	info.found = true;
	info.id = 0;
	printer = add_printer(&info, &rc);
	if (printer == NULL)
		return;
	list_foreach(printers, printers, printer_t, other) {
		if (other != printer && !other->removed &&
		    str_cmp(other->info.uri, printer->info.uri) == 0) {
			list_remove(&printer->printers);
			free(printer);
			return;
		}
	}
	printer->info.id = ++last_id;
	queue_changed();
}

static bool discovering;

static errno_t discover_fibril(void *arg)
{
	print_printer_info_t *found = NULL;
	size_t count = 0;

	(void) arg;
	(void) mdns_discover(&found, &count);

	fibril_mutex_lock(&lock);
	list_foreach_safe(printers, cur, next) {
		printer_t *printer = list_get_instance(cur, printer_t, printers);
		bool here = !printer->info.found;

		/* Printers that were turned off are not offered any more */
		for (size_t i = 0; i < count && !here; i++)
			here = str_cmp(found[i].uri, printer->info.uri) == 0;
		if (!here && !printer->removed) {
			printer->removed = true;
			release_printer(printer);
		}
	}
	for (size_t i = 0; i < count; i++)
		add_found(&found[i]);
	discovering = false;
	queue_changed();
	fibril_mutex_unlock(&lock);
	free(found);
	return EOK;
}

/** Look for printers in the network. */
errno_t queue_discover(void)
{
	fid_t fibril;

	if (discovering)
		return EOK;
	fibril = fibril_create(discover_fibril, NULL);
	if (fibril == 0)
		return ENOMEM;
	discovering = true;
	fibril_add_ready(fibril);
	return EOK;
}

/*
 * Printing
 */

/** Find the oldest waiting job for a printer. */
static job_t *next_job(const printer_t *printer)
{
	list_foreach(jobs, jobs, job_t, job) {
		if (job->info.params.printer == printer->info.id &&
		    job->info.state != print_job_receiving &&
		    print_job_active(&job->info))
			return job;
	}
	return NULL;
}

static void start_printer(printer_t *printer)
{
	fid_t fibril;

	if (printer->working)
		return;
	printer->working = true;
	fibril = fibril_create(printer_fibril, printer);
	if (fibril == 0) {
		printer->working = false;
		return;
	}
	fibril_add_ready(fibril);
}

/** Print one job. Called with the lock held, which is released meanwhile. */
static void print_job(printer_t *printer, job_t *job)
{
	print_printer_info_t pinfo = printer->info;
	print_job_info_t jinfo = job->info;
	task_info_t task = {
		.uri = pinfo.uri,
		.printer = &pinfo,
		.job = &jinfo,
		.cancel = &job->cancel,
		.remote = job->remote
	};
	char path[400];
	errno_t rc;

	store_job_path(jinfo.id, path, sizeof(path));
	task.path = path;
	job->busy = true;
	if (task.remote == 0)
		set_state(job, print_job_sending, "");
	fibril_mutex_unlock(&lock);

	rc = printer->backend->print(&task);
	log_msg(LOG_DEFAULT, LVL_NOTE, "Job %" PRIu32 " for %s: %s %s",
	    jinfo.id, pinfo.name, str_error(rc), task.message);

	fibril_mutex_lock(&lock);
	job->busy = false;
	job->tried = uptime();
	if (rc == EOK) {
		job->info.pages_done = job->info.params.pages;
		set_state(job, print_job_done, task.message);
	} else if (job->cancel) {
		set_state(job, print_job_canceled, task.message);
	} else if (rc == EAGAIN) {
		set_state(job, print_job_waiting, task.message);
	} else {
		set_state(job, print_job_failed, task.message[0] != '\0' ?
		    task.message : str_error(rc));
	}
	job->remote = rc == EAGAIN ? job->remote : 0;
}

/** Print jobs of one printer until there are none. */
static errno_t printer_fibril(void *arg)
{
	printer_t *printer = arg;
	job_t *job;

	fibril_mutex_lock(&lock);
	while (!printer->removed && (job = next_job(printer)) != NULL) {
		if (job->tried != 0 && uptime() < job->tried + retry_seconds) {
			/* A job can be canceled during this time */
			fibril_mutex_unlock(&lock);
			fibril_usleep(500000);
			fibril_mutex_lock(&lock);
			continue;
		}
		print_job(printer, job);
	}
	printer->working = false;
	limit_history();
	if (!printer->removed)
		start_check(printer);
	release_printer(printer);
	fibril_mutex_unlock(&lock);
	return EOK;
}

/** Report what is going on with a job.
 *
 * @param task Task
 * @param state Sending or printing
 * @param pages Number of finished pages
 * @param fmt Message for the user
 */
void task_progress(task_info_t *task, print_job_state_t state, uint32_t pages,
    const char *fmt, ...)
{
	char message[print_message_size];
	va_list ap;
	job_t *job;

	va_start(ap, fmt);
	(void) vsnprintf(message, sizeof(message), fmt, ap);
	va_end(ap);

	fibril_mutex_lock(&lock);
	job = find_job(task->job->id);
	if (job != NULL && (job->info.state != state ||
	    job->info.pages_done != pages ||
	    str_cmp(job->info.message, message) != 0)) {
		job->info.pages_done = pages;
		if (job->info.state != state) {
			set_state(job, state, message);
		} else {
			str_cpy(job->info.message, sizeof(job->info.message),
			    message);
			queue_changed();
		}
	}
	fibril_mutex_unlock(&lock);
}

/** Remember number of the job in the printer.
 *
 * If the service restarts, the job is not sent again.
 */
void task_accepted(task_info_t *task, int32_t remote)
{
	job_t *job;

	fibril_mutex_lock(&lock);
	job = find_job(task->job->id);
	if (job != NULL) {
		job->remote = remote;
		set_state(job, print_job_printing, "");
	}
	fibril_mutex_unlock(&lock);
}

/*
 * Jobs
 */

/** Create job.
 *
 * @param params Parameters
 * @param rid Place to store its identifier
 * @param rfile Place to store file to which its data should be written
 */
errno_t queue_create_job(const print_params_t *params, print_id_t *rid,
    FILE **rfile)
{
	printer_t *printer = NULL;
	char path[400];
	job_t *job;

	list_foreach(printers, printers, printer_t, p) {
		if (!p->removed && !p->info.found && (params->printer == 0 ?
		    p->info.is_default : p->info.id == params->printer))
			printer = p;
	}
	if (printer == NULL)
		return ENOENT;
	if (params->copies == 0 || params->copies > print_copies_max ||
	    params->sides > print_short_edge ||
	    params->format > print_format_pdf)
		return EINVAL;
	if (list_count(&jobs) >= print_jobs_max) {
		limit_history();
		if (list_count(&jobs) >= print_jobs_max)
			return ELIMIT;
	}

	job = calloc(1, sizeof(job_t));
	if (job == NULL)
		return ENOMEM;
	link_initialize(&job->jobs);
	job->info.id = ++last_id;
	job->info.params = *params;
	job->info.params.printer = printer->info.id;
	job->info.state = print_job_receiving;
	job->info.created = time(NULL);
	str_cpy(job->info.printer, sizeof(job->info.printer),
	    printer->info.name);

	/* Identifiers must not be used again after a restart */
	save_printers();
	store_job_path(job->info.id, path, sizeof(path));
	*rfile = fopen(path, "wb");
	if (*rfile == NULL) {
		free(job);
		return EIO;
	}
	list_append(&job->jobs, &jobs);
	queue_changed();
	*rid = job->info.id;
	return EOK;
}

/** Finish receiving of a job.
 *
 * @param id Job
 * @param f File with its data
 * @param ok The data are complete, otherwise the job is forgotten
 */
errno_t queue_close_job(print_id_t id, FILE *f, bool ok)
{
	job_t *job = find_job(id);
	printer_t *printer;
	errno_t rc = EOK;

	if (fclose(f) != 0)
		rc = EIO;
	if (job == NULL)
		return ENOENT;
	if (rc != EOK || !ok) {
		store_remove_job(id);
		list_remove(&job->jobs);
		free(job);
		queue_changed();
		return rc;
	}

	if (job->cancel) {
		set_state(job, print_job_canceled, "");
		return EOK;
	}
	printer = find_printer(job->info.params.printer);
	if (printer == NULL) {
		set_state(job, print_job_failed, "The printer was removed.");
		return ENOENT;
	}
	set_state(job, print_job_waiting, "");
	start_printer(printer);
	return EOK;
}

errno_t queue_cancel_job(print_id_t id)
{
	job_t *job = find_job(id);

	if (job == NULL)
		return ENOENT;
	if (!print_job_active(&job->info))
		return EINVAL;
	job->cancel = true;
	if (!job->busy && job->info.state != print_job_receiving)
		set_state(job, print_job_canceled, "");
	return EOK;
}

errno_t queue_retry_job(print_id_t id)
{
	job_t *job = find_job(id);
	printer_t *printer;
	vfs_stat_t st;
	char path[400];

	if (job == NULL)
		return ENOENT;
	/* Data are kept only if it was not printed */
	store_job_path(id, path, sizeof(path));
	if (print_job_active(&job->info) || vfs_stat_path(path, &st) != EOK)
		return EINVAL;
	printer = find_printer(job->info.params.printer);
	if (printer == NULL)
		return ENOENT;
	job->cancel = false;
	job->remote = 0;
	job->tried = 0;
	job->info.pages_done = 0;
	job->info.finished = 0;
	set_state(job, print_job_waiting, "");
	start_printer(printer);
	return EOK;
}

errno_t queue_remove_job(print_id_t id)
{
	job_t *job = find_job(id);

	if (job == NULL)
		return ENOENT;
	if (print_job_active(&job->info) || job->busy)
		return EBUSY;
	store_remove_job(id);
	list_remove(&job->jobs);
	free(job);
	queue_changed();
	return EOK;
}

/*
 * Start of the service
 */

static void load_printer(const print_printer_info_t *info)
{
	errno_t rc;

	if (add_printer(info, &rc) == NULL)
		log_msg(LOG_DEFAULT, LVL_ERROR, "Printer %s cannot be used.",
		    info->uri);
	if (info->id > last_id)
		last_id = info->id;
}

static void load_job(const print_job_info_t *info, int32_t remote)
{
	job_t *job = calloc(1, sizeof(job_t));
	job_t *after = NULL;

	if (job == NULL)
		return;
	link_initialize(&job->jobs);
	job->info = *info;
	job->remote = remote;
	if (info->id > last_id)
		last_id = info->id;

	list_foreach(jobs, jobs, job_t, other) {
		if (other->info.id < info->id)
			after = other;
	}
	if (after != NULL)
		list_insert_after(&job->jobs, &after->jobs);
	else
		list_prepend(&job->jobs, &jobs);
}

/** Load saved printers and jobs and continue with printing. */
errno_t queue_init(void)
{
	print_id_t last = 0;

	fibril_mutex_lock(&lock);
	store_open();
	(void) store_load(load_printer, load_job, &last);
	if (last > last_id)
		last_id = last;

	list_foreach(jobs, jobs, job_t, job) {
		if (job->info.state == print_job_done)
			store_remove_data(job->info.id);
		if (!print_job_active(&job->info))
			continue;
		if (find_printer(job->info.params.printer) == NULL) {
			set_state(job, print_job_failed,
			    "The printer was removed.");
		} else if (job->remote == 0 &&
		    job->info.state != print_job_waiting) {
			set_state(job, print_job_waiting,
			    "The print service was restarted.");
		}
	}
	list_foreach(printers, printers, printer_t, printer) {
		if (next_job(printer) != NULL)
			start_printer(printer);
		else
			start_check(printer);
	}
	fibril_mutex_unlock(&lock);
	return EOK;
}

/** @}
 */
