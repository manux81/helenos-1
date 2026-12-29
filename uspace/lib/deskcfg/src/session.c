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

/** @addtogroup libdeskcfg
 * @{
 */
/**
 * @file Files with state of running programs
 *
 * A program writes its state, for example text which was not saved, to a new
 * file whenever it changes and gives its name to the arguments which start it
 * again. Files which nobody needs are removed by the workspace manager.
 */

#include <deskcfg.h>
#include <errno.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <str.h>
#include <task.h>
#include <time.h>
#include <vfs/vfs.h>
#include "../private/file.h"

enum {
	max_path = 360,
	/** Larger files are not from us */
	max_state = 16 * 1024 * 1024
};

/** Find out if the state of programs should be remembered. */
bool session_enabled(void)
{
	char text[8];

	if (deskcfg_open_dir() != EOK)
		return false;
	return deskcfg_load_value(SESSION_SETTING, text, sizeof(text)) != EOK ||
	    str_cmp(text, "false") != 0;
}

/** Get a directory with configuration and create it if it is needed.
 *
 * @param name Name of the directory
 * @param path Place to store the path
 * @param size Size of @a path
 * @return EOK on success or an error code
 */
errno_t session_dir(const char *name, char *path, size_t size)
{
	errno_t rc = deskcfg_open_dir();

	if (rc != EOK)
		return rc;
	if (snprintf(path, size, "%s/%s", deskcfg_get_dir(), name) >=
	    (int) size)
		return ELIMIT;
	rc = vfs_link_path(path, KIND_DIRECTORY, NULL);
	return rc == EEXIST ? EOK : rc;
}

/** Write a file and make sure that it is on the disk.
 *
 * @param path Path
 * @param data Contents
 * @param size Size of @a data
 * @return EOK on success or an error code
 */
errno_t session_write_file(const char *path, const void *data, size_t size)
{
	aoff64_t pos = 0;
	size_t written;
	errno_t rc;
	int file;

	rc = vfs_lookup_open(path, WALK_REGULAR | WALK_MAY_CREATE, MODE_WRITE,
	    &file);
	if (rc != EOK)
		return rc;
	rc = vfs_resize(file, 0);
	if (rc == EOK && size > 0)
		rc = vfs_write(file, &pos, data, size, &written);
	if (rc == EOK && size > 0 && written != size)
		rc = ENOSPC;
	if (rc == EOK)
		rc = vfs_sync(file);
	(void) vfs_put(file);
	if (rc != EOK)
		(void) vfs_unlink_path(path);
	return rc;
}

/** Save the state of this program to a new file.
 *
 * @param prefix Beginning of its name
 * @param data State
 * @param size Size of @a data
 * @param rpath Place to store new string with the path
 * @return EOK on success or an error code
 */
errno_t session_write(const char *prefix, const void *data, size_t size,
    char **rpath)
{
	static unsigned counter;
	struct timespec now;
	char path[max_path];
	size_t len;
	errno_t rc;

	rc = session_dir(SESSION_DIR, path, sizeof(path));
	if (rc != EOK)
		return rc;
	getrealtime(&now);
	len = str_size(path);
	if (snprintf(path + len, sizeof(path) - len, "/%s-%lld-%" PRIu64
	    "-%u.dat", prefix, (long long) now.tv_sec, task_get_id(),
	    ++counter) >= (int) (sizeof(path) - len))
		return ELIMIT;
	rc = session_write_file(path, data, size);
	if (rc != EOK)
		return rc;
	*rpath = str_dup(path);
	return *rpath != NULL ? EOK : ENOMEM;
}

/** Read a file with state.
 *
 * @param path Path
 * @param rdata Place to store its contents with a zero byte at the end
 * @param rsize Place to store size of the contents
 * @return EOK on success or an error code
 */
errno_t session_read(const char *path, void **rdata, size_t *rsize)
{
	vfs_stat_t stat;
	aoff64_t pos = 0;
	char *data;
	errno_t rc;
	int file;

	rc = vfs_lookup_open(path, WALK_REGULAR, MODE_READ, &file);
	if (rc != EOK)
		return rc;
	rc = vfs_stat(file, &stat);
	if (rc == EOK && stat.size > max_state)
		rc = ELIMIT;
	if (rc != EOK) {
		(void) vfs_put(file);
		return rc;
	}
	data = malloc(stat.size + 1);
	if (data == NULL) {
		(void) vfs_put(file);
		return ENOMEM;
	}
	rc = vfs_read(file, &pos, data, stat.size, rsize);
	(void) vfs_put(file);
	if (rc != EOK) {
		free(data);
		return rc;
	}
	data[*rsize] = '\0';
	*rdata = data;
	return EOK;
}

/** @}
 */
