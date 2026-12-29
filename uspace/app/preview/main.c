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
 * @file Preview of documents and pictures
 */

#include <errno.h>
#include <preview/control.h>
#include <stdio.h>
#include <stdlib.h>
#include <str.h>
#include <str_error.h>
#include <vfs/vfs.h>
#include "preview.h"

static app_t app;

static void print_syntax(void)
{
	printf("Show PDF documents and pictures.\n"
	    "preview [<file>...]          open files, or an empty window\n"
	    "preview -p <page> <file>...  show this page of the first file\n"
	    "preview -f <text>            find text in the current document\n"
	    "preview -n <text>            find its next occurrence\n"
	    "preview -g <page>            go to page\n"
	    "preview -P                   print the current document\n"
	    "preview -l                   list open documents\n"
	    "preview -t <file>            print text of a PDF document here\n");
}

/** Print text of a document to the terminal. */
static errno_t show_text(const char *path)
{
	preview_doc_t *doc;
	errno_t rc;

	rc = preview_doc_open(path, NULL, &doc);
	for (size_t i = 0; rc == EOK && i < preview_doc_page_count(doc); i++) {
		pdf_text_t text;
		char *str;

		rc = preview_doc_text(doc, i, &text);
		if (rc != EOK)
			break;
		str = pdf_text_str(&text, 0, text.count);
		pdf_text_fini(&text);
		if (str == NULL)
			return ENOMEM;
		printf("%s\n", str);
		free(str);
	}
	return rc;
}

/** Create window in this process. */
static int run(const char *const *paths, size_t count, size_t page,
    const char *display, bool again)
{
	errno_t rc;

	list_initialize(&app.documents);
	list_initialize(&app.tiles);
	app.hover = -1;
	app.side = true;
	app.note_color = 0xd03030;
	rc = ui_create(display, &app.ui);
	if (rc == EOK && ui_is_textmode(app.ui)) {
		ui_destroy(app.ui);
		rc = ENOTSUP;
	}
	if (rc != EOK) {
		printf("%s needs a graphical display.\n", NAME);
		return 1;
	}
	recent_load(&app);
	ui_lock(app.ui);
	rc = window_create(&app);
	ui_unlock(app.ui);
	if (rc != EOK) {
		printf("The window cannot be created: %s.\n", str_error(rc));
		return 1;
	}
	ui_lock(app.ui);
	if (again)
		restart_open(&app, paths, count);
	for (size_t i = 0; !again && i < count; i++) {
		char *path = vfs_absolutize(paths[i], NULL);

		if (path != NULL)
			command_open(&app, path, i == 0 ? page : SIZE_MAX);
		free(path);
	}
	if (!again && count > 1) {
		app.current = list_get_instance(list_first(&app.documents),
		    document_t, link);
		window_caption(&app);
		document_wake(app.current);
	}
	ui_unlock(app.ui);
	(void) remote_start(&app);
	restart_start(&app);
	ui_run(app.ui);
	/* Processes of documents end when the connections do */
	return 0;
}

static int fail(const char *what, errno_t rc)
{
	printf("%s: %s.\n", what, rc == EPERM ? "A password is needed" :
	    rc == ENOTSUP ? "The format is not supported" :
	    rc == EINVAL ? "The file is damaged or nothing is open" :
	    rc == ENOENT ? "It was not found" : str_error(rc));
	return 1;
}

int main(int argc, char *argv[])
{
	const char *display = UI_DISPLAY_DEFAULT;
	const char *arg = argc > 2 ? argv[2] : NULL;
	char option = argc > 1 && argv[1][0] == '-' ? argv[1][1] : '\0';
	size_t page = SIZE_MAX, found;
	int first = 1;
	preview_t *preview;
	errno_t rc;

	if (option == 'd' && arg != NULL) {
		display = arg;
		first = 3;
		option = 's';
	} else if (option == 's') {
		first = 2;
	}
	if ((option == 'p' || option == 'g') && arg != NULL) {
		uint64_t num;

		if (str_uint64_t(arg, NULL, 10, true, &num) != EOK ||
		    num == 0) {
			print_syntax();
			return 1;
		}
		page = num - 1;
		first = 3;
	}

	switch (option) {
	case '\0':
	case 'p':
		if (option == 'p' && argc < 4)
			break;
		/* Fallthrough */
	case 's':
		rc = option == 's' ? ENOENT : preview_connect(false, &preview);
		if (rc != EOK)
			return run((const char *const *) argv + first, argc -
			    first, page, display, false);
		rc = preview_open_files(preview, (const char *const *) argv +
		    first, argc - first, page);
		preview_disconnect(preview);
		return rc != EOK ? fail(argv[first], rc) : 0;
	case 'R':
		/* The workspace is being restored */
		return run((const char *const *) argv + 2, argc - 2, SIZE_MAX,
		    display, true);
	case 't':
		if (arg == NULL)
			break;
		rc = show_text(arg);
		return rc != EOK ? fail(arg, rc) : 0;
	case 'f':
	case 'n':
	case 'g':
	case 'P':
	case 'l':
		if (arg == NULL && option != 'P' && option != 'l')
			break;
		rc = preview_connect(false, &preview);
		if (rc != EOK) {
			printf("%s is not running.\n", NAME);
			return 1;
		}
		if (option == 'g') {
			rc = preview_go(preview, page);
		} else if (option == 'P') {
			rc = preview_print(preview);
		} else if (option == 'l') {
			char *text;

			rc = preview_state(preview, &text);
			if (rc == EOK) {
				printf("%s", text);
				free(text);
			}
		} else {
			rc = preview_find(preview, arg, option == 'n', &found);
			if (rc == EOK)
				printf("Page %zu\n", found + 1);
		}
		preview_disconnect(preview);
		return rc != EOK ? fail(arg != NULL ? arg : NAME, rc) : 0;
	default:
		break;
	}
	print_syntax();
	return 1;
}

/** @}
 */
