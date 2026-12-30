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
 * @file Programs which can read pixels of the whole screen
 */

#include <deskcfg.h>
#include <errno.h>
#include <sif.h>
#include <stdlib.h>
#include <str.h>
#include "../private/file.h"

#define FILE_SCREEN "screen"

static const char *get_text(sif_node_t *node, const char *name)
{
	const char *text = sif_node_get_attr(node, name);

	return text != NULL ? text : "";
}

static sif_node_t *find_node(sif_node_t *node, const char *path)
{
	node = sif_node_first_child(node);
	while (node != NULL && str_cmp(get_text(node, "path"), path) != 0)
		node = sif_node_next_child(node);
	return node;
}

/** Load decisions of the user.
 *
 * @param rlist Place to store new array
 * @param rcount Place to store their number
 * @return EOK on success, also if there are none, or an error code
 */
errno_t screen_access_load(screen_access_t **rlist, size_t *rcount)
{
	screen_access_t *list;
	sif_node_t *root;
	sif_node_t *node;
	sif_doc_t *doc;
	size_t count = 0;

	*rlist = NULL;
	*rcount = 0;
	if (deskcfg_load_file(FILE_SCREEN, &doc, &root) != EOK)
		return EOK;
	for (node = sif_node_first_child(root); node != NULL;
	    node = sif_node_next_child(node))
		count++;
	list = calloc(count + 1, sizeof(screen_access_t));
	if (list == NULL) {
		sif_delete(doc);
		return ENOMEM;
	}
	for (node = sif_node_first_child(root); node != NULL;
	    node = sif_node_next_child(node)) {
		str_cpy(list[*rcount].path, sizeof(list->path),
		    get_text(node, "path"));
		list[(*rcount)++].allowed = str_cmp(get_text(node, "allowed"),
		    "y") == 0;
	}
	sif_delete(doc);
	*rlist = list;
	return EOK;
}

/** Find the decision for one program.
 *
 * @param path Program
 * @param allowed Place to store it
 * @return EOK on success, ENOENT if the user was not asked or an error code
 */
errno_t screen_access_find(const char *path, bool *allowed)
{
	screen_access_t *list;
	size_t count;
	errno_t rc = screen_access_load(&list, &count);

	if (rc != EOK)
		return rc;
	rc = ENOENT;
	for (size_t i = 0; i < count && rc != EOK; i++) {
		if (str_cmp(list[i].path, path) == 0) {
			*allowed = list[i].allowed;
			rc = EOK;
		}
	}
	free(list);
	return rc;
}

/** Save the decision for one program. */
errno_t screen_access_put(const char *path, bool allowed)
{
	sif_node_t *root;
	sif_node_t *node;
	sif_doc_t *doc;
	errno_t rc = deskcfg_open_dir();

	if (rc != EOK)
		return rc;
	rc = deskcfg_load_file(FILE_SCREEN, &doc, &root);
	if (rc != EOK)
		rc = deskcfg_new_file(FILE_SCREEN, &doc, &root);
	if (rc != EOK)
		return rc;
	node = find_node(root, path);
	if (node == NULL)
		rc = sif_node_append_child(root, "program", &node);
	if (rc == EOK)
		rc = sif_node_set_attr(node, "path", path);
	if (rc == EOK)
		rc = sif_node_set_attr(node, "allowed", allowed ? "y" : "n");
	if (rc == EOK)
		rc = deskcfg_save_file(FILE_SCREEN, doc);
	sif_delete(doc);
	return rc;
}

/** Forget the decision, the program can ask again. */
errno_t screen_access_remove(const char *path)
{
	sif_node_t *root;
	sif_node_t *node;
	sif_doc_t *doc;
	errno_t rc = deskcfg_load_file(FILE_SCREEN, &doc, &root);

	if (rc != EOK)
		return rc;
	node = find_node(root, path);
	rc = ENOENT;
	if (node != NULL) {
		sif_node_destroy(node);
		rc = deskcfg_save_file(FILE_SCREEN, doc);
	}
	sif_delete(doc);
	return rc;
}

/** @}
 */
