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
 * @file Downloading of files
 */

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <str.h>
#include <strbuf.h>
#include <vfs/vfs.h>
#include "server.h"

#include "desktop/download.h"
#include "netsurf/download.h"
#include "utils/nsurl.h"

enum {
	max_name = 120
};

typedef enum {
	download_running,
	download_done,
	download_failed,
	download_cancelled
} download_status_t;

/** NetSurf calls it a window */
struct gui_download_window {
	struct gui_download_window *next;
	unsigned id;
	struct download_context *context;
	FILE *file;
	char *path;
	char *name;
	char *url;
	uint64_t size;
	/** Zero if the server has not said it */
	uint64_t total;
	download_status_t status;
	char *error;
};

static struct gui_download_window *downloads;
static unsigned last_id;

/** Get a name that is safe in a file system.
 *
 * It comes from a server, so it cannot go to another directory.
 */
static void clean_name(const char *name, char *out)
{
	size_t pos = 0;
	size_t len = 0;
	char32_t c;

	while ((c = str_decode(name, &pos, STR_NO_LIMIT)) != '\0') {
		if (c < ' ' || c == 0x7f || c == '/' || c == '\\' ||
		    c == ':' || c == '*' || c == '?' || c == '"' ||
		    c == '<' || c == '>' || c == '|')
			c = '_';
		/* Hidden files and .. */
		if (len == 0 && (c == '.' || c == ' '))
			c = '_';
		if (chr_encode(c, out, &len, max_name - 1) != EOK)
			break;
	}
	out[len] = '\0';
	if (len == 0)
		str_cpy(out, max_name, "download");
}

/** Create a file that does not exist yet. */
static FILE *create_file(const char *name, char **rpath)
{
	const char *ending = str_rchr(name, '.');
	size_t base = ending != NULL && ending != name ?
	    (size_t) (ending - name) : str_size(name);
	vfs_stat_t stat;

	(void) vfs_link_path(setup.downloads, KIND_DIRECTORY, NULL);
	for (int i = 1; i < 1000; i++) {
		char number[16] = "";
		char *path;
		FILE *f;

		if (i > 1)
			snprintf(number, sizeof(number), "-%d", i);
		if (asprintf(&path, "%s/%.*s%s%s", setup.downloads, (int) base,
		    name, number, name + base) < 0)
			return NULL;
		if (vfs_stat_path(path, &stat) != EOK) {
			f = fopen(path, "wb");
			if (f != NULL) {
				*rpath = path;
				return f;
			}
			free(path);
			return NULL;
		}
		free(path);
	}
	return NULL;
}

static struct gui_download_window *table_create(
    struct download_context *context, struct gui_window *parent)
{
	struct gui_download_window *d;
	char name[max_name];

	(void) parent;
	if (setup.downloads == NULL)
		return NULL;
	d = calloc(1, sizeof(struct gui_download_window));
	if (d == NULL)
		return NULL;
	clean_name(download_context_get_filename(context), name);
	d->file = create_file(name, &d->path);
	if (d->file == NULL) {
		free(d);
		return NULL;
	}
	d->id = ++last_id;
	d->context = context;
	d->name = str_dup(name);
	d->url = str_dup(nsurl_access(download_context_get_url(context)));
	d->total = download_context_get_total_length(context);
	d->next = downloads;
	downloads = d;
	engine_changed();
	return d;
}

static void finish(struct gui_download_window *d, download_status_t status,
    const char *error)
{
	if (d->file != NULL && fclose(d->file) != 0 &&
	    status == download_done) {
		status = download_failed;
		error = "The disk is full";
	}
	d->file = NULL;
	d->context = NULL;
	d->status = status;
	d->error = error != NULL ? str_dup(error) : NULL;
	if (status != download_done)
		(void) vfs_unlink_path(d->path);
	engine_changed();
}

static nserror table_data(struct gui_download_window *d, const char *data,
    unsigned size)
{
	if (d->file == NULL)
		return NSERROR_SAVE_FAILED;
	if (fwrite(data, 1, size, d->file) != size)
		return NSERROR_SAVE_FAILED;
	d->size += size;
	engine_changed();
	return NSERROR_OK;
}

static void table_error(struct gui_download_window *d, const char *text)
{
	struct download_context *context = d->context;

	if (context == NULL)
		return;
	finish(d, download_failed, text);
	download_context_destroy(context);
}

static void table_done(struct gui_download_window *d)
{
	struct download_context *context = d->context;

	if (context == NULL)
		return;
	finish(d, download_done, NULL);
	download_context_destroy(context);
}

struct gui_download_table download_table = {
	.create = table_create,
	.data = table_data,
	.error = table_error,
	.done = table_done
};

errno_t download_cancel(unsigned id)
{
	struct gui_download_window *d = downloads;
	struct download_context *context;

	while (d != NULL && d->id != id)
		d = d->next;
	if (d == NULL || d->context == NULL)
		return ENOENT;
	context = d->context;
	finish(d, download_cancelled, NULL);
	download_context_abort(context);
	download_context_destroy(context);
	return EOK;
}

/** List downloads in JSON, the newest one is the first. */
void download_list(strbuf_t *out)
{
	static const char *const names[] = {
		[download_running] = "running",
		[download_done] = "done",
		[download_failed] = "failed",
		[download_cancelled] = "cancelled"
	};

	strbuf_add(out, "[");
	for (struct gui_download_window *d = downloads; d != NULL;
	    d = d->next) {
		strbuf_printf(out, "{\"id\":%u,\"name\":", d->id);
		strbuf_json(out, d->name != NULL ? d->name : "");
		strbuf_add(out, ",\"path\":");
		strbuf_json(out, d->path);
		strbuf_add(out, ",\"url\":");
		strbuf_json(out, d->url != NULL ? d->url : "");
		if (d->error != NULL) {
			strbuf_add(out, ",\"error\":");
			strbuf_json(out, d->error);
		}
		strbuf_printf(out, ",\"size\":%llu,\"total\":%llu,"
		    "\"status\":\"%s\"}%s", (unsigned long long) d->size,
		    (unsigned long long) d->total, names[d->status],
		    d->next != NULL ? "," : "");
	}
	strbuf_add(out, "]");
}

/** @}
 */
