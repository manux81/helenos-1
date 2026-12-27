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
 * @file Files of the print service
 *
 * They are on the first volume to which it is possible to write, so that jobs
 * and printers are not lost when the service or the system restarts. Each job
 * has a file with its description and another one with its data.
 */

#include <dirent.h>
#include <errno.h>
#include <fibril.h>
#include <inttypes.h>
#include <io/log.h>
#include <sif.h>
#include <stdio.h>
#include <stdlib.h>
#include <str.h>
#include <vfs/vfs.h>
#include "print.h"

enum {
	/** How long to wait for volumes after the system starts */
	wait_seconds = 15,
	dir_size = 280,
	path_size = dir_size + 40
};

static char dir[dir_size];
static bool persistent;

/** Create directory and find out whether it is possible to write to it. */
static bool try_dir(const char *path)
{
	char test[path_size];
	vfs_stat_t st;
	FILE *f;
	bool ok;

	/* Do not write to the disk every time when the system starts */
	if (vfs_stat_path(path, &st) == EOK)
		return st.is_directory;
	if (vfs_link_path(path, KIND_DIRECTORY, NULL) != EOK)
		return false;
	(void) snprintf(test, sizeof(test), "%s/test", path);
	f = fopen(test, "wb");
	if (f == NULL)
		return false;
	ok = fwrite("x", 1, 1, f) == 1;
	ok &= fclose(f) == 0;
	(void) vfs_unlink_path(test);
	return ok;
}

/** Find volume for the files. */
static bool find_volume(void)
{
	DIR *vol = opendir("/vol");
	struct dirent *entry;
	bool found = false;

	if (vol == NULL)
		return false;
	while (!found && (entry = readdir(vol)) != NULL) {
		if (str_size(entry->d_name) > dir_size - 20)
			continue;
		(void) snprintf(dir, sizeof(dir), "/vol/%s/Print",
		    entry->d_name);
		found = try_dir(dir);
	}
	closedir(vol);
	return found;
}

/** Choose place for the files. */
void store_open(void)
{
	for (int i = 0; i < wait_seconds && !persistent; i++) {
		persistent = find_volume();
		if (!persistent)
			fibril_usleep(1000000);
	}
	if (!persistent) {
		str_cpy(dir, sizeof(dir), "/tmp/print");
		if (!try_dir(dir))
			log_msg(LOG_DEFAULT, LVL_ERROR,
			    "There is no place for print jobs.");
	}
	log_msg(LOG_DEFAULT, LVL_NOTE, "Print jobs are in %s%s.", dir,
	    persistent ? "" : " until the system is turned off");
}

/** Determine whether files survive restart of the system. */
bool store_persistent(void)
{
	return persistent;
}

/** Get name of the file with data of a job. */
void store_job_path(print_id_t id, char *path, size_t size)
{
	(void) snprintf(path, size, "%s/%08" PRIu32 ".dat", dir, id);
}

/** Get name of the file with certificates of printers, which the user can
 * add if they are not signed by a known authority.
 */
void store_cert_path(char *path, size_t size)
{
	(void) snprintf(path, size, "%s/ca.pem", dir);
}

static errno_t set_num(sif_node_t *node, const char *name, int64_t value)
{
	char buf[24];

	(void) snprintf(buf, sizeof(buf), "%" PRId64, value);
	return sif_node_set_attr(node, name, buf);
}

static int64_t get_num(sif_node_t *node, const char *name)
{
	const char *value = sif_node_get_attr(node, name);

	return value != NULL ? strtol(value, NULL, 10) : 0;
}

static void get_str(sif_node_t *node, const char *name, char *str, size_t size)
{
	const char *value = sif_node_get_attr(node, name);

	str_cpy(str, size, value != NULL ? value : "");
}

/** Make sure that a file is really on the disk. */
static void sync_file(const char *path)
{
	int fd;

	if (vfs_lookup_open(path, WALK_REGULAR, MODE_WRITE, &fd) == EOK) {
		(void) vfs_sync(fd);
		vfs_put(fd);
	}
}

/** Write a file so that at least one complete version of it always exists.
 *
 * Not all file systems can rename, therefore it is written twice.
 */
static errno_t save(sif_doc_t *doc, const char *name)
{
	char path[path_size];
	char temp[path_size];
	errno_t rc;

	(void) snprintf(path, sizeof(path), "%s/%s", dir, name);
	(void) snprintf(temp, sizeof(temp), "%s/%s.new", dir, name);
	rc = sif_save(doc, temp);
	if (rc == EOK)
		rc = sif_save(doc, path);
	if (rc == EOK) {
		sync_file(path);
		(void) vfs_unlink_path(temp);
	}
	if (rc != EOK)
		log_msg(LOG_DEFAULT, LVL_ERROR, "Cannot write %s: %d", path,
		    (int) rc);
	return rc;
}

/** Load a file, use the first version if writing was not finished. */
static errno_t load(const char *name, sif_doc_t **rdoc)
{
	char path[path_size];
	char temp[path_size];
	errno_t rc;

	(void) snprintf(path, sizeof(path), "%s/%s", dir, name);
	(void) snprintf(temp, sizeof(temp), "%s/%s.new", dir, name);
	rc = sif_load(path, rdoc);
	if (rc != EOK)
		return sif_load(temp, rdoc);
	(void) vfs_unlink_path(temp);
	return EOK;
}

/** Save description of a job. */
errno_t store_save_job(const job_t *job)
{
	const print_job_info_t *info = &job->info;
	const print_params_t *p = &info->params;
	sif_doc_t *doc;
	sif_node_t *node;
	char name[32];
	errno_t rc;

	rc = sif_new(&doc);
	if (rc != EOK)
		return rc;
	rc = sif_node_append_child(sif_get_root(doc), "job", &node);
	if (rc == EOK)
		rc = set_num(node, "id", info->id);
	if (rc == EOK)
		rc = set_num(node, "printer", p->printer);
	if (rc == EOK)
		rc = sif_node_set_attr(node, "printer-name", info->printer);
	if (rc == EOK)
		rc = sif_node_set_attr(node, "title", p->title);
	if (rc == EOK)
		rc = set_num(node, "format", p->format);
	if (rc == EOK)
		rc = set_num(node, "pages", p->pages);
	if (rc == EOK)
		rc = set_num(node, "copies", p->copies);
	if (rc == EOK)
		rc = set_num(node, "sides", p->sides);
	if (rc == EOK)
		rc = set_num(node, "mono", p->mono);
	if (rc == EOK)
		rc = set_num(node, "state", info->state);
	if (rc == EOK)
		rc = sif_node_set_attr(node, "message", info->message);
	if (rc == EOK)
		rc = set_num(node, "pages-done", info->pages_done);
	if (rc == EOK)
		rc = set_num(node, "created", info->created);
	if (rc == EOK)
		rc = set_num(node, "finished", info->finished);
	if (rc == EOK)
		rc = set_num(node, "remote", job->remote);
	if (rc == EOK) {
		(void) snprintf(name, sizeof(name), "%08" PRIu32 ".job",
		    info->id);
		rc = save(doc, name);
	}
	sif_delete(doc);
	return rc;
}

/** Remove data of a job, its description is kept. */
void store_remove_data(print_id_t id)
{
	char path[path_size];

	store_job_path(id, path, sizeof(path));
	(void) vfs_unlink_path(path);
}

/** Remove everything about a job. */
void store_remove_job(print_id_t id)
{
	char path[path_size];

	store_remove_data(id);
	(void) snprintf(path, sizeof(path), "%s/%08" PRIu32 ".job", dir, id);
	(void) vfs_unlink_path(path);
}

/** Save printers and the last used identifier. */
errno_t store_save_printers(list_t *list, print_id_t last)
{
	sif_doc_t *doc;
	sif_node_t *root;
	sif_node_t *node;
	errno_t rc;

	rc = sif_new(&doc);
	if (rc != EOK)
		return rc;
	rc = sif_node_append_child(sif_get_root(doc), "printers", &root);
	if (rc == EOK)
		rc = set_num(root, "last", last);

	list_foreach(*list, printers, printer_t, printer) {
		if (rc != EOK || printer->info.found || printer->removed)
			continue;
		rc = sif_node_append_child(root, "printer", &node);
		if (rc == EOK)
			rc = set_num(node, "id", printer->info.id);
		if (rc == EOK)
			rc = sif_node_set_attr(node, "name",
			    printer->info.name);
		if (rc == EOK)
			rc = sif_node_set_attr(node, "uri", printer->info.uri);
		if (rc == EOK)
			rc = set_num(node, "default",
			    printer->info.is_default);
	}
	if (rc == EOK)
		rc = save(doc, "printers.cfg");
	sif_delete(doc);
	return rc;
}

static errno_t load_printers(void (*add)(const print_printer_info_t *),
    print_id_t *last)
{
	sif_doc_t *doc;
	sif_node_t *root;
	errno_t rc = load("printers.cfg", &doc);

	if (rc != EOK)
		return rc;
	root = sif_node_first_child(sif_get_root(doc));
	if (root != NULL && str_cmp(sif_node_get_type(root), "printers") == 0) {
		*last = get_num(root, "last");
		for (sif_node_t *node = sif_node_first_child(root);
		    node != NULL; node = sif_node_next_child(node)) {
			print_printer_info_t info = {
				.id = get_num(node, "id"),
				.is_default = get_num(node, "default") != 0
			};

			get_str(node, "name", info.name, sizeof(info.name));
			get_str(node, "uri", info.uri, sizeof(info.uri));
			if (info.id != 0 && info.uri[0] != '\0')
				add(&info);
		}
	}
	sif_delete(doc);
	return EOK;
}

static void load_job(const char *name,
    void (*add)(const print_job_info_t *, int32_t))
{
	sif_doc_t *doc;
	sif_node_t *node;

	if (load(name, &doc) != EOK)
		return;
	node = sif_node_first_child(sif_get_root(doc));
	if (node != NULL && str_cmp(sif_node_get_type(node), "job") == 0) {
		int64_t state = get_num(node, "state");
		int64_t sides = get_num(node, "sides");
		print_job_info_t info = {
			.id = get_num(node, "id"),
			.params = {
				.printer = get_num(node, "printer"),
				.format = get_num(node, "format") ==
				    print_format_pdf ? print_format_pdf :
				    print_format_doc,
				.pages = get_num(node, "pages"),
				.copies = get_num(node, "copies"),
				.sides = sides >= print_one_side &&
				    sides <= print_short_edge ? sides :
				    print_one_side,
				.mono = get_num(node, "mono") != 0
			},
			.state = state >= print_job_receiving &&
			    state <= print_job_failed ? state :
			    print_job_failed,
			.pages_done = get_num(node, "pages-done"),
			.created = get_num(node, "created"),
			.finished = get_num(node, "finished")
		};

		get_str(node, "printer-name", info.printer,
		    sizeof(info.printer));
		get_str(node, "title", info.params.title,
		    sizeof(info.params.title));
		get_str(node, "message", info.message, sizeof(info.message));
		if (info.id != 0)
			add(&info, get_num(node, "remote"));
	}
	sif_delete(doc);
}

/** Load everything that was saved.
 *
 * @param add_printer Called for each printer
 * @param add_job Called for each job
 * @param last Place to store the last used identifier
 */
errno_t store_load(void (*add_printer)(const print_printer_info_t *),
    void (*add_job)(const print_job_info_t *, int32_t), print_id_t *last)
{
	struct dirent *entry;
	DIR *d;

	(void) load_printers(add_printer, last);

	d = opendir(dir);
	if (d == NULL)
		return EIO;
	while ((entry = readdir(d)) != NULL) {
		size_t len = str_size(entry->d_name);

		if (len == 12 && str_cmp(entry->d_name + len - 4, ".job") == 0)
			load_job(entry->d_name, add_job);
	}
	closedir(d);
	return EOK;
}

/** @}
 */
