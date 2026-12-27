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
 * @file PDF documents
 */

#include <errno.h>
#include <mem.h>
#include <pdf/pdf.h>
#include <stdio.h>
#include <stdlib.h>
#include <str.h>
#include <vgfx/context.h>
#include <vgfx/fix.h>
#include "server.h"

/** Find the header, there can be something else before it. */
static bool is_pdf(const uint8_t *data, size_t size)
{
	for (size_t i = 0; i + 5 <= size && i < 1024; i++) {
		if (memcmp(data + i, "%PDF-", 5) == 0)
			return true;
	}
	return false;
}

errno_t pdf_start(document_t *document, const char *password)
{
	errno_t rc;

	if (!is_pdf(document->data, document->size))
		return ENOTSUP;
	rc = pdf_open_data(document->data, document->size, password[0] != '\0' ?
	    password : NULL, &document->pdf);
	document->data = NULL;
	if (rc != EOK)
		return rc;
	document->npages = pdf_page_count(document->pdf);
	document->notes = calloc(document->npages, sizeof(notes_t));
	return document->notes != NULL ? EOK : ENOMEM;
}

errno_t pdf_sizes(document_t *document, buffer_t *result)
{
	for (size_t i = 0; i < document->npages; i++) {
		preview_page_t page;
		vgfx_fix_t w, h;
		errno_t rc = pdf_page_size(document->pdf, i, &w, &h);

		if (rc != EOK)
			return rc;
		page.width = (double) w / vgfx_fix_one;
		page.height = (double) h / vgfx_fix_one;
		buffer_add(result, &page, sizeof(page));
	}
	return EOK;
}

/** Find out if the client still needs the picture. */
static bool render_cancelled(void *arg)
{
	return ((preview_shared_t *) arg)->cancel != 0;
}

errno_t pdf_render(document_t *document, const preview_render_t *what,
    preview_shared_t *shared, vgfx_context_t *ctx)
{
	const notes_t *notes = &document->notes[what->page];
	pdf_draw_t draw = {
		.scale = what->scale,
		.cancel = shared != NULL ? render_cancelled : NULL,
		.arg = shared
	};
	errno_t rc;

	rc = pdf_draw_page(document->pdf, what->page, ctx, &draw);
	if (shared != NULL)
		shared->missing = draw.missing;
	if (rc == EOK)
		rc = pdf_draw_notes(ctx, notes->notes, notes->count);
	return rc;
}

static void add_info(document_t *document, buffer_t *result)
{
	static const char *keys[] = { "Title", "Author", "Subject",
		"Keywords", "Creator", "Producer", "CreationDate", "ModDate" };
	static const char *names[] = { "Title", "Author", "Subject",
		"Keywords", "Created by", "Written by", "Created", "Changed" };
	char text[64];

	snprintf(text, sizeof(text), "PDF %s", pdf_version(document->pdf));
	add_item(result, "Format", text, 0, SIZE_MAX, NULL);
	for (int i = 0; i < 8; i++) {
		char *value = pdf_info(document->pdf, keys[i]);

		if (value != NULL && i >= 6 && str_length(value) >= 16 &&
		    str_lcmp(value, "D:", 2) == 0) {
			/* D:YYYYMMDDHHmm */
			snprintf(text, sizeof(text), "%.4s-%.2s-%.2s "
			    "%.2s:%.2s", value + 2, value + 6, value + 8,
			    value + 10, value + 12);
			add_item(result, names[i], text, 0, SIZE_MAX, NULL);
		} else if (value != NULL && value[0] != '\0') {
			add_item(result, names[i], value, 0, SIZE_MAX, NULL);
		}
		free(value);
	}
	add_item(result, "Encrypted", pdf_encrypted(document->pdf) ? "Yes" :
	    "No", 0, SIZE_MAX, NULL);
}

errno_t pdf_items(document_t *document, preview_items_t kind, size_t page,
    buffer_t *result)
{
	pdf_outline_t *outline;
	pdf_link_t *links;
	size_t count;
	errno_t rc;

	switch (kind) {
	case preview_items_info:
		add_info(document, result);
		return EOK;
	case preview_items_outline:
		rc = pdf_outline(document->pdf, &outline, &count);
		if (rc != EOK)
			return rc;
		for (size_t i = 0; i < count; i++)
			add_item(result, outline[i].title, NULL,
			    outline[i].level, outline[i].page, NULL);
		pdf_outline_free(outline, count);
		return EOK;
	case preview_items_links:
		rc = pdf_links(document->pdf, page, &links, &count);
		if (rc != EOK)
			return rc;
		for (size_t i = 0; i < count; i++)
			add_item(result, "", links[i].uri, 0, links[i].page,
			    &links[i].rect);
		pdf_links_free(links, count);
		return EOK;
	}
	return ENOTSUP;
}

static void free_notes(pdf_note_t *notes, size_t count)
{
	for (size_t i = 0; i < count; i++) {
		free(notes[i].points);
		free(notes[i].text);
	}
	free(notes);
}

/** Read annotations that were sent by the client. */
errno_t pdf_set_notes(document_t *document, size_t page, const uint8_t *data,
    size_t size)
{
	notes_t *notes = &document->notes[page];
	size_t count = 0;
	pdf_note_t *list;

	list = calloc(size / sizeof(preview_note_data_t) + 1,
	    sizeof(pdf_note_t));
	if (list == NULL)
		return ENOMEM;
	while (size > 0) {
		preview_note_data_t head;
		pdf_note_t *note = &list[count];
		size_t len;

		if (size < sizeof(head))
			goto invalid;
		memcpy(&head, data, sizeof(head));
		data += sizeof(head);
		size -= sizeof(head);
		len = (size_t) head.npoints * sizeof(vgfx_point_t);
		if (head.kind > pdf_note_ink || head.npoints < 2 ||
		    len > size || head.text_size > size - len ||
		    head.size <= 0 || head.size > VGFX_FIX(1000))
			goto invalid;
		note->kind = head.kind;
		note->color = head.color;
		note->size = head.size;
		note->npoints = head.npoints;
		note->points = malloc(len);
		count++;
		if (note->points == NULL)
			goto invalid;
		memcpy(note->points, data, len);
		data += len;
		size -= len;
		if (head.text_size > 0) {
			note->text = str_ndup((const char *) data,
			    head.text_size - 1);
			if (note->text == NULL)
				goto invalid;
			data += head.text_size;
			size -= head.text_size;
		}
	}
	free_notes(notes->notes, notes->count);
	notes->notes = list;
	notes->count = count;
	return EOK;
invalid:
	free_notes(list, count);
	return EINVAL;
}

/** @}
 */
