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
 * @file Printing to a directory
 *
 * Address file:/vol/DATA/Printed is a directory to which every job is saved
 * as a PDF file.
 */

#include <doc/doc.h>
#include <errno.h>
#include <inttypes.h>
#include <mem.h>
#include <stdio.h>
#include <stdlib.h>
#include <str.h>
#include <str_error.h>
#include <vfs/vfs.h>
#include "print.h"

#define SCHEME "file:"

static const char *get_dir(const char *uri)
{
	return uri + str_size(SCHEME);
}

static bool file_match(char *uri, size_t size)
{
	size_t len = str_size(SCHEME);

	(void) size;
	if (str_lcmp(uri, SCHEME, len) != 0 || uri[len] != '/')
		return false;
	/* File URLs start with three slashes */
	while (uri[len + 1] == '/')
		memmove(uri + len, uri + len + 1, str_size(uri + len + 1) + 1);
	return true;
}

/** Create the directory if it does not exist. */
static errno_t prepare(const char *dir)
{
	vfs_stat_t st;
	errno_t rc = vfs_stat_path(dir, &st);

	if (rc == EOK)
		return st.is_directory ? EOK : ENOTDIR;
	return vfs_link_path(dir, KIND_DIRECTORY, NULL);
}

static errno_t file_check(const char *uri, print_printer_info_t *info)
{
	errno_t rc = prepare(get_dir(uri));

	if (rc != EOK) {
		(void) snprintf(info->message, sizeof(info->message),
		    "Cannot use %s: %s", get_dir(uri), str_error(rc));
		return rc;
	}
	info->state = print_printer_ready;
	info->known = true;
	str_cpy(info->model, sizeof(info->model), "PDF files");
	str_cpy(info->location, sizeof(info->location), get_dir(uri));
	info->pdf = true;
	info->color = true;
	info->duplex = false;
	info->copies_max = 1;
	info->papers = UINT32_MAX;
	return EOK;
}

static errno_t copy_file(const char *from, const char *to)
{
	FILE *in = fopen(from, "rb");
	FILE *out = in != NULL ? fopen(to, "wb") : NULL;
	uint8_t *buf = malloc(16384);
	errno_t rc = EOK;
	size_t n;

	if (in == NULL || out == NULL)
		rc = EIO;
	else if (buf == NULL)
		rc = ENOMEM;
	while (rc == EOK && (n = fread(buf, 1, 16384, in)) > 0) {
		if (fwrite(buf, 1, n, out) != n)
			rc = EIO;
	}
	if (rc == EOK && ferror(in))
		rc = EIO;
	free(buf);
	if (in != NULL)
		(void) fclose(in);
	if (out != NULL && fclose(out) != 0 && rc == EOK)
		rc = EIO;
	return rc;
}

static errno_t file_print(task_info_t *task)
{
	const char *dir = get_dir(task->uri);
	const char *title = task->job->params.title;
	char path[print_uri_size + 80];
	char name[40];
	size_t n = 0;
	doc_t *doc;
	errno_t rc;
	FILE *f;

	rc = prepare(dir);
	if (rc != EOK) {
		(void) snprintf(task->message, sizeof(task->message),
		    "Cannot use %s: %s", dir, str_error(rc));
		return rc;
	}

	for (size_t i = 0; title[i] != '\0' && n < sizeof(name) - 1; i++) {
		char c = title[i];

		if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
		    (c >= '0' && c <= '9'))
			name[n++] = c;
		else if (n > 0 && name[n - 1] != '-')
			name[n++] = '-';
	}
	name[n] = '\0';
	(void) snprintf(path, sizeof(path), "%s/%04" PRIu32 "-%s.pdf", dir,
	    task->job->id, name);

	if (task->job->params.format == print_format_pdf) {
		rc = copy_file(task->path, path);
	} else {
		f = fopen(task->path, "rb");
		if (f == NULL) {
			str_cpy(task->message, sizeof(task->message),
			    "Data of the job are missing.");
			return EIO;
		}
		rc = doc_load(f, &doc);
		(void) fclose(f);
		if (rc != EOK) {
			str_cpy(task->message, sizeof(task->message),
			    "Data of the job are damaged.");
			return rc;
		}
		rc = doc_export_pdf(doc, 0, doc_page_count(doc), path);
		doc_destroy(doc);
	}

	if (rc != EOK || *task->cancel) {
		(void) vfs_unlink_path(path);
		(void) snprintf(task->message, sizeof(task->message),
		    "%s", rc != EOK ? str_error(rc) : "");
		return rc != EOK ? rc : EINTR;
	}
	(void) snprintf(task->message, sizeof(task->message), "Saved to %.180s",
	    path);
	return EOK;
}

const backend_t file_backend = {
	.match = file_match,
	.check = file_check,
	.print = file_print
};

/** @}
 */
