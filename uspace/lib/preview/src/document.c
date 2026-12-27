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

/** @addtogroup libpreview
 * @{
 */
/**
 * @file Documents that are read by another process
 *
 * Every document has its own process. A file that is damaged or takes long
 * can neither stop nor break the program that shows it.
 */

#include <as.h>
#include <async.h>
#include <doc/doc.h>
#include <errno.h>
#include <fibril_synch.h>
#include <inttypes.h>
#include <ipc/preview.h>
#include <loc.h>
#include <macros.h>
#include <mem.h>
#include <preview/document.h>
#include <stdio.h>
#include <stdlib.h>
#include <str.h>
#include <task.h>
#include <vfs/vfs.h>

#define SERVER "/srv/preview"

struct preview_doc {
	async_sess_t *sess;
	task_id_t task;
	/** Only one request at a time */
	fibril_mutex_t lock;
	preview_kind_t kind;
	preview_page_t *pages;
	size_t npages;
	/** Memory shared with the process */
	preview_shared_t *shared;
	/** Pixels that fit there */
	size_t capacity;
};

/** Send input of the next request. */
static errno_t put_input(async_exch_t *exch, const void *data, size_t size)
{
	size_t pos = 0;

	do {
		size_t part = min(size - pos, (size_t) DATA_XFER_LIMIT);
		ipc_call_t answer;
		aid_t req;
		errno_t rc, rc2;

		req = async_send_2(exch, PREVIEW_DOC_INPUT, pos, size,
		    &answer);
		rc = async_data_write_start(exch, (const char *) data + pos,
		    part);
		async_wait_for(req, &rc2);
		if (rc != EOK || rc2 != EOK)
			return rc2 != EOK ? rc2 : rc;
		pos += part;
	} while (pos < size);
	return EOK;
}

/** Read result of the last request.
 *
 * @return Data followed by zero or @c NULL
 */
static void *get_result(async_exch_t *exch, size_t size)
{
	char *data = malloc(size + 1);
	size_t pos = 0;

	if (data == NULL)
		return NULL;
	data[size] = '\0';
	while (pos < size) {
		size_t part = min(size - pos, (size_t) DATA_XFER_LIMIT);
		ipc_call_t answer;
		aid_t req;
		errno_t rc, rc2;

		req = async_send_1(exch, PREVIEW_DOC_RESULT, pos, &answer);
		rc = async_data_read_start(exch, data + pos, part);
		async_wait_for(req, &rc2);
		if (rc != EOK || rc2 != EOK) {
			free(data);
			return NULL;
		}
		pos += part;
	}
	return data;
}

/** Make a request.
 *
 * @param result Place to store the result or @c NULL
 * @param size Place to store its size or @c NULL
 */
static errno_t request(preview_doc_t *doc, preview_doc_request_t method,
    const sysarg_t *args, const void *input, size_t input_size, void **result,
    size_t *size)
{
	sysarg_t rsize = 0;
	async_exch_t *exch;
	errno_t rc = EOK;

	fibril_mutex_lock(&doc->lock);
	exch = async_exchange_begin(doc->sess);
	if (exch == NULL) {
		fibril_mutex_unlock(&doc->lock);
		return ENOMEM;
	}
	if (input != NULL)
		rc = put_input(exch, input, input_size);
	if (rc == EOK)
		rc = async_req_4_1(exch, method, args[0], args[1], args[2],
		    args[3], &rsize);
	if (rc == EOK && result != NULL) {
		*result = get_result(exch, rsize);
		if (*result == NULL)
			rc = ENOMEM;
	}
	async_exchange_end(exch);
	fibril_mutex_unlock(&doc->lock);
	if (size != NULL)
		*size = rsize;
	return rc;
}

/** Start process for a document and connect to it. */
static errno_t start_server(preview_doc_t *doc)
{
	static unsigned count = 0;
	char name[64];
	const char *id = name + str_size(SERVICE_NAME_PREVIEW_DOC);
	service_id_t sid;
	task_wait_t wait;
	task_exit_t texit;
	int retval;
	errno_t rc;

	snprintf(name, sizeof(name), "%s%" PRIu64 "-%u",
	    SERVICE_NAME_PREVIEW_DOC, task_get_id(), ++count);
	rc = task_spawnl(&doc->task, &wait, SERVER, SERVER, id, NULL);
	if (rc != EOK)
		return rc;
	/* It ends or tells that it is ready */
	rc = task_wait(&wait, &texit, &retval);
	if (rc != EOK)
		return rc;
	if (texit != TASK_EXIT_NORMAL || retval != 0)
		return EIO;
	rc = loc_service_get_id(name, &sid, 0);
	if (rc != EOK)
		return rc;
	doc->sess = loc_service_connect(sid, INTERFACE_PREVIEW_DOC, 0);
	return doc->sess != NULL ? EOK : EIO;
}

/** Open document or picture.
 *
 * @param password Password or @c NULL
 * @param rdoc Place to store the document
 * @return EOK on success, EPERM if a password is needed or it is wrong,
 *         ENOTSUP if the format is not known, EINVAL if the file is damaged
 */
errno_t preview_doc_open(const char *path, const char *password,
    preview_doc_t **rdoc)
{
	sysarg_t kind, npages, rsize;
	size_t path_size, pass_size, size;
	async_exch_t *exch;
	preview_doc_t *doc;
	char *full, *input;
	errno_t rc;

	full = vfs_absolutize(path, NULL);
	if (full == NULL)
		return ENOENT;
	if (password == NULL)
		password = "";
	path_size = str_size(full) + 1;
	pass_size = str_size(password) + 1;
	size = path_size + pass_size;
	input = malloc(size);
	doc = calloc(1, sizeof(preview_doc_t));
	if (input == NULL || doc == NULL) {
		free(input);
		free(doc);
		free(full);
		return ENOMEM;
	}
	memcpy(input, full, path_size);
	memcpy(input + path_size, password, pass_size);
	free(full);
	fibril_mutex_initialize(&doc->lock);

	rc = start_server(doc);
	if (rc != EOK) {
		free(input);
		preview_doc_close(doc);
		return rc;
	}
	exch = async_exchange_begin(doc->sess);
	rc = put_input(exch, input, size);
	if (rc == EOK)
		rc = async_req_0_3(exch, PREVIEW_DOC_OPEN, &kind, &npages,
		    &rsize);
	if (rc == EOK) {
		doc->kind = kind;
		doc->npages = npages;
		if (npages == 0 || rsize != npages * sizeof(preview_page_t))
			rc = EINVAL;
		else
			doc->pages = get_result(exch, rsize);
		if (rc == EOK && doc->pages == NULL)
			rc = ENOMEM;
	}
	async_exchange_end(exch);
	memset(input, 0, size);
	free(input);
	if (rc != EOK) {
		preview_doc_close(doc);
		/* The process has crashed */
		return rc == EHANGUP ? EINVAL : rc;
	}
	*rdoc = doc;
	return EOK;
}

/** Close document, no request can be in progress.
 *
 * @param doc Document or @c NULL
 */
void preview_doc_close(preview_doc_t *doc)
{
	if (doc == NULL)
		return;
	if (doc->sess != NULL)
		async_hangup(doc->sess);
	if (doc->shared != NULL)
		as_area_destroy(doc->shared);
	free(doc->pages);
	free(doc);
}

/** Stop drawing if it is in progress.
 *
 * It is called by another fibril than the one that waits for the picture.
 */
void preview_doc_cancel(preview_doc_t *doc)
{
	if (doc->shared != NULL)
		doc->shared->cancel = 1;
}

preview_kind_t preview_doc_kind(const preview_doc_t *doc)
{
	return doc->kind;
}

size_t preview_doc_page_count(const preview_doc_t *doc)
{
	return doc->npages;
}

/** Get size of a page. */
const preview_page_t *preview_doc_page(const preview_doc_t *doc, size_t page)
{
	return &doc->pages[page];
}

/** Get enough of shared memory. */
static errno_t share(preview_doc_t *doc, async_exch_t *exch, size_t pixels)
{
	size_t size = sizeof(preview_shared_t) + pixels * sizeof(uint32_t);
	ipc_call_t answer;
	void *area;
	aid_t req;
	errno_t rc, rc2;

	if (doc->shared != NULL && pixels <= doc->capacity)
		return EOK;
	area = as_area_create(AS_AREA_ANY, size, AS_AREA_READ |
	    AS_AREA_WRITE | AS_AREA_CACHEABLE, AS_AREA_UNPAGED);
	if (area == AS_MAP_FAILED)
		return ENOMEM;
	req = async_send_1(exch, PREVIEW_DOC_SHARE, size, &answer);
	rc = async_share_out_start(exch, area, AS_AREA_READ | AS_AREA_WRITE);
	async_wait_for(req, &rc2);
	if (rc != EOK || rc2 != EOK) {
		as_area_destroy(area);
		return rc2 != EOK ? rc2 : rc;
	}
	if (doc->shared != NULL)
		as_area_destroy(doc->shared);
	doc->shared = area;
	doc->capacity = pixels;
	return EOK;
}

/** Draw part of a page.
 *
 * @param render What is drawn
 * @param pixels Place for width * height pixels 0xAARRGGBB
 * @param missing Place to store what could not be drawn or @c NULL, see
 *                pdf_missing_*
 * @return EOK on success, EINTR if it was cancelled or an error code
 */
errno_t preview_doc_render(preview_doc_t *doc, const preview_render_t *render,
    uint32_t *pixels, unsigned *missing)
{
	size_t count = (size_t) render->width * render->height;
	preview_shared_t *shared;
	async_exch_t *exch;
	errno_t rc;

	if (render->width <= 0 || render->height <= 0)
		return EINVAL;
	fibril_mutex_lock(&doc->lock);
	exch = async_exchange_begin(doc->sess);
	rc = share(doc, exch, count);
	if (rc == EOK) {
		shared = doc->shared;
		shared->cancel = 0;
		shared->missing = 0;
		shared->page = render->page;
		shared->rotate = render->rotate;
		shared->scale = render->scale;
		shared->x = render->x;
		shared->y = render->y;
		shared->width = render->width;
		shared->height = render->height;
		shared->pattern = render->pattern;
		rc = async_req_0_0(exch, PREVIEW_DOC_RENDER);
		if (rc == EOK) {
			memcpy(pixels, shared->pixels, count *
			    sizeof(uint32_t));
			if (missing != NULL)
				*missing = shared->missing;
		}
	}
	async_exchange_end(exch);
	fibril_mutex_unlock(&doc->lock);
	return rc;
}

/** Get text of a page.
 *
 * @param text Place to store the text, it is destroyed by pdf_text_fini()
 */
errno_t preview_doc_text(preview_doc_t *doc, size_t page, pdf_text_t *text)
{
	const sysarg_t args[4] = { page };
	void *result;
	size_t size;
	errno_t rc;

	rc = request(doc, PREVIEW_DOC_TEXT, args, NULL, 0, &result, &size);
	if (rc != EOK)
		return rc;
	text->chars = result;
	text->count = size / sizeof(pdf_char_t);
	return EOK;
}

/** Get properties, chapters or links.
 *
 * @param page Number of the page, only for links
 * @param ritems Place to store the items
 * @param rcount Place to store number of them
 */
errno_t preview_doc_items(preview_doc_t *doc, preview_items_t kind,
    size_t page, preview_item_t **ritems, size_t *rcount)
{
	const sysarg_t args[4] = { kind, page };
	preview_item_t *items;
	void *result;
	size_t size, count = 0;
	errno_t rc;

	rc = request(doc, PREVIEW_DOC_ITEMS, args, NULL, 0, &result, &size);
	if (rc != EOK)
		return rc;
	items = calloc(size / sizeof(preview_item_data_t) + 1,
	    sizeof(preview_item_t));
	if (items == NULL) {
		free(result);
		return ENOMEM;
	}
	for (size_t pos = 0; size - pos >= sizeof(preview_item_data_t);) {
		const char *str = (const char *) result + pos +
		    sizeof(preview_item_data_t);
		preview_item_data_t data;
		preview_item_t *item = &items[count];

		memcpy(&data, (const char *) result + pos, sizeof(data));
		pos += sizeof(data);
		if (data.title_size == 0 || data.title_size > size - pos ||
		    data.value_size > size - pos - data.title_size)
			break;
		pos += data.title_size + data.value_size;
		item->title = str_ndup(str, data.title_size - 1);
		if (data.value_size > 0)
			item->value = str_ndup(str + data.title_size,
			    data.value_size - 1);
		item->page = data.page == UINT64_MAX ? SIZE_MAX : data.page;
		item->level = data.level;
		item->x0 = data.rect[0];
		item->y0 = data.rect[1];
		item->x1 = data.rect[2];
		item->y1 = data.rect[3];
		if (item->title == NULL)
			break;
		count++;
	}
	free(result);
	*ritems = items;
	*rcount = count;
	return EOK;
}

/** Destroy items.
 *
 * @param items Items or @c NULL
 */
void preview_items_free(preview_item_t *items, size_t count)
{
	for (size_t i = 0; items != NULL && i < count; i++) {
		free(items[i].title);
		free(items[i].value);
	}
	free(items);
}

/** Replace annotations of a page that are not in the file.
 *
 * They are drawn on the page and saved to new files.
 */
errno_t preview_doc_set_notes(preview_doc_t *doc, size_t page,
    const pdf_note_t *notes, size_t count)
{
	const sysarg_t args[4] = { page };
	size_t size = 0;
	char *data, *pos;
	errno_t rc;

	for (size_t i = 0; i < count; i++) {
		size += sizeof(preview_note_data_t) + notes[i].npoints *
		    sizeof(vgfx_point_t);
		if (notes[i].text != NULL)
			size += str_size(notes[i].text) + 1;
	}
	data = malloc(size + 1);
	if (data == NULL)
		return ENOMEM;
	pos = data;
	for (size_t i = 0; i < count; i++) {
		const pdf_note_t *note = &notes[i];
		preview_note_data_t head = {
			.kind = note->kind,
			.color = note->color,
			.size = note->size,
			.npoints = note->npoints,
			.text_size = note->text != NULL ?
			    str_size(note->text) + 1 : 0
		};

		memcpy(pos, &head, sizeof(head));
		pos += sizeof(head);
		memcpy(pos, note->points, note->npoints *
		    sizeof(vgfx_point_t));
		pos += note->npoints * sizeof(vgfx_point_t);
		if (note->text != NULL)
			memcpy(pos, note->text, head.text_size);
		pos += head.text_size;
	}
	rc = request(doc, PREVIEW_DOC_NOTES, args, data, size, NULL, NULL);
	free(data);
	return rc;
}

/** Set which part of a picture is visible.
 *
 * The size of the page changes.
 *
 * @param rect Left, top, right and bottom in pixels or @c NULL for everything
 */
errno_t preview_doc_set_crop(preview_doc_t *doc, size_t page,
    const double *rect)
{
	const sysarg_t args[4] = { page };
	void *result;
	size_t size;
	errno_t rc;

	if (page >= doc->npages)
		return ENOENT;
	rc = request(doc, PREVIEW_DOC_CROP, args, rect != NULL ? (const void *)
	    rect : "", rect != NULL ? 4 * sizeof(double) : 0, &result, &size);
	if (rc != EOK)
		return rc;
	if (size == sizeof(preview_page_t))
		memcpy(&doc->pages[page], result, size);
	free(result);
	return EOK;
}

/** Make input with pages and a path. */
static char *make_input(const preview_write_page_t *pages, size_t count,
    const char *path, size_t *size)
{
	char *full = vfs_absolutize(path, NULL);
	preview_page_data_t *data;
	size_t len;

	if (full == NULL)
		return NULL;
	len = str_size(full) + 1;
	*size = count * sizeof(preview_page_data_t) + len;
	data = calloc(1, *size);
	if (data != NULL) {
		for (size_t i = 0; i < count; i++) {
			data[i].page = pages[i].page;
			data[i].rotate = pages[i].rotate;
		}
		memcpy(data + count, full, len);
	}
	free(full);
	return (char *) data;
}

/** Write new file.
 *
 * Existing file is replaced after the new one is complete. Only PDF can
 * have more pages, other formats get more files with numbers.
 *
 * @param pages Pages in the order in which they are written
 */
errno_t preview_doc_write(preview_doc_t *doc, const preview_write_t *params,
    const preview_write_page_t *pages, size_t count, const char *path)
{
	const sysarg_t args[4] = {
		params->format, params->dpi, params->quality, count
	};
	size_t size;
	char *input = make_input(pages, count, path, &size);
	errno_t rc;

	if (input == NULL)
		return ENOMEM;
	rc = request(doc, PREVIEW_DOC_WRITE, args, input, size, NULL, NULL);
	free(input);
	return rc;
}

/** Get drawing of pages that can be printed.
 *
 * @param result Place to store the drawing
 */
errno_t preview_doc_record(preview_doc_t *doc,
    const preview_write_page_t *pages, size_t count, doc_t **result)
{
	const sysarg_t args[4] = { count };
	char path[64];
	size_t size;
	char *input;
	errno_t rc;
	FILE *f;

	snprintf(path, sizeof(path), "/tmp/preview-%" PRIu64 ".doc",
	    doc->task);
	input = make_input(pages, count, path, &size);
	if (input == NULL)
		return ENOMEM;
	rc = request(doc, PREVIEW_DOC_RECORD, args, input, size, NULL, NULL);
	free(input);
	if (rc == EOK) {
		f = fopen(path, "rb");
		if (f != NULL) {
			rc = doc_load(f, result);
			(void) fclose(f);
		} else {
			rc = EIO;
		}
	}
	(void) remove(path);
	return rc;
}

/** @}
 */
