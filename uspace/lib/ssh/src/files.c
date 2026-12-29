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

/** @addtogroup libssh
 * @{
 */
/**
 * @file Files with keys, they are in AppData/SSH on a volume
 */

#include <dirent.h>
#include <ssh/files.h>
#include <stdbool.h>
#include <stdio.h>
#include <str.h>
#include <vfs/vfs.h>

#define VOLUMES "/vol"
#define TEMPORARY "/tmp/SSH"

static char directory[200];
static bool saved;

static errno_t make_dir(const char *path)
{
	errno_t rc = vfs_link_path(path, KIND_DIRECTORY, NULL);

	return rc == EEXIST ? EOK : rc;
}

/** Find out if it is possible to create files in a directory. */
static bool is_writable(const char *dir)
{
	char path[files_max_path];
	int file;

	(void) snprintf(path, sizeof(path), "%s/probe.tmp", dir);
	if (vfs_lookup_open(path, WALK_REGULAR | WALK_MAY_CREATE, MODE_WRITE,
	    &file) != EOK)
		return false;
	(void) vfs_put(file);
	(void) vfs_unlink_path(path);
	return true;
}

/** Find or create the directory. */
static errno_t open_dir(void)
{
	char path[sizeof(directory)];
	struct dirent *volume;
	DIR *dir;

	if (directory[0] != '\0')
		return EOK;
	dir = opendir(VOLUMES);
	while (dir != NULL && !saved && (volume = readdir(dir)) != NULL) {
		if (snprintf(path, sizeof(path), VOLUMES "/%s/AppData",
		    volume->d_name) + 8 > (int) sizeof(path) ||
		    make_dir(path) != EOK)
			continue;
		str_append(path, sizeof(path), "/SSH");
		if (make_dir(path) != EOK || !is_writable(path))
			continue;
		str_cpy(directory, sizeof(directory), path);
		saved = true;
	}
	if (dir != NULL)
		closedir(dir);
	if (saved)
		return EOK;

	/* Without a disk it works until the computer is turned off */
	if (make_dir(TEMPORARY) != EOK)
		return ENOENT;
	str_cpy(directory, sizeof(directory), TEMPORARY);
	return EOK;
}

/** Find out if files stay there after a restart. */
bool files_are_saved(void)
{
	return open_dir() == EOK && saved;
}

/** Get path of a file.
 *
 * @param name Name of the file
 * @param path Place for the path
 * @param size Size of the place
 */
errno_t files_path(const char *name, char *path, size_t size)
{
	errno_t rc = open_dir();

	if (rc == EOK)
		(void) snprintf(path, size, "%s/%s", directory, name);
	return rc;
}

/** Add a line to the list of known servers. */
errno_t files_append_host(const char *name, const char *host,
    const char *type, const char *key)
{
	char path[files_max_path];
	errno_t rc = files_path(name, path, sizeof(path));
	bool ok;
	FILE *f;

	if (rc != EOK)
		return rc;
	f = fopen(path, "a");
	if (f == NULL)
		return EIO;
	ok = fprintf(f, "%s %s %s\n", host, type, key) > 0;
	if (fclose(f) != 0)
		ok = false;
	return ok ? EOK : EIO;
}

/** @}
 */
