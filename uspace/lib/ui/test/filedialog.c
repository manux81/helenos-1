/*
 * Copyright (c) 2021 Jiri Svoboda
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

#include <pcut/pcut.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <str.h>
#include <ui/entry.h>
#include <vfs/vfs.h>
#include <ui/pbutton.h>
#include <ui/ui.h>
#include <ui/filedialog.h>
#include "../private/filedialog.h"
#include "../private/window.h"
#include "../private/msgdialog.h"

PCUT_INIT;

PCUT_TEST_SUITE(file_dialog);

static void test_dialog_bok(ui_file_dialog_t *, void *, const char *);
static void test_dialog_bcancel(ui_file_dialog_t *, void *);
static void test_dialog_close(ui_file_dialog_t *, void *);

static ui_file_dialog_cb_t test_file_dialog_cb = {
	.bok = test_dialog_bok,
	.bcancel = test_dialog_bcancel,
	.close = test_dialog_close
};

static ui_file_dialog_cb_t dummy_file_dialog_cb = {
};

typedef struct {
	bool bok;
	char fname[256];
	bool bcancel;
	bool close;
} test_cb_resp_t;

/** Create and destroy file dialog */
PCUT_TEST(create_destroy)
{
	errno_t rc;
	ui_t *ui = NULL;
	ui_file_dialog_params_t params;
	ui_file_dialog_t *dialog = NULL;

	rc = ui_create_disp(NULL, &ui);
	PCUT_ASSERT_ERRNO_VAL(EOK, rc);

	ui_file_dialog_params_init(&params);
	params.caption = "Open";

	rc = ui_file_dialog_create(ui, &params, &dialog);
	PCUT_ASSERT_ERRNO_VAL(EOK, rc);
	PCUT_ASSERT_NOT_NULL(dialog);

	ui_file_dialog_destroy(dialog);
	ui_destroy(ui);
}

/** ui_file_dialog_destroy() can take NULL argument (no-op) */
PCUT_TEST(destroy_null)
{
	ui_file_dialog_destroy(NULL);
}

/** Button click invokes callback set via ui_file_dialog_set_cb() */
PCUT_TEST(button_cb)
{
	errno_t rc;
	ui_t *ui = NULL;
	ui_file_dialog_params_t params;
	ui_file_dialog_t *dialog = NULL;
	test_cb_resp_t resp;

	rc = ui_create_disp(NULL, &ui);
	PCUT_ASSERT_ERRNO_VAL(EOK, rc);

	ui_file_dialog_params_init(&params);
	params.caption = "Save";
	params.mode = ui_fd_save;
	params.directory = "/tmp";
	params.ifname = "new file";
	params.default_extension = "txt";
	params.confirm_overwrite = false;
	rc = ui_file_dialog_create(ui, &params, &dialog);
	PCUT_ASSERT_ERRNO_VAL(EOK, rc);
	PCUT_ASSERT_NOT_NULL(dialog);

	/* OK button callback with no callbacks set */
	ui_pbutton_clicked(dialog->bok);

	/* OK button callback with callback not implemented */
	ui_file_dialog_set_cb(dialog, &dummy_file_dialog_cb, NULL);
	ui_pbutton_clicked(dialog->bok);

	/* OK button callback with real callback set */
	resp.bok = false;
	ui_file_dialog_set_cb(dialog, &test_file_dialog_cb, &resp);
	ui_pbutton_clicked(dialog->bok);
	PCUT_ASSERT_TRUE(resp.bok);
	PCUT_ASSERT_STR_EQUALS("/tmp/new file.txt", resp.fname);

	ui_file_dialog_destroy(dialog);
	ui_destroy(ui);
}

/** Sending window close request invokes callback set via
 * ui_file_dialog_set_cb()
 */
PCUT_TEST(close_cb)
{
	errno_t rc;
	ui_t *ui = NULL;
	ui_file_dialog_params_t params;
	ui_file_dialog_t *dialog = NULL;
	test_cb_resp_t resp;

	rc = ui_create_disp(NULL, &ui);
	PCUT_ASSERT_ERRNO_VAL(EOK, rc);

	ui_file_dialog_params_init(&params);
	params.caption = "Open";

	rc = ui_file_dialog_create(ui, &params, &dialog);
	PCUT_ASSERT_ERRNO_VAL(EOK, rc);
	PCUT_ASSERT_NOT_NULL(dialog);

	/* Button callback with no callbacks set */
	ui_window_send_close(dialog->window);

	/* Button callback with unfocus callback not implemented */
	ui_file_dialog_set_cb(dialog, &dummy_file_dialog_cb, NULL);
	ui_window_send_close(dialog->window);

	/* Button callback with real callback set */
	resp.close = false;
	ui_file_dialog_set_cb(dialog, &test_file_dialog_cb, &resp);
	ui_window_send_close(dialog->window);
	PCUT_ASSERT_TRUE(resp.close);

	ui_file_dialog_destroy(dialog);
	ui_destroy(ui);
}

/** Opening a directory does not change the process cwd. Only existing
 * files matching the filter can be returned, even with manual input.
 */
PCUT_TEST(open_validate)
{
	ui_t *ui;
	ui_file_dialog_t *d;
	ui_file_dialog_params_t p;
	test_cb_resp_t resp = { 0 };
	char dir[L_tmpnam];
	char name[64];
	char cwd[256], after[256];
	kbd_event_t esc = { .type = KEY_PRESS, .key = KC_ESCAPE };

	PCUT_ASSERT_ERRNO_VAL(EOK, vfs_cwd_get(cwd, sizeof(cwd)));
	PCUT_ASSERT_NOT_NULL(tmpnam(dir));
	PCUT_ASSERT_ERRNO_VAL(EOK, vfs_link_path(dir, KIND_DIRECTORY, NULL));
	snprintf(name, sizeof(name), "%s/notes.TXT", dir);
	PCUT_ASSERT_ERRNO_VAL(EOK, vfs_link_path(name, KIND_FILE, NULL));
	PCUT_ASSERT_ERRNO_VAL(EOK, ui_create_disp(NULL, &ui));
	ui_file_dialog_params_init(&p);
	p.extensions = "md,txt";
	PCUT_ASSERT_ERRNO_VAL(EOK, ui_file_dialog_create(ui, &p, &d));
	ui_file_dialog_set_cb(d, &test_file_dialog_cb, &resp);
	PCUT_ASSERT_ERRNO_VAL(EOK, ui_entry_set_text(d->ename, dir));
	ui_pbutton_clicked(d->bok);
	PCUT_ASSERT_FALSE(resp.bok);
	PCUT_ASSERT_STR_EQUALS(dir, d->view.dir);
	PCUT_ASSERT_INT_EQUALS(1, d->view.visible);
	PCUT_ASSERT_ERRNO_VAL(EOK, vfs_cwd_get(after, sizeof(after)));
	PCUT_ASSERT_STR_EQUALS(cwd, after);
	PCUT_ASSERT_ERRNO_VAL(EOK, ui_entry_set_text(d->ename, "absent.txt"));
	ui_pbutton_clicked(d->bok);
	PCUT_ASSERT_FALSE(resp.bok);
	PCUT_ASSERT_ERRNO_VAL(EOK, ui_entry_set_text(d->ename, "notes.TXT"));
	ui_pbutton_clicked(d->bok);
	PCUT_ASSERT_TRUE(resp.bok);
	PCUT_ASSERT_STR_EQUALS(name, resp.fname);
	ui_window_send_kbd(d->window, &esc);
	PCUT_ASSERT_TRUE(resp.bcancel);
	ui_file_dialog_destroy(d);
	ui_destroy(ui);
	PCUT_ASSERT_INT_EQUALS(0, remove(name));
	PCUT_ASSERT_INT_EQUALS(0, remove(dir));
}

/** The chooser cannot create files or implicitly overwrite a file. */
PCUT_TEST(save_confirm)
{
	ui_t *ui;
	ui_file_dialog_t *d;
	ui_file_dialog_params_t p;
	test_cb_resp_t resp = { 0 };
	char name[L_tmpnam];
	vfs_stat_t st;

	PCUT_ASSERT_NOT_NULL(tmpnam(name));
	PCUT_ASSERT_ERRNO_VAL(EOK, ui_create_disp(NULL, &ui));
	ui_file_dialog_params_init(&p);
	p.mode = ui_fd_save;
	p.ifname = name;
	PCUT_ASSERT_ERRNO_VAL(EOK, ui_file_dialog_create(ui, &p, &d));
	ui_file_dialog_set_cb(d, &test_file_dialog_cb, &resp);
	PCUT_ASSERT_STR_EQUALS("/tmp", d->view.dir);
	PCUT_ASSERT_STR_EQUALS(name + 5, ui_entry_get_text(d->ename));
	ui_pbutton_clicked(d->bok);
	PCUT_ASSERT_TRUE(resp.bok);
	PCUT_ASSERT_STR_EQUALS(name, resp.fname);
	PCUT_ASSERT_ERRNO_VAL(ENOENT, vfs_stat_path(name, &st));
	resp.bok = false;
	PCUT_ASSERT_ERRNO_VAL(EOK, vfs_link_path(name, KIND_FILE, NULL));
	ui_pbutton_clicked(d->bok);
	PCUT_ASSERT_FALSE(resp.bok);
	PCUT_ASSERT_NOT_NULL(d->confirm);
	ui_pbutton_clicked(d->confirm->btn[1]);
	PCUT_ASSERT_NULL(d->confirm);
	PCUT_ASSERT_FALSE(resp.bok);
	ui_pbutton_clicked(d->bok);
	PCUT_ASSERT_NOT_NULL(d->confirm);
	ui_pbutton_clicked(d->confirm->btn[0]);
	PCUT_ASSERT_TRUE(resp.bok);
	PCUT_ASSERT_STR_EQUALS(name, resp.fname);
	ui_file_dialog_destroy(d);
	ui_destroy(ui);
	PCUT_ASSERT_INT_EQUALS(0, remove(name));
}

/** A failed navigation keeps the previous snapshot and forward history. */
PCUT_TEST(navigation)
{
	ui_file_view_t v;
	char path[L_tmpnam];

	PCUT_ASSERT_NOT_NULL(tmpnam(path));
	PCUT_ASSERT_ERRNO_VAL(EOK, ui_file_view_init(&v, "/", NULL));
	PCUT_ASSERT_ERRNO_VAL(EOK, ui_file_view_go(&v, "tmp"));
	ui_file_view_action(&v, ui_fv_back);
	PCUT_ASSERT_STR_EQUALS("/", v.dir);
	PCUT_ASSERT_TRUE(ui_file_view_go(&v, path) != EOK);
	PCUT_ASSERT_STR_EQUALS("/", v.dir);
	ui_file_view_layout(&v, 710, 380);
	PCUT_ASSERT_TRUE(v.columns > 1);
	PCUT_ASSERT_INT_EQUALS(0, ui_file_view_hit(&v, v.left + 5, v.top + 5));
	ui_file_view_action(&v, ui_fv_forward);
	PCUT_ASSERT_STR_EQUALS("/tmp", v.dir);
	ui_file_view_action(&v, ui_fv_details);
	ui_file_view_layout(&v, 390, 240);
	PCUT_ASSERT_INT_EQUALS(1, v.columns);
	ui_file_view_action(&v, ui_fv_search);
	PCUT_ASSERT_TRUE(ui_file_view_key(&v, KC_A, 'a', false, false));
	PCUT_ASSERT_STR_EQUALS("a", v.input);
	PCUT_ASSERT_TRUE(ui_file_view_key(&v, KC_ESCAPE, 0, false, false));
	PCUT_ASSERT_INT_EQUALS(ui_fv_none, v.editing);
	ui_file_view_fini(&v);
}

static void test_dialog_bok(ui_file_dialog_t *dialog, void *arg,
    const char *fname)
{
	test_cb_resp_t *resp = (test_cb_resp_t *) arg;

	str_cpy(resp->fname, sizeof(resp->fname), fname);
	resp->bok = true;
}

static void test_dialog_bcancel(ui_file_dialog_t *dialog, void *arg)
{
	test_cb_resp_t *resp = (test_cb_resp_t *) arg;

	resp->bcancel = true;
}

static void test_dialog_close(ui_file_dialog_t *dialog, void *arg)
{
	test_cb_resp_t *resp = (test_cb_resp_t *) arg;

	resp->close = true;
}

PCUT_EXPORT(file_dialog);
