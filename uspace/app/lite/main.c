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
 * @file Opening documents, saving and confirming changes
 */

#include <deskcfg.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <str.h>
#include <str_error.h>
#include <ui/filedialog.h>
#include <ui/msgdialog.h>
#include <vfs/vfs.h>
#include "lite.h"

static void message_button(ui_msg_dialog_t *, void *, unsigned);
static void message_close(ui_msg_dialog_t *, void *);
static void file_ok(ui_file_dialog_t *, void *, const char *);
static void file_cancel(ui_file_dialog_t *, void *);

static ui_msg_dialog_cb_t message_cb = {
	.button = message_button,
	.close = message_close
};

static ui_file_dialog_cb_t file_cb = {
	.bok = file_ok,
	.bcancel = file_cancel,
	.close = file_cancel
};

static void message(editor_t *ed, ask_t ask, const char *text)
{
	ui_msg_dialog_params_t params;
	ui_msg_dialog_t *dialog;
	errno_t rc;

	ui_msg_dialog_params_init(&params);
	params.caption = NAME;
	params.text = text;
	params.flags |= umdf_center;
	params.choice = ask == ask_error ? umdc_ok : umdc_ok_cancel;
	rc = ui_msg_dialog_create(ed->ui, &params, &dialog);
	if (rc == EOK) {
		ui_msg_dialog_set_cb(dialog, &message_cb, ed);
		ed->ask = ask;
	} else {
		window_message(ed, "Cannot open the dialog.");
	}
}

void editor_error(editor_t *ed, errno_t rc)
{
	if (rc != EOK)
		message(ed, ask_error, str_error(rc));
}

static document_t *find_document(editor_t *ed, const char *path)
{
	list_foreach(ed->view.documents, link, document_t, doc) {
		if (doc->path != NULL && str_cmp(doc->path, path) == 0)
			return doc;
	}
	return NULL;
}

static void add_document(editor_t *ed, document_t *doc)
{
	link_initialize(&doc->link);
	list_append(&doc->link, &ed->view.documents);
	ed->view.doc = doc;
}

static errno_t new_document(editor_t *ed)
{
	document_t *doc;
	errno_t rc;

	rc = document_new(&doc);
	if (rc != EOK)
		return rc;
	doc->crlf = ed->view.settings.crlf;
	doc->bom = ed->view.settings.bom;
	add_document(ed, doc);
	return EOK;
}

/** Open an absolute path. Directories select the project. */
void editor_open(editor_t *ed, const char *path)
{
	view_t *v = &ed->view;
	document_t *doc;
	vfs_stat_t stat;
	errno_t rc;

	doc = find_document(ed, path);
	if (doc != NULL) {
		v->doc = doc;
		return;
	}
	rc = vfs_stat_path(path, &stat);
	if (rc == EOK && stat.is_directory) {
		rc = project_open(&v->project, path);
		if (rc == EOK)
			v->sidebar = true;
	} else if (rc == EOK) {
		rc = document_load(path, &doc);
		if (rc == EOK) {
			add_document(ed, doc);
			return;
		}
	}
	if (rc == EINVAL)
		message(ed, ask_error, "This is not a UTF-8 text file.");
	else if (rc == ELIMIT)
		message(ed, ask_error, "This file is larger than 16 MiB.");
	else
		editor_error(ed, rc);
}

static void close_document(editor_t *ed, document_t *doc)
{
	view_t *v = &ed->view;
	link_t *sibling = list_next(&doc->link, &v->documents);

	if (sibling == NULL)
		sibling = list_prev(&doc->link, &v->documents);
	if (sibling == NULL) {
		ui_quit(ed->ui);
		return;
	}
	if (doc == v->doc)
		v->doc = list_get_instance(sibling, document_t, link);
	list_remove(&doc->link);
	ed->caption_doc = NULL;
	document_destroy(doc);
}

void editor_close(editor_t *ed, document_t *doc)
{
	if (doc->saved != doc->revision) {
		ed->view.doc = doc;
		message(ed, ask_close, "Discard changes to this document?");
	} else {
		close_document(ed, doc);
	}
}

static void quit(editor_t *ed)
{
	list_foreach(ed->view.documents, link, document_t, doc) {
		if (doc->revision != doc->saved) {
			ed->view.doc = doc;
			message(ed, ask_quit,
			    "Discard all unsaved changes and quit?");
			return;
		}
	}
	ui_quit(ed->ui);
}

static void save(editor_t *ed, const char *path, bool replace)
{
	document_t *doc = ed->view.doc;
	errno_t rc;

	if (find_document(ed, path) != NULL && find_document(ed, path) != doc) {
		message(ed, ask_error, "This file is open in another tab.");
		return;
	}
	rc = document_save(doc, path, replace);
	if (rc == EOK) {
		ed->caption_doc = NULL;
		settings_saved(ed, path);
		if (ed->view.project.root != NULL)
			(void) project_open(&ed->view.project,
			    ed->view.project.root);
	} else if (rc == EEXIST && !replace) {
		ed->target = str_dup(path);
		if (ed->target != NULL)
			message(ed, ask_replace, "Replace the existing file?");
		else
			editor_error(ed, ENOMEM);
	} else {
		editor_error(ed, rc);
	}
}

static void message_button(ui_msg_dialog_t *dialog, void *arg, unsigned button)
{
	editor_t *ed = arg;
	ask_t ask = ed->ask;
	char *path = ed->target;

	ed->target = NULL;
	ed->ask = ask_none;
	ui_msg_dialog_destroy(dialog);
	if (button == 0) {
		if (ask == ask_replace)
			save(ed, path, true);
		else if (ask == ask_close)
			close_document(ed, ed->view.doc);
		else if (ask == ask_quit)
			ui_quit(ed->ui);
	}
	free(path);
	window_update(ed, true);
}

static void message_close(ui_msg_dialog_t *dialog, void *arg)
{
	message_button(dialog, arg, 1);
}

static void file_cancel(ui_file_dialog_t *dialog, void *arg)
{
	editor_t *ed = arg;

	ed->ask = ask_none;
	ui_file_dialog_destroy(dialog);
}

static void file_ok(ui_file_dialog_t *dialog, void *arg, const char *name)
{
	editor_t *ed = arg;
	bool writing = ed->ask == ask_save;
	char *path = vfs_absolutize(name, NULL);
	const char *base;

	file_cancel(dialog, arg);
	if (*name == '\0' || path == NULL) {
		free(path);
		editor_error(ed, EINVAL);
		return;
	}

	base = str_rchr(path, '/');
	if (writing && ed->view.settings.extension &&
	    str_chr(base != NULL ? base + 1 : path, '.') == NULL) {
		char *extended;

		if (asprintf(&extended, "%s.txt", path) < 0) {
			free(path);
			editor_error(ed, ENOMEM);
			return;
		}
		free(path);
		path = extended;
	}
	if (writing)
		save(ed, path, false);
	else
		editor_open(ed, path);
	free(path);
	window_update(ed, true);
}

static char *parent_dir(const char *path)
{
	const char *slash = str_rchr(path, '/');

	return slash == NULL || slash == path ? str_dup("/") :
	    str_ndup(path, slash - path);
}

static void file_dialog(editor_t *ed, bool writing)
{
	document_t *doc = ed->view.doc;
	ui_file_dialog_params_t params;
	ui_file_dialog_t *dialog;
	errno_t rc;

	if (doc->path != NULL) {
		char *dir = parent_dir(doc->path);

		if (dir != NULL)
			(void) vfs_cwd_set(dir);
		free(dir);
	} else if (ed->view.project.root != NULL) {
		(void) vfs_cwd_set(ed->view.project.root);
	} else {
		char *dir = deskcfg_documents();

		if (dir != NULL)
			(void) vfs_cwd_set(dir);
		free(dir);
	}
	ui_file_dialog_params_init(&params);
	params.caption = writing ? "Save As" : "Open";
	if (writing && doc->path != NULL)
		params.ifname = document_name(doc);
	rc = ui_file_dialog_create(ed->ui, &params, &dialog);
	if (rc != EOK) {
		editor_error(ed, rc);
		return;
	}
	ui_file_dialog_set_cb(dialog, &file_cb, ed);
	ed->ask = writing ? ask_save : ask_open;
}

void editor_file_command(editor_t *ed, command_t cmd)
{
	document_t *doc = ed->view.doc;

	switch (cmd) {
	case cmd_new:
		editor_error(ed, new_document(ed));
		break;
	case cmd_open:
		file_dialog(ed, false);
		break;
	case cmd_save:
		if (doc->path != NULL) {
			save(ed, doc->path, true);
			break;
		}
		/* Fall through */
	case cmd_save_as:
		file_dialog(ed, true);
		break;
	case cmd_close:
		editor_close(ed, doc);
		break;
	case cmd_settings:
		editor_error(ed, settings_open(ed));
		break;
	case cmd_quit:
		quit(ed);
		break;
	default:
		break;
	}
}

static void start(editor_t *ed, int argc, char **argv, bool again)
{
	view_t *v = &ed->view;
	char *root;
	int i;

	if (again)
		restart_open(ed, argc, argv);
	for (i = 0; !again && i < argc && ed->ask == ask_none; i++) {
		char *path = vfs_absolutize(argv[i], NULL);

		if (path != NULL)
			editor_open(ed, path);
		else
			editor_error(ed, ENOMEM);
		free(path);
	}
	if (v->project.root == NULL) {
		root = v->doc->path != NULL ? parent_dir(v->doc->path) :
		    vfs_absolutize(".", NULL);
		if (root != NULL)
			(void) project_open(&v->project, root);
		free(root);
	}
	if (list_count(&v->documents) > 1) {
		document_t *blank = list_get_instance(list_first(&v->documents),
		    document_t, link);

		close_document(ed, blank);
		if (!again) {
			v->doc = list_get_instance(list_first(&v->documents),
			    document_t, link);
		}
	}
	window_update(ed, true);
}

int main(int argc, char **argv)
{
	static editor_t ed;
	const char *display = UI_DISPLAY_DEFAULT;
	view_t *v = &ed.view;
	bool again = false;
	int first = 1;
	errno_t rc;

	if (argc > 2 && str_cmp(argv[1], "-d") == 0) {
		display = argv[2];
		first = 3;
	} else if (argc > 1 && str_cmp(argv[1], "-R") == 0) {
		/* The workspace is being restored */
		again = true;
		first = 2;
	} else if (argc > 1 && argv[1][0] == '-') {
		printf("Usage: lite [-d display] [directory] [file ...]\n");
		return 1;
	}

	rc = ui_create(display, &ed.ui);
	if (rc != EOK || ui_is_textmode(ed.ui)) {
		printf(NAME " needs a graphical display.\n");
		if (rc == EOK)
			ui_destroy(ed.ui);
		return 1;
	}
	list_initialize(&v->documents);
	settings_load(&v->settings);
	v->numbers = v->settings.numbers;
	v->status = v->settings.status;
	v->wrap = v->settings.wrap;
	v->hover = -1;
	ui_lock(ed.ui);
	rc = new_document(&ed);
	if (rc == EOK)
		rc = window_create(&ed);
	if (rc == EOK)
		start(&ed, argc - first, argv + first, again);
	ui_unlock(ed.ui);
	if (rc == EOK) {
		port_commands(&ed);
		restart_start(&ed);
		ui_run(ed.ui);
	} else {
		printf(NAME ": %s.\n", str_error(rc));
	}

	window_destroy(&ed);
	ui_destroy(ed.ui);
	project_close(&v->project);
	while (!list_empty(&v->documents)) {
		link_t *link = list_first(&v->documents);

		list_remove(link);
		document_destroy(list_get_instance(link, document_t, link));
	}
	free(ed.needle);
	free(ed.target);
	return rc == EOK ? 0 : 1;
}

/** @}
 */
