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

/** @addtogroup libport
 * @{
 */
/**
 * @file Running applications
 *
 * Menus of all applications are in the display server, therefore they can be
 * used also in those which do not know anything about ports.
 */

#include <inttypes.h>
#include <loc.h>
#include <mem.h>
#include <port.h>
#include <stats.h>
#include <stdio.h>
#include <stdlib.h>
#include <str.h>
#include <types/display/wndparams.h>
#include <wndmgt.h>
#include "../private/port.h"

#define MENU "menu"

/** Item of a menu */
typedef struct {
	char *menu;
	char *text;
	unsigned number;
	bool disabled;
} item_t;

/** Text which is being made */
typedef struct {
	char *str;
	size_t size;
	bool failed;
} text_t;

static bool has_port(task_id_t task)
{
	char name[40];
	service_id_t sid;

	(void) snprintf(name, sizeof(name), PORT_SERVICE, task);
	return loc_service_get_id(name, &sid, 0) == EOK;
}

/** Find an application in the list or add it. */
static port_app_t *get_app(port_app_t **apps, size_t *count, task_id_t task)
{
	port_app_t *app;

	for (size_t i = 0; i < *count; i++) {
		if ((*apps)[i].task == task)
			return &(*apps)[i];
	}
	app = realloc(*apps, (*count + 1) * sizeof(port_app_t));
	if (app == NULL)
		return NULL;
	*apps = app;
	app += (*count)++;
	memset(app, 0, sizeof(*app));
	app->task = task;
	app->port = has_port(task);
	return app;
}

/** Add a window to the list of applications. */
static errno_t add_window(wndmgt_t *wndmgt, sysarg_t id, port_app_t **apps,
    size_t *count)
{
	wndmgt_window_info_t *info;
	port_app_t *app;
	char *menu = NULL;

	/* It could be closed meanwhile */
	if (wndmgt_get_window_info(wndmgt, id, &info) != EOK)
		return EOK;
	if ((info->flags & (wndf_popup | wndf_system | wndf_avoid)) != 0 ||
	    info->task_id == task_get_id()) {
		wndmgt_free_window_info(info);
		return EOK;
	}
	app = get_app(apps, count, info->task_id);
	if (app != NULL) {
		if (wndmgt_get_window_menu(wndmgt, id, &menu) != EOK)
			menu = NULL;
		if (menu != NULL && menu[0] != '\0')
			app->menu = id;
		/* Others are usually dialogs, they are newer */
		if (app->window == 0 || id < app->window) {
			app->window = id;
			str_cpy(app->name, sizeof(app->name),
			    info->caption);
		}
		free(menu);
	}
	wndmgt_free_window_info(info);
	return app != NULL ? EOK : ENOMEM;
}

/** Get applications with windows.
 *
 * @param rapps Place to store new array
 * @param rcount Place to store their number
 * @return EOK on success or an error code
 */
errno_t port_list(port_app_t **rapps, size_t *rcount)
{
	wndmgt_window_list_t *list;
	wndmgt_t *wndmgt;
	errno_t rc;

	*rapps = NULL;
	*rcount = 0;
	rc = wndmgt_open(NULL, NULL, NULL, &wndmgt);
	if (rc != EOK)
		return rc;
	rc = wndmgt_get_window_list(wndmgt, &list);
	if (rc == EOK) {
		for (size_t i = 0; rc == EOK && i < list->nwindows; i++) {
			rc = add_window(wndmgt, list->windows[i], rapps,
			    rcount);
		}
		wndmgt_free_window_list(list);
	}
	wndmgt_close(wndmgt);
	if (rc != EOK) {
		free(*rapps);
		*rapps = NULL;
		*rcount = 0;
	}
	return rc;
}

/** Find text regardless of upper and lower case. */
static bool contains(const char *text, const char *what)
{
	size_t len = str_length(what);

	for (; *text != '\0'; text++) {
		if (str_lcasecmp(text, what, len) == 0)
			return true;
	}
	return false;
}

/** Find a running application.
 *
 * @param name Its number, name or a part of the name
 * @param rapp Place to store it
 * @param problem Place to store new string with an explanation or @c NULL
 * @return EOK on success, ENOENT if it is not running, ELIMIT if there are
 *         more of them or an error code
 */
errno_t port_find(const char *name, port_app_t *rapp, char **problem)
{
	port_app_t *apps;
	size_t count;
	/* Applications whose name contains it or is the same */
	size_t similar = 0;
	size_t same = 0;
	errno_t rc = port_list(&apps, &count);

	*problem = NULL;
	if (rc != EOK)
		return rc;
	for (size_t i = 0; i < count && name[0] != '\0'; i++) {
		char number[24];

		(void) snprintf(number, sizeof(number), "%" PRIu64,
		    apps[i].task);
		if (str_cmp(number, name) == 0) {
			*rapp = apps[i];
			same = 1;
			break;
		}
		if (str_casecmp(apps[i].name, name) == 0) {
			*rapp = apps[i];
			same++;
		} else if (contains(apps[i].name, name)) {
			if (same == 0)
				*rapp = apps[i];
			similar++;
		}
	}
	free(apps);
	if (same == 1 || (same == 0 && similar == 1))
		return EOK;
	rc = same + similar == 0 ? ENOENT : ELIMIT;
	if (asprintf(problem, rc == ENOENT ? "%s is not running." :
	    "There are more applications with name %s, use the number.",
	    name) < 0)
		*problem = NULL;
	return rc;
}

/** Take the next part of a text. */
static char *next_part(char **text, char end)
{
	char *part = *text;
	char *pos = str_chr(part, end);

	if (pos != NULL)
		*pos++ = '\0';
	else
		pos = part + str_size(part);
	*text = pos;
	return part;
}

/** Get the menu and call a function for all items.
 *
 * @param app Application
 * @param func Function, it returns @c true to stop
 * @param arg Its argument
 * @return EOK on success or an error code
 */
static errno_t walk_menu(const port_app_t *app, bool (*func)(void *,
    const item_t *), void *arg)
{
	item_t item = { .menu = NULL };
	wndmgt_t *wndmgt;
	char *menu;
	char *text;
	errno_t rc;

	if (app->menu == 0)
		return ENOENT;
	rc = wndmgt_open(NULL, NULL, NULL, &wndmgt);
	if (rc != EOK)
		return rc;
	rc = wndmgt_get_window_menu(wndmgt, app->menu, &menu);
	wndmgt_close(wndmgt);
	if (rc != EOK)
		return rc;

	/* See display_window_set_menu() */
	text = menu;
	while (*text != '\0') {
		char *line = next_part(&text, '\n');
		char *flags;

		if (*line == '=') {
			item.menu = line + 1;
			continue;
		}
		item.number++;
		if (item.menu == NULL || str_cmp(line, "-") == 0)
			continue;
		flags = next_part(&line, '\t');
		/* Icon and shortcut */
		(void) next_part(&line, '\t');
		(void) next_part(&line, '\t');
		item.text = line;
		item.disabled = str_chr(flags, 'd') != NULL;
		if (func(arg, &item))
			break;
	}
	free(menu);
	return EOK;
}

static void add(text_t *text, const char *str)
{
	size_t len = str_size(str);
	char *bigger = realloc(text->str, text->size + len + 1);

	if (bigger == NULL) {
		text->failed = true;
		return;
	}
	text->str = bigger;
	memcpy(bigger + text->size, str, len + 1);
	text->size += len;
}

static bool describe_item(void *arg, const item_t *item)
{
	text_t *text = arg;

	if (!item->disabled) {
		add(text, " ");
		add(text, item->menu);
		add(text, " > ");
		add(text, item->text);
		add(text, ";");
	}
	return false;
}

/** Get commands of an application.
 *
 * @param app Application
 * @param ranswer Place to store new string, see port.h
 * @return EOK on success, EPERM if it cannot be controlled or an error code
 */
errno_t port_describe(const port_app_t *app, char **ranswer)
{
	const port_request_t request = { .command = PORT_DESCRIBE };
	text_t text = { NULL };
	char *answer = NULL;
	errno_t rc = ENOENT;

	add(&text, "");
	if (app->port) {
		rc = port_call(app->task, &request, &answer);
		if (rc == EOK && answer != NULL)
			add(&text, answer);
		free(answer);
	}
	if (rc != EPERM && app->menu != 0) {
		add(&text, "change\t" MENU "\titem\tChoose an item of the "
		    "menu:");
		rc = walk_menu(app, describe_item, &text);
		add(&text, "\n");
	}
	if (rc == EOK && text.failed)
		rc = ENOMEM;
	if (rc != EOK) {
		free(text.str);
		return rc;
	}
	*ranswer = text.str;
	return EOK;
}

/** Find out if the application says that a command changes nothing. */
bool port_is_read(const port_app_t *app, const char *command)
{
	bool res = false;
	char *answer;
	char *text;

	if (str_cmp(command, MENU) == 0 || port_describe(app, &answer) != EOK)
		return false;
	text = answer;
	while (*text != '\0') {
		char *line = next_part(&text, '\n');
		char *kind = next_part(&line, '\t');

		if (str_cmp(next_part(&line, '\t'), command) == 0)
			res = str_cmp(kind, "read") == 0;
	}
	free(answer);
	return res;
}

/** What is searched in the menu */
typedef struct {
	const char *name;
	unsigned number;
	bool disabled;
} wanted_t;

static bool find_item(void *arg, const item_t *item)
{
	wanted_t *wanted = arg;
	char path[300];

	(void) snprintf(path, sizeof(path), "%s > %s", item->menu, item->text);
	if (str_casecmp(path, wanted->name) != 0 &&
	    str_casecmp(item->text, wanted->name) != 0)
		return false;
	wanted->number = item->number;
	wanted->disabled = item->disabled;
	return true;
}

/** Choose an item in the menu. */
static errno_t run_menu(const port_app_t *app, const port_request_t *request,
    char **ranswer)
{
	wanted_t wanted = { .name = port_get(request, "item") };
	wndmgt_t *wndmgt;
	char *commands;
	errno_t rc;

	if (wanted.name == NULL) {
		*ranswer = str_dup("Argument item is missing.");
		return EINVAL;
	}
	/* The application can refuse it */
	rc = port_describe(app, &commands);
	if (rc != EOK)
		return rc;
	free(commands);
	rc = walk_menu(app, find_item, &wanted);
	if (rc != EOK)
		return rc;
	if (wanted.number == 0 || wanted.disabled) {
		*ranswer = str_dup(wanted.disabled ?
		    "This item is disabled now." :
		    "There is no such item in the menu.");
		return ENOENT;
	}
	rc = wndmgt_open(NULL, NULL, NULL, &wndmgt);
	if (rc != EOK)
		return rc;
	rc = wndmgt_select_menu(wndmgt, app->menu, wanted.number);
	wndmgt_close(wndmgt);
	if (rc == EOK) {
		*ranswer = str_dup("The item was chosen. The application does "
		    "not say what it has done.");
	}
	return rc;
}

/** Do a command in an application.
 *
 * @param app Application
 * @param request Command
 * @param ranswer Place to store new string, it can be @c NULL
 * @return EOK on success or an error code
 */
errno_t port_run(const port_app_t *app, const port_request_t *request,
    char **ranswer)
{
	*ranswer = NULL;
	if (str_cmp(request->command, MENU) == 0)
		return run_menu(app, request, ranswer);
	if (!app->port) {
		*ranswer = str_dup("There is no such command.");
		return ENOENT;
	}
	return port_call(app->task, request, ranswer);
}

/** @}
 */
