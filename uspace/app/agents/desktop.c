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

/** @addtogroup agents
 * @{
 */
/**
 * @file Settings of the desktop for agents
 *
 * Agents can look at the theme, widgets and applications which start with the
 * desktop. Every change has to be allowed by the user, starting with the
 * desktop even if the user has allowed everything else in the conversation.
 */

#include <deskcfg.h>
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <str.h>
#include <str_error.h>
#include <task.h>
#include <toaru/helenos.h>
#include <toaru/theme.h>
#include <vfs/vfs.h>
#include "apps.h"
#include "desktop.h"

#define WIDGETS "/usr/share/lua/widgets"

/** Find out if a file is a part of the configuration of the desktop. */
bool desktop_is_config(const char *path)
{
	return str_str(path, "/AppData/Desktop") != NULL ||
	    str_str(path, "/appdata/desktop") != NULL ||
	    str_str(path, "/APPDATA/DESKTOP") != NULL;
}

/** Get path of an application from its name or path.
 *
 * @return New string or @c NULL if it does not exist
 */
static char *find_program(const char *name, strbuf_t *out)
{
	vfs_stat_t stat;
	char *path;

	if (name[0] == '/') {
		path = str_dup(name);
	} else {
		path = app_path(name, out);
		if (path == NULL)
			return NULL;
	}
	if (path != NULL && (vfs_stat_path(path, &stat) != EOK ||
	    !stat.is_file)) {
		strbuf_printf(out, "There is no application %s.", name);
		free(path);
		path = NULL;
	}
	return path;
}

static const char *base_name(const char *path)
{
	const char *slash = str_rchr(path, '/');

	return slash != NULL ? slash + 1 : path;
}

/** Fill in an entry from arguments of the agent. */
static bool get_entry(const json_t *args, startup_entry_t *entry,
    strbuf_t *out)
{
	const char *mode = json_str(args, "mode");
	int delay = json_int(args, "delay", 0);
	char *path = find_program(json_str(args, "name"), out);
	char *dot;

	if (path == NULL)
		return false;
	memset(entry, 0, sizeof(*entry));
	if (mode[0] != '\0' && !startup_mode_parse(mode, &entry->mode)) {
		strbuf_add(out, "Mode must be normal, minimized or widget.");
		free(path);
		return false;
	}
	str_cpy(entry->path, sizeof(entry->path), path);
	str_cpy(entry->name, sizeof(entry->name), base_name(path));
	dot = str_rchr(entry->name, '.');
	if (dot != NULL)
		*dot = '\0';
	str_cpy(entry->reason, sizeof(entry->reason),
	    json_str(args, "reason"));
	entry->delay = delay > 0 ? delay < 3600 ? delay : 3600 : 0;
	entry->restore = entry->mode != startup_widget;
	entry->enabled = true;
	free(path);
	return true;
}

/** Say what is going to be done.
 *
 * @param args Arguments from the agent
 * @param plan Place to store it
 * @param out Message for the agent if it is not possible
 * @return @c true if it is possible
 */
bool desktop_plan(const json_t *args, tool_plan_t *plan, strbuf_t *out)
{
	const char *action = json_str(args, "action");
	const char *name = json_str(args, "name");
	startup_entry_t entry;

	if (str_cmp(action, "look") == 0) {
		(void) snprintf(plan->summary, sizeof(plan->summary),
		    "Looking at the desktop");
	} else if (str_cmp(action, "set_theme") == 0) {
		if (str_cmp(name, "dark") != 0 && str_cmp(name, "light") != 0) {
			strbuf_add(out, "The theme must be dark or light.");
			return false;
		}
		plan->ask = true;
		(void) snprintf(plan->summary, sizeof(plan->summary),
		    "Use the %s theme", name);
	} else if (str_cmp(action, "add_startup") == 0) {
		if (!get_entry(args, &entry, out))
			return false;
		plan->ask = true;
		plan->always_ask = true;
		(void) snprintf(plan->summary, sizeof(plan->summary),
		    "Start %s with the desktop", entry.name);
		strbuf_printf(&plan->detail, "%s\nIt will start every time, "
		    "mode: %s, after %u s.\n", entry.path,
		    startup_mode_name(entry.mode), entry.delay);
		if (entry.reason[0] != '\0')
			strbuf_printf(&plan->detail, "%s\n", entry.reason);
	} else if (str_cmp(action, "remove_startup") == 0) {
		plan->ask = true;
		(void) snprintf(plan->summary, sizeof(plan->summary),
		    "Do not start %s with the desktop", name);
	} else {
		strbuf_add(out, "Unknown action.");
		return false;
	}
	return true;
}

/** Describe widgets of the system. */
static void add_widgets(strbuf_t *out)
{
	struct dirent *entry;
	DIR *dir = opendir(WIDGETS);

	if (dir == NULL)
		return;
	strbuf_add(out, "Widgets of the system:\n");
	while ((entry = readdir(dir)) != NULL)
		strbuf_printf(out, WIDGETS "/%s\n", entry->d_name);
	closedir(dir);
}

static bool look(strbuf_t *out)
{
	startup_entry_t *entries;
	size_t count;
	errno_t rc;

	strbuf_printf(out, "Theme: %s, accent color 0x%06x. Applications "
	    "follow it by themselves, see STYLE in /usr/share/lua/ui.txt.\n",
	    theme_is_light() ? "light" : "dark", (unsigned) THEME_ACCENT);
	add_widgets(out);

	rc = startup_load(&entries, &count);
	if (rc != EOK) {
		strbuf_printf(out, "Startup applications are not available: "
		    "%s\n", str_error(rc));
		return true;
	}
	strbuf_add(out, count > 0 ? "Startup applications:\n" :
	    "No applications start with the desktop.\n");
	for (size_t i = 0; i < count; i++) {
		strbuf_printf(out, "%s: %s, mode %s, after %u s%s\n",
		    entries[i].path, entries[i].enabled ? "enabled" :
		    entries[i].requested ? "waiting for the user" : "disabled",
		    startup_mode_name(entries[i].mode), entries[i].delay,
		    entries[i].failures >= STARTUP_FAILURES ?
		    ", it has failed too often" : "");
	}
	free(entries);
	return true;
}

static bool finish(errno_t rc, const char *text, strbuf_t *out)
{
	if (rc == EOK)
		strbuf_add(out, text);
	else
		strbuf_printf(out, "It was not possible: %s", str_error(rc));
	return rc == EOK;
}

static bool set_theme(const char *name, strbuf_t *out)
{
	uint32_t value = theme_appearance() & ~THEME_LIGHT;

	if (str_cmp(name, "light") == 0)
		value |= THEME_LIGHT;
	if (!toaru_set_appearance(value))
		return finish(ENOENT, "", out);
	return finish(deskcfg_save_appearance(value & ~THEME_ARRANGE),
	    "All windows have the new theme.", out);
}

static bool add_startup(const json_t *args, strbuf_t *out)
{
	startup_entry_t entry;
	bool widget;
	errno_t rc;

	if (!get_entry(args, &entry, out))
		return false;
	rc = startup_put(&entry);
	widget = rc == EOK && entry.mode == startup_widget;
	/* If it is there already, the second one ends */
	if (widget) {
		(void) task_spawnl(NULL, NULL, "/app/lua", "/app/lua", "-g",
		    "-w", entry.path, NULL);
	}
	return finish(rc, widget ? "It is on the desktop now and it will be "
	    "there after every start." : "It will start with the desktop.",
	    out);
}

static bool remove_startup(const char *name, strbuf_t *out)
{
	char *path = find_program(name, out);
	errno_t rc;

	if (path == NULL)
		return false;
	rc = startup_remove(path);
	free(path);
	if (rc == ENOENT) {
		strbuf_add(out, "It does not start with the desktop.");
		return true;
	}
	return finish(rc, "It will not start any more. If it is running, it "
	    "stays open.", out);
}

/** Do what the user has allowed.
 *
 * @param args Arguments from the agent
 * @param out Result for the agent
 * @return @c true on success
 */
bool desktop_run(const json_t *args, strbuf_t *out)
{
	const char *action = json_str(args, "action");
	const char *name = json_str(args, "name");

	if (str_cmp(action, "look") == 0)
		return look(out);
	if (str_cmp(action, "set_theme") == 0)
		return set_theme(name, out);
	if (str_cmp(action, "add_startup") == 0)
		return add_startup(args, out);
	if (str_cmp(action, "remove_startup") == 0)
		return remove_startup(name, out);
	strbuf_add(out, "Unknown action.");
	return false;
}

/** @}
 */
