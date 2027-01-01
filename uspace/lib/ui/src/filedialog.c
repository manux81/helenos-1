/*
 * Copyright (c) 2026 Jiri Svoboda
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
 * @file File dialog
 */

#include <errno.h>
#include <fibril_synch.h>
#include <gfx/bitmap.h>
#include <gfx/render.h>
#include <macros.h>
#include <stdio.h>
#include <stdlib.h>
#include <str.h>
#include <ui/entry.h>
#include <ui/filedialog.h>
#include <ui/fixed.h>
#include <ui/label.h>
#include <ui/list.h>
#include <ui/msgdialog.h>
#include <ui/pbutton.h>
#include <ui/ui.h>
#include <ui/window.h>
#include <vfs/vfs.h>
#include "../private/filedialog.h"
#include "../private/list.h"

static void resize(ui_window_t *, void *);
static void close_window(ui_window_t *, void *);
static void keyboard(ui_window_t *, void *, kbd_event_t *);
static void pointer(ui_window_t *, void *, pos_event_t *);
static errno_t paint(ui_window_t *, void *);
static void button(ui_pbutton_t *, void *);
static void list_activate(ui_list_t *, void *);
static void list_open(ui_list_entry_t *, void *);
static void accept(ui_file_dialog_t *, const char *);

static ui_window_cb_t window_cb = {
	.resize = resize,
	.close = close_window,
	.kbd = keyboard,
	.pos = pointer,
	.paint = paint
};

static ui_pbutton_cb_t button_cb = { .clicked = button };

static ui_list_cb_t list_cb = {
	.activate_req = list_activate,
	.selected = list_open
};

void ui_file_dialog_params_init(ui_file_dialog_params_t *params)
{
	*params = (ui_file_dialog_params_t) {
		.ifname = "",
		.mode = ui_fd_open,
		.confirm_overwrite = true
	};
}

/** The list in a terminal has a synthetic parent row with a NULL argument. */
static errno_t text_listing(ui_file_dialog_t *d)
{
	ui_list_entry_attr_t attr;
	errno_t rc;

	ui_list_clear_entries(d->list);
	ui_list_entry_attr_init(&attr);
	if (str_cmp(d->view.dir, "/") != 0) {
		attr.caption = "[..]";
		rc = ui_list_entry_append(d->list, &attr, NULL);
		if (rc != EOK)
			return rc;
	}
	for (int i = 0; i < d->view.visible; i++) {
		ui_file_item_t *item = d->view.items[i];
		char text[260];

		snprintf(text, sizeof(text), item->directory ? "[%s]" : "%s",
		    item->name);
		attr.caption = text;
		attr.arg = item;
		rc = ui_list_entry_append(d->list, &attr, NULL);
		if (rc != EOK)
			return rc;
	}
	return EOK;
}

static errno_t layout(ui_file_dialog_t *d)
{
	gfx_bitmap_params_t params;
	gfx_rect_t r, label, ok, cancel;
	ui_window_get_app_rect(d->window, &r);
	int x = r.p0.x, y = r.p0.y, right = r.p1.x, bottom = r.p1.y;

	if (d->list) {
		label = (gfx_rect_t) { { x + 2, bottom - 4 }, { x + 8, bottom - 3 } };
		d->name_rect = (gfx_rect_t) { { x + 9, bottom - 4 }, { right - 2, bottom - 3 } };
		cancel = (gfx_rect_t) { { right - 24, bottom - 2 }, { right - 14, bottom - 1 } };
		ok = (gfx_rect_t) { { right - 12, bottom - 2 }, { right - 2, bottom - 1 } };
		gfx_rect_t where = { { x + 2, y + 1 }, { right - 2, y + 2 } };
		gfx_rect_t rows = { { x + 2, y + 3 }, { right - 2, bottom - 5 } };
		ui_entry_set_rect(d->location, &where);
		ui_list_set_rect(d->list, &rows);
	} else {
		label = (gfx_rect_t) { { x + 16, bottom - 46 }, { x + 70, bottom - 14 } };
		d->name_rect = (gfx_rect_t) { { x + 73, bottom - 46 }, { right - 208, bottom - 14 } };
		cancel = (gfx_rect_t) { { right - 196, bottom - 46 }, { right - 110, bottom - 14 } };
		ok = (gfx_rect_t) { { right - 100, bottom - 46 }, { right - 14, bottom - 14 } };
	}

	ui_label_set_rect(d->lname, &label);
	ui_entry_set_rect(d->ename, &d->name_rect);
	ui_pbutton_set_rect(d->bok, &ok);
	ui_pbutton_set_rect(d->bcancel, &cancel);
	if (d->list)
		return EOK;

	if (d->bitmap) {
		(void) gfx_bitmap_destroy(d->bitmap);
		d->bitmap = NULL;
	}
	d->area = r;
	d->area.p1.y -= 60;
	gfx_bitmap_params_init(&params);
	gfx_rect_dims(&d->area, &params.rect.p1);
	return gfx_bitmap_create(ui_window_get_gc(d->window), &params, NULL,
	    &d->bitmap);
}

static errno_t paint(ui_window_t *window, void *arg)
{
	ui_file_dialog_t *d = arg;
	gfx_bitmap_alloc_t alloc;
	gfx_coord2_t dims;
	errno_t rc;

	if (d->location)
		(void) ui_entry_set_text(d->location, d->view.error ?
		    d->view.error : d->view.dir);
	rc = ui_window_def_paint(window);
	if (rc != EOK || !d->bitmap)
		return rc;

	rc = gfx_bitmap_get_alloc(d->bitmap, &alloc);
	if (rc != EOK)
		return rc;
	gfx_rect_dims(&d->area, &dims);
	ui_file_view_layout(&d->view, dims.x, dims.y);
	ui_file_view_draw(&d->view, alloc.pixels, alloc.pitch);
	rc = gfx_bitmap_render(d->bitmap, NULL, &d->area.p0);
	if (rc != EOK)
		return rc;
	return gfx_update(ui_window_get_gc(window));
}

static void resize(ui_window_t *window, void *arg)
{
	if (layout(arg) == EOK)
		(void) ui_window_paint(window);
}

static void focus_name(ui_file_dialog_t *d, bool focus)
{
	d->name_focus = focus;
	if (focus) {
		if (d->list)
			ui_list_deactivate(d->list);
		ui_entry_activate(d->ename);
	} else {
		ui_entry_deactivate(d->ename);
		if (d->list)
			(void) ui_list_activate(d->list);
	}
}

/** Copy the initial directory and split a supplied path into folder and leaf. */
static errno_t initial_path(ui_file_dialog_t *d, ui_file_dialog_params_t *p,
    const char **name)
{
	const char *initial = p->ifname ? p->ifname : "";
	const char *dir = p->directory;
	const char *slash = str_rchr(initial, '/');
	char *path = NULL;
	vfs_stat_t st;

	*name = initial;
	if (initial[0]) {
		path = ui_file_view_path(dir, initial);
		if (!path)
			return ENOMEM;
		if (vfs_stat_path(path, &st) == EOK && st.is_directory) {
			dir = path;
			*name = "";
		} else if (slash) {
			char *end = str_rchr(path, '/');
			end[end == path ? 1 : 0] = '\0';
			dir = path;
			*name = slash + 1;
		}
	}
	errno_t rc = ui_file_view_init(&d->view, dir, p->extensions);
	free(path);
	return rc;
}

/** Add a control or dispose of it if the layout could not take ownership. */
static errno_t add(ui_fixed_t *fixed, ui_control_t *control)
{
	errno_t rc = ui_fixed_add(fixed, control);
	if (rc != EOK)
		ui_control_destroy(control);
	return rc;
}

errno_t ui_file_dialog_create(ui_t *ui, ui_file_dialog_params_t *params,
    ui_file_dialog_t **rdialog)
{
	ui_file_dialog_t *d;
	ui_wnd_params_t wp;
	ui_fixed_t *fixed;
	ui_resource_t *res;
	gfx_rect_t screen;
	const char *name;
	const char *action = params->mode == ui_fd_save ? "Save" : "Open";
	bool text = ui_is_textmode(ui);
	errno_t rc;

	d = calloc(1, sizeof(*d));
	if (!d)
		return ENOMEM;
	d->mode = params->mode;
	d->confirm_overwrite = params->confirm_overwrite;
	rc = initial_path(d, params, &name);
	if (rc != EOK)
		goto error;
	d->view.mode = ui_fv_list;
	if (params->default_extension) {
		d->default_extension = str_dup(params->default_extension);
		if (!d->default_extension) {
			rc = ENOMEM;
			goto error;
		}
	}

	ui_wnd_params_init(&wp);
	wp.caption = params->caption ? params->caption : action;
	wp.style |= ui_wds_maximize_btn | ui_wds_resizable;
	wp.placement = ui_wnd_place_center;
	wp.rect.p1 = text ? (gfx_coord2_t) { 62, 21 } : (gfx_coord2_t) { 790, 530 };
	wp.min_size = text ? (gfx_coord2_t) { 32, 14 } : (gfx_coord2_t) { 420, 290 };
	if (ui_get_rect(ui, &screen) == EOK) {
		wp.rect.p1.x = min(wp.rect.p1.x, screen.p1.x - screen.p0.x);
		wp.rect.p1.y = min(wp.rect.p1.y, screen.p1.y - screen.p0.y);
	}
	rc = ui_window_create(ui, &wp, &d->window);
	if (rc != EOK)
		goto error;
	res = ui_window_get_res(d->window);
	rc = ui_fixed_create(&fixed);
	if (rc != EOK)
		goto error;
	ui_window_add(d->window, ui_fixed_ctl(fixed));

	rc = ui_label_create(res, "Name", &d->lname);
	if (rc != EOK)
		goto error;
	rc = add(fixed, ui_label_ctl(d->lname));
	if (rc != EOK)
		goto error;
	rc = ui_entry_create(d->window, name, &d->ename);
	if (rc != EOK)
		goto error;
	rc = add(fixed, ui_entry_ctl(d->ename));
	if (rc != EOK)
		goto error;
	if (text) {
		rc = ui_entry_create(d->window, d->view.dir, &d->location);
		if (rc != EOK)
			goto error;
		ui_entry_set_read_only(d->location, true);
		rc = add(fixed, ui_entry_ctl(d->location));
		if (rc != EOK)
			goto error;
		rc = ui_list_create(d->window, false, &d->list);
		if (rc != EOK)
			goto error;
		rc = add(fixed, ui_list_ctl(d->list));
		if (rc != EOK)
			goto error;
		ui_list_set_cb(d->list, &list_cb, d);
		rc = text_listing(d);
		if (rc != EOK)
			goto error;
	}

	rc = ui_pbutton_create(res, action, &d->bok);
	if (rc != EOK)
		goto error;
	ui_pbutton_set_default(d->bok, true);
	ui_pbutton_set_cb(d->bok, &button_cb, d);
	rc = add(fixed, ui_pbutton_ctl(d->bok));
	if (rc != EOK)
		goto error;
	rc = ui_pbutton_create(res, "Cancel", &d->bcancel);
	if (rc != EOK)
		goto error;
	ui_pbutton_set_cb(d->bcancel, &button_cb, d);
	rc = add(fixed, ui_pbutton_ctl(d->bcancel));
	if (rc != EOK)
		goto error;
	rc = layout(d);
	if (rc != EOK)
		goto error;

	ui_window_set_cb(d->window, &window_cb, d);
	focus_name(d, true);
	ui_entry_seek_start(d->ename, false);
	ui_entry_seek_end(d->ename, true);
	rc = ui_window_paint(d->window);
	if (rc != EOK)
		goto error;
	*rdialog = d;
	return EOK;
error:
	ui_file_dialog_destroy(d);
	return rc;
}

void ui_file_dialog_destroy(ui_file_dialog_t *d)
{
	if (!d)
		return;
	if (d->confirm)
		ui_msg_dialog_destroy(d->confirm);
	if (d->bitmap)
		(void) gfx_bitmap_destroy(d->bitmap);
	if (d->window)
		ui_window_destroy(d->window);
	ui_file_view_fini(&d->view);
	free(d->default_extension);
	free(d->pending);
	free(d);
}

void ui_file_dialog_set_cb(ui_file_dialog_t *d, ui_file_dialog_cb_t *cb,
    void *arg)
{
	d->cb = cb;
	d->arg = arg;
}

static void close_window(ui_window_t *window, void *arg)
{
	ui_file_dialog_t *d = arg;
	if (d->cb && d->cb->close)
		d->cb->close(d, d->arg);
}

static void cancel(ui_file_dialog_t *d)
{
	if (d->cb && d->cb->bcancel)
		d->cb->bcancel(d, d->arg);
}

/** The client may destroy its dialog before inspecting the path. */
static void deliver(ui_file_dialog_t *d, char *path)
{
	if (d->cb && d->cb->bok)
		d->cb->bok(d, d->arg, path);
	free(path);
}

static void confirm_button(ui_msg_dialog_t *dialog, void *arg, unsigned btn)
{
	ui_file_dialog_t *d = arg;
	char *path = d->pending;

	d->pending = NULL;
	d->confirm = NULL;
	ui_msg_dialog_destroy(dialog);
	if (btn == 0)
		deliver(d, path);
	else
		free(path);
}

static void confirm_close(ui_msg_dialog_t *dialog, void *arg)
{
	confirm_button(dialog, arg, 1);
}

static ui_msg_dialog_cb_t confirm_cb = {
	.button = confirm_button, .close = confirm_close
};

static void refresh(ui_file_dialog_t *d)
{
	if (d->list && text_listing(d) != EOK)
		d->view.error = "Out of memory";
	if (d->mode == ui_fd_open)
		(void) ui_entry_set_text(d->ename, "");
	(void) ui_window_paint(d->window);
}

/** Validate the final path. The file is never created by the chooser. */
static void accept(ui_file_dialog_t *d, const char *name)
{
	vfs_stat_t st;
	char *path = NULL;
	const char *error = NULL;
	errno_t rc;

	if (d->confirm)
		return;
	if (!name || !*name) {
		error = "Enter a file name";
		goto fail;
	}
	path = ui_file_view_path(d->view.dir, name);
	if (!path) {
		error = "Invalid file name";
		goto fail;
	}
	rc = vfs_stat_path(path, &st);
	if (rc == EOK && st.is_directory) {
		if (ui_file_view_go(&d->view, path) == EOK) {
			if (d->mode == ui_fd_save && name == ui_entry_get_text(d->ename))
				(void) ui_entry_set_text(d->ename, "");
			refresh(d);
		} else {
			(void) ui_window_paint(d->window);
		}
		free(path);
		return;
	}
	if (name[str_size(name) - 1] == '/') {
		error = "Folder not found";
		goto fail;
	}

	const char *base = str_rchr(path, '/') + 1;
	if (d->mode == ui_fd_save && d->default_extension && !str_chr(base, '.')) {
		char *extended;
		if (asprintf(&extended, "%s.%s", path, d->default_extension) < 0) {
			error = "Out of memory";
			goto fail;
		}
		free(path);
		path = extended;
		base = str_rchr(path, '/') + 1;
		rc = vfs_stat_path(path, &st);
	}
	if (!ui_file_view_allowed(&d->view, base)) {
		error = "Unsupported file type";
		goto fail;
	}
	if (rc == EOK && (!st.is_file || st.service != 0)) {
		error = "Choose a regular file";
		goto fail;
	}
	if (d->mode == ui_fd_open && rc != EOK) {
		error = "File not found";
		goto fail;
	}
	if (rc != EOK) {
		if (rc != ENOENT) {
			error = "Cannot access this file";
			goto fail;
		}
		char *dir = str_ndup(path, max((size_t) 1, (size_t) (base - path - 1)));
		if (!dir || vfs_stat_path(dir, &st) != EOK || !st.is_directory) {
			free(dir);
			error = "Folder not found";
			goto fail;
		}
		free(dir);
	} else if (d->mode == ui_fd_save && d->confirm_overwrite) {
		ui_msg_dialog_params_t p;
		char question[128];

		snprintf(question, sizeof(question), "Replace the existing file %.30s?", base);
		ui_msg_dialog_params_init(&p);
		p.caption = "Replace File";
		p.text = question;
		p.choice = umdc_ok_cancel;
		p.flags = umdf_center;
		if (ui_msg_dialog_create(ui_window_get_ui(d->window), &p,
		    &d->confirm) != EOK) {
			error = "Cannot confirm replacement";
			goto fail;
		}
		d->pending = path;
		ui_msg_dialog_set_cb(d->confirm, &confirm_cb, d);
		return;
	}
	deliver(d, path);
	return;
fail:
	free(path);
	d->view.error = error;
	(void) ui_window_paint(d->window);
}

static void list_activate(ui_list_t *list, void *arg)
{
	focus_name(arg, false);
}

static void list_open(ui_list_entry_t *entry, void *arg)
{
	ui_file_dialog_t *d = ui_list_get_cb_arg(ui_list_entry_get_list(entry));
	ui_file_item_t *item = arg;
	accept(d, item ? item->name : "..");
}

static void submit(ui_file_dialog_t *d)
{
	if (!d->name_focus && d->list) {
		ui_list_entry_t *entry = ui_list_get_cursor(d->list);
		if (entry) {
			list_open(entry, ui_list_entry_get_arg(entry));
			return;
		}
	}
	if (!d->name_focus && d->view.cursor >= 0) {
		accept(d, d->view.items[d->view.cursor]->name);
		return;
	}
	accept(d, ui_entry_get_text(d->ename));
}

static void button(ui_pbutton_t *button, void *arg)
{
	ui_file_dialog_t *d = arg;

	if (d->confirm)
		return;
	if (button == d->bok)
		submit(d);
	else
		cancel(d);
}

static void sync_selection(ui_file_dialog_t *d)
{
	ui_file_view_t *v = &d->view;
	if (v->cursor >= 0 && !v->items[v->cursor]->directory)
		(void) ui_entry_set_text(d->ename, v->items[v->cursor]->name);
	else if (d->mode == ui_fd_open)
		(void) ui_entry_set_text(d->ename, "");
}

static void keyboard(ui_window_t *window, void *arg, kbd_event_t *event)
{
	ui_file_dialog_t *d = arg;
	ui_file_view_t *v = &d->view;
	bool ctrl = (event->mods & KM_CTRL) != 0;
	bool alt = (event->mods & KM_ALT) != 0;
	int key = event->key == KC_NENTER ? KC_ENTER : event->key;

	if (d->confirm)
		return;
	if (event->type != KEY_PRESS) {
		if (d->name_focus)
			(void) ui_entry_kbd_event(d->ename, event);
		return;
	}
	if (key == KC_ESCAPE && v->editing == ui_fv_none) {
		cancel(d);
		return;
	}
	if (key == KC_TAB) {
		ui_file_view_action(v, ui_fv_none);
		focus_name(d, !d->name_focus);
		(void) ui_window_paint(window);
		return;
	}
	if (key == KC_ENTER && v->editing == ui_fv_none) {
		submit(d);
		return;
	}
	if (d->list) {
		if (ctrl && key == KC_H) {
			v->hidden = !v->hidden;
			ui_file_view_filter(v);
			refresh(d);
		} else {
			(void) ui_window_def_kbd(window, event);
		}
		return;
	}

	if (key == KC_UP || key == KC_DOWN || key == KC_PAGE_DOWN ||
	    key == KC_PAGE_UP || key == KC_F5 || alt ||
	    (ctrl && (key == KC_L || key == KC_F || key == KC_H)))
		focus_name(d, false);
	if (d->name_focus) {
		if (v->error) {
			v->error = NULL;
			(void) ui_window_paint(window);
		}
		(void) ui_entry_kbd_event(d->ename, event);
		return;
	}
	if (ui_file_view_key(v, key, event->c, ctrl, alt)) {
		sync_selection(d);
		(void) ui_window_paint(window);
	} else if (key == KC_ENTER) {
		submit(d);
	} else if (!ctrl && !alt && event->c >= ' ') {
		focus_name(d, true);
		ui_entry_seek_start(d->ename, false);
		ui_entry_seek_end(d->ename, true);
		(void) ui_entry_kbd_event(d->ename, event);
	}
}

static void pointer(ui_window_t *window, void *arg, pos_event_t *event)
{
	ui_file_dialog_t *d = arg;
	ui_file_view_t *v = &d->view;
	gfx_coord2_t pos = {event->hpos, event->vpos};
	int x = pos.x - d->area.p0.x, y = pos.y - d->area.p0.y;

	if (d->confirm)
		return;
	if (event->type == POS_PRESS && gfx_pix_inside_rect(&pos, &d->name_rect)) {
		if (v->editing != ui_fv_none) {
			ui_file_view_action(v, ui_fv_none);
			(void) ui_window_paint(window);
		}
		focus_name(d, true);
	}
	if (d->list || event->type == POS_RELEASE) {
		d->scrolling = false;
		ui_window_def_pos(window, event);
		return;
	}
	int hit = ui_file_view_hit(v, x, y);
	if (event->type == POS_UPDATE) {
		ui_window_def_pos(window, event);
		if (d->scrolling)
			ui_file_view_scroll(v, y);
		else if (v->hover == hit)
			return;
		v->hover = hit;
		(void) ui_window_paint(window);
		return;
	}
	if (hit == ui_fv_none) {
		ui_window_def_pos(window, event);
		return;
	}
	if (event->type == POS_DCLICK && hit >= 0 && v->cursor == hit) {
		accept(d, v->items[hit]->name);
		return;
	}
	if (event->type != POS_PRESS)
		return;
	if (hit == ui_fv_scrollbar) {
		d->scrolling = true;
		ui_file_view_scroll(v, y);
	} else {
		focus_name(d, false);
		v->error = NULL;
		if (hit >= 0 || hit == ui_fv_space) {
			if (v->editing == ui_fv_location)
				ui_file_view_action(v, ui_fv_none);
			ui_file_view_select(v, hit, false);
		} else if (hit == ui_fv_search && v->editing == ui_fv_search) {
			ui_file_view_action(v, ui_fv_none);
		} else if (hit != ui_fv_location || v->editing != ui_fv_search) {
			ui_file_view_action(v, hit);
		}
		sync_selection(d);
	}
	(void) ui_window_paint(window);
}

/** Synchronous interface for applications with their own event loop. */
typedef struct {
	fibril_mutex_t lock;
	fibril_condvar_t cv;
	bool done;
	errno_t rc;
	char *path;
} file_wait_t;

static void finish(ui_file_dialog_t *d, void *arg, const char *path)
{
	file_wait_t *wait = arg;

	fibril_mutex_lock(&wait->lock);
	if (!wait->done) {
		wait->path = path ? str_dup(path) : NULL;
		wait->rc = path && !wait->path ? ENOMEM : EOK;
		wait->done = true;
		fibril_condvar_signal(&wait->cv);
	}
	fibril_mutex_unlock(&wait->lock);
}

static void dismissed(ui_file_dialog_t *d, void *arg)
{
	finish(d, arg, NULL);
}

static ui_file_dialog_cb_t run_cb = {
	.bok = finish, .bcancel = dismissed, .close = dismissed
};

/** Show a graphical file dialog and wait. On success the caller owns *path,
 * which is NULL if the user cancelled.
 */
errno_t ui_file_dialog_run(ui_file_dialog_params_t *params, char **path)
{
	file_wait_t wait = { 0 };
	ui_file_dialog_t *d;
	ui_t *ui;
	errno_t rc;

	*path = NULL;
	fibril_mutex_initialize(&wait.lock);
	fibril_condvar_initialize(&wait.cv);
	rc = ui_create(UI_DISPLAY_DEFAULT, &ui);
	if (rc != EOK)
		return rc;
	ui_lock(ui);
	rc = ui_file_dialog_create(ui, params, &d);
	if (rc == EOK)
		ui_file_dialog_set_cb(d, &run_cb, &wait);
	ui_unlock(ui);
	if (rc == EOK) {
		fibril_mutex_lock(&wait.lock);
		while (!wait.done)
			fibril_condvar_wait(&wait.cv, &wait.lock);
		fibril_mutex_unlock(&wait.lock);
		ui_lock(ui);
		ui_file_dialog_destroy(d);
		ui_unlock(ui);
		*path = wait.path;
		rc = wait.rc;
	}
	ui_destroy(ui);
	return rc;
}

/** @}
 */
