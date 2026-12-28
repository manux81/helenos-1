/*
 * Copyright (c) 2008 Jakub Jermar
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

/** @addtogroup libc
 * @{
 */
/** @file
 */

#include <vfs/vfs.h>
#include <async.h>
#include <ipc/vfs.h>
#include <vfs/vfs.h>
#include <vfs/vfs_mtab.h>
#include <macros.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <dirent.h>
#include <errno.h>
#include <assert.h>
#include <str.h>

static void process_mp(const char *path, vfs_stat_t *stat, list_t *mtab_list)
{
	mtab_ent_t *ent;

	ent = (mtab_ent_t *) malloc(sizeof(mtab_ent_t));
	if (!ent)
		return;

	link_initialize(&ent->link);
	str_cpy(ent->mp, sizeof(ent->mp), path);
	ent->service_id = stat->service_id;

	vfs_statfs_t stfs;
	if (vfs_statfs_path(path, &stfs) == EOK)
		str_cpy(ent->fs_name, sizeof(ent->fs_name), stfs.fs_name);
	else
		str_cpy(ent->fs_name, sizeof(ent->fs_name), "?");

	list_append(&ent->link, mtab_list);
}

/** Directory which has not been searched yet */
typedef struct {
	link_t link;
	fs_handle_t fs_handle;
	service_id_t service_id;
	char path[];
} dir_t;

static errno_t dir_add(list_t *dirs, const char *path, vfs_stat_t *stat)
{
	size_t size = str_size(path) + 1;
	dir_t *dir = malloc(sizeof(dir_t) + size);

	if (dir == NULL)
		return ENOMEM;
	link_initialize(&dir->link);
	dir->fs_handle = stat->fs_handle;
	dir->service_id = stat->service_id;
	str_cpy(dir->path, size, path);
	/* The volume server mounts disks there, look at it first. */
	if (str_cmp(path, "/vol") == 0)
		list_prepend(&dir->link, dirs);
	else
		list_append(&dir->link, dirs);
	return EOK;
}

/** Get number of mount points without the root.
 *
 * @return Number of mount points or @c SIZE_MAX if it is not known
 */
static size_t mount_count(void)
{
	async_exch_t *exch = vfs_exchange_begin();
	sysarg_t count;
	errno_t rc = async_req_0_1(exch, VFS_IN_MOUNT_COUNT, &count);

	vfs_exchange_end(exch);
	return rc == EOK ? count : SIZE_MAX;
}

/** Search one directory for mount points.
 *
 * @param dir       Directory
 * @param mtab_list Where to add mount points
 * @param dirs      Where to add subdirectories
 * @param left      Number of mount points which have not been found yet
 */
static void dir_search(dir_t *dir, list_t *mtab_list, list_t *dirs,
    size_t *left)
{
	struct dirent *dirent;
	DIR *d = opendir(dir->path);

	if (d == NULL)
		return;

	while (*left > 0 && (dirent = readdir(d)) != NULL) {
		vfs_stat_t st;
		char *child;
		char *path;

		if (asprintf(&child, "%s/%s", dir->path, dirent->d_name) < 0)
			break;
		path = vfs_absolutize(child, NULL);
		free(child);
		if (path == NULL)
			break;

		/* The file could have been removed in the meantime. */
		if (vfs_stat_path(path, &st) == EOK) {
			if (st.fs_handle != dir->fs_handle ||
			    st.service_id != dir->service_id) {
				/* We have discovered a mount point. */
				process_mp(path, &st, mtab_list);
				--*left;
			}
			if (st.is_directory)
				(void) dir_add(dirs, path, &st);
		}
		free(path);
	}

	closedir(d);
}

/** Get list of mounted file systems.
 *
 * Only nodes know that something is mounted on them, so we have to look for
 * the paths. Mount points use to be close to the root. Search directories
 * from the closest ones and stop when all mount points are found.
 *
 * @param mtab_list List where to add entries of type mtab_ent_t
 * @return EOK on success or an error code
 */
errno_t vfs_get_mtab_list(list_t *mtab_list)
{
	size_t left = mount_count();
	list_t dirs;
	vfs_stat_t st;

	errno_t rc = vfs_stat_path("/", &st);
	if (rc != EOK)
		return rc;

	process_mp("/", &st, mtab_list);

	list_initialize(&dirs);
	rc = dir_add(&dirs, "/", &st);
	while (!list_empty(&dirs)) {
		dir_t *dir = list_get_instance(list_first(&dirs), dir_t, link);

		list_remove(&dir->link);
		if (left > 0)
			dir_search(dir, mtab_list, &dirs, &left);
		free(dir);
	}

	return rc;
}

/** @}
 */
