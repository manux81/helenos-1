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
 * @file Project tree and quick file search
 */

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <mem.h>
#include <qsort.h>
#include <stdio.h>
#include <stdlib.h>
#include <str.h>
#include <vfs/vfs.h>
#include "project.h"

enum {
	max_items = 4096,
	max_depth = 32
};

/** Prefer adjacent characters, word starts and the basename. */
int match_score(const char *text, const char *query)
{
	int score = 0;
	bool adjacent = false;
	size_t pos = 0;
	size_t q = 0;
	char32_t prev = '/';

	while (query[q] != '\0') {
		char32_t c = str_decode(text, &pos, STR_NO_LIMIT);
		size_t next = q;
		char32_t key = str_decode(query, &next, STR_NO_LIMIT);

		if (c == 0)
			return -1;
		if (c == key || (c < 128 && key < 128 &&
		    tolower(c) == tolower(key))) {
			score += adjacent ? 8 : 1;
			if (prev == '/' || prev == ' ' || prev == '_')
				score += 5;
			q = next;
			adjacent = true;
		} else {
			adjacent = false;
		}
		prev = c;
	}
	if (q != 0 && str_chr(text + pos, '/') == NULL)
		score += 5;
	return score;
}

const char *project_relative(project_t *project, size_t index)
{
	const char *path = project->items[index].path + str_size(project->root);

	return *path == '/' ? path + 1 : path;
}

static int compare(const void *a, const void *b)
{
	const project_item_t *ia = a;
	const project_item_t *ib = b;

	if (ia->directory != ib->directory)
		return ia->directory ? -1 : 1;
	return str_casecmp(ia->path, ib->path);
}

static void visible_items(project_t *p)
{
	unsigned depth = 0;

	p->rows = 0;
	for (size_t i = 0; i < p->count; i++) {
		project_item_t *item = &p->items[i];

		if (item->depth > depth)
			continue;
		p->visible[p->rows++] = i;
		depth = item->depth + (item->expanded ? 1 : 0);
	}
}

/** Read one directory and insert its children in traversal order. */
static errno_t read_items(project_t *p, const char *path, size_t at,
    unsigned depth)
{
	struct dirent *entry;
	DIR *dir = opendir(path);
	size_t count = 0;
	errno_t rc = EOK;

	if (dir == NULL)
		return ENOENT;
	while ((entry = readdir(dir)) != NULL) {
		vfs_stat_t stat;
		char *name;

		if (entry->d_name[0] == '.')
			continue;
		if (count + p->count == max_items) {
			p->partial = true;
			break;
		}
		if (asprintf(&name, "%s%s%s", path,
		    str_cmp(path, "/") == 0 ? "" : "/", entry->d_name) < 0) {
			rc = ENOMEM;
			break;
		}
		if (vfs_stat_path(name, &stat) != EOK) {
			free(name);
			continue;
		}
		p->items[p->count + count++] = (project_item_t) {
			.path = name, .depth = depth, .directory = stat.is_directory
		};
	}
	closedir(dir);
	if (rc == EOK && count > 0) {
		project_item_t *items = p->items + p->count;

		qsort(items, count, sizeof(project_item_t), compare);
		if (at < p->count) {
			size_t bytes = count * sizeof(project_item_t);
			project_item_t *copy = malloc(bytes);

			if (copy == NULL) {
				rc = ENOMEM;
			} else {
				memcpy(copy, items, bytes);
				memmove(p->items + at + count, p->items + at,
				    (p->count - at) * sizeof(project_item_t));
				memcpy(p->items + at, copy, bytes);
				free(copy);
			}
		}
	}
	if (rc != EOK) {
		for (size_t i = 0; i < count; i++)
			free(p->items[p->count + i].path);
		return rc;
	}
	p->count += count;
	return EOK;
}

void project_close(project_t *p)
{
	for (size_t i = 0; i < p->count; i++)
		free(p->items[i].path);
	free(p->items);
	free(p->visible);
	free(p->root);
	*p = (project_t) { 0 };
}

errno_t project_open(project_t *project, const char *root)
{
	project_t p = { 0 };
	errno_t rc;

	p.root = str_dup(root);
	p.items = calloc(max_items, sizeof(project_item_t));
	p.visible = calloc(max_items, sizeof(size_t));
	if (p.root == NULL || p.items == NULL || p.visible == NULL) {
		project_close(&p);
		return ENOMEM;
	}
	rc = read_items(&p, root, 0, 0);
	if (rc != EOK) {
		project_close(&p);
		return rc;
	}
	visible_items(&p);
	project_close(project);
	*project = p;
	return EOK;
}

static errno_t load_children(project_t *p, size_t index)
{
	project_item_t *item = &p->items[index];
	errno_t rc;

	if (item->loaded)
		return EOK;
	rc = read_items(p, item->path, index + 1, item->depth + 1);
	if (rc == EOK)
		item->loaded = true;
	return rc;
}

errno_t project_expand(project_t *p, size_t index)
{
	errno_t rc = load_children(p, index);

	if (rc != EOK)
		return rc;
	p->items[index].expanded = !p->items[index].expanded;
	visible_items(p);
	return EOK;
}

/** Only traverse closed folders when a file search is requested. */
void project_index(project_t *p)
{
	if (p->indexed)
		return;
	for (size_t i = 0; i < p->count && p->count < max_items; i++) {
		project_item_t *item = &p->items[i];

		if (!item->directory || str_cmp(item->path, "/loc") == 0)
			continue;
		if (item->depth >= max_depth || load_children(p, i) != EOK)
			p->partial = true;
	}
	visible_items(p);
	p->indexed = true;
}

/** @}
 */
