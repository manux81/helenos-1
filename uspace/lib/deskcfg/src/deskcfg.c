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
 * @file Configuration of the desktop on a disk of the user
 *
 * Files are in the directory AppData/Desktop on the first volume to which it
 * is possible to write, the same where data of applications are. Each file is
 * saved twice, one of the copies is complete even if the computer is turned
 * off in the middle of writing.
 */

#include <deskcfg.h>
#include <dirent.h>
#include <errno.h>
#include <inttypes.h>
#include <sif.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <str.h>
#include <vfs/vfs.h>
#include "../private/file.h"

#define VOLUMES "/vol"
#define DATA_DIR "AppData"
#define DESKTOP_DIR "Desktop"

enum {
	max_path = 280
};

/** Directory with files or an empty string if it is not known yet */
static char config_dir[max_path];

static errno_t make_dir(const char *path)
{
	errno_t rc = vfs_link_path(path, KIND_DIRECTORY, NULL);

	return rc == EEXIST ? EOK : rc;
}

/** Find out if it is possible to create files in a directory. */
static bool is_writable(const char *dir)
{
	char path[max_path];
	int file;

	if (snprintf(path, sizeof(path), "%s/probe.tmp", dir) >=
	    (int) sizeof(path))
		return false;
	if (vfs_lookup_open(path, WALK_REGULAR | WALK_MAY_CREATE, MODE_WRITE,
	    &file) != EOK)
		return false;
	(void) vfs_put(file);
	(void) vfs_unlink_path(path);
	return true;
}

/** Use another directory. It is needed by tests.
 *
 * @param dir Existing directory
 * @return EOK on success or ELIMIT if the path is too long
 */
errno_t deskcfg_set_dir(const char *dir)
{
	if (str_size(dir) + 32 > max_path)
		return ELIMIT;
	str_cpy(config_dir, sizeof(config_dir), dir);
	return EOK;
}

/** Get the directory found by deskcfg_open_dir(). */
const char *deskcfg_get_dir(void)
{
	return config_dir;
}

/** Get directory for documents of the user, it is created if needed.
 *
 * @return New string or @c NULL if there is no disk
 */
char *deskcfg_documents(void)
{
	const char *end;
	char *path;

	if (deskcfg_open_dir() != EOK ||
	    str_lcmp(config_dir, "/vol/", 5) != 0)
		return NULL;
	/* Documents are on the same volume */
	end = str_chr(config_dir + 5, '/');
	if (end == NULL || asprintf(&path, "%.*s/Documents",
	    (int) (end - config_dir), config_dir) < 0)
		return NULL;
	(void) vfs_link_path(path, KIND_DIRECTORY, NULL);
	return path;
}

/** Find or create the directory with configuration.
 *
 * @return EOK on success or ENOENT if there is no volume with free space.
 *         Volumes can appear later.
 */
errno_t deskcfg_open_dir(void)
{
	char path[max_path];
	struct dirent *volume;
	errno_t rc = ENOENT;
	DIR *dir;

	if (config_dir[0] != '\0')
		return EOK;

	dir = opendir(VOLUMES);
	if (dir == NULL)
		return ENOENT;
	while (rc != EOK && (volume = readdir(dir)) != NULL) {
		if (snprintf(path, sizeof(path), VOLUMES "/%s/" DATA_DIR,
		    volume->d_name) + 32 > (int) sizeof(path) ||
		    make_dir(path) != EOK || !is_writable(path))
			continue;
		str_append(path, sizeof(path), "/" DESKTOP_DIR);
		if (make_dir(path) == EOK)
			rc = deskcfg_set_dir(path);
	}
	closedir(dir);
	return rc;
}

/** Load a file or its copy.
 *
 * @param name Name of the file, also type of its first element
 * @param rdoc Place to store the document
 * @param rnode Place to store the first element
 * @return EOK on success or an error code
 */
errno_t deskcfg_load_file(const char *name, sif_doc_t **rdoc,
    sif_node_t **rnode)
{
	static const char *const suffixes[] = { "sif", "bak" };
	char path[max_path + 32];
	sif_node_t *node;
	errno_t rc;

	rc = deskcfg_open_dir();
	if (rc != EOK)
		return rc;
	for (size_t i = 0; i < 2; i++) {
		(void) snprintf(path, sizeof(path), "%s/%s.%s", config_dir,
		    name, suffixes[i]);
		rc = sif_load(path, rdoc);
		if (rc != EOK)
			continue;
		node = sif_node_first_child(sif_get_root(*rdoc));
		if (node != NULL && str_cmp(sif_node_get_type(node),
		    name) == 0) {
			*rnode = node;
			return EOK;
		}
		sif_delete(*rdoc);
		rc = EIO;
	}
	return rc;
}

/** Create a document with its first element. */
errno_t deskcfg_new_file(const char *name, sif_doc_t **rdoc,
    sif_node_t **rnode)
{
	errno_t rc = deskcfg_open_dir();

	if (rc != EOK)
		return rc;
	rc = sif_new(rdoc);
	if (rc != EOK)
		return rc;
	rc = sif_node_append_child(sif_get_root(*rdoc), name, rnode);
	if (rc != EOK)
		sif_delete(*rdoc);
	return rc;
}

/** Save a document to one file and make sure that it is on the disk. */
static errno_t save_copy(const char *name, const char *suffix, sif_doc_t *doc)
{
	char path[max_path + 32];
	int file;
	errno_t rc;

	(void) snprintf(path, sizeof(path), "%s/%s.%s", config_dir, name,
	    suffix);
	rc = sif_save(doc, path);
	if (rc != EOK)
		return rc;
	if (vfs_lookup_open(path, WALK_REGULAR, MODE_READ, &file) == EOK) {
		(void) vfs_sync(file);
		(void) vfs_put(file);
	}
	return EOK;
}

/** Save a document twice. */
errno_t deskcfg_save_file(const char *name, sif_doc_t *doc)
{
	errno_t rc = save_copy(name, "bak", doc);

	return rc == EOK ? save_copy(name, "sif", doc) : rc;
}

/** Load appearance of the desktop.
 *
 * @param rvalue Place to store the value for display_set_appearance()
 * @return EOK on success or an error code, ENOENT if it was not chosen
 */
errno_t deskcfg_load_appearance(uint32_t *rvalue)
{
	const char *text;
	sif_node_t *node;
	sif_doc_t *doc;
	errno_t rc;

	rc = deskcfg_load_file("appearance", &doc, &node);
	if (rc != EOK)
		return rc;
	text = sif_node_get_attr(node, "value");
	rc = text != NULL ? str_uint32_t(text, NULL, 16, true, rvalue) : EIO;
	sif_delete(doc);
	return rc;
}

/** Save appearance of the desktop.
 *
 * @param value Value for display_set_appearance()
 * @return EOK on success or an error code
 */
errno_t deskcfg_save_appearance(uint32_t value)
{
	char text[16];
	sif_node_t *node;
	sif_doc_t *doc;
	errno_t rc;

	rc = deskcfg_new_file("appearance", &doc, &node);
	if (rc != EOK)
		return rc;
	(void) snprintf(text, sizeof(text), "%" PRIx32, value);
	rc = sif_node_set_attr(node, "value", text);
	if (rc == EOK)
		rc = deskcfg_save_file("appearance", doc);
	sif_delete(doc);
	return rc;
}

/** Find a value in the file or @c NULL. */
static sif_node_t *find_value(sif_node_t *node, const char *name)
{
	const char *found;

	node = sif_node_first_child(node);
	while (node != NULL) {
		found = sif_node_get_attr(node, "name");
		if (found != NULL && str_cmp(found, name) == 0)
			break;
		node = sif_node_next_child(node);
	}
	return node;
}

/** Load a value which was saved by the user.
 *
 * @param name Name of the value
 * @param buf Place to store it
 * @param size Size of @a buf
 * @return EOK on success, ENOENT if it was not saved or an error code
 */
errno_t deskcfg_load_value(const char *name, char *buf, size_t size)
{
	const char *text;
	sif_node_t *node;
	sif_doc_t *doc;
	errno_t rc;

	rc = deskcfg_load_file("settings", &doc, &node);
	if (rc != EOK)
		return rc;
	node = find_value(node, name);
	text = node != NULL ? sif_node_get_attr(node, "value") : NULL;
	if (text != NULL)
		str_cpy(buf, size, text);
	else
		rc = ENOENT;
	sif_delete(doc);
	return rc;
}

/** Save a value.
 *
 * @param name Name of the value
 * @param value Value or @c NULL to forget it
 * @return EOK on success or an error code
 */
errno_t deskcfg_save_value(const char *name, const char *value)
{
	sif_node_t *root;
	sif_node_t *node;
	sif_doc_t *doc;
	errno_t rc;

	rc = deskcfg_load_file("settings", &doc, &root);
	if (rc != EOK)
		rc = deskcfg_new_file("settings", &doc, &root);
	if (rc != EOK)
		return rc;

	node = find_value(root, name);
	if (value == NULL) {
		if (node != NULL)
			sif_node_destroy(node);
	} else {
		if (node == NULL)
			rc = sif_node_append_child(root, "value", &node);
		if (rc == EOK)
			rc = sif_node_set_attr(node, "name", name);
		if (rc == EOK)
			rc = sif_node_set_attr(node, "value", value);
	}
	if (rc == EOK)
		rc = deskcfg_save_file("settings", doc);
	sif_delete(doc);
	return rc;
}

/** @}
 */
