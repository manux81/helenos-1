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

/**
 * @file Copying of files whose names are in the clipboard
 */

#include <clipboard.h>
#include <errno.h>
#include <fibril.h>
#include <futil.h>
#include <stdio.h>
#include <stdlib.h>
#include <str.h>
#include <vfs/vfs.h>
#include "paste.h"

enum {
	path_size = 1024,
	/** How many copies can have the same name */
	copies_max = 100
};

/** Files are being copied to a directory */
typedef struct {
	/** Absolute paths, one in a line */
	char *paths;
	char *directory;
} paste_t;

volatile int paste_done;

/** Find a name which is not used.
 *
 * @return @c false if there is none
 */
static bool find_name(const char *directory, const char *name, char *path)
{
	const char *slash = str_cmp(directory, "/") != 0 ? "/" : "";
	vfs_stat_t stat;

	for (int i = 0; i < copies_max; i++) {
		if (i == 0)
			snprintf(path, path_size, "%s%s%s", directory, slash,
			    name);
		else if (i == 1)
			snprintf(path, path_size, "%s%scopy of %s", directory,
			    slash, name);
		else
			snprintf(path, path_size, "%s%scopy %d of %s",
			    directory, slash, i, name);
		if (vfs_stat_path(path, &stat) != EOK)
			return true;
	}
	return false;
}

static void copy_path(futil_t *futil, const char *path, const char *directory)
{
	const char *name = str_rchr(path, '/');
	size_t size = str_size(path);
	char target[path_size];
	vfs_stat_t stat;

	/* The clipboard can have any text */
	if (path[0] != '/' || name[1] == '\0' ||
	    vfs_stat_path(path, &stat) != EOK ||
	    !find_name(directory, name + 1, target))
		return;
	if (stat.is_file) {
		(void) futil_copy_file(futil, path, target);
		return;
	}
	/* A directory can not be copied to itself */
	if (str_lcmp(target, path, str_length(path)) == 0 &&
	    target[size] == '/')
		return;
	if (vfs_link_path(target, KIND_DIRECTORY, NULL) == EOK)
		(void) futil_rcopy_contents(futil, path, target);
}

static errno_t paste_fibril(void *arg)
{
	static futil_cb_t callbacks;
	paste_t *paste = arg;
	futil_t *futil;

	if (futil_create(&callbacks, NULL, &futil) == EOK) {
		char *next = paste->paths;

		while (next != NULL && *next != '\0') {
			char *path = next;

			next = str_chr(path, '\n');
			if (next != NULL)
				*next++ = '\0';
			copy_path(futil, path, paste->directory);
		}
		futil_destroy(futil);
	}
	free(paste->paths);
	free(paste->directory);
	free(paste);
	paste_done = 1;
	return EOK;
}

/** Copy files from the clipboard in the background.
 *
 * Nothing is overwritten, a copy gets another name if there is one with the
 * same.
 */
void paste_files(const char *directory)
{
	paste_t *paste = calloc(1, sizeof(paste_t));
	fid_t fibril;

	if (paste == NULL)
		return;
	if (clipboard_get_str(&paste->paths) == EOK && paste->paths != NULL) {
		paste->directory = str_dup(directory);
		fibril = paste->directory != NULL ?
		    fibril_create(paste_fibril, paste) : 0;
		if (fibril != 0) {
			fibril_add_ready(fibril);
			return;
		}
	}
	free(paste->directory);
	free(paste->paths);
	free(paste);
}
