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

#ifndef PRINT_H
#define PRINT_H

#include <adt/list.h>
#include <errno.h>
#include <fibril_synch.h>
#include <stdbool.h>
#include <stdio.h>
#include <types/print/print.h>

#define NAME "print"

struct backend;

/** Printer */
typedef struct {
	link_t printers;
	print_printer_info_t info;
	const struct backend *backend;
	/** Fibril which prints its jobs is running */
	bool working;
	/** State is being found out */
	bool checking;
	/** Removed, but still used by a fibril */
	bool removed;
} printer_t;

/** Job */
typedef struct {
	link_t jobs;
	print_job_info_t info;
	/** The printer should not get it, or should stop printing it */
	volatile bool cancel;
	/** Number of the job in the printer or zero */
	int32_t remote;
	/** It is being used by a backend */
	bool busy;
	/** When it was tried the last time, in seconds of uptime */
	time_t tried;
} job_t;

/** Job being printed, this is all that backends can use */
typedef struct {
	const char *uri;
	const print_printer_info_t *printer;
	const print_job_info_t *job;
	/** File with data of the job */
	const char *path;
	const volatile bool *cancel;
	/** Number that was given to it by the printer before a restart of the
	 * service, or zero
	 */
	int32_t remote;
	/** Set it to explain the result */
	char message[print_message_size];
} task_info_t;

/** Driver of printers with some kind of address */
typedef struct backend {
	/** Determine whether the address is for this driver, it can be changed
	 * to its complete form
	 */
	bool (*match)(char *, size_t);
	/** Ask the printer about its state and capabilities.
	 *
	 * If it fails, a message should be set in the information.
	 */
	errno_t (*check)(const char *, print_printer_info_t *);
	/** Print a job and wait until it is finished.
	 *
	 * @return EOK if it was printed, EINTR if it was canceled, EAGAIN if
	 *         it is worth trying again later, other errors are final
	 */
	errno_t (*print)(task_info_t *);
} backend_t;

extern const backend_t file_backend;
extern const backend_t ipp_backend;

/* store.c */
extern void store_open(void);
extern bool store_persistent(void);
extern void store_job_path(print_id_t, char *, size_t);
extern void store_cert_path(char *, size_t);
extern errno_t store_save_job(const job_t *);
extern void store_remove_data(print_id_t);
extern void store_remove_job(print_id_t);
extern errno_t store_save_printers(list_t *, print_id_t);
extern errno_t store_load(void (*)(const print_printer_info_t *),
    void (*)(const print_job_info_t *, int32_t), print_id_t *);

/* queue.c */
extern fibril_mutex_t lock;
extern sysarg_t version;
extern list_t printers;
extern list_t jobs;

extern errno_t queue_init(void);
extern void queue_changed(void);
extern printer_t *find_printer(print_id_t);
extern job_t *find_job(print_id_t);
extern errno_t queue_add_printer(const print_new_printer_t *, print_id_t *);
extern errno_t queue_remove_printer(print_id_t);
extern errno_t queue_set_default(print_id_t);
extern errno_t queue_check_printer(print_id_t);
extern errno_t queue_discover(void);
extern errno_t queue_create_job(const print_params_t *, print_id_t *, FILE **);
extern errno_t queue_close_job(print_id_t, FILE *, bool);
extern errno_t queue_cancel_job(print_id_t);
extern errno_t queue_retry_job(print_id_t);
extern errno_t queue_remove_job(print_id_t);

/* Called by backends */
extern void task_progress(task_info_t *, print_job_state_t, uint32_t,
    const char *, ...) __attribute__((format(printf, 4, 5)));
extern void task_accepted(task_info_t *, int32_t);

#endif

/** @}
 */
