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
 * @file Applications which start with the desktop
 *
 * What the user has chosen is in the file startup. Positions of windows and
 * failures are in the file state, the startup manager writes it while the
 * system is running.
 */

#include <deskcfg.h>
#include <errno.h>
#include <sif.h>
#include <stdio.h>
#include <stdlib.h>
#include <str.h>
#include "../private/file.h"

#define FILE_STARTUP "startup"
#define FILE_STATE "state"

enum {
	max_delay = 3600
};

static const char *const mode_names[] = {
	[startup_normal] = "normal",
	[startup_minimized] = "minimized",
	[startup_widget] = "widget"
};

/** Get name of a mode. */
const char *startup_mode_name(startup_mode_t mode)
{
	return mode_names[mode];
}

/** Get a mode from its name.
 *
 * @return @c false if there is no such mode
 */
bool startup_mode_parse(const char *name, startup_mode_t *mode)
{
	for (size_t i = 0; i < sizeof(mode_names) / sizeof(mode_names[0]);
	    i++) {
		if (str_cmp(name, mode_names[i]) == 0) {
			*mode = i;
			return true;
		}
	}
	return false;
}

static const char *get_text(sif_node_t *node, const char *name)
{
	const char *text = sif_node_get_attr(node, name);

	return text != NULL ? text : "";
}

static bool get_flag(sif_node_t *node, const char *name)
{
	return str_cmp(get_text(node, name), "y") == 0;
}

static bool get_int(sif_node_t *node, const char *name, int *value)
{
	const char *text = get_text(node, name);
	char *end;
	long number = strtol(text, &end, 10);

	if (end == text || *end != '\0' || number < -100000 ||
	    number > 100000)
		return false;
	*value = number;
	return true;
}

static errno_t set_flag(sif_node_t *node, const char *name, bool value)
{
	return sif_node_set_attr(node, name, value ? "y" : "n");
}

static errno_t set_int(sif_node_t *node, const char *name, int value)
{
	char text[16];

	(void) snprintf(text, sizeof(text), "%d", value);
	return sif_node_set_attr(node, name, text);
}

/** Find element of an application or @c NULL. */
static sif_node_t *find_node(sif_node_t *node, const char *path)
{
	node = sif_node_first_child(node);
	while (node != NULL && str_cmp(get_text(node, "path"), path) != 0)
		node = sif_node_next_child(node);
	return node;
}

static void read_entry(sif_node_t *node, sif_node_t *state,
    startup_entry_t *entry)
{
	int delay = 0;
	int failures = 0;

	memset(entry, 0, sizeof(*entry));
	str_cpy(entry->path, sizeof(entry->path), get_text(node, "path"));
	str_cpy(entry->name, sizeof(entry->name), get_text(node, "name"));
	str_cpy(entry->reason, sizeof(entry->reason),
	    get_text(node, "reason"));
	if (!startup_mode_parse(get_text(node, "mode"), &entry->mode))
		entry->mode = startup_normal;
	if (get_int(node, "delay", &delay) && delay > 0)
		entry->delay = delay < max_delay ? delay : max_delay;
	entry->requested = get_flag(node, "requested");
	/* What nobody has answered is never allowed */
	entry->enabled = get_flag(node, "enabled") && !entry->requested;
	entry->restore = get_flag(node, "restore");

	if (state != NULL)
		state = find_node(state, entry->path);
	if (state == NULL)
		return;
	entry->has_pos = get_int(state, "x", &entry->x) &&
	    get_int(state, "y", &entry->y);
	if (get_int(state, "failures", &failures) && failures > 0)
		entry->failures = failures;
}

static errno_t write_entry(sif_node_t *node, const startup_entry_t *entry)
{
	errno_t rc;

	rc = sif_node_set_attr(node, "path", entry->path);
	if (rc == EOK)
		rc = sif_node_set_attr(node, "name", entry->name);
	if (rc == EOK) {
		rc = sif_node_set_attr(node, "mode",
		    startup_mode_name(entry->mode));
	}
	if (rc == EOK)
		rc = set_int(node, "delay", entry->delay);
	if (rc == EOK)
		rc = set_flag(node, "enabled", entry->enabled);
	if (rc == EOK)
		rc = set_flag(node, "requested", entry->requested);
	if (rc == EOK)
		rc = sif_node_set_attr(node, "reason", entry->reason);
	if (rc == EOK)
		rc = set_flag(node, "restore", entry->restore);
	return rc;
}

/** Open a file to change it, create it if it is not there. */
static errno_t open_file(const char *name, sif_doc_t **rdoc,
    sif_node_t **rnode)
{
	errno_t rc = deskcfg_open_dir();

	if (rc != EOK)
		return rc;
	rc = deskcfg_load_file(name, rdoc, rnode);
	if (rc != EOK)
		rc = deskcfg_new_file(name, rdoc, rnode);
	return rc;
}

/** Get element of an application, create it if it is not there. */
static errno_t open_node(sif_node_t *parent, const char *path,
    sif_node_t **rnode)
{
	errno_t rc;

	*rnode = find_node(parent, path);
	if (*rnode != NULL)
		return EOK;
	rc = sif_node_append_child(parent, "entry", rnode);
	if (rc == EOK)
		rc = sif_node_set_attr(*rnode, "path", path);
	return rc;
}

/** Load all applications which can start with the desktop.
 *
 * @param rentries Place to store an array, free it by free()
 * @param rcount Place to store number of them
 * @return EOK on success, ENOENT if there is no disk or an error code
 */
errno_t startup_load(startup_entry_t **rentries, size_t *rcount)
{
	startup_entry_t *entries;
	sif_doc_t *doc;
	sif_doc_t *state_doc = NULL;
	sif_node_t *root;
	sif_node_t *node;
	sif_node_t *state = NULL;
	size_t count = 0;
	errno_t rc;

	*rentries = NULL;
	*rcount = 0;
	rc = deskcfg_open_dir();
	if (rc != EOK)
		return rc;
	/* Nothing was chosen yet */
	if (deskcfg_load_file(FILE_STARTUP, &doc, &root) != EOK)
		return EOK;

	for (node = sif_node_first_child(root); node != NULL;
	    node = sif_node_next_child(node))
		count++;
	entries = calloc(count + 1, sizeof(startup_entry_t));
	if (entries == NULL) {
		sif_delete(doc);
		return ENOMEM;
	}
	if (deskcfg_load_file(FILE_STATE, &state_doc, &state) != EOK)
		state_doc = NULL;

	count = 0;
	for (node = sif_node_first_child(root); node != NULL;
	    node = sif_node_next_child(node)) {
		bool known = false;

		read_entry(node, state_doc != NULL ? state : NULL,
		    &entries[count]);
		for (size_t i = 0; i < count; i++) {
			known |= str_cmp(entries[i].path,
			    entries[count].path) == 0;
		}
		if (entries[count].path[0] == '/' && !known)
			count++;
	}
	if (state_doc != NULL)
		sif_delete(state_doc);
	sif_delete(doc);
	*rentries = entries;
	*rcount = count;
	return EOK;
}

/** Find an application.
 *
 * @param path Program or script
 * @param entry Place to store it
 * @return EOK on success, ENOENT if it is not there or an error code
 */
errno_t startup_find(const char *path, startup_entry_t *entry)
{
	startup_entry_t *entries;
	size_t count;
	errno_t rc;

	rc = startup_load(&entries, &count);
	if (rc != EOK)
		return rc;
	rc = ENOENT;
	for (size_t i = 0; i < count && rc != EOK; i++) {
		if (str_cmp(entries[i].path, path) == 0) {
			*entry = entries[i];
			rc = EOK;
		}
	}
	free(entries);
	return rc;
}

/** Add an application or change it.
 *
 * Failures are forgotten if the entry has none.
 *
 * @param entry Application
 * @return EOK on success or an error code
 */
errno_t startup_put(const startup_entry_t *entry)
{
	startup_entry_t old;
	sif_doc_t *doc;
	sif_node_t *root;
	sif_node_t *node;
	errno_t rc;

	if (entry->path[0] != '/')
		return EINVAL;
	if (startup_find(entry->path, &old) == EOK && old.failures > 0 &&
	    entry->failures == 0) {
		old.failures = 0;
		(void) startup_save_state(&old);
	}

	rc = open_file(FILE_STARTUP, &doc, &root);
	if (rc != EOK)
		return rc;
	rc = open_node(root, entry->path, &node);
	if (rc == EOK)
		rc = write_entry(node, entry);
	if (rc == EOK)
		rc = deskcfg_save_file(FILE_STARTUP, doc);
	sif_delete(doc);
	return rc;
}

/** Remove an application from a file. */
static errno_t remove_from(const char *file, const char *path)
{
	sif_doc_t *doc;
	sif_node_t *root;
	sif_node_t *node;
	errno_t rc;

	rc = deskcfg_load_file(file, &doc, &root);
	if (rc != EOK)
		return rc;
	node = find_node(root, path);
	rc = ENOENT;
	if (node != NULL) {
		sif_node_destroy(node);
		rc = deskcfg_save_file(file, doc);
	}
	sif_delete(doc);
	return rc;
}

/** Remove an application.
 *
 * @param path Program or script
 * @return EOK on success or an error code, ENOENT if it is not there
 */
errno_t startup_remove(const char *path)
{
	(void) remove_from(FILE_STATE, path);
	return remove_from(FILE_STARTUP, path);
}

/** Save position of a window and failures.
 *
 * @param entry Application
 * @return EOK on success or an error code
 */
errno_t startup_save_state(const startup_entry_t *entry)
{
	sif_doc_t *doc;
	sif_node_t *root;
	sif_node_t *node;
	errno_t rc;

	rc = open_file(FILE_STATE, &doc, &root);
	if (rc != EOK)
		return rc;
	rc = open_node(root, entry->path, &node);
	if (rc == EOK && entry->has_pos) {
		rc = set_int(node, "x", entry->x);
		if (rc == EOK)
			rc = set_int(node, "y", entry->y);
	}
	if (rc == EOK)
		rc = set_int(node, "failures", entry->failures);
	if (rc == EOK)
		rc = deskcfg_save_file(FILE_STATE, doc);
	sif_delete(doc);
	return rc;
}

/** Get how many times in a row the system has not finished starting of
 * applications.
 */
unsigned startup_load_unfinished(void)
{
	sif_doc_t *doc;
	sif_node_t *root;
	int value = 0;

	if (deskcfg_load_file(FILE_STATE, &doc, &root) != EOK)
		return 0;
	if (!get_int(root, "unfinished", &value) || value < 0)
		value = 0;
	sif_delete(doc);
	return value;
}

/** Remember how many times it was not finished.
 *
 * @param value New number
 * @return EOK on success or an error code
 */
errno_t startup_save_unfinished(unsigned value)
{
	sif_doc_t *doc;
	sif_node_t *root;
	errno_t rc;

	rc = open_file(FILE_STATE, &doc, &root);
	if (rc != EOK)
		return rc;
	rc = set_int(root, "unfinished", value);
	if (rc == EOK)
		rc = deskcfg_save_file(FILE_STATE, doc);
	sif_delete(doc);
	return rc;
}

/** @}
 */
