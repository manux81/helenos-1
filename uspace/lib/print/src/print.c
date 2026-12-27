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

/** @addtogroup libprint
 * @{
 */
/**
 * @file Client of the print service
 */

#include <async.h>
#include <doc/doc.h>
#include <errno.h>
#include <ipc/print.h>
#include <ipc/services.h>
#include <loc.h>
#include <mem.h>
#include <print/print.h>
#include <stdio.h>
#include <stdlib.h>
#include <str.h>
#include <vfs/vfs.h>

struct print {
	async_sess_t *sess;
};

enum {
	/** Size of parts in which a document is sent */
	part_size = 32768
};

/** Connect to the print service.
 *
 * @param rprint Place to store the connection
 * @return EOK on success, ENOENT if the service is not running
 */
errno_t print_open(print_t **rprint)
{
	service_id_t sid;
	print_t *print;
	errno_t rc;

	rc = loc_service_get_id(SERVICE_NAME_PRINT, &sid, 0);
	if (rc != EOK)
		return rc;
	print = calloc(1, sizeof(print_t));
	if (print == NULL)
		return ENOMEM;
	print->sess = loc_service_connect(sid, INTERFACE_PRINT, 0);
	if (print->sess == NULL) {
		free(print);
		return ENOENT;
	}
	*rprint = print;
	return EOK;
}

/** Close the connection.
 *
 * @param print Connection or @c NULL
 */
void print_close(print_t *print)
{
	if (print == NULL)
		return;
	async_hangup(print->sess);
	free(print);
}

/** Send a request with a number. */
static errno_t simple(print_t *print, print_request_t method, sysarg_t arg)
{
	async_exch_t *exch = async_exchange_begin(print->sess);
	errno_t rc = async_req_1_0(exch, method, arg);

	async_exchange_end(exch);
	return rc;
}

/** Send a request with data.
 *
 * @param result Place to store the returned number or @c NULL
 */
static errno_t send(print_t *print, print_request_t method, const void *data,
    size_t size, print_id_t *result)
{
	async_exch_t *exch = async_exchange_begin(print->sess);
	ipc_call_t answer;
	aid_t req = async_send_0(exch, method, &answer);
	errno_t rc = async_data_write_start(exch, data, size);
	errno_t retval;

	async_exchange_end(exch);
	async_wait_for(req, &retval);
	if (retval != EOK)
		return retval;
	if (rc == EOK && result != NULL)
		*result = ipc_get_arg1(&answer);
	return rc;
}

/** Get array of items. */
static errno_t get_items(print_t *print, print_request_t method, size_t item,
    size_t max, void **ritems, size_t *rcount)
{
	void *items = calloc(max, item);
	async_exch_t *exch;
	ipc_call_t answer;
	errno_t rc, retval;
	aid_t req;

	if (items == NULL)
		return ENOMEM;

	exch = async_exchange_begin(print->sess);
	req = async_send_0(exch, method, &answer);
	rc = async_data_read_start(exch, items, max * item);
	async_exchange_end(exch);
	async_wait_for(req, &retval);
	if (retval != EOK)
		rc = retval;
	if (rc != EOK) {
		free(items);
		return rc;
	}
	*ritems = items;
	*rcount = ipc_get_arg1(&answer);
	return EOK;
}

/** Get number that is different after any change of printers and jobs. */
errno_t print_get_version(print_t *print, sysarg_t *version)
{
	async_exch_t *exch = async_exchange_begin(print->sess);
	errno_t rc = async_req_0_1(exch, PRINT_GET_VERSION, version);

	async_exchange_end(exch);
	return rc;
}

/** Get all printers, the caller frees the array. */
errno_t print_get_printers(print_t *print, print_printer_info_t **rprinters,
    size_t *rcount)
{
	return get_items(print, PRINT_GET_PRINTERS,
	    sizeof(print_printer_info_t), print_printers_max,
	    (void **) rprinters, rcount);
}

/** Add printer.
 *
 * @param name Name or @c NULL to use the address
 * @param uri Address
 * @param rid Place to store its identifier
 * @return EOK on success, ENOTSUP if there is no driver for the address,
 *         EEXIST if there is already a printer with this address
 */
errno_t print_add_printer(print_t *print, const char *name, const char *uri,
    print_id_t *rid)
{
	print_new_printer_t printer;

	memset(&printer, 0, sizeof(printer));
	if (str_size(uri) >= sizeof(printer.uri))
		return ELIMIT;
	str_cpy(printer.uri, sizeof(printer.uri), uri);
	if (name != NULL)
		str_cpy(printer.name, sizeof(printer.name), name);
	return send(print, PRINT_ADD_PRINTER, &printer, sizeof(printer), rid);
}

/** Remove printer. Its waiting jobs fail. */
errno_t print_remove_printer(print_t *print, print_id_t id)
{
	return simple(print, PRINT_REMOVE_PRINTER, id);
}

errno_t print_set_default(print_t *print, print_id_t id)
{
	return simple(print, PRINT_SET_DEFAULT, id);
}

/** Start finding out state and capabilities of a printer. */
errno_t print_check_printer(print_t *print, print_id_t id)
{
	return simple(print, PRINT_CHECK_PRINTER, id);
}

/** Start looking for printers in the network. */
errno_t print_discover(print_t *print)
{
	return simple(print, PRINT_DISCOVER, 0);
}

/** Initialize parameters of a job for the default printer. */
void print_params_init(print_params_t *params, const char *title)
{
	memset(params, 0, sizeof(*params));
	str_cpy(params->title, sizeof(params->title), title != NULL &&
	    title[0] != '\0' ? title : "Document");
	params->copies = 1;
}

/** Send contents of a file as a new job. */
static errno_t submit(print_t *print, const print_params_t *params, FILE *f,
    print_id_t *rid)
{
	uint8_t *buf = malloc(part_size);
	size_t n;
	errno_t rc;

	if (buf == NULL)
		return ENOMEM;
	rc = send(print, PRINT_CREATE_JOB, params, sizeof(*params), rid);
	while (rc == EOK && (n = fread(buf, 1, part_size, f)) > 0)
		rc = send(print, PRINT_WRITE_JOB, buf, n, NULL);
	free(buf);
	if (rc == EOK && ferror(f))
		rc = EIO;
	/* The service forgets a job that was not closed */
	if (rc == EOK)
		rc = simple(print, PRINT_CLOSE_JOB, 0);
	return rc;
}

/** Print pages of a document.
 *
 * It returns as soon as the service has the whole document, which does not
 * mean that anything was printed.
 *
 * @param print Connection
 * @param params Parameters, format and number of pages are filled in
 * @param sheets Document made by doc_make_sheets()
 * @param first Index of the first page
 * @param count Number of pages
 * @param rid Place to store identifier of the job
 */
errno_t print_submit_doc(print_t *print, const print_params_t *params,
    const doc_t *sheets, size_t first, size_t count, print_id_t *rid)
{
	print_params_t p = *params;
	char name[L_tmpnam];
	errno_t rc;
	FILE *f;

	p.format = print_format_doc;
	p.pages = count;
	if (tmpnam(name) == NULL)
		return EIO;
	f = fopen(name, "wb+");
	if (f == NULL)
		return EIO;
	rc = doc_save(sheets, first, count, f);
	if (rc == EOK && fseek(f, 0, SEEK_SET) != 0)
		rc = EIO;
	if (rc == EOK)
		rc = submit(print, &p, f, rid);
	(void) fclose(f);
	(void) vfs_unlink_path(name);
	return rc;
}

/** Print PDF file without changing it. */
errno_t print_submit_file(print_t *print, const print_params_t *params,
    const char *path, print_id_t *rid)
{
	print_params_t p = *params;
	char magic[5];
	errno_t rc;
	FILE *f = fopen(path, "rb");

	if (f == NULL)
		return ENOENT;
	p.format = print_format_pdf;
	if (fread(magic, 1, sizeof(magic), f) != sizeof(magic) ||
	    memcmp(magic, "%PDF-", sizeof(magic)) != 0)
		rc = ENOTSUP;
	else if (fseek(f, 0, SEEK_SET) != 0)
		rc = EIO;
	else
		rc = submit(print, &p, f, rid);
	(void) fclose(f);
	return rc;
}

/** Get all jobs from the newest one, the caller frees the array. */
errno_t print_get_jobs(print_t *print, print_job_info_t **rjobs,
    size_t *rcount)
{
	return get_items(print, PRINT_GET_JOBS, sizeof(print_job_info_t),
	    print_jobs_max, (void **) rjobs, rcount);
}

/** Get one job. */
errno_t print_get_job(print_t *print, print_id_t id, print_job_info_t *info)
{
	print_job_info_t *jobs;
	size_t count;
	errno_t rc = print_get_jobs(print, &jobs, &count);

	if (rc != EOK)
		return rc;
	rc = ENOENT;
	for (size_t i = 0; i < count; i++) {
		if (jobs[i].id == id) {
			*info = jobs[i];
			rc = EOK;
		}
	}
	free(jobs);
	return rc;
}

errno_t print_cancel_job(print_t *print, print_id_t id)
{
	return simple(print, PRINT_CANCEL_JOB, id);
}

errno_t print_retry_job(print_t *print, print_id_t id)
{
	return simple(print, PRINT_RETRY_JOB, id);
}

errno_t print_remove_job(print_t *print, print_id_t id)
{
	return simple(print, PRINT_REMOVE_JOB, id);
}

/** Determine whether something is still going to happen with a job. */
bool print_job_active(const print_job_info_t *job)
{
	return job->state < print_job_done;
}

const char *print_job_state_name(print_job_state_t state)
{
	switch (state) {
	case print_job_receiving:
		return "Receiving";
	case print_job_waiting:
		return "Waiting";
	case print_job_sending:
		return "Sending";
	case print_job_printing:
		return "Printing";
	case print_job_done:
		return "Completed";
	case print_job_canceled:
		return "Canceled";
	case print_job_failed:
		return "Failed";
	}
	return "Unknown";
}

const char *print_printer_state_name(print_printer_state_t state)
{
	switch (state) {
	case print_printer_unknown:
		return "Not checked";
	case print_printer_ready:
		return "Ready";
	case print_printer_busy:
		return "Printing";
	case print_printer_stopped:
		return "Stopped";
	case print_printer_offline:
		return "Not available";
	}
	return "Unknown";
}

/** @}
 */
