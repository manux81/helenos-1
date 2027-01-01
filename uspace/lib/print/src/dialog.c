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

/** @addtogroup libprint
 * @{
 */
/**
 * @file Print dialog
 */

#include <dirent.h>
#include <doc/doc.h>
#include <doc/story.h>
#include <errno.h>
#include <fibril.h>
#include <fibril_synch.h>
#include <io/kbd_event.h>
#include <io/keycode.h>
#include <print/dialog.h>
#include <print/print.h>
#include <stdio.h>
#include <stdlib.h>
#include <str.h>
#include <str_error.h>
#include <ui/choice.h>
#include <ui/entry.h>
#include <ui/filedialog.h>
#include <ui/fixed.h>
#include <ui/label.h>
#include <ui/pbutton.h>
#include <ui/ui.h>
#include <ui/window.h>
#include <vfs/vfs.h>
#include <vgfx/fix.h>
#include "../private/preview.h"

enum {
	window_w = 800,
	window_h = 590,
	area_y = 36,
	area_h = 500,
	preview_x = 12,
	preview_w = 470,
	/** Column with settings */
	set_x = 498,
	set_w = 290,
	label_w = 84,
	row_h = 32,
	control_h = 25,
	button_h = 28
};

/** Settings with a list of options */
typedef enum {
	set_printer,
	set_paper,
	set_orientation,
	set_margins,
	set_scale,
	set_pages,
	set_copies,
	set_sides,
	set_color,
	set_count
} setting_t;

typedef enum {
	btn_prev,
	btn_next,
	btn_less,
	btn_fit,
	btn_more,
	btn_cancel,
	btn_print,
	btn_count
} button_t;

struct print_dialog {
	ui_t *ui;
	ui_window_t *window;
	ui_fixed_t *fixed;
	preview_t *preview;
	ui_choice_t *choices[set_count];
	ui_entry_t *pages;
	ui_entry_t *copies;
	ui_pbutton_t *buttons[btn_count];
	ui_label_t *page_label;
	ui_label_t *status;
	ui_file_dialog_t *file_dialog;
	print_source_t source;
	char *title;
	doc_setup_t setup;
	/** Setup that was given by the program */
	doc_setup_t initial;
	/** Pages as they are going to be on paper or @c NULL */
	doc_t *sheets;
	size_t page;
	print_dialog_cb_t *cb;
	void *arg;
	/** Printing or saving is in progress */
	bool busy;
	/** File to which the document is being saved or @c NULL to print it */
	char *path;
	/** Printers, the first option of the choice is saving to a file */
	print_printer_info_t *printers;
	size_t nprinters;
	/** Printers are being loaded, the dialog must not be destroyed */
	bool loading;
	/** The dialog ended while printers were being loaded */
	bool closed;
	/** The document was printed or saved */
	bool result;
	print_params_t params;
	/** Pages to be printed */
	size_t first;
	size_t count;
};

static const int margins_mm[] = { 20, 10, 30, 0 };
/** Item of the margins which are not in the list */
enum {
	margins_own = sizeof(margins_mm) / sizeof(margins_mm[0])
};

static const int scales[] = { 100, 50, 75, 90, 125, 150 };

static void dialog_button(ui_pbutton_t *, void *);
static void dialog_selected(ui_choice_t *, void *, size_t);
static void dialog_close(ui_window_t *, void *);
static void dialog_kbd(ui_window_t *, void *, kbd_event_t *);
static void file_ok(ui_file_dialog_t *, void *, const char *);
static void file_cancel(ui_file_dialog_t *, void *);

static ui_pbutton_cb_t dialog_button_cb = {
	.clicked = dialog_button
};

static ui_choice_cb_t dialog_choice_cb = {
	.selected = dialog_selected
};

static ui_window_cb_t dialog_window_cb = {
	.close = dialog_close,
	.kbd = dialog_kbd
};

static ui_file_dialog_cb_t file_dialog_cb = {
	.bok = file_ok,
	.bcancel = file_cancel,
	.close = file_cancel
};

static void set_status(print_dialog_t *dialog, const char *text)
{
	(void) ui_label_set_text(dialog->status, text);
	(void) ui_label_paint(dialog->status);
}

/** Explain an error in words that say what can be done. */
static const char *error_text(errno_t rc)
{
	switch (rc) {
	case ENOSPC:
		return "The disk is full.";
	case ENOENT:
		return "The directory does not exist.";
	case EINVAL:
		return "Nothing fits between the margins.";
	case ELIMIT:
		return "There are too many jobs or pages.";
	default:
		return str_error(rc);
	}
}

/*
 * Pages
 */

static void show_page(print_dialog_t *dialog, bool keep)
{
	size_t count = dialog->sheets != NULL ? doc_page_count(dialog->sheets) :
	    0;
	int zoom;
	char text[80];

	if (dialog->page >= count)
		dialog->page = count > 0 ? count - 1 : 0;
	preview_set_page(dialog->preview, dialog->sheets, dialog->page, keep);
	(void) preview_paint(dialog->preview);

	zoom = preview_get_zoom(dialog->preview);
	if (count == 0)
		(void) snprintf(text, sizeof(text), "No pages");
	else if (zoom == 0)
		(void) snprintf(text, sizeof(text), "Page %zu of %zu",
		    dialog->page + 1, count);
	else
		(void) snprintf(text, sizeof(text), "Page %zu of %zu, %d%%",
		    dialog->page + 1, count, zoom);
	(void) ui_label_set_text(dialog->page_label, text);
	(void) ui_label_paint(dialog->page_label);
}

/** Divide the document again with the current setup. */
static void update_pages(print_dialog_t *dialog)
{
	doc_t *sheets = NULL;
	doc_t *doc;
	errno_t rc;

	rc = dialog->source.layout(dialog->source.arg, &dialog->setup, &doc);
	if (rc == EOK) {
		rc = doc_make_sheets(doc, &dialog->setup, &sheets);
		doc_destroy(doc);
	}

	preview_set_page(dialog->preview, NULL, 0, false);
	doc_destroy(dialog->sheets);
	dialog->sheets = sheets;
	set_status(dialog, rc == EOK ? "" : error_text(rc));
	show_page(dialog, false);
}

/** Read which pages should be printed, empty text means all of them.
 *
 * @return @c false if it is not valid
 */
static bool get_range(print_dialog_t *dialog)
{
	const char *text = ui_entry_get_text(dialog->pages);
	size_t total = doc_page_count(dialog->sheets);
	size_t num[2] = { 0, 0 };
	int part = 0;
	bool digits = false;

	dialog->first = 0;
	dialog->count = total;
	if (text[0] == '\0' || str_casecmp(text, "all") == 0)
		return true;

	for (const char *c = text; *c != '\0'; c++) {
		if (*c >= '0' && *c <= '9' && num[part] < 100000) {
			num[part] = num[part] * 10 + (*c - '0');
			digits = true;
		} else if (*c == '-' && part == 0 && digits) {
			part = 1;
			digits = false;
		} else if (*c != ' ') {
			return false;
		}
	}
	if (!digits)
		return false;
	if (part == 0)
		num[1] = num[0];
	if (num[0] == 0 || num[0] > num[1] || num[1] > total)
		return false;
	dialog->first = num[0] - 1;
	dialog->count = num[1] - num[0] + 1;
	return true;
}

/*
 * Saving
 */

/** End the dialog. It may not exist any more after this. */
static void finish(print_dialog_t *dialog, bool done)
{
	if (dialog->loading) {
		dialog->closed = true;
		dialog->result = done;
		return;
	}
	if (dialog->cb != NULL && dialog->cb->done != NULL)
		dialog->cb->done(dialog, dialog->arg, done);
}

/** Get selected printer.
 *
 * @return Printer or @c NULL if a file should be saved
 */
static const print_printer_info_t *get_printer(print_dialog_t *dialog)
{
	size_t i = ui_choice_get_selected(dialog->choices[set_printer]);

	return i > 0 && i <= dialog->nprinters ? &dialog->printers[i - 1] :
	    NULL;
}

/** Give the document to the print service. */
static errno_t submit(print_dialog_t *dialog)
{
	print_t *print;
	print_id_t id;
	errno_t rc;

	rc = print_open(&print);
	if (rc != EOK)
		return rc;
	rc = print_submit_doc(print, &dialog->params, dialog->sheets,
	    dialog->first, dialog->count, &id);
	print_close(print);
	return rc;
}

/** Work that can take long, the window still reacts. */
static errno_t save_fibril(void *arg)
{
	print_dialog_t *dialog = (print_dialog_t *) arg;
	bool file = dialog->path != NULL;
	ui_t *ui = dialog->ui;
	errno_t rc;

	if (file)
		rc = doc_export_pdf(dialog->sheets, dialog->first,
		    dialog->count, dialog->path);
	else
		rc = submit(dialog);

	ui_lock(ui);
	free(dialog->path);
	dialog->path = NULL;
	dialog->busy = false;
	if (rc != EOK) {
		char text[128];

		(void) snprintf(text, sizeof(text), "Not %s. %s",
		    file ? "saved" : "printed", !file && rc == ENOENT ?
		    "The printer is not available." : error_text(rc));
		set_status(dialog, text);
	} else {
		finish(dialog, true);
	}
	/* The dialog may not exist any more */
	ui_unlock(ui);
	return EOK;
}

/** Start saving or printing, it depends on the path. */
static void start_work(print_dialog_t *dialog)
{
	fid_t fibril;

	dialog->busy = true;
	set_status(dialog, dialog->path != NULL ? "Saving..." :
	    "Sending to the print service...");
	fibril = fibril_create(save_fibril, dialog);
	if (fibril == 0) {
		dialog->busy = false;
		set_status(dialog, "Not enough memory.");
		return;
	}
	fibril_add_ready(fibril);
}

/** Find the first volume to propose a place for the file. */
static void find_volume(char *path, size_t size)
{
	DIR *dir = opendir("/vol");
	struct dirent *entry;

	str_cpy(path, size, "/tmp");
	if (dir == NULL)
		return;
	entry = readdir(dir);
	if (entry != NULL) {
		vfs_stat_t stat;

		(void) snprintf(path, size, "/vol/%s/Documents", entry->d_name);
		(void) vfs_link_path(path, KIND_DIRECTORY, NULL);
		/* It is not possible to write to every disk */
		if (vfs_stat_path(path, &stat) != EOK)
			str_cpy(path, size, "/tmp");
	}
	closedir(dir);
}

static void ask_file(print_dialog_t *dialog)
{
	ui_file_dialog_params_t params;
	char dir[300];
	char name[80];
	char *path;
	size_t n = 0;

	/* Names are kept simple, they have to work on all file systems */
	for (const char *c = dialog->title; *c != '\0' &&
	    n < sizeof(name) - 1; c++) {
		if ((*c >= 'a' && *c <= 'z') || (*c >= 'A' && *c <= 'Z') ||
		    (*c >= '0' && *c <= '9') || *c == '-' || *c == '_')
			name[n++] = *c;
		else if (n > 0 && name[n - 1] != '-')
			name[n++] = '-';
	}
	while (n > 0 && name[n - 1] == '-')
		--n;
	name[n] = '\0';
	find_volume(dir, sizeof(dir));
	if (asprintf(&path, "%s/%s.pdf", dir, n > 0 ? name : "document") < 0)
		return;

	ui_file_dialog_params_init(&params);
	params.caption = "Save as PDF";
	params.mode = ui_fd_save;
	params.extensions = "pdf";
	params.default_extension = "pdf";
	params.ifname = path;
	if (ui_file_dialog_create(dialog->ui, &params, &dialog->file_dialog) ==
	    EOK)
		ui_file_dialog_set_cb(dialog->file_dialog, &file_dialog_cb,
		    dialog);
	free(path);
}

static void file_ok(ui_file_dialog_t *fdialog, void *arg, const char *path)
{
	print_dialog_t *dialog = (print_dialog_t *) arg;

	dialog->path = str_dup(path);
	ui_file_dialog_destroy(fdialog);
	dialog->file_dialog = NULL;
	if (dialog->path != NULL)
		start_work(dialog);
}

static void file_cancel(ui_file_dialog_t *fdialog, void *arg)
{
	print_dialog_t *dialog = (print_dialog_t *) arg;

	ui_file_dialog_destroy(fdialog);
	dialog->file_dialog = NULL;
}

/** Read parameters of the job.
 *
 * @return Explanation why it is not possible or @c NULL
 */
static const char *get_params(print_dialog_t *dialog,
    const print_printer_info_t *printer)
{
	print_params_t *params = &dialog->params;
	const char *text = ui_entry_get_text(dialog->copies);
	char *end;
	unsigned long copies = strtoul(text, &end, 10);

	print_params_init(params, dialog->title);
	params->printer = printer->id;
	params->sides = (print_sides_t)
	    ui_choice_get_selected(dialog->choices[set_sides]);
	params->mono = ui_choice_get_selected(dialog->choices[set_color]) != 0;
	params->copies = copies;

	if (text[0] < '0' || text[0] > '9' || *end != '\0' || copies < 1 ||
	    copies > print_copies_max)
		return "Copies have to be a number from 1 to 99.";
	if (!printer->known)
		return NULL;
	if (params->sides != print_one_side && !printer->duplex)
		return "This printer uses only one side.";
	if (printer->papers != 0 && (printer->papers &
	    (1U << dialog->setup.paper)) == 0)
		return "This printer does not have such paper.";
	return NULL;
}

/** The main button was pressed. */
static void start(print_dialog_t *dialog)
{
	const print_printer_info_t *printer = get_printer(dialog);
	const char *error;

	if (dialog->busy || dialog->closed || dialog->file_dialog != NULL ||
	    dialog->sheets == NULL)
		return;
	if (!get_range(dialog)) {
		set_status(dialog, "Pages have to be like 2 or 1-3.");
		return;
	}
	if (printer == NULL) {
		set_status(dialog, "");
		ask_file(dialog);
		return;
	}
	error = get_params(dialog, printer);
	if (error != NULL)
		set_status(dialog, error);
	else
		start_work(dialog);
}

/** Show state of the selected printer. */
static void show_printer(print_dialog_t *dialog)
{
	const print_printer_info_t *printer = get_printer(dialog);
	char text[print_message_size + 40];

	(void) ui_pbutton_set_caption(dialog->buttons[btn_print],
	    printer != NULL ? "Print" : "Save...");
	(void) ui_pbutton_paint(dialog->buttons[btn_print]);
	text[0] = '\0';
	if (printer != NULL && printer->state != print_printer_unknown) {
		(void) snprintf(text, sizeof(text), "%s%s%s",
		    print_printer_state_name(printer->state),
		    printer->message[0] != '\0' ? ". " : "", printer->message);
	}
	set_status(dialog, text);
}

/** Get printers from the print service, it can be busy. */
static errno_t load_fibril(void *arg)
{
	print_dialog_t *dialog = (print_dialog_t *) arg;
	ui_t *ui = dialog->ui;
	print_printer_info_t *printers = NULL;
	ui_choice_t *choice;
	size_t count = 0;
	print_t *print;

	if (print_open(&print) == EOK) {
		if (print_get_printers(print, &printers, &count) != EOK)
			count = 0;
		print_close(print);
	}

	ui_lock(ui);
	dialog->loading = false;
	if (dialog->closed) {
		free(printers);
		finish(dialog, dialog->result);
		ui_unlock(ui);
		return EOK;
	}

	choice = dialog->choices[set_printer];
	dialog->printers = printers;
	for (size_t i = 0; i < count; i++) {
		/* Only configured printers have a queue */
		if (printers[i].found)
			continue;
		printers[dialog->nprinters] = printers[i];
		if (ui_choice_append(choice, printers[i].name) != EOK)
			break;
		++dialog->nprinters;
		if (printers[i].is_default)
			ui_choice_set_selected(choice, dialog->nprinters);
	}
	(void) ui_choice_paint(choice);
	if (dialog->sheets != NULL)
		show_printer(dialog);
	ui_unlock(ui);
	return EOK;
}

/*
 * Events
 */

static void dialog_button(ui_pbutton_t *button, void *arg)
{
	print_dialog_t *dialog = (print_dialog_t *) arg;
	int id = 0;

	while (id < btn_count && dialog->buttons[id] != button)
		++id;

	switch (id) {
	case btn_prev:
		if (dialog->page > 0) {
			--dialog->page;
			show_page(dialog, false);
		}
		break;
	case btn_next:
		++dialog->page;
		show_page(dialog, false);
		break;
	case btn_less:
	case btn_fit:
	case btn_more:
		preview_zoom(dialog->preview, id - btn_fit);
		show_page(dialog, true);
		break;
	case btn_cancel:
		dialog_close(dialog->window, dialog);
		break;
	case btn_print:
		start(dialog);
		break;
	}
}

static void dialog_selected(ui_choice_t *choice, void *arg, size_t selected)
{
	print_dialog_t *dialog = (print_dialog_t *) arg;
	doc_setup_t *setup = &dialog->setup;
	vgfx_fix_t margin;

	/* The document must not change while it is being saved */
	if (dialog->busy)
		return;

	if (choice == dialog->choices[set_paper]) {
		setup->paper = (vgfx_paper_t) selected;
	} else if (choice == dialog->choices[set_orientation]) {
		setup->landscape = selected != 0;
	} else if (choice == dialog->choices[set_margins]) {
		if (selected == margins_own) {
			setup->left = dialog->initial.left;
			setup->right = dialog->initial.right;
			setup->top = dialog->initial.top;
			setup->bottom = dialog->initial.bottom;
		} else {
			margin = VGFX_FRAC(margins_mm[selected] * 720, 254);
			setup->left = margin;
			setup->right = margin;
			setup->top = margin;
			setup->bottom = margin;
		}
	} else if (choice == dialog->choices[set_scale]) {
		setup->scale = scales[selected];
	} else if (choice == dialog->choices[set_color]) {
		preview_set_mono(dialog->preview, selected != 0);
		show_page(dialog, true);
		return;
	} else {
		if (choice == dialog->choices[set_printer])
			show_printer(dialog);
		return;
	}
	update_pages(dialog);
}

static void dialog_close(ui_window_t *window, void *arg)
{
	print_dialog_t *dialog = (print_dialog_t *) arg;

	(void) window;
	if (!dialog->busy && dialog->file_dialog == NULL)
		finish(dialog, false);
}

static void dialog_kbd(ui_window_t *window, void *arg, kbd_event_t *event)
{
	print_dialog_t *dialog = (print_dialog_t *) arg;

	if (event->type == KEY_PRESS && (event->mods & (KM_CTRL | KM_SHIFT |
	    KM_ALT)) == 0) {
		switch (event->key) {
		case KC_ENTER:
			start(dialog);
			return;
		case KC_ESCAPE:
			dialog_close(window, dialog);
			return;
		case KC_PAGE_UP:
			dialog_button(dialog->buttons[btn_prev], dialog);
			return;
		case KC_PAGE_DOWN:
			dialog_button(dialog->buttons[btn_next], dialog);
			return;
		default:
			break;
		}
	}
	(void) ui_window_def_kbd(window, event);
}

/*
 * Controls
 */

static errno_t add_label(print_dialog_t *dialog, const char *text, int x,
    int y, int w, gfx_halign_t align, ui_label_t **rlabel)
{
	gfx_rect_t rect = { { x, y }, { x + w, y + control_h } };
	ui_label_t *label;
	errno_t rc;

	rc = ui_label_create(ui_window_get_res(dialog->window), text, &label);
	if (rc != EOK)
		return rc;
	ui_label_set_rect(label, &rect);
	ui_label_set_halign(label, align);
	ui_label_set_valign(label, gfx_valign_center);
	rc = ui_fixed_add(dialog->fixed, ui_label_ctl(label));
	if (rc != EOK) {
		ui_label_destroy(label);
		return rc;
	}
	if (rlabel != NULL)
		*rlabel = label;
	return EOK;
}

static errno_t add_button(print_dialog_t *dialog, button_t id,
    const char *caption, int x, int y, int w)
{
	gfx_rect_t rect = { { x, y }, { x + w, y + button_h } };
	ui_pbutton_t *button;
	errno_t rc;

	rc = ui_pbutton_create(ui_window_get_res(dialog->window), caption,
	    &button);
	if (rc != EOK)
		return rc;
	ui_pbutton_set_rect(button, &rect);
	ui_pbutton_set_cb(button, &dialog_button_cb, dialog);
	if (id == btn_print)
		ui_pbutton_set_default(button, true);
	rc = ui_fixed_add(dialog->fixed, ui_pbutton_ctl(button));
	if (rc != EOK) {
		ui_pbutton_destroy(button);
		return rc;
	}
	dialog->buttons[id] = button;
	return EOK;
}

static void row_rect(setting_t row, gfx_rect_t *rect)
{
	rect->p0.x = set_x + label_w;
	rect->p0.y = area_y + row * row_h;
	rect->p1.x = set_x + set_w;
	rect->p1.y = rect->p0.y + control_h;
}

/** Add row with options, the last one is followed by @c NULL. */
static errno_t add_choice(print_dialog_t *dialog, setting_t row,
    const char *label, const char *const *options)
{
	ui_choice_t *choice;
	gfx_rect_t rect;
	errno_t rc;

	row_rect(row, &rect);
	rc = add_label(dialog, label, set_x, rect.p0.y, label_w,
	    gfx_halign_left, NULL);
	if (rc != EOK)
		return rc;
	rc = ui_choice_create(dialog->window, &choice);
	if (rc != EOK)
		return rc;
	ui_choice_set_rect(choice, &rect);
	ui_choice_set_cb(choice, &dialog_choice_cb, dialog);
	for (; *options != NULL && rc == EOK; options++)
		rc = ui_choice_append(choice, *options);
	if (rc == EOK)
		rc = ui_fixed_add(dialog->fixed, ui_choice_ctl(choice));
	if (rc != EOK) {
		ui_choice_destroy(choice);
		return rc;
	}
	dialog->choices[row] = choice;
	return EOK;
}

static errno_t add_entry(print_dialog_t *dialog, setting_t row,
    const char *label, const char *text, ui_entry_t **rentry)
{
	ui_entry_t *entry;
	gfx_rect_t rect;
	errno_t rc;

	row_rect(row, &rect);
	rc = add_label(dialog, label, set_x, rect.p0.y, label_w,
	    gfx_halign_left, NULL);
	if (rc != EOK)
		return rc;
	rc = ui_entry_create(dialog->window, text, &entry);
	if (rc != EOK)
		return rc;
	ui_entry_set_rect(entry, &rect);
	rc = ui_fixed_add(dialog->fixed, ui_entry_ctl(entry));
	if (rc != EOK) {
		ui_entry_destroy(entry);
		return rc;
	}
	*rentry = entry;
	return EOK;
}

static errno_t add_controls(print_dialog_t *dialog)
{
	static const char *const printers[] = { "Save as PDF", NULL };
	static const char *const orientations[] = {
		"Portrait", "Landscape", NULL
	};
	static const char *const margins[] = {
		"Normal (20 mm)", "Narrow (10 mm)", "Wide (30 mm)", "None", NULL
	};
	static const char *const scale_names[] = {
		"100%", "50%", "75%", "90%", "125%", "150%", NULL
	};
	static const char *const sides[] = {
		"One side", "Both, like a book", "Both, like a calendar", NULL
	};
	static const char *const colors[] = {
		"Color", "Black and white", NULL
	};
	const char *papers[8] = { NULL };
	gfx_rect_t rect = {
		{ preview_x, area_y }, { preview_x + preview_w,
		    area_y + area_h - button_h - 8 }
	};
	int y = area_y + area_h - button_h;
	errno_t rc;

	for (size_t i = 0; i < 7 && doc_paper_name((vgfx_paper_t) i) != NULL;
	    i++)
		papers[i] = doc_paper_name((vgfx_paper_t) i);

	rc = preview_create(dialog->window, &dialog->preview);
	if (rc != EOK)
		return rc;
	preview_set_rect(dialog->preview, &rect);
	rc = ui_fixed_add(dialog->fixed, preview_ctl(dialog->preview));
	if (rc != EOK) {
		preview_destroy(dialog->preview);
		return rc;
	}

	if (rc == EOK)
		rc = add_button(dialog, btn_prev, "<", preview_x, y, 36);
	if (rc == EOK)
		rc = add_button(dialog, btn_next, ">", preview_x + 42, y, 36);
	if (rc == EOK)
		rc = add_label(dialog, "", preview_x + 92, y, 200,
		    gfx_halign_left, &dialog->page_label);
	if (rc == EOK)
		rc = add_button(dialog, btn_less, "-", preview_x + preview_w -
		    150, y, 36);
	if (rc == EOK)
		rc = add_button(dialog, btn_fit, "Whole", preview_x +
		    preview_w - 108, y, 66);
	if (rc == EOK)
		rc = add_button(dialog, btn_more, "+", preview_x + preview_w -
		    36, y, 36);

	if (rc == EOK)
		rc = add_choice(dialog, set_printer, "Printer", printers);
	if (rc == EOK)
		rc = add_choice(dialog, set_paper, "Paper", papers);
	if (rc == EOK)
		rc = add_choice(dialog, set_orientation, "Orientation",
		    orientations);
	if (rc == EOK)
		rc = add_choice(dialog, set_margins, "Margins", margins);
	if (rc == EOK)
		rc = add_choice(dialog, set_scale, "Scale", scale_names);
	if (rc == EOK)
		rc = add_entry(dialog, set_pages, "Pages", "All",
		    &dialog->pages);
	if (rc == EOK)
		rc = add_entry(dialog, set_copies, "Copies", "1",
		    &dialog->copies);
	if (rc == EOK)
		rc = add_choice(dialog, set_sides, "Sides", sides);
	if (rc == EOK)
		rc = add_choice(dialog, set_color, "Colors", colors);
	if (rc == EOK)
		rc = add_label(dialog, "", set_x, area_y + area_h - button_h -
		    40, set_w, gfx_halign_left, &dialog->status);
	if (rc == EOK)
		rc = add_button(dialog, btn_cancel, "Cancel", set_x + set_w -
		    216, y, 100);
	if (rc == EOK)
		rc = add_button(dialog, btn_print, "Save...", set_x + set_w -
		    108, y, 108);
	return rc;
}

/** Select margins of the initial setup, add an option if it is not there. */
static errno_t select_margins(print_dialog_t *dialog)
{
	const doc_setup_t *setup = &dialog->setup;
	ui_choice_t *choice = dialog->choices[set_margins];
	errno_t rc;

	for (size_t i = 0; i < margins_own; i++) {
		if (setup->left == VGFX_FRAC(margins_mm[i] * 720, 254) &&
		    setup->right == setup->left && setup->top == setup->left &&
		    setup->bottom == setup->left) {
			ui_choice_set_selected(choice, i);
			return EOK;
		}
	}
	rc = ui_choice_append(choice, "Of the document");
	if (rc == EOK)
		ui_choice_set_selected(choice, margins_own);
	return rc;
}

/** Create print dialog.
 *
 * @param ui User interface
 * @param source Document, it must exist as long as the dialog
 * @param setup Initial setup or @c NULL for the default one
 * @param rdialog Place to store pointer to new dialog
 * @return EOK on success or an error code
 */
errno_t print_dialog_create(ui_t *ui, const print_source_t *source,
    const doc_setup_t *setup, print_dialog_t **rdialog)
{
	print_dialog_t *dialog;
	ui_wnd_params_t params;
	fid_t fibril;
	errno_t rc;

	if (ui_is_textmode(ui))
		return ENOTSUP;
	dialog = calloc(1, sizeof(print_dialog_t));
	if (dialog == NULL)
		return ENOMEM;
	dialog->ui = ui;
	dialog->source = *source;
	dialog->title = str_dup(source->title != NULL ? source->title : "");
	if (dialog->title == NULL) {
		free(dialog);
		return ENOMEM;
	}
	if (setup != NULL)
		dialog->setup = *setup;
	else
		doc_setup_init(&dialog->setup);

	ui_wnd_params_init(&params);
	params.caption = "Print";
	params.placement = ui_wnd_place_center;
	params.rect.p1.x = window_w;
	params.rect.p1.y = window_h - 40;
	rc = ui_window_create(ui, &params, &dialog->window);
	if (rc != EOK)
		goto error;
	ui_window_set_cb(dialog->window, &dialog_window_cb, dialog);

	rc = ui_fixed_create(&dialog->fixed);
	if (rc != EOK)
		goto error;
	ui_window_add(dialog->window, ui_fixed_ctl(dialog->fixed));

	rc = add_controls(dialog);
	if (rc != EOK)
		goto error;
	dialog->initial = dialog->setup;
	rc = select_margins(dialog);
	if (rc != EOK)
		goto error;
	ui_choice_set_selected(dialog->choices[set_paper],
	    dialog->setup.paper);
	ui_choice_set_selected(dialog->choices[set_orientation],
	    dialog->setup.landscape);

	ui_window_begin_paint(dialog->window);
	(void) ui_window_paint(dialog->window);
	update_pages(dialog);
	ui_window_end_paint(dialog->window);

	fibril = fibril_create(load_fibril, dialog);
	if (fibril != 0) {
		dialog->loading = true;
		fibril_add_ready(fibril);
	}
	*rdialog = dialog;
	return EOK;
error:
	print_dialog_destroy(dialog);
	return rc;
}

/** Set print dialog callback. */
void print_dialog_set_cb(print_dialog_t *dialog, print_dialog_cb_t *cb,
    void *arg)
{
	dialog->cb = cb;
	dialog->arg = arg;
}

/** Destroy print dialog.
 *
 * @param dialog Print dialog or @c NULL
 */
void print_dialog_destroy(print_dialog_t *dialog)
{
	if (dialog == NULL)
		return;
	if (dialog->file_dialog != NULL)
		ui_file_dialog_destroy(dialog->file_dialog);
	/* Controls are destroyed with the window */
	if (dialog->window != NULL)
		ui_window_destroy(dialog->window);
	doc_destroy(dialog->sheets);
	free(dialog->path);
	free(dialog->printers);
	free(dialog->title);
	free(dialog);
}

/*
 * Simple use
 */

/** Result of a dialog that is being waited for */
typedef struct {
	fibril_mutex_t lock;
	fibril_condvar_t cv;
	bool done;
	bool printed;
} wait_t;

static void run_done(print_dialog_t *dialog, void *arg, bool printed)
{
	wait_t *wait = (wait_t *) arg;

	(void) dialog;
	fibril_mutex_lock(&wait->lock);
	wait->done = true;
	wait->printed = printed;
	fibril_condvar_broadcast(&wait->cv);
	fibril_mutex_unlock(&wait->lock);
}

static print_dialog_cb_t run_cb = {
	.done = run_done
};

/** Show print dialog and wait until it is closed.
 *
 * The program does not need to use libui.
 *
 * @param source Document
 * @param setup Initial setup or @c NULL
 * @param printed Place to store whether the document was printed or saved
 * @return EOK if the dialog was shown or an error code
 */
errno_t print_dialog_run(const print_source_t *source,
    const doc_setup_t *setup, bool *printed)
{
	print_dialog_t *dialog;
	wait_t wait = { .done = false };
	ui_t *ui;
	errno_t rc;

	*printed = false;
	fibril_mutex_initialize(&wait.lock);
	fibril_condvar_initialize(&wait.cv);
	rc = ui_create(UI_DISPLAY_DEFAULT, &ui);
	if (rc != EOK)
		return rc;

	ui_lock(ui);
	rc = print_dialog_create(ui, source, setup, &dialog);
	if (rc == EOK)
		print_dialog_set_cb(dialog, &run_cb, &wait);
	ui_unlock(ui);
	if (rc != EOK) {
		ui_destroy(ui);
		return rc;
	}

	fibril_mutex_lock(&wait.lock);
	while (!wait.done)
		fibril_condvar_wait(&wait.cv, &wait.lock);
	fibril_mutex_unlock(&wait.lock);

	/* The callback that ended waiting still holds the lock */
	ui_lock(ui);
	print_dialog_destroy(dialog);
	ui_unlock(ui);
	ui_destroy(ui);
	*printed = wait.printed;
	return EOK;
}

static errno_t story_layout(void *arg, const doc_setup_t *setup, doc_t **rdoc)
{
	return doc_story_layout((const doc_story_t *) arg, setup, rdoc);
}

/** Use story as a source for the dialog. */
void print_source_story(const doc_story_t *story, print_source_t *source)
{
	*source = (print_source_t) {
		.title = doc_story_title(story),
		.layout = story_layout,
		.arg = (void *) story
	};
}

/** @}
 */
