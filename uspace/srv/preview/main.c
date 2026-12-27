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
 * @file Process that reads one document
 *
 * It is started by libpreview for every document, serves one connection and
 * ends with it.
 */

#include <as.h>
#include <async.h>
#include <errno.h>
#include <fibril.h>
#include <gfximage/image.h>
#include <ipc/preview.h>
#include <loc.h>
#include <macros.h>
#include <math.h>
#include <mem.h>
#include <pdf/pdf.h>
#include <stdio.h>
#include <stdlib.h>
#include <str.h>
#include <str_error.h>
#include <task.h>
#include <vfs/vfs.h>
#include <vgfx/bitmap.h>
#include <vgfx/context.h>
#include <vgfx/fix.h>
#include "server.h"

#define NAME "preview"

enum {
	/** Time for which the server waits for its client in seconds */
	connect_time = 60,
	max_file = 512 * 1024 * 1024
};

/** State of the only connection */
static struct {
	bool connected;
	document_t *document;
	/** Input of the next request */
	uint8_t *input;
	size_t input_size;
	/** Result of the last one */
	buffer_t result;
	preview_shared_t *shared;
	size_t shared_size;
} server;

/** Add data to a buffer, errors are remembered in it. */
void buffer_add(buffer_t *buffer, const void *data, size_t size)
{
	if (size > buffer->alloc - buffer->size) {
		size_t alloc = max(buffer->alloc * 2, buffer->size + size +
		    1024);
		uint8_t *ndata = realloc(buffer->data, alloc);

		if (ndata == NULL) {
			buffer->failed = true;
			return;
		}
		buffer->data = ndata;
		buffer->alloc = alloc;
	}
	if (buffer->failed || size == 0)
		return;
	memcpy(buffer->data + buffer->size, data, size);
	buffer->size += size;
}

void buffer_fini(buffer_t *buffer)
{
	free(buffer->data);
	memset(buffer, 0, sizeof(buffer_t));
}

/** Add item to the result.
 *
 * @param value Value or @c NULL
 * @param rect Area of a link or @c NULL
 */
void add_item(buffer_t *buffer, const char *title, const char *value,
    unsigned level, size_t page, const vgfx_rect_t *rect)
{
	preview_item_data_t data = {
		.page = page == SIZE_MAX ? UINT64_MAX : page,
		.level = level,
		.title_size = str_size(title) + 1,
		.value_size = value != NULL ? str_size(value) + 1 : 0
	};

	if (rect != NULL) {
		data.rect[0] = (double) rect->p0.x / vgfx_fix_one;
		data.rect[1] = (double) rect->p0.y / vgfx_fix_one;
		data.rect[2] = (double) rect->p1.x / vgfx_fix_one;
		data.rect[3] = (double) rect->p1.y / vgfx_fix_one;
	}
	buffer_add(buffer, &data, sizeof(data));
	buffer_add(buffer, title, data.title_size);
	if (value != NULL)
		buffer_add(buffer, value, data.value_size);
}

/** Read whole file. */
static errno_t read_file(document_t *document)
{
	size_t nread, pos = 0;
	vfs_stat_t stat;
	aoff64_t offset = 0;
	errno_t rc;
	int file;

	rc = vfs_lookup_open(document->path, WALK_REGULAR, MODE_READ, &file);
	if (rc != EOK)
		return rc;
	rc = vfs_stat(file, &stat);
	if (rc == EOK && stat.size > max_file)
		rc = ELIMIT;
	if (rc == EOK) {
		document->size = stat.size;
		document->data = malloc(document->size + 1);
		if (document->data == NULL)
			rc = ENOMEM;
	}
	while (rc == EOK && pos < document->size) {
		rc = vfs_read(file, &offset, document->data + pos,
		    document->size - pos, &nread);
		if (nread == 0)
			break;
		pos += nread;
	}
	document->size = pos;
	(void) vfs_put(file);
	return rc;
}

static errno_t open_document(void)
{
	document_t *document;
	const char *path = (const char *) server.input;
	const char *password;
	errno_t rc;

	if (server.document != NULL)
		return EBUSY;
	/* There are two strings, data always end by zero */
	if (server.input_size < 2 || str_size(path) + 1 >= server.input_size)
		return EINVAL;
	password = path + str_size(path) + 1;
	document = calloc(1, sizeof(document_t));
	if (document == NULL)
		return ENOMEM;
	document->path = str_dup(path);
	if (document->path == NULL)
		return ENOMEM;
	rc = read_file(document);
	if (rc != EOK)
		return rc;

	if (gfximage_identify(document->data, document->size) !=
	    gfximage_unknown) {
		document->kind = preview_kind_picture;
		rc = picture_start(document);
		if (rc == EOK)
			rc = picture_sizes(document, &server.result);
	} else {
		document->kind = preview_kind_pdf;
		rc = pdf_start(document, password);
		if (rc == EOK)
			rc = pdf_sizes(document, &server.result);
	}
	if (rc == EOK && server.result.failed)
		rc = ENOMEM;
	/* The process ends after an error, so nothing has to be freed */
	if (rc == EOK)
		server.document = document;
	return rc;
}

static errno_t share(ipc_call_t *icall)
{
	ipc_call_t call;
	unsigned flags;
	size_t size;
	void *area;
	errno_t rc;

	if (!async_share_out_receive(&call, &size, &flags)) {
		async_answer_0(&call, EINVAL);
		return EINVAL;
	}
	if (size < sizeof(preview_shared_t) ||
	    size < ipc_get_arg1(icall)) {
		async_answer_0(&call, EINVAL);
		return EINVAL;
	}
	rc = async_share_out_finalize(&call, &area);
	if (rc != EOK || area == AS_MAP_FAILED)
		return ENOMEM;
	if (server.shared != NULL)
		as_area_destroy(server.shared);
	server.shared = area;
	server.shared_size = ipc_get_arg1(icall);
	return EOK;
}

static errno_t receive_input(ipc_call_t *icall)
{
	size_t pos = ipc_get_arg1(icall);
	size_t total = ipc_get_arg2(icall);
	ipc_call_t call;
	size_t size;
	errno_t rc = EOK;

	if (!async_data_write_receive(&call, &size)) {
		async_answer_0(&call, EINVAL);
		return EINVAL;
	}
	if (pos == 0) {
		free(server.input);
		server.input_size = 0;
		server.input = total <= preview_max_input ? malloc(total + 1) :
		    NULL;
		if (server.input == NULL)
			rc = ENOMEM;
	}
	if (rc == EOK && (pos != server.input_size || pos > total ||
	    size > total - pos))
		rc = EINVAL;
	if (rc != EOK) {
		async_answer_0(&call, rc);
		return rc;
	}
	rc = async_data_write_finalize(&call, server.input + pos, size);
	if (rc == EOK) {
		server.input_size += size;
		server.input[server.input_size] = '\0';
	}
	return rc;
}

static errno_t send_result(ipc_call_t *icall)
{
	size_t pos = ipc_get_arg1(icall);
	ipc_call_t call;
	size_t size;

	if (!async_data_read_receive(&call, &size)) {
		async_answer_0(&call, EINVAL);
		return EINVAL;
	}
	if (pos > server.result.size || size > server.result.size - pos) {
		async_answer_0(&call, EINVAL);
		return EINVAL;
	}
	return async_data_read_finalize(&call, server.result.data + pos,
	    size);
}

/** Draw part of a page.
 *
 * @param shared Shared memory or @c NULL if it cannot be cancelled
 */
errno_t render(document_t *document, const preview_render_t *what,
    preview_shared_t *shared, uint32_t *pixels)
{
	const vgfx_surface_t surface = {
		pixels, what->width, what->height, what->width
	};
	const vgfx_fix_t s = what->scale * vgfx_fix_one + 0.5;
	preview_page_t size;
	vgfx_matrix_t m;
	vgfx_context_t *ctx;
	double w, h;
	errno_t rc;

	if (document->kind == preview_kind_picture) {
		rc = picture_size(document, what->page, &size);
		if (rc != EOK)
			return rc;
	} else {
		vgfx_fix_t fw, fh;

		rc = pdf_page_size(document->pdf, what->page, &fw, &fh);
		if (rc != EOK)
			return rc;
		size.width = (double) fw / vgfx_fix_one;
		size.height = (double) fh / vgfx_fix_one;
	}
	w = size.width * what->scale * vgfx_fix_one;
	h = size.height * what->scale * vgfx_fix_one;
	if (fmax(w, h) >= 32000.0 * vgfx_fix_one)
		return ELIMIT;

	switch (what->rotate) {
	case 90:
		m = (vgfx_matrix_t) { 0, s, -s, 0, h, 0 };
		break;
	case 180:
		m = (vgfx_matrix_t) { -s, 0, 0, -s, w, h };
		break;
	case 270:
		m = (vgfx_matrix_t) { 0, -s, s, 0, 0, w };
		break;
	default:
		m = (vgfx_matrix_t) { s, 0, 0, s, 0, 0 };
	}
	m.e -= VGFX_FIX(what->x);
	m.f -= VGFX_FIX(what->y);

	for (int y = 0; y < what->height; y++) {
		for (int x = 0; x < what->width; x++) {
			bool dark = what->pattern && (((x + what->x) >> 3) +
			    ((y + what->y) >> 3)) % 2 != 0;

			*pixels++ = dark ? 0xffd8dce2 : 0xffffffff;
		}
	}
	rc = vgfx_bitmap_context_create(&surface, &m, &ctx);
	if (rc != EOK)
		return rc;
	if (document->kind == preview_kind_picture)
		rc = picture_render(document, what, ctx);
	else
		rc = pdf_render(document, what, shared, ctx);
	vgfx_context_destroy(ctx);
	return rc;
}

static errno_t render_shared(void)
{
	preview_shared_t *shared = server.shared;
	preview_render_t what;
	size_t max;

	if (shared == NULL)
		return EINVAL;
	/* The client can change it at any time */
	what.page = shared->page;
	what.rotate = shared->rotate;
	what.scale = shared->scale;
	what.x = shared->x;
	what.y = shared->y;
	what.width = shared->width;
	what.height = shared->height;
	what.pattern = shared->pattern != 0 &&
	    server.document->kind == preview_kind_picture;
	max = (server.shared_size - sizeof(preview_shared_t)) /
	    sizeof(uint32_t);
	if (what.page >= server.document->npages || what.width <= 0 ||
	    what.height <= 0 || what.width > 32000 || what.height > 32000 ||
	    (size_t) what.width * what.height > max || what.x < -32000 ||
	    what.x > 32000 || what.y < -32000 || what.y > 32000 ||
	    !(what.scale > 0.0001) || what.scale > 1000)
		return EINVAL;
	return render(server.document, &what, shared, shared->pixels);
}

/** Copy text to the result. */
static errno_t get_text(size_t page)
{
	pdf_text_t text;
	errno_t rc;

	if (server.document->kind != preview_kind_pdf)
		return EOK;
	rc = pdf_page_text(server.document->pdf, page, &text);
	if (rc != EOK)
		return rc;
	buffer_add(&server.result, text.chars, text.count *
	    sizeof(pdf_char_t));
	pdf_text_fini(&text);
	return EOK;
}

static errno_t set_crop(size_t page)
{
	preview_page_t size;
	double rect[4];
	errno_t rc;

	if (server.document->kind != preview_kind_picture)
		return ENOTSUP;
	if (server.input_size == sizeof(rect)) {
		memcpy(rect, server.input, sizeof(rect));
		rc = picture_set_crop(server.document, page, rect);
	} else {
		rc = picture_set_crop(server.document, page, NULL);
	}
	if (rc != EOK)
		return rc;
	rc = picture_size(server.document, page, &size);
	buffer_add(&server.result, &size, sizeof(size));
	return rc;
}

/** Check pages in the input that are followed by a path. */
static errno_t check_pages(size_t count, const preview_page_data_t **pages,
    const char **path)
{
	*pages = (const preview_page_data_t *) server.input;
	if (count == 0 || count >= server.input_size /
	    sizeof(preview_page_data_t) + 1)
		return EINVAL;
	for (size_t i = 0; i < count; i++) {
		if ((*pages)[i].page >= server.document->npages ||
		    (*pages)[i].rotate % 90 != 0)
			return EINVAL;
	}
	*path = (const char *) (*pages + count);
	return **path != '\0' ? EOK : EINVAL;
}

/** Process one request that is not only transfer of data. */
static errno_t process(ipc_call_t *call)
{
	const preview_page_data_t *pages;
	preview_write_t params;
	const char *path;
	size_t page = ipc_get_arg1(call);
	errno_t rc;

	if (ipc_get_imethod(call) == PREVIEW_DOC_OPEN)
		return open_document();
	if (server.document == NULL)
		return EINVAL;

	switch (ipc_get_imethod(call)) {
	case PREVIEW_DOC_RENDER:
		return render_shared();
	case PREVIEW_DOC_WRITE:
		params.format = ipc_get_arg1(call);
		params.dpi = min(max(ipc_get_arg2(call), 10), 1200);
		params.quality = min(max(ipc_get_arg3(call), 1), 100);
		rc = check_pages(ipc_get_arg4(call), &pages, &path);
		if (rc != EOK)
			return rc;
		return write_file(server.document, &params, pages,
		    ipc_get_arg4(call), path);
	case PREVIEW_DOC_RECORD:
		rc = check_pages(page, &pages, &path);
		if (rc != EOK)
			return rc;
		return write_record(server.document, pages, page, path);
	case PREVIEW_DOC_ITEMS:
		page = ipc_get_arg2(call);
		if (page >= server.document->npages)
			return ENOENT;
		if (server.document->kind == preview_kind_picture)
			return picture_items(server.document,
			    ipc_get_arg1(call), &server.result);
		return pdf_items(server.document, ipc_get_arg1(call), page,
		    &server.result);
	default:
		break;
	}

	if (page >= server.document->npages)
		return ENOENT;
	switch (ipc_get_imethod(call)) {
	case PREVIEW_DOC_TEXT:
		return get_text(page);
	case PREVIEW_DOC_NOTES:
		if (server.document->kind != preview_kind_pdf)
			return ENOTSUP;
		return pdf_set_notes(server.document, page, server.input,
		    server.input_size);
	case PREVIEW_DOC_CROP:
		return set_crop(page);
	default:
		return ENOTSUP;
	}
}

static void client_connection(ipc_call_t *icall, void *arg)
{
	if (server.connected) {
		async_answer_0(icall, EBUSY);
		return;
	}
	server.connected = true;
	async_accept_0(icall);

	while (true) {
		ipc_call_t call;
		errno_t rc;

		async_get_call(&call);
		if (!ipc_get_imethod(&call)) {
			async_answer_0(&call, EOK);
			break;
		}
		switch (ipc_get_imethod(&call)) {
		case PREVIEW_DOC_SHARE:
			async_answer_0(&call, share(&call));
			continue;
		case PREVIEW_DOC_INPUT:
			async_answer_0(&call, receive_input(&call));
			continue;
		case PREVIEW_DOC_RESULT:
			async_answer_0(&call, send_result(&call));
			continue;
		}

		buffer_fini(&server.result);
		rc = process(&call);
		if (rc == EOK && server.result.failed)
			rc = ENOMEM;
		if (rc == EOK && ipc_get_imethod(&call) == PREVIEW_DOC_OPEN)
			async_answer_3(&call, EOK, server.document->kind,
			    server.document->npages, server.result.size);
		else
			async_answer_1(&call, rc, server.result.size);
		free(server.input);
		server.input = NULL;
		server.input_size = 0;
	}
	/* The document was closed */
	exit(0);
}

/** End if nobody has connected. */
static errno_t wait_fibril(void *arg)
{
	(void) arg;
	fibril_sleep(connect_time);
	if (!server.connected)
		exit(1);
	return EOK;
}

int main(int argc, char *argv[])
{
	char name[64];
	loc_srv_t *srv;
	service_id_t sid;
	fid_t fibril;
	errno_t rc;

	if (argc != 2) {
		printf("%s: This program is started by other ones to read "
		    "documents.\n", NAME);
		return 1;
	}
	async_set_fallback_port_handler(client_connection, NULL);
	snprintf(name, sizeof(name), "%s%s", SERVICE_NAME_PREVIEW_DOC,
	    argv[1]);
	rc = loc_server_register(NAME, &srv);
	if (rc == EOK)
		rc = loc_service_register(srv, name, fallback_port_id, &sid);
	if (rc != EOK) {
		printf("%s: Failed registering service: %s\n", NAME,
		    str_error(rc));
		return 1;
	}
	fibril = fibril_create(wait_fibril, NULL);
	if (fibril != 0)
		fibril_add_ready(fibril);

	task_retval(0);
	async_manager();
	return 0;
}

/** @}
 */
