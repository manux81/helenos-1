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

/** @addtogroup libui
 * @{
 */
/**
 * @file Port of applications
 *
 * Controls of every application are available to agents and other programs by
 * its port without any work in the application, see port.h. The application
 * can add commands of its own.
 */

#include <errno.h>
#include <macros.h>
#include <mem.h>
#include <port.h>
#include <stdio.h>
#include <stdlib.h>
#include <str.h>
#include <ui/checkbox.h>
#include <ui/command.h>
#include <ui/entry.h>
#include <ui/filelist.h>
#include <ui/list.h>
#include <ui/pbutton.h>
#include <ui/rbutton.h>
#include <ui/ui.h>
#include <ui/window.h>
#include "../private/checkbox.h"
#include "../private/control.h"
#include "../private/entry.h"
#include "../private/filelist.h"
#include "../private/fixed.h"
#include "../private/label.h"
#include "../private/list.h"
#include "../private/pbutton.h"
#include "../private/port.h"
#include "../private/rbutton.h"
#include "../private/tab.h"
#include "../private/tabset.h"
#include "../private/ui.h"
#include "../private/wdecor.h"
#include "../private/window.h"

/** Longest list in the description of windows */
#define MAX_ITEMS 200

typedef enum {
	k_button,
	k_check,
	k_entry,
	k_radio,
	k_tab,
	k_item,
	k_label,
	k_count
} kind_t;

static const char *const kind_names[] = {
	[k_button] = "button",
	[k_check] = "check",
	[k_entry] = "field",
	[k_radio] = "choice",
	[k_tab] = "tab",
	[k_item] = "item",
	[k_label] = "label"
};

/** Something in a window */
typedef struct {
	kind_t kind;
	/** Its number among others of the same kind */
	unsigned number;
	/** Name for people, it can be empty */
	const char *name;
	/** Contents of a field or @c NULL */
	const char *value;
	/** It is checked or selected */
	bool on;
	ui_window_t *window;
	ui_control_t *control;
	/** Tab or item of a list */
	void *part;
} thing_t;

/** Walk through windows */
typedef struct {
	/** Function called for each thing, it returns @c true to stop */
	bool (*func)(void *, const thing_t *);
	void *arg;
	ui_window_t *window;
	/** The last label, it is usually the name of what follows */
	const char *label;
	unsigned numbers[k_count];
} walk_t;

/** Text which is being made */
typedef struct {
	char *str;
	size_t size;
	bool failed;
} text_t;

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

static bool report(walk_t *walk, thing_t *thing)
{
	thing->number = ++walk->numbers[thing->kind];
	thing->window = walk->window;
	if (thing->name == NULL)
		thing->name = "";
	return walk->func(walk->arg, thing);
}

static bool walk_list(walk_t *walk, ui_list_t *list)
{
	ui_list_entry_t *entry = ui_list_first(list);

	for (; entry != NULL; entry = ui_list_next(entry)) {
		thing_t thing = {
			.kind = k_item,
			.name = entry->caption,
			.on = entry == list->cursor,
			.control = list->control,
			.part = entry
		};

		if (report(walk, &thing))
			return true;
	}
	return false;
}

static bool walk_control(walk_t *, ui_control_t *);

static bool walk_tabs(walk_t *walk, ui_tab_set_t *tabset)
{
	list_foreach(tabset->tabs, ltabs, ui_tab_t, tab) {
		thing_t thing = {
			.kind = k_tab,
			.name = tab->caption,
			.on = tab == tabset->selected,
			.control = tabset->control,
			.part = tab
		};

		if (report(walk, &thing))
			return true;
	}
	return tabset->selected != NULL && tabset->selected->content != NULL &&
	    walk_control(walk, tabset->selected->content);
}

/** Report a control and those which are in it. */
static bool walk_control(walk_t *walk, ui_control_t *control)
{
	thing_t thing = { .control = control };
	ui_fixed_elem_t *elem;

	if (control->ops == &ui_fixed_ops) {
		for (elem = ui_fixed_first(control->ext); elem != NULL;
		    elem = ui_fixed_next(elem)) {
			if (walk_control(walk, elem->control))
				return true;
		}
		return false;
	} else if (control->ops == &ui_tab_set_ops) {
		return walk_tabs(walk, control->ext);
	} else if (control->ops == &ui_list_ctl_ops) {
		return walk_list(walk, control->ext);
	} else if (control->ops == &ui_file_list_ctl_ops) {
		ui_file_list_t *files = control->ext;

		return walk_list(walk, files->list);
	} else if (control->ops == &ui_pbutton_ops) {
		thing.kind = k_button;
		thing.name = ((ui_pbutton_t *) control->ext)->caption;
	} else if (control->ops == &ui_checkbox_ops) {
		ui_checkbox_t *check = control->ext;

		thing.kind = k_check;
		thing.name = check->caption;
		thing.on = check->checked;
	} else if (control->ops == &ui_rbutton_ops) {
		ui_rbutton_t *radio = control->ext;

		thing.kind = k_radio;
		thing.name = radio->caption;
		thing.on = radio->group->selected == radio;
	} else if (control->ops == &ui_entry_ops) {
		ui_entry_t *entry = control->ext;

		thing.kind = k_entry;
		thing.name = entry->hint != NULL ? entry->hint : walk->label;
		thing.value = entry->text;
	} else if (control->ops == &ui_label_ops) {
		thing.kind = k_label;
		thing.name = ((struct ui_label *) control->ext)->text;
		walk->label = thing.name;
	} else {
		return false;
	}
	return report(walk, &thing);
}

/** Call a function for everything in all windows. */
static void walk_windows(ui_t *ui, bool (*func)(void *, const thing_t *),
    void *arg)
{
	walk_t walk = { .func = func, .arg = arg };

	list_foreach(ui->windows, lwindows, ui_window_t, window) {
		walk.window = window;
		walk.label = NULL;
		if (window->control != NULL &&
		    walk_control(&walk, window->control))
			return;
	}
}

/** Description of windows which is being made */
typedef struct {
	text_t text;
	ui_window_t *window;
	unsigned items;
} state_t;

static bool add_thing(void *arg, const thing_t *thing)
{
	state_t *state = arg;
	char number[24];

	if (thing->window != state->window) {
		state->window = thing->window;
		state->items = 0;
		add(&state->text, "Window \"");
		add(&state->text, thing->window->wdecor->caption);
		add(&state->text, "\"\n");
	}
	if (thing->kind == k_item && ++state->items > MAX_ITEMS) {
		if (state->items == MAX_ITEMS + 1)
			add(&state->text, "  ...\n");
		return false;
	}
	(void) snprintf(number, sizeof(number), "  %s %u",
	    kind_names[thing->kind], thing->number);
	add(&state->text, number);
	if (thing->name[0] != '\0') {
		add(&state->text, " \"");
		add(&state->text, thing->name);
		add(&state->text, "\"");
	}
	if (thing->value != NULL) {
		add(&state->text, " = \"");
		add(&state->text, thing->value);
		add(&state->text, "\"");
	}
	if (thing->on) {
		add(&state->text, thing->kind == k_check ? " = on" :
		    " (selected)");
	} else if (thing->kind == k_check) {
		add(&state->text, " = off");
	}
	add(&state->text, "\n");
	return false;
}

static errno_t cmd_state(void *arg, const port_request_t *request,
    char **answer)
{
	state_t state = { .window = NULL };

	add(&state.text, "");
	walk_windows(arg, add_thing, &state);
	if (state.text.failed) {
		free(state.text.str);
		return ENOMEM;
	}
	/* Without the last end of line */
	if (state.text.size > 0)
		state.text.str[state.text.size - 1] = '\0';
	*answer = state.text.str;
	return EOK;
}

/** What is being searched */
typedef struct {
	const char *name;
	/** Bits of allowed kinds */
	unsigned kinds;
	thing_t thing;
	bool found;
} find_t;

static bool compare(void *arg, const thing_t *thing)
{
	find_t *find = arg;
	char number[24];

	if ((find->kinds & (1 << thing->kind)) == 0)
		return false;
	(void) snprintf(number, sizeof(number), "%s %u",
	    kind_names[thing->kind], thing->number);
	if (str_casecmp(find->name, number) != 0 &&
	    str_casecmp(find->name, thing->name) != 0)
		return false;
	find->thing = *thing;
	find->found = true;
	return true;
}

/** Find what a command should be done with.
 *
 * @param ui User interface
 * @param request Command
 * @param arg Name of its argument
 * @param kinds Bits of allowed kinds
 * @param find Place to store what was found
 * @param answer Place to store explanation of a problem
 */
static errno_t find_thing(ui_t *ui, const port_request_t *request,
    const char *arg, unsigned kinds, find_t *find, char **answer)
{
	find->name = port_get(request, arg);
	find->kinds = kinds;
	find->found = false;
	if (find->name == NULL) {
		if (asprintf(answer, "Argument %s is missing.", arg) < 0)
			*answer = NULL;
		return EINVAL;
	}
	walk_windows(ui, compare, find);
	if (!find->found) {
		if (asprintf(answer, "There is no %s in the windows, see "
		    "command state.", find->name) < 0)
			*answer = NULL;
		return ENOENT;
	}
	return EOK;
}

/** Paint a window if it still exists. */
static void paint(ui_t *ui, ui_window_t *what)
{
	list_foreach(ui->windows, lwindows, ui_window_t, window) {
		if (window == what) {
			(void) ui_window_paint(window);
			break;
		}
	}
}

static errno_t cmd_press(void *arg, const port_request_t *request,
    char **answer)
{
	find_t find;
	errno_t rc = find_thing(arg, request, "button", 1 << k_button, &find,
	    answer);

	if (rc != EOK)
		return rc;
	ui_pbutton_clicked(find.thing.control->ext);
	paint(arg, find.thing.window);
	return cmd_state(arg, request, answer);
}

static errno_t cmd_set(void *arg, const port_request_t *request, char **answer)
{
	const char *value = port_get(request, "value");
	find_t find;
	errno_t rc = find_thing(arg, request, "control", 1 << k_entry |
	    1 << k_check, &find, answer);

	if (rc != EOK)
		return rc;
	if (value == NULL) {
		*answer = str_dup("Argument value is missing.");
		return EINVAL;
	}
	if (find.thing.kind == k_entry) {
		ui_entry_t *entry = find.thing.control->ext;

		if (entry->read_only) {
			*answer = str_dup("This field cannot be changed.");
			return EPERM;
		}
		rc = ui_entry_set_text(entry, value);
	} else {
		ui_checkbox_t *check = find.thing.control->ext;
		bool on = str_cmp(value, "on") == 0;

		if (!on && str_cmp(value, "off") != 0) {
			*answer = str_dup("The value can be on or off.");
			return EINVAL;
		}
		if (check->checked != on) {
			ui_checkbox_set_checked(check, on);
			ui_checkbox_switched(check);
		}
	}
	paint(arg, find.thing.window);
	return rc == EOK ? cmd_state(arg, request, answer) : rc;
}

static errno_t cmd_select(void *arg, const port_request_t *request,
    char **answer)
{
	find_t find;
	ui_control_t *control;
	errno_t rc = find_thing(arg, request, "item", 1 << k_item |
	    1 << k_tab | 1 << k_radio, &find, answer);

	if (rc != EOK)
		return rc;
	control = find.thing.control;
	if (find.thing.kind == k_tab) {
		ui_tab_set_select(control->ext, find.thing.part);
	} else if (find.thing.kind == k_radio) {
		ui_rbutton_select(control->ext);
	} else {
		ui_list_entry_t *entry = find.thing.part;

		ui_list_set_cursor(entry->list, entry);
		ui_list_selected(entry);
	}
	paint(arg, find.thing.window);
	return cmd_state(arg, request, answer);
}

/** Get rectangle of a control in its window. */
static bool control_rect(const thing_t *thing, gfx_rect_t *rect)
{
	void *ext = thing->control->ext;

	switch (thing->kind) {
	case k_button:
		*rect = ((ui_pbutton_t *) ext)->rect;
		return true;
	case k_check:
		*rect = ((ui_checkbox_t *) ext)->rect;
		return true;
	case k_entry:
		*rect = ((ui_entry_t *) ext)->rect;
		return true;
	case k_radio:
		*rect = ((ui_rbutton_t *) ext)->rect;
		return true;
	case k_label:
		*rect = ((struct ui_label *) ext)->rect;
		return true;
	case k_item:
		/* The whole list */
		*rect = ((ui_list_entry_t *) thing->part)->list->rect;
		return thing->number == 1;
	default:
		return false;
	}
}

/** Add a line about a part of a window, see command parts.
 *
 * @param text Text for the answer or @c NULL, it can move
 * @param rect Rectangle in the window
 * @param name Name for people
 * @param value Value which it shows or an empty string
 * @return New text or @c NULL if there is no memory
 */
char *ui_port_add_part(char *text, const gfx_rect_t *rect, const char *name,
    const char *value)
{
	char *bigger;

	if (asprintf(&bigger, "%s%d\t%d\t%d\t%d\t%s\t%s\n", text != NULL ?
	    text : "", (int) rect->p0.x, (int) rect->p0.y,
	    (int) (rect->p1.x - rect->p0.x), (int) (rect->p1.y - rect->p0.y),
	    name, value) < 0)
		bigger = NULL;
	free(text);
	return bigger;
}

/** Add a line about a window, its parts follow. */
char *ui_port_add_window(char *text, ui_window_t *window)
{
	char *bigger;

	if (asprintf(&bigger, "%sWindow\t%s\n", text != NULL ? text : "",
	    window->wdecor->caption) < 0)
		bigger = NULL;
	free(text);
	return bigger;
}

/** Description of parts which is being made */
typedef struct {
	char *text;
	ui_window_t *window;
} parts_t;

static bool add_part(void *arg, const thing_t *thing)
{
	parts_t *parts = arg;
	gfx_rect_t rect;

	if (!control_rect(thing, &rect))
		return false;
	if (thing->window != parts->window) {
		parts->window = thing->window;
		parts->text = ui_port_add_window(parts->text, thing->window);
	}
	parts->text = ui_port_add_part(parts->text, &rect, thing->kind ==
	    k_item ? "List" : thing->name, thing->value != NULL ?
	    thing->value : thing->kind == k_label ? thing->name :
	    thing->kind == k_check ? thing->on ? "on" : "off" : "");
	return false;
}

static errno_t cmd_parts(void *arg, const port_request_t *request,
    char **answer)
{
	parts_t parts = { NULL };

	walk_windows(arg, add_part, &parts);
	*answer = parts.text;
	return EOK;
}

/** Commands of all applications */
static const ui_command_t common[] = {
	{
		.name = "state",
		.args = "",
		.text = "Get everything in windows of the application and "
		    "values of controls",
		.read = true,
		.run = cmd_state
	},
	{
		.name = "parts",
		.args = "",
		.text = "Get x, y, width, height, name and value of parts of "
		    "windows",
		.read = true,
		.run = cmd_parts
	},
	{
		.name = "press",
		.args = "button",
		.text = "Press a button, by its name or for example "
		    "button 2",
		.run = cmd_press
	},
	{
		.name = "set",
		.args = "control,value",
		.text = "Write to a field, or switch a check on or "
		    "off",
		.run = cmd_set
	},
	{
		.name = "select",
		.args = "item",
		.text = "Select a tab, a choice or open an item of a list",
		.run = cmd_select
	}
};

static void describe(text_t *text, const ui_command_t *commands, size_t count)
{
	for (size_t i = 0; i < count; i++) {
		add(text, commands[i].read ? "read\t" : "change\t");
		add(text, commands[i].name);
		add(text, "\t");
		add(text, commands[i].args);
		add(text, "\t");
		add(text, commands[i].text);
		add(text, "\n");
	}
}

static const ui_command_t *find_command(const ui_command_t *commands,
    size_t count, const char *name)
{
	for (size_t i = 0; i < count; i++) {
		if (str_cmp(commands[i].name, name) == 0)
			return &commands[i];
	}
	return NULL;
}

/** Do a command from another program. */
static errno_t handle(void *arg, const port_request_t *request, char **answer)
{
	ui_t *ui = arg;
	const ui_command_t *command;
	void *carg = ui->commands_arg;
	errno_t rc;

	if (str_cmp(request->command, PORT_DESCRIBE) == 0) {
		text_t text = { NULL };

		describe(&text, ui->commands, ui->ncommands);
		describe(&text, common, ARRAY_SIZE(common));
		if (text.failed) {
			free(text.str);
			return ENOMEM;
		}
		*answer = text.str;
		return EOK;
	}

	command = find_command(ui->commands, ui->ncommands, request->command);
	if (command == NULL) {
		command = find_command(common, ARRAY_SIZE(common),
		    request->command);
		carg = ui;
	}
	if (command == NULL) {
		*answer = str_dup("There is no such command.");
		return ENOENT;
	}
	ui_lock(ui);
	rc = command->run(carg, request, answer);
	ui_unlock(ui);
	return rc;
}

/** Offer commands of the application to agents and other programs.
 *
 * It must be called before ui_run().
 *
 * @param ui User interface
 * @param commands Commands
 * @param count Their number
 * @param arg Argument of their functions
 */
void ui_set_commands(ui_t *ui, const ui_command_t *commands, size_t count,
    void *arg)
{
	ui->commands = commands;
	ui->ncommands = count;
	ui->commands_arg = arg;
}

/** Open the port of the application. */
void ui_port_start(ui_t *ui)
{
	/* The application works also without it */
	if (ui->display != NULL)
		(void) port_start(handle, ui);
}

/** @}
 */
