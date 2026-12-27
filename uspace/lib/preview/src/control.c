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
 * @file Control of the Preview application
 *
 * There is only one application, everything opens in its window.
 */

#include <async.h>
#include <errno.h>
#include <fibril.h>
#include <ipc/preview.h>
#include <loc.h>
#include <macros.h>
#include <preview/control.h>
#include <stdlib.h>
#include <str.h>
#include <task.h>
#include <vfs/vfs.h>

#define APP "/app/preview"

struct preview {
	async_sess_t *sess;
};

/** Connect to the application.
 *
 * @param start Start it if it is not running
 * @param rpreview Place to store the connection
 * @return EOK on success, ENOENT if it is not running
 */
errno_t preview_connect(bool start, preview_t **rpreview)
{
	preview_t *preview;
	service_id_t sid;
	task_id_t id;
	errno_t rc;

	rc = loc_service_get_id(SERVICE_NAME_PREVIEW, &sid, 0);
	if (rc != EOK) {
		if (!start)
			return ENOENT;
		rc = task_spawnl(&id, NULL, APP, APP, "-s", NULL);
		if (rc != EOK)
			return rc;
		/* It can end without registering if there is no display */
		for (int i = 0; i < 100; i++) {
			fibril_usleep(100000);
			rc = loc_service_get_id(SERVICE_NAME_PREVIEW, &sid, 0);
			if (rc == EOK)
				break;
		}
		if (rc != EOK)
			return ETIMEOUT;
	}
	preview = calloc(1, sizeof(preview_t));
	if (preview == NULL)
		return ENOMEM;
	preview->sess = loc_service_connect(sid, INTERFACE_PREVIEW, 0);
	if (preview->sess == NULL) {
		free(preview);
		return ENOENT;
	}
	*rpreview = preview;
	return EOK;
}

/** Close connection.
 *
 * @param preview Connection or @c NULL
 */
void preview_disconnect(preview_t *preview)
{
	if (preview == NULL)
		return;
	async_hangup(preview->sess);
	free(preview);
}

/** Make request with data. */
static errno_t request(preview_t *preview, preview_request_t method,
    sysarg_t arg, const void *data, size_t size, sysarg_t *result)
{
	async_exch_t *exch = async_exchange_begin(preview->sess);
	ipc_call_t answer;
	aid_t req;
	errno_t rc, rc2;

	req = async_send_1(exch, method, arg, &answer);
	rc = async_data_write_start(exch, data, size);
	async_exchange_end(exch);
	async_wait_for(req, &rc2);
	if (rc2 != EOK || rc != EOK)
		return rc2 != EOK ? rc2 : rc;
	if (result != NULL)
		*result = ipc_get_arg1(&answer);
	return EOK;
}

/** Show files.
 *
 * It returns after the first one is open or an error is known.
 *
 * @param page Page of the first file from zero or @c SIZE_MAX
 */
errno_t preview_open_files(preview_t *preview, const char *const *paths,
    size_t count, size_t page)
{
	size_t size = 0;
	char *data = NULL;
	errno_t rc;

	for (size_t i = 0; i < count; i++) {
		char *path = vfs_absolutize(paths[i], NULL);
		size_t len;
		char *ndata;

		if (path == NULL) {
			free(data);
			return ENOENT;
		}
		len = str_size(path) + 1;
		ndata = realloc(data, size + len);
		if (ndata == NULL || size + len > DATA_XFER_LIMIT) {
			free(path);
			free(ndata != NULL ? ndata : data);
			return ENOMEM;
		}
		data = ndata;
		str_cpy(data + size, len, path);
		size += len;
		free(path);
	}
	rc = request(preview, PREVIEW_OPEN, page, data != NULL ? data : "",
	    max(size, (size_t) 1), NULL);
	free(data);
	return rc;
}

/** Go to a page of the current document, numbers are from zero. */
errno_t preview_go(preview_t *preview, size_t page)
{
	async_exch_t *exch = async_exchange_begin(preview->sess);
	errno_t rc = async_req_1_0(exch, PREVIEW_GO, page);

	async_exchange_end(exch);
	return rc;
}

/** Find text in the current document and show it.
 *
 * @param next Continue after what was found the last time
 * @param rpage Place to store the page
 * @return EOK on success, ENOENT if it is not there
 */
errno_t preview_find(preview_t *preview, const char *text, bool next,
    size_t *rpage)
{
	sysarg_t page = 0;
	errno_t rc;

	rc = request(preview, PREVIEW_FIND, next, text, str_size(text) + 1,
	    &page);
	if (rc == EOK && rpage != NULL)
		*rpage = page;
	return rc;
}

/** Show dialog for printing of the current document. */
errno_t preview_print(preview_t *preview)
{
	async_exch_t *exch = async_exchange_begin(preview->sess);
	errno_t rc = async_req_0_0(exch, PREVIEW_PRINT);

	async_exchange_end(exch);
	return rc;
}

/** Get description of open documents.
 *
 * Every line has these fields divided by tabulators: star at the current
 * document, path, page from one, number of pages, kind.
 *
 * @param rtext Place to store the text, the caller frees it
 */
errno_t preview_state(preview_t *preview, char **rtext)
{
	async_exch_t *exch;
	ipc_call_t answer;
	char *text = calloc(1, DATA_XFER_LIMIT + 1);
	aid_t req;
	errno_t rc, rc2;

	if (text == NULL)
		return ENOMEM;
	exch = async_exchange_begin(preview->sess);
	req = async_send_0(exch, PREVIEW_STATE, &answer);
	rc = async_data_read_start(exch, text, DATA_XFER_LIMIT);
	async_exchange_end(exch);
	async_wait_for(req, &rc2);
	if (rc != EOK || rc2 != EOK) {
		free(text);
		return rc2 != EOK ? rc2 : rc;
	}
	*rtext = text;
	return EOK;
}

/** @}
 */
