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
 * @file Menu actions, keyboard shortcuts and filtering
 */

#include <clipboard.h>
#include <macros.h>
#include <mem.h>
#include <stdlib.h>
#include <str.h>
#include <ui/menudd.h>
#include <ui/menuentry.h>
#include <vfs/vfs.h>
#include "lite.h"

/** Menus, shortcut handling and command search share the same definitions. */
typedef struct {
	const char *menu;
	const char *name;
	const char *shortcut;
	keycode_t key;
	unsigned mods;
} binding_t;

static const binding_t commands[cmd_count] = {
	[cmd_new] = { "~F~ile", "New Document", "Ctrl+N", KC_N, KM_CTRL },
	[cmd_open] = { NULL, "Open...", "Ctrl+O", KC_O, KM_CTRL },
	[cmd_folder] = { NULL, "Open Folder...", "Ctrl+Shift+O", KC_O,
	    KM_CTRL | KM_SHIFT },
	[cmd_save] = { NULL, "Save", "Ctrl+S", KC_S, KM_CTRL },
	[cmd_save_as] = { NULL, "Save As...", "Ctrl+Shift+S", KC_S,
	    KM_CTRL | KM_SHIFT },
	[cmd_close] = { NULL, "Close Tab", "Ctrl+W", KC_W, KM_CTRL },
	[cmd_settings] = { NULL, "Settings...", "Ctrl+,", KC_COMMA, KM_CTRL },
	[cmd_quit] = { NULL, "Quit", "Ctrl+Q", KC_Q, KM_CTRL },
	[cmd_undo] = { "~E~dit", "Undo", "Ctrl+Z", KC_Z, KM_CTRL },
	[cmd_redo] = { NULL, "Redo", "Ctrl+Shift+Z", KC_Z,
	    KM_CTRL | KM_SHIFT },
	[cmd_cut] = { NULL, "Cut", "Ctrl+X", KC_X, KM_CTRL },
	[cmd_copy] = { NULL, "Copy", "Ctrl+C", KC_C, KM_CTRL },
	[cmd_paste] = { NULL, "Paste", "Ctrl+V", KC_V, KM_CTRL },
	[cmd_all] = { NULL, "Select All", "Ctrl+A", KC_A, KM_CTRL },
	[cmd_find] = { "~S~earch", "Find...", "Ctrl+F", KC_F, KM_CTRL },
	[cmd_next] = { NULL, "Find Next", "F3", KC_F3, 0 },
	[cmd_previous] = { NULL, "Find Previous", "Shift+F3", KC_F3, KM_SHIFT },
	[cmd_replace] = { NULL, "Replace All...", "Ctrl+H", KC_H, KM_CTRL },
	[cmd_line] = { NULL, "Go to Line...", "Ctrl+G", KC_G, KM_CTRL },
	[cmd_files] = { NULL, "Find File...", "Ctrl+P", KC_P, KM_CTRL },
	[cmd_commands] = { NULL, "Commands...", "Ctrl+Shift+P", KC_P,
	    KM_CTRL | KM_SHIFT },
	[cmd_sidebar] = { "~V~iew", "Toggle Project", "Ctrl+B", KC_B, KM_CTRL },
	[cmd_refresh] = { NULL, "Refresh Project", "F5", KC_F5, 0 },
	[cmd_wrap] = { NULL, "Toggle Line Wrap", "Alt+Z", KC_Z, KM_ALT },
	[cmd_numbers] = { NULL, "Toggle Line Numbers", "F9", KC_F9, 0 },
	[cmd_status] = { NULL, "Toggle Status Bar", "F8", KC_F8, 0 },
	[cmd_tab_next] = { NULL, "Next Tab", "Ctrl+Tab", KC_TAB, KM_CTRL },
	[cmd_tab_prev] = { NULL, "Previous Tab", "Ctrl+Shift+Tab", KC_TAB,
	    KM_CTRL | KM_SHIFT }
};

static editor_t *menu_editor;

static void menu_selected(ui_menu_entry_t *entry, void *arg)
{
	editor_t *ed = menu_editor;

	if (ed->ask == ask_none) {
		editor_panel(ed, panel_none);
		editor_command(ed, (command_t) (uintptr_t) arg);
		window_update(ed, true);
	}
}

errno_t editor_menus(editor_t *ed)
{
	ui_menu_t *menu = NULL;
	errno_t rc;

	menu_editor = ed;
	rc = ui_menu_bar_create(ed->ui, ed->window, &ed->menu);
	if (rc != EOK)
		return rc;
	ui_window_add(ed->window, ui_menu_bar_ctl(ed->menu));
	for (size_t i = 0; i < cmd_count; i++) {
		const binding_t *cmd = &commands[i];
		ui_menu_entry_t *entry;

		if (cmd->menu != NULL)
			rc = ui_menu_dd_create(ed->menu, cmd->menu, NULL, &menu);
		if (rc == EOK)
			rc = ui_menu_entry_create(menu, cmd->name, cmd->shortcut,
			    &entry);
		if (rc != EOK)
			return rc;
		ui_menu_entry_set_cb(entry, menu_selected, (void *) (uintptr_t) i);
	}
	return EOK;
}

bool editor_shortcut(editor_t *ed, kbd_event_t *event)
{
	unsigned mods = 0;

	if (event->mods & KM_SHIFT)
		mods |= KM_SHIFT;
	if (event->mods & KM_CTRL)
		mods |= KM_CTRL;
	if (event->mods & KM_ALT)
		mods |= KM_ALT;
	if (event->key == KC_Y && mods == KM_CTRL) {
		editor_command(ed, cmd_redo);
		return true;
	}
	for (unsigned i = 0; i < cmd_count; i++) {
		if (commands[i].key == event->key && commands[i].mods == mods) {
			editor_command(ed, i);
			return true;
		}
	}
	return false;
}

static errno_t copy_selection(document_t *doc, bool cut)
{
	size_t start = min(doc->caret, doc->anchor);
	size_t end = max(doc->caret, doc->anchor);
	char *text;
	errno_t rc;

	if (start == end)
		return EOK;
	/* str_ndup() would sanitize newlines and tabs. */
	text = malloc(end - start + 1);
	if (text == NULL)
		return ENOMEM;
	memcpy(text, doc->text + start, end - start);
	text[end - start] = '\0';
	rc = clipboard_put_str(text);
	free(text);
	if (rc == EOK && cut)
		rc = document_replace(doc, "");
	return rc;
}

static errno_t paste(document_t *doc)
{
	char *text;
	errno_t rc = clipboard_get_str(&text);

	if (rc == EOK) {
		if (text != NULL && text[0] != '\0')
			rc = document_replace(doc, text);
		free(text);
	}
	return rc;
}

static void switch_tab(view_t *v, bool next)
{
	link_t *link = next ? list_next(&v->doc->link, &v->documents) :
	    list_prev(&v->doc->link, &v->documents);

	if (link == NULL)
		link = next ? list_first(&v->documents) : list_last(&v->documents);
	v->doc = list_get_instance(link, document_t, link);
}

void editor_command(editor_t *ed, command_t cmd)
{
	view_t *v = &ed->view;
	document_t *doc = v->doc;
	errno_t rc = EOK;

	v->message = NULL;
	switch (cmd) {
	case cmd_undo:
	case cmd_redo:
		rc = document_undo(doc, cmd == cmd_redo);
		break;
	case cmd_copy:
	case cmd_cut:
		rc = copy_selection(doc, cmd == cmd_cut);
		break;
	case cmd_paste:
		rc = paste(doc);
		break;
	case cmd_all:
		document_select(doc, 0, doc->size);
		break;
	case cmd_next:
	case cmd_previous:
		if (ed->needle == NULL)
			editor_panel(ed, panel_find);
		else if (!document_find(doc, ed->needle, cmd == cmd_previous))
			v->message = "Text not found";
		break;
	case cmd_find:
		editor_panel(ed, panel_find);
		break;
	case cmd_replace:
		editor_panel(ed, panel_replace_find);
		break;
	case cmd_line:
		editor_panel(ed, panel_line);
		break;
	case cmd_folder:
		editor_panel(ed, panel_folder);
		break;
	case cmd_commands:
		editor_panel(ed, panel_commands);
		break;
	case cmd_files:
		if (v->project.root == NULL) {
			editor_panel(ed, panel_folder);
			break;
		}
		if (!v->project.indexed) {
			window_message(ed, "Reading project...");
			project_index(&v->project);
			v->message = v->project.partial ?
			    "Showing part of this project" : NULL;
		}
		editor_panel(ed, panel_files);
		break;
	case cmd_sidebar:
		if (v->project.root == NULL)
			editor_panel(ed, panel_folder);
		else
			v->sidebar = !v->sidebar;
		break;
	case cmd_refresh:
		if (v->project.root != NULL)
			rc = project_open(&v->project, v->project.root);
		break;
	case cmd_wrap:
		v->wrap = !v->wrap;
		break;
	case cmd_numbers:
		v->numbers = !v->numbers;
		break;
	case cmd_status:
		v->status = !v->status;
		break;
	case cmd_tab_next:
	case cmd_tab_prev:
		switch_tab(v, cmd == cmd_tab_next);
		break;
	default:
		editor_file_command(ed, cmd);
		break;
	}
	editor_error(ed, rc);
}

/** Insert a match into the bounded list, keeping original order on ties. */
static void add_result(view_t *v, const char *query, const char *label,
    const char *shortcut, size_t index)
{
	int score = match_score(label, query);
	size_t i = v->nresults;

	if (score < 0)
		return;
	while (i > 0 && v->results[i - 1].score < score) {
		if (i < max_results)
			v->results[i] = v->results[i - 1];
		i--;
	}
	if (i == max_results)
		return;
	v->results[i] = (result_t) { label, shortcut, index, score };
	if (v->nresults < max_results)
		v->nresults++;
}

static void filter(editor_t *ed)
{
	view_t *v = &ed->view;
	const char *query = ui_entry_get_text(ed->query);

	v->nresults = 0;
	v->selected = 0;
	if (v->panel == panel_commands) {
		for (size_t i = 0; i < cmd_count; i++)
			add_result(v, query, commands[i].name,
			    commands[i].shortcut, i);
	} else if (v->panel == panel_files) {
		project_t *p = &v->project;

		for (size_t i = 0; i < p->count; i++) {
			if (!p->items[i].directory)
				add_result(v, query, project_relative(p, i),
				    NULL, i);
		}
	}
}

void editor_panel(editor_t *ed, panel_t panel)
{
	view_t *v = &ed->view;
	const char *text = "";

	v->panel = panel;
	if (panel == panel_none) {
		ui_entry_deactivate(ed->query);
		return;
	}
	if (panel == panel_folder && v->project.root != NULL)
		text = v->project.root;
	if ((panel == panel_find || panel == panel_replace_find) &&
	    ed->needle != NULL)
		text = ed->needle;
	(void) ui_entry_set_text(ed->query, text);
	ui_entry_activate(ed->query);
	ui_entry_seek_start(ed->query, true);
	filter(ed);
}

void editor_choose(editor_t *ed)
{
	view_t *v = &ed->view;
	panel_t panel = v->panel;
	const char *query = ui_entry_get_text(ed->query);
	document_t *doc = v->doc;
	size_t line;
	char *path;
	errno_t rc;

	if ((panel == panel_files || panel == panel_commands) &&
	    v->nresults == 0)
		return;
	if (*query == '\0' && panel != panel_replace && panel != panel_files &&
	    panel != panel_commands)
		return;
	editor_panel(ed, panel_none);
	v->message = NULL;
	switch (panel) {
	case panel_commands:
		editor_command(ed, v->results[v->selected].index);
		break;
	case panel_files:
		editor_open(ed, v->project.items[v->results[v->selected].index].path);
		break;
	case panel_folder:
		path = vfs_absolutize(query, NULL);
		rc = path != NULL ? project_open(&v->project, path) : ENOMEM;
		free(path);
		if (rc == EOK)
			v->sidebar = true;
		else
			editor_error(ed, rc);
		break;
	case panel_find:
	case panel_replace_find:
		free(ed->needle);
		ed->needle = str_dup(query);
		if (ed->needle == NULL)
			editor_error(ed, ENOMEM);
		else if (panel == panel_replace_find)
			editor_panel(ed, panel_replace);
		else
			editor_command(ed, cmd_next);
		break;
	case panel_replace:
		rc = document_replace_all(doc, ed->needle, query);
		if (rc == ENOENT)
			v->message = "Text not found";
		else
			editor_error(ed, rc);
		break;
	case panel_line:
		if (str_size_t(query, NULL, 10, true, &line) != EOK ||
		    line == 0 || line > doc->count) {
			v->message = "No such line";
			break;
		}
		document_select(doc, doc->lines[line - 1].start,
		    doc->lines[line - 1].start);
		break;
	case panel_none:
		break;
	}
}

bool editor_panel_key(editor_t *ed, kbd_event_t *event)
{
	view_t *v = &ed->view;

	if (v->panel == panel_none)
		return false;
	if (event->type == KEY_PRESS && event->key == KC_ESCAPE) {
		editor_panel(ed, panel_none);
	} else if (event->type == KEY_PRESS && (event->key == KC_ENTER ||
	    event->key == KC_NENTER)) {
		editor_choose(ed);
	} else if (event->type == KEY_PRESS && event->key == KC_DOWN) {
		if (v->selected + 1 < v->nresults)
			v->selected++;
	} else if (event->type == KEY_PRESS && event->key == KC_UP) {
		if (v->selected > 0)
			v->selected--;
	} else if (event->type == KEY_PRESS && event->key == KC_A &&
	    (event->mods & KM_CTRL) != 0) {
		ui_entry_seek_end(ed->query, false);
		ui_entry_seek_start(ed->query, true);
	} else {
		(void) ui_entry_kbd_event(ed->query, event);
		if (event->type == KEY_PRESS)
			filter(ed);
	}
	return true;
}

/** @}
 */
