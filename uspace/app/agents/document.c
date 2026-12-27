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
 * @file Tools for documents
 *
 * Documents are read by libpreview and shown by the Preview application.
 */

#include <errno.h>
#include <macros.h>
#include <pdf/pdf.h>
#include <preview/control.h>
#include <preview/document.h>
#include <stdlib.h>
#include <str.h>
#include <str_error.h>
#include "document.h"

enum {
	/** Text that is given at once */
	max_text = 24000,
	/** Pages in the result of searching */
	max_found = 40,
	/** Characters around the found text */
	around = 60
};

static void explain(strbuf_t *out, const char *path, errno_t rc)
{
	strbuf_printf(out, "%s: %s", path, rc == EPERM ? "It is protected by "
	    "a password. Only the user can open it in Preview." :
	    rc == ENOTSUP ? "It is not a PDF document or a supported "
	    "picture." : rc == EINVAL ? "The file is damaged." :
	    rc == ENOENT ? "There is no such file." : str_error(rc));
}

/** Show document or picture to the user.
 *
 * @param page Page from one or zero
 * @param text Text that should be found and shown or an empty string
 */
bool document_show(const char *path, int page, const char *text, strbuf_t *out)
{
	preview_t *preview;
	size_t found;
	errno_t rc;

	rc = preview_connect(true, &preview);
	if (rc != EOK) {
		strbuf_printf(out, "Preview cannot be started: %s",
		    str_error(rc));
		return false;
	}
	rc = preview_open_files(preview, &path, 1, page > 0 ? (size_t) page -
	    1 : SIZE_MAX);
	if (rc != EOK) {
		preview_disconnect(preview);
		explain(out, path, rc);
		return false;
	}
	strbuf_add(out, "It is shown in Preview.");
	if (text[0] != '\0') {
		rc = preview_find(preview, text, false, &found);
		if (rc == EOK)
			strbuf_printf(out, " The text is highlighted on page "
			    "%zu.", found + 1);
		else
			strbuf_add(out, " The text was not found.");
	}
	preview_disconnect(preview);
	return rc == EOK;
}

/** Read text of a document.
 *
 * @param page The first page from one
 */
bool document_read(const char *path, int page, const bool *cancel,
    strbuf_t *out)
{
	preview_item_t *items;
	preview_doc_t *doc;
	size_t count, nitems, i;
	bool empty = true;
	errno_t rc;

	rc = preview_doc_open(path, NULL, &doc);
	if (rc != EOK) {
		explain(out, path, rc);
		return false;
	}
	count = preview_doc_page_count(doc);
	i = page > 1 ? page - 1 : 0;
	if (i >= count) {
		strbuf_printf(out, "There are only %zu pages.", count);
		preview_doc_close(doc);
		return false;
	}
	if (i == 0) {
		strbuf_printf(out, "Pages: %zu\n", count);
		if (preview_doc_items(doc, preview_items_info, 0, &items,
		    &nitems) == EOK) {
			for (size_t j = 0; j < nitems; j++)
				strbuf_printf(out, "%s: %s\n", items[j].title,
				    items[j].value);
			preview_items_free(items, nitems);
		}
	}
	for (; i < count && !*cancel && str_size(strbuf_get(out)) < max_text;
	    i++) {
		pdf_text_t text;
		char *str;

		rc = preview_doc_text(doc, i, &text);
		if (rc != EOK)
			break;
		str = pdf_text_str(&text, 0, text.count);
		pdf_text_fini(&text);
		strbuf_printf(out, "\n[Page %zu]\n", i + 1);
		if (str != NULL && str[0] != '\0') {
			strbuf_add(out, str);
			empty = false;
		}
		free(str);
	}
	preview_doc_close(doc);
	if (rc != EOK) {
		strbuf_printf(out, "\n[Page %zu cannot be read: %s]", i + 1,
		    str_error(rc));
		return false;
	}
	if (empty)
		strbuf_add(out, "\n[There is no text on these pages, they "
		    "contain only pictures or drawings]");
	if (i < count)
		strbuf_printf(out, "\n[Continue with page %zu of %zu]", i + 1,
		    count);
	return true;
}

/** Find text in a document. */
bool document_search(const char *path, const char *find, const bool *cancel,
    strbuf_t *out)
{
	preview_doc_t *doc;
	size_t total = 0, pages = 0;
	errno_t rc;

	rc = preview_doc_open(path, NULL, &doc);
	if (rc != EOK) {
		explain(out, path, rc);
		return false;
	}
	for (size_t i = 0; i < preview_doc_page_count(doc) && !*cancel; i++) {
		size_t pos = 0, start, end, count = 0, first = 0, last = 0;
		pdf_text_t text;
		char *str;

		rc = preview_doc_text(doc, i, &text);
		if (rc != EOK)
			break;
		while (pdf_text_find(&text, find, pos, &start, &end)) {
			if (count++ == 0) {
				first = start > around ? start - around : 0;
				last = min(end + around, text.count);
			}
			pos = end > start ? end : start + 1;
		}
		if (count > 0 && pages++ < max_found) {
			str = pdf_text_str(&text, first, last);
			strbuf_printf(out, "Page %zu (%zu times): ...", i + 1,
			    count);
			for (char *c = str; c != NULL && *c != '\0'; c++) {
				if (*c == '\n')
					*c = ' ';
			}
			strbuf_add(out, str != NULL ? str : "");
			strbuf_add(out, "...\n");
			free(str);
		}
		total += count;
		pdf_text_fini(&text);
	}
	preview_doc_close(doc);
	if (rc != EOK) {
		explain(out, path, rc);
		return false;
	}
	strbuf_printf(out, "Found %zu times on %zu pages.", total, pages);
	return true;
}

/** Show dialog for printing of a document. */
bool document_print(const char *path, strbuf_t *out)
{
	preview_t *preview;
	errno_t rc;

	rc = preview_connect(true, &preview);
	if (rc != EOK) {
		strbuf_printf(out, "Preview cannot be started: %s",
		    str_error(rc));
		return false;
	}
	rc = preview_open_files(preview, &path, 1, SIZE_MAX);
	if (rc != EOK)
		explain(out, path, rc);
	else {
		rc = preview_print(preview);
		strbuf_add(out, rc == EOK ? "The dialog for printing is open, "
		    "the user chooses the printer and confirms it. It was not "
		    "printed yet." : rc == EBUSY ? "Another window of Preview "
		    "waits for an answer of the user." : str_error(rc));
	}
	preview_disconnect(preview);
	return rc == EOK;
}

/** @}
 */
