/*
 * Copyright (c) 2026 HelenOS contributors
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

/** @addtogroup lite
 * @{
 */
/**
 * @file UTF-8 files and line endings
 */

#include <errno.h>
#include <mem.h>
#include <stdio.h>
#include <stdlib.h>
#include <str.h>
#include <vfs/vfs.h>
#include "document.h"

#define BOM "\xef\xbb\xbf"

/** Import a file, keeping its byte order mark and line ending convention. */
static errno_t import_text(document_t *doc, char *data, size_t size)
{
	size_t out = 0;

	if (!text_valid(data, size))
		return EINVAL;
	doc->bom = size >= 3 && memcmp(data, BOM, 3) == 0;
	for (size_t i = doc->bom ? 3 : 0; i < size; i++) {
		if (data[i] == '\r' && i + 1 < size && data[i + 1] == '\n') {
			doc->crlf = true;
			continue;
		}
		data[out++] = data[i];
	}
	return document_init_text(doc, data, out);
}

errno_t document_load(const char *path, document_t **rdoc)
{
	vfs_stat_t stat;
	document_t *doc;
	char *data = NULL;
	aoff64_t pos = 0;
	size_t nr;
	int fd;
	errno_t rc;

	rc = vfs_lookup_open(path, WALK_REGULAR, MODE_READ, &fd);
	if (rc != EOK)
		return rc;
	rc = vfs_stat(fd, &stat);
	if (rc == EOK && stat.size > document_limit)
		rc = ELIMIT;
	if (rc == EOK) {
		data = malloc(stat.size + 1);
		if (data == NULL)
			rc = ENOMEM;
	}
	if (rc == EOK) {
		rc = vfs_read(fd, &pos, data, stat.size + 1, &nr);
		if (rc == EOK && nr != stat.size)
			rc = EIO;
	}
	vfs_put(fd);
	if (rc == EOK)
		rc = document_new(&doc);
	if (rc != EOK) {
		free(data);
		return rc;
	}

	doc->path = str_dup(path);
	doc->language = syntax_language(path);
	rc = doc->path != NULL ? import_text(doc, data, nr) : ENOMEM;
	free(data);
	if (rc != EOK) {
		document_destroy(doc);
		return rc;
	}
	*rdoc = doc;
	return EOK;
}

/** Never truncate an existing file before the replacement is complete. */
static errno_t write_new(const char *path, const char *data, size_t size)
{
	int fd;
	aoff64_t pos = 0;
	size_t nw;
	errno_t rc;

	rc = vfs_lookup_open(path, WALK_REGULAR | WALK_MUST_CREATE,
	    MODE_WRITE, &fd);
	if (rc != EOK)
		return rc;
	if (size != 0) {
		rc = vfs_write(fd, &pos, data, size, &nw);
		if (rc == EOK && nw != size)
			rc = EIO;
	}
	if (rc == EOK)
		rc = vfs_sync(fd);
	vfs_put(fd);
	if (rc != EOK)
		(void) vfs_unlink_path(path);
	return rc;
}

static errno_t replace_file(const char *path, const char *data, size_t size)
{
	char *temp;
	errno_t rc;

	if (asprintf(&temp, "%s.lite-tmp", path) < 0)
		return ENOMEM;
	rc = write_new(temp, data, size);
	if (rc == EOK) {
		rc = vfs_rename_path(temp, path);
		if (rc != EOK)
			(void) vfs_unlink_path(temp);
	}
	free(temp);
	return rc;
}

/** Save a file without adding or removing a final newline.
 *
 * @param replace User has allowed overwriting the destination.
 */
errno_t document_save(document_t *doc, const char *path, bool replace)
{
	char *name = str_dup(path);
	char *copy = NULL;
	const char *data = doc->text;
	size_t size = doc->size;
	errno_t rc;

	if (name == NULL)
		return ENOMEM;
	if (doc->crlf || doc->bom) {
		copy = malloc(size + doc->count + 3);
		if (copy == NULL) {
			free(name);
			return ENOMEM;
		}
		size = 0;
		if (doc->bom) {
			memcpy(copy, BOM, 3);
			size = 3;
		}
		for (size_t i = 0; i < doc->size; i++) {
			if (doc->crlf && data[i] == '\n')
				copy[size++] = '\r';
			copy[size++] = data[i];
		}
		data = copy;
	}

	rc = replace ? replace_file(name, data, size) :
	    write_new(name, data, size);
	free(copy);
	if (rc != EOK) {
		free(name);
		return rc;
	}
	free(doc->path);
	doc->path = name;
	doc->saved = doc->revision;
	doc->language = syntax_language(name);
	doc->invalid = 0;
	return EOK;
}

/** @}
 */
