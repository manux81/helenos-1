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

/** @addtogroup preview
 * @{
 */
/**
 * @file Commands and dialogs
 */

#include <clipboard.h>
#include <errno.h>
#include <fibril.h>
#include <macros.h>
#include <mem.h>
#include <stdio.h>
#include <stdlib.h>
#include <str.h>
#include <str_error.h>
#include <task.h>
#include <ui/list.h>
#include <vfs/vfs.h>
#include <vgfx/fix.h>
#include "preview.h"

#define LUA "/app/lua"
#define IMAGE_LAB "/usr/share/lua/image-lab.lua"

enum {
	/** Resolution of exported pages */
	export_dpi = 150,
	export_quality = 92,
	path_size = 1024
};

static const int zooms[] = {
	10, 25, 33, 50, 67, 75, 90, 100, 110, 125, 150, 175, 200, 250, 300, 400,
	600, 800, 1200, 1600
};

static void file_ok(ui_file_dialog_t *, void *, const char *);
static void file_cancel(ui_file_dialog_t *, void *);
static void prompt_ok(ui_prompt_dialog_t *, void *, const char *);
static void prompt_cancel(ui_prompt_dialog_t *, void *);
static void message_button(ui_msg_dialog_t *, void *, unsigned);
static void message_close(ui_msg_dialog_t *, void *);
static void select_ok(ui_select_dialog_t *, void *, void *);
static void select_cancel(ui_select_dialog_t *, void *);
static void print_done(print_dialog_t *, void *, bool);
static void write_target(app_t *, document_t *);

static ui_file_dialog_cb_t file_cb = {
	.bok = file_ok,
	.bcancel = file_cancel,
	.close = file_cancel
};

static ui_prompt_dialog_cb_t prompt_cb = {
	.bok = prompt_ok,
	.bcancel = prompt_cancel,
	.close = prompt_cancel
};

static ui_msg_dialog_cb_t message_cb = {
	.button = message_button,
	.close = message_close
};

static ui_select_dialog_cb_t select_cb = {
	.bok = select_ok,
	.bcancel = select_cancel,
	.close = select_cancel
};

static print_dialog_cb_t print_cb = {
	.done = print_done
};

/*
 * Dialogs
 */

/** End the current question.
 *
 * @return What it was
 */
static ask_t end_ask(app_t *app, document_t **document)
{
	ask_t ask = app->ask;

	*document = app->ask_document;
	app->ask = ask_none;
	app->ask_document = NULL;
	clear_status(app);
	return ask;
}

/** Start dialogs in the directory of the current document. */
static void set_directory(app_t *app)
{
	char path[path_size];
	char *slash;

	if (app->current == NULL)
		return;
	str_cpy(path, sizeof(path), app->current->path);
	slash = str_rchr(path, '/');
	if (slash == NULL)
		return;
	slash[slash == path ? 1 : 0] = '\0';
	(void) vfs_cwd_set(path);
}

/** Ask the user.
 *
 * @param text Initial text or a message
 */
void ask_for(app_t *app, ask_t ask, document_t *document, const char *text)
{
	ui_file_dialog_params_t file;
	ui_prompt_dialog_params_t prompt;
	ui_msg_dialog_params_t message;
	ui_select_dialog_params_t select;
	errno_t rc = EOK;

	if (app->ask != ask_none)
		return;
	ui_prompt_dialog_params_init(&prompt);
	prompt.itext = text;

	switch (ask) {
	case ask_open:
	case ask_save:
	case ask_export:
	case ask_extract_file:
		set_directory(app);
		ui_file_dialog_params_init(&file);
		file.caption = ask == ask_open ? "Open" : ask == ask_export ?
		    "Export (.pdf .png .jpg .bmp .tif)" : "Save As";
		file.ifname = text;
		rc = ui_file_dialog_create(app->ui, &file, &app->file_dialog);
		if (rc == EOK)
			ui_file_dialog_set_cb(app->file_dialog, &file_cb, app);
		break;
	case ask_password:
		prompt.caption = "Protected document";
		prompt.prompt = "Password:";
		break;
	case ask_page:
		prompt.caption = "Go to page";
		prompt.prompt = "Number of the page:";
		break;
	case ask_extract:
		prompt.caption = "Extract pages";
		prompt.prompt = "Pages, for example 1-3, 7:";
		break;
	case ask_note:
		prompt.caption = "Add text";
		prompt.prompt = "Text:";
		break;
	case ask_close:
	case ask_quit:
	case ask_message:
	case ask_replace:
		ui_msg_dialog_params_init(&message);
		message.caption = NAME;
		message.text = text;
		message.choice = ask == ask_message ? umdc_ok :
		    umdc_ok_cancel;
		message.flags |= umdf_center;
		rc = ui_msg_dialog_create(app->ui, &message, &app->message);
		if (rc == EOK)
			ui_msg_dialog_set_cb(app->message, &message_cb, app);
		break;
	case ask_recent:
		ui_select_dialog_params_init(&select);
		select.caption = "Open Recent";
		select.prompt = "Recently opened files:";
		select.flags |= usdf_center;
		rc = ui_select_dialog_create(app->ui, &select, &app->select);
		if (rc != EOK)
			break;
		for (size_t i = 0; i < app->nrecent; i++) {
			ui_list_entry_attr_t attr = {
				.caption = app->recent[i],
				.arg = app->recent[i]
			};

			(void) ui_select_dialog_append(app->select, &attr);
		}
		ui_select_dialog_set_cb(app->select, &select_cb, app);
		(void) ui_select_dialog_paint(app->select);
		break;
	default:
		return;
	}
	if (ask == ask_password || ask == ask_page || ask == ask_extract ||
	    ask == ask_note) {
		rc = ui_prompt_dialog_create(app->ui, &prompt, &app->prompt);
		if (rc == EOK)
			ui_prompt_dialog_set_cb(app->prompt, &prompt_cb, app);
	}
	if (rc != EOK) {
		set_status(app, "Not enough memory.");
		return;
	}
	app->ask = ask;
	app->ask_document = document;
}

static void select_ok(ui_select_dialog_t *dialog, void *arg, void *earg)
{
	app_t *app = (app_t *) arg;
	document_t *document;
	/* The list can change when the file is opened */
	char *path = earg != NULL ? str_dup((char *) earg) : NULL;

	ui_select_dialog_destroy(dialog);
	(void) end_ask(app, &document);
	if (path != NULL)
		command_open(app, path, SIZE_MAX);
	free(path);
}

static void select_cancel(ui_select_dialog_t *dialog, void *arg)
{
	document_t *document;

	ui_select_dialog_destroy(dialog);
	(void) end_ask((app_t *) arg, &document);
}

/*
 * Closing
 */

static void close_document(app_t *app, document_t *document)
{
	link_t *next = list_next(&document->link, &app->documents);

	if (next == NULL)
		next = list_prev(&document->link, &app->documents);
	if (app->current == document)
		app->current = next != NULL ? list_get_instance(next,
		    document_t, link) : NULL;
	document_close(document);
	app->drag = drag_none;
	app->hover = -1;
	clear_status(app);
	window_caption(app);
	command_update(app);
	/* The list of documents is smaller */
	window_update(app);
	if (app->current != NULL)
		document_wake(app->current);
}

static void message_button(ui_msg_dialog_t *dialog, void *arg, unsigned button)
{
	app_t *app = (app_t *) arg;
	document_t *document;
	ask_t ask;

	ui_msg_dialog_destroy(dialog);
	ask = end_ask(app, &document);
	if (button != 0) {
		free(app->target);
		app->target = NULL;
		return;
	}
	if (ask == ask_close)
		close_document(app, document);
	else if (ask == ask_quit)
		ui_quit(app->ui);
	else if (ask == ask_replace)
		write_target(app, document);
}

static void message_close(ui_msg_dialog_t *dialog, void *arg)
{
	message_button(dialog, arg, 1);
}

/*
 * Writing
 */

/** Get all pages of the edited document. */
static preview_write_page_t *get_pages(const document_t *document)
{
	const model_t *model = document->model;
	preview_write_page_t *pages = calloc(model->npages,
	    sizeof(preview_write_page_t));

	for (size_t i = 0; pages != NULL && i < model->npages; i++) {
		pages[i].page = model->pages[i].source;
		pages[i].rotate = model->pages[i].rotate;
	}
	return pages;
}

/** Start writing of a file.
 *
 * @param pages Pages, the function takes them
 */
static void start_write(document_t *document, preview_write_page_t *pages,
    size_t count, preview_format_t format, const char *path, bool complete)
{
	op_t op = {
		.kind = op_write,
		.params = {
			.format = format,
			.dpi = export_dpi,
			.quality = export_quality
		},
		.pages = pages,
		.count = count,
		.path = str_dup(path),
		.complete = complete
	};

	if (pages == NULL || op.path == NULL) {
		free(pages);
		free(op.path);
		set_status(document->app, "Not enough memory.");
		return;
	}
	document_start(document, &op);
}

/** Write to the chosen file. */
static void write_target(app_t *app, document_t *document)
{
	preview_format_t format = preview_format_by_name(app->target);
	bool same = (format == preview_format_pdf) == (document->kind ==
	    preview_kind_pdf);
	preview_write_page_t *pages;
	size_t count = document->model->npages;
	bool complete = false;

	if (app->target_kind == ask_extract_file) {
		count = app->nextract;
		pages = calloc(count, sizeof(preview_write_page_t));
		for (size_t i = 0; pages != NULL && i < count; i++) {
			const page_t *page =
			    &document->model->pages[app->extract[i]];

			pages[i].page = page->source;
			pages[i].rotate = page->rotate;
		}
	} else {
		pages = get_pages(document);
	}
	if (app->target_kind == ask_save && same && (count == 1 ||
	    format == preview_format_pdf)) {
		char *path = str_dup(app->target);

		/* The document continues in the new file */
		if (path != NULL) {
			free(document->path);
			document->path = path;
			complete = true;
			recent_add(app, path);
		}
	}
	start_write(document, pages, count, format, app->target, complete);
	free(app->target);
	app->target = NULL;
	window_caption(app);
	tools_paint(app);
}

/** Find out if the chosen file exists. */
static errno_t check_target(void *arg)
{
	document_t *document = (document_t *) arg;
	app_t *app = document->app;
	vfs_stat_t stat;
	errno_t rc;

	rc = vfs_stat_path(app->target, &stat);
	ui_lock(app->ui);
	(void) end_ask(app, &document);
	if (rc != EOK) {
		write_target(app, document);
	} else if (!stat.is_file) {
		set_status(app, "%s is a directory.", app->target);
		free(app->target);
		app->target = NULL;
	} else {
		char text[256];
		const char *name = str_rchr(app->target, '/');

		snprintf(text, sizeof(text), "Replace the existing file %s?",
		    name != NULL ? name + 1 : app->target);
		ask_for(app, ask_replace, document, text);
	}
	ui_unlock(app->ui);
	return EOK;
}

static const char *extension(preview_kind_t kind, ask_t ask)
{
	return (kind == preview_kind_pdf) == (ask != ask_export) ? ".pdf" :
	    ".png";
}

/** Process name of a new file. */
static void file_chosen(app_t *app, ask_t ask, document_t *document,
    const char *path)
{
	char *target;
	fid_t fibril;

	if (preview_format_by_name(path) == preview_format_same) {
		if (asprintf(&target, "%s%s", path, extension(document->kind,
		    ask == ask_export ? ask_export : ask_save)) < 0)
			target = NULL;
	} else {
		target = str_dup(path);
	}
	if (target == NULL)
		return;
	free(app->target);
	app->target = target;
	app->target_kind = ask;
	/* The disk can be slow, nothing else is possible until it answers */
	app->ask = ask_replace;
	app->ask_document = document;
	fibril = fibril_create(check_target, document);
	if (fibril != 0) {
		fibril_add_ready(fibril);
	} else {
		app->ask = ask_none;
		set_status(app, "Not enough memory.");
	}
}

static void file_ok(ui_file_dialog_t *dialog, void *arg, const char *path)
{
	app_t *app = (app_t *) arg;
	char *copy = vfs_absolutize(path, NULL);
	document_t *document;
	ask_t ask;

	ui_file_dialog_destroy(dialog);
	ask = end_ask(app, &document);
	if (copy == NULL)
		return;
	if (ask == ask_open)
		command_open(app, copy, SIZE_MAX);
	else
		file_chosen(app, ask, document, copy);
	free(copy);
}

static void file_cancel(ui_file_dialog_t *dialog, void *arg)
{
	document_t *document;

	ui_file_dialog_destroy(dialog);
	(void) end_ask((app_t *) arg, &document);
}

/** Make name of a new file next to the original.
 *
 * @param add Text after the name
 * @param ext Extension or @c NULL to keep the original one
 */
static void new_name(const document_t *document, const char *add,
    const char *ext, char *path, size_t size)
{
	const char *dot = str_rchr(document->path, '.');

	if (dot == NULL || str_chr(dot, '/') != NULL)
		dot = document->path + str_size(document->path);
	snprintf(path, size, "%.*s%s%s", (int) (dot - document->path),
	    document->path, add, ext != NULL ? ext : dot);
}

static void save(app_t *app, document_t *document)
{
	preview_format_t format = preview_format_by_name(document->path);
	char path[path_size];

	if (!document_modified(document)) {
		set_status(app, "Nothing has changed.");
		return;
	}
	if (format == preview_format_same || (document->kind ==
	    preview_kind_picture && document->model->npages > 1)) {
		/* This format cannot be written */
		new_name(document, "", document->kind == preview_kind_pdf ?
		    ".pdf" : ".png", path, sizeof(path));
		ask_for(app, ask_save, document, path);
		return;
	}
	start_write(document, get_pages(document), document->model->npages,
	    format, document->path, true);
}

/** Read list of pages such as "1-3, 7". */
static bool parse_pages(app_t *app, const char *text, size_t count)
{
	size_t *list = NULL;
	size_t n = 0;

	while (*text != '\0') {
		uint64_t first, last;
		const char *end;

		if (*text == ' ' || *text == ',') {
			text++;
			continue;
		}
		if (str_uint64_t(text, &end, 10, false, &first) != EOK)
			break;
		last = first;
		text = end;
		while (*text == ' ')
			text++;
		if (*text == '-') {
			text++;
			while (*text == ' ')
				text++;
			if (str_uint64_t(text, &end, 10, false, &last) != EOK)
				last = count;
			else
				text = end;
		}
		if (first < 1 || last > count || first > last ||
		    n + last - first >= 100000)
			break;
		for (uint64_t i = first; i <= last; i++) {
			size_t *nlist = realloc(list, (n + 1) *
			    sizeof(size_t));

			if (nlist == NULL)
				break;
			list = nlist;
			list[n++] = i - 1;
		}
	}
	if (*text != '\0' || n == 0) {
		free(list);
		return false;
	}
	free(app->extract);
	app->extract = list;
	app->nextract = n;
	return true;
}

static void add_text_note(app_t *app, document_t *document, const char *text)
{
	const preview_page_t *size = preview_doc_page(document->doc,
	    app->note_source);
	const double font = 13;
	vgfx_point_t points[2];
	double width = text_width(font, false, text) + 6;

	if (text[0] == '\0')
		return;
	points[0].x = app->note_x * vgfx_fix_one;
	points[0].y = (app->note_y - font * 0.7) * vgfx_fix_one;
	points[1].x = min(app->note_x + width, max(size->width,
	    app->note_x + 20)) * vgfx_fix_one;
	points[1].y = (app->note_y + font * 0.7) * vgfx_fix_one;
	if (edit_add_note(document, app->note_source, pdf_note_text,
	    app->note_color, points, 2, text, font) != EOK)
		set_status(app, "Text can be added only to PDF documents.");
}

static void prompt_ok(ui_prompt_dialog_t *dialog, void *arg, const char *text)
{
	app_t *app = (app_t *) arg;
	char *copy = str_dup(text);
	char path[path_size];
	document_t *document;
	uint64_t page;
	ask_t ask;

	ui_prompt_dialog_destroy(dialog);
	ask = end_ask(app, &document);
	if (copy == NULL)
		return;
	switch (ask) {
	case ask_password:
		document_retry(document, copy);
		window_paint(app);
		break;
	case ask_page:
		if (str_uint64_t(copy, NULL, 10, true, &page) == EOK &&
		    page > 0)
			view_go(app, page - 1);
		else
			set_status(app, "It is not a number of a page.");
		break;
	case ask_extract:
		if (parse_pages(app, copy, document->model->npages)) {
			new_name(document, "-pages", document->kind ==
			    preview_kind_pdf ? ".pdf" : ".png", path,
			    sizeof(path));
			ask_for(app, ask_extract_file, document, path);
		} else {
			set_status(app, "There are pages from 1 to %zu.",
			    document->model->npages);
		}
		break;
	case ask_note:
		add_text_note(app, document, copy);
		break;
	default:
		break;
	}
	memset(copy, 0, str_size(copy));
	free(copy);
}

static void prompt_cancel(ui_prompt_dialog_t *dialog, void *arg)
{
	document_t *document;

	ui_prompt_dialog_destroy(dialog);
	(void) end_ask((app_t *) arg, &document);
}

/*
 * Printing
 */

static errno_t print_layout(void *arg, const doc_setup_t *setup, doc_t **rdoc)
{
	(void) setup;
	/* Pages are fitted to the paper by the dialog */
	*rdoc = doc_ref((doc_t *) arg);
	return EOK;
}

static void print_done(print_dialog_t *dialog, void *arg, bool done)
{
	app_t *app = (app_t *) arg;

	print_dialog_destroy(dialog);
	app->print = NULL;
	doc_destroy(app->print_doc);
	app->print_doc = NULL;
	set_status(app, "%s", done ? "The document was sent." : "");
}

/** Show dialog for printing.
 *
 * @param doc Drawing of the pages, the function takes it
 */
void print_show(document_t *document, doc_t *doc)
{
	app_t *app = document->app;
	print_source_t source = {
		.title = document_name(document),
		.layout = print_layout,
		.arg = doc
	};
	vgfx_fix_t w, h;
	doc_setup_t setup;

	if (app->print != NULL) {
		doc_destroy(doc);
		return;
	}
	doc_setup_init(&setup);
	doc_page_size(doc, 0, &w, &h);
	setup.landscape = w > h;
	if (print_dialog_create(app->ui, &source, &setup, &app->print) !=
	    EOK) {
		app->print = NULL;
		doc_destroy(doc);
		set_status(app, "The print dialog cannot be shown.");
		return;
	}
	app->print_doc = doc;
	print_dialog_set_cb(app->print, &print_cb, app);
}

/*
 * Commands
 */

/** Find out what is possible now. */
bool command_enabled(const app_t *app, command_t cmd)
{
	const document_t *document = app->current;
	bool ready = document != NULL && document->state == doc_ready;
	bool pdf = ready && document->kind == preview_kind_pdf;
	bool more = ready && document->model->npages > 1;

	switch (cmd) {
	case cmd_open:
	case cmd_quit:
	case cmd_sidebar:
		return true;
	case cmd_recent:
		return app->nrecent > 0;
	case cmd_close:
		return document != NULL;
	case cmd_tab_next:
		return list_count(&app->documents) > 1;
	case cmd_undo:
		return ready && document->nundo > 0;
	case cmd_redo:
		return ready && document->nredo > 0;
	case cmd_copy:
		return ready && document->selected;
	case cmd_select_all:
	case cmd_tool_highlight:
	case cmd_tool_underline:
	case cmd_tool_text:
	case cmd_tool_box:
	case cmd_tool_ink:
	case cmd_side_outline:
	case cmd_find:
	case cmd_find_next:
	case cmd_find_prev:
		return pdf;
	case cmd_delete:
		return ready && document->sel_note != SIZE_MAX;
	case cmd_page_up:
	case cmd_page_down:
	case cmd_page_delete:
	case cmd_extract:
		return more;
	case cmd_edit:
		return ready && !pdf && !more && document->path != NULL;
	case cmd_crop:
		return ready && !pdf && !more && document->area_selected;
	case cmd_uncrop:
		return ready && !pdf && document->model->crop[2] > 0;
	default:
		return ready;
	}
}

/** Update state of menus. */
void command_update(app_t *app)
{
	for (int i = 0; i < cmd_count; i++) {
		if (app->entries[i] != NULL)
			ui_menu_entry_set_disabled(app->entries[i],
			    !command_enabled(app, i));
	}
}

/** Show file, it is opened unless it already is.
 *
 * @param path Absolute path
 * @param page Page from zero or @c SIZE_MAX
 */
void command_open(app_t *app, const char *path, size_t page)
{
	document_t *found = NULL;

	list_foreach(app->documents, link, document_t, document) {
		if (str_cmp(document->path, path) == 0)
			found = document;
	}
	if (found != NULL) {
		app->current = found;
		if (found->state == doc_loading)
			found->first_page = page;
		else if (page != SIZE_MAX)
			view_go(app, page);
	} else {
		found = document_open(app, path, page);
		if (found == NULL) {
			set_status(app, "Not enough memory.");
			return;
		}
		app->current = found;
	}
	app->drag = drag_none;
	app->hover = -1;
	clear_status(app);
	window_caption(app);
	command_update(app);
	window_update(app);
	document_wake(found);
}

/** File was opened or it was not possible. */
void document_loaded(document_t *document)
{
	app_t *app = document->app;

	if (document->closed)
		return;
	if (document->state == doc_failed) {
		if (document->error == EPERM && document ==
		    app->current)
			ask_for(app, ask_password, document, "");
	} else {
		recent_add(app, document->path);
		if (document->kind == preview_kind_picture)
			document->mode = zoom_page;
		if (document->first_page != SIZE_MAX)
			document->page = min(document->first_page,
			    document->model->npages - 1);
	}
	command_update(app);
	if (document != app->current)
		return;
	if (document->state == doc_ready && document->page > 0)
		view_go(app, document->page);
	window_paint(app);
}

static void copy_text(app_t *app, document_t *document)
{
	const page_t *page = &document->model->pages[document->sel_page];
	const pdf_text_t *text = document_text(document, page->source);
	char *str;

	if (!document->selected || text == NULL)
		return;
	str = pdf_text_str(text, document->sel_start, document->sel_end);
	if (str != NULL && clipboard_put_str(str) == EOK)
		set_status(app, "The text was copied.");
	else
		set_status(app, "The text was not copied.");
	free(str);
}

static void zoom_step(app_t *app, document_t *document, int dir)
{
	const int count = sizeof(zooms) / sizeof(zooms[0]);
	int i;

	if (dir > 0) {
		i = 0;
		while (i < count - 1 && zooms[i] <= document->zoom + 0.5)
			i++;
	} else {
		i = count - 1;
		while (i > 0 && zooms[i] >= document->zoom - 0.5)
			i--;
	}
	view_zoom(app, zoom_fixed, zooms[i]);
}

static void rotate_page(app_t *app, document_t *document, int angle)
{
	model_t *model = edit_begin(document);
	page_t *page;

	if (model == NULL)
		return;
	page = &model->pages[document->page];
	page->rotate = (page->rotate + angle + 360) % 360;
	edit_done(document);
	if (document->mode != zoom_fixed)
		view_zoom(app, document->mode, 0);
}

static void swap_page(app_t *app, document_t *document, int dir)
{
	size_t from = document->page;
	size_t to = from + dir;
	model_t *model;
	page_t page;

	if (to >= document->model->npages)
		return;
	model = edit_begin(document);
	if (model == NULL)
		return;
	page = model->pages[from];
	model->pages[from] = model->pages[to];
	model->pages[to] = page;
	edit_done(document);
	view_go(app, to);
}

static void delete_page(app_t *app, document_t *document)
{
	model_t *model;

	if (!edit_can_pages(document))
		return;
	model = edit_begin(document);
	if (model == NULL)
		return;
	model->npages--;
	memmove(&model->pages[document->page], &model->pages[document->page +
	    1], (model->npages - document->page) * sizeof(page_t));
	edit_done(document);
	set_status(app, "The page was deleted, it can be undone.");
}

static void delete_note(document_t *document)
{
	size_t index = document->sel_note;
	model_t *model;

	if (index >= document->model->nnotes)
		return;
	model = edit_begin(document);
	if (model == NULL)
		return;
	free(model->notes[index].note.points);
	free(model->notes[index].note.text);
	model->nnotes--;
	memmove(&model->notes[index], &model->notes[index + 1],
	    (model->nnotes - index) * sizeof(note_t));
	edit_done(document);
}

static void close_command(app_t *app, document_t *document)
{
	char text[200];

	if (document->busy) {
		set_status(app, "The document is being saved.");
		return;
	}
	if (!document_modified(document)) {
		close_document(app, document);
		return;
	}
	snprintf(text, sizeof(text), "Close %s without saving the changes?",
	    document_name(document));
	ask_for(app, ask_close, document, text);
}

static void quit_command(app_t *app)
{
	size_t count = 0;

	list_foreach(app->documents, link, document_t, document) {
		if (document->busy) {
			set_status(app, "A document is being saved.");
			return;
		}
		if (document_modified(document))
			count++;
	}
	if (count == 0)
		ui_quit(app->ui);
	else
		ask_for(app, ask_quit, NULL, "There are changes that were not "
		    "saved. Exit without saving them?");
}

/** Change between window and full screen. The window cannot be destroyed by
 * its own event.
 */
static errno_t switch_fibril(void *arg)
{
	app_t *app = (app_t *) arg;

	ui_lock(app->ui);
	window_destroy(app);
	app->full = !app->full;
	app->drag = drag_none;
	app->hover = -1;
	if (window_create(app) != EOK) {
		/* There is nothing that could be shown */
		ui_quit(app->ui);
	} else if (app->current != NULL) {
		view_go(app, app->current->page);
	}
	app->switching = false;
	ui_unlock(app->ui);
	return EOK;
}

static void switch_command(app_t *app)
{
	fid_t fibril;

	if (app->switching)
		return;
	fibril = fibril_create(switch_fibril, app);
	if (fibril == 0)
		return;
	app->switching = true;
	fibril_add_ready(fibril);
}

static void next_document(app_t *app)
{
	link_t *next;

	if (app->current == NULL)
		return;
	next = list_next(&app->current->link, &app->documents);
	if (next == NULL)
		next = list_first(&app->documents);
	app->current = list_get_instance(next, document_t, link);
	window_caption(app);
	command_update(app);
	document_wake(app->current);
	window_paint(app);
}

static void set_side(app_t *app, bool side, side_mode_t mode)
{
	app->side = side;
	app->side_mode = mode;
	if (app->current != NULL)
		app->current->layout_valid = false;
	window_update(app);
	side_show_page(app);
}

static void select_all(app_t *app, document_t *document)
{
	const page_t *page = &document->model->pages[document->page];
	const pdf_text_t *text = document_text(document, page->source);

	if (text == NULL || text->count == 0)
		return;
	document->selected = true;
	document->sel_page = document->page;
	document->sel_start = 0;
	document->sel_end = text->count;
	command_update(app);
	view_paint(app);
}

/** Do what the user wants. */
void command(app_t *app, command_t cmd)
{
	document_t *document = app->current;
	char path[path_size];

	if (app->ask != ask_none || app->print != NULL || app->window == NULL ||
	    !command_enabled(app, cmd))
		return;
	clear_status(app);

	switch (cmd) {
	case cmd_open:
		if (document != NULL) {
			const char *name = document_name(document);

			str_cpy(path, min(sizeof(path), (size_t) (name -
			    document->path) + 1), document->path);
		} else {
			path[0] = '\0';
		}
		ask_for(app, ask_open, NULL, path);
		break;
	case cmd_recent:
		ask_for(app, ask_recent, NULL, "");
		break;
	case cmd_close:
		close_command(app, document);
		break;
	case cmd_quit:
		quit_command(app);
		break;
	case cmd_save:
		save(app, document);
		break;
	case cmd_save_as:
		ask_for(app, ask_save, document, document->path);
		break;
	case cmd_export:
		new_name(document, "", extension(document->kind, ask_export),
		    path, sizeof(path));
		ask_for(app, ask_export, document, path);
		break;
	case cmd_edit:
		(void) task_spawnl(NULL, NULL, LUA, LUA, "-g", IMAGE_LAB,
		    document->path, NULL);
		break;
	case cmd_print:
	{
		op_t op = {
			.kind = op_print,
			.pages = get_pages(document),
			.count = document->model->npages
		};

		if (op.pages != NULL)
			document_start(document, &op);
		break;
	}
	case cmd_undo:
	case cmd_redo:
		(void) edit_undo(document, cmd == cmd_redo);
		break;
	case cmd_copy:
		copy_text(app, document);
		break;
	case cmd_select_all:
		select_all(app, document);
		break;
	case cmd_find:
		if (app->search == NULL)
			break;
		if (!app->side)
			set_side(app, true, app->side_mode);
		app->search_active = true;
		side_paint(app);
		ui_entry_activate(app->search);
		ui_entry_seek_start(app->search, false);
		ui_entry_seek_end(app->search, true);
		break;
	case cmd_find_next:
	case cmd_find_prev:
		search_next(document, cmd == cmd_find_next ? 1 : -1);
		break;
	case cmd_delete:
		delete_note(document);
		break;
	case cmd_zoom_in:
	case cmd_zoom_out:
		zoom_step(app, document, cmd == cmd_zoom_in ? 1 : -1);
		break;
	case cmd_zoom_100:
		view_zoom(app, zoom_fixed, 100);
		break;
	case cmd_fit_page:
		view_zoom(app, zoom_page, 0);
		break;
	case cmd_fit_width:
		view_zoom(app, zoom_width, 0);
		break;
	case cmd_sidebar:
		set_side(app, !app->side, app->side_mode);
		break;
	case cmd_side_pages:
		set_side(app, true, side_pages);
		break;
	case cmd_side_outline:
		set_side(app, true, side_outline);
		break;
	case cmd_side_info:
		set_side(app, true, side_info);
		break;
	case cmd_full_screen:
		switch_command(app);
		break;
	case cmd_page_prev:
		if (document->page > 0)
			view_go(app, document->page - 1);
		break;
	case cmd_page_next:
		view_go(app, document->page + 1);
		break;
	case cmd_page_first:
		view_go(app, 0);
		break;
	case cmd_page_last:
		view_go(app, document->model->npages - 1);
		break;
	case cmd_page_go:
		ask_for(app, ask_page, document, "");
		break;
	case cmd_tab_next:
		next_document(app);
		break;
	case cmd_rotate_left:
	case cmd_rotate_right:
		rotate_page(app, document, cmd == cmd_rotate_right ? 90 :
		    270);
		break;
	case cmd_page_up:
	case cmd_page_down:
		swap_page(app, document, cmd == cmd_page_down ? 1 : -1);
		break;
	case cmd_page_delete:
		delete_page(app, document);
		break;
	case cmd_extract:
		ask_for(app, ask_extract, document, "");
		break;
	case cmd_crop:
		(void) edit_crop(document, document->area);
		break;
	case cmd_uncrop:
		(void) edit_crop(document, NULL);
		break;
	default:
		if (cmd >= cmd_tool_select && cmd <= cmd_tool_ink) {
			app->tool = tool_select + (cmd - cmd_tool_select);
			tools_paint(app);
		}
	}
}

/** @}
 */
