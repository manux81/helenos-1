/*
 * Copyright (c) 2027 Manuele Conti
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

/** @addtogroup libgamepad
 * @{
 */
/** @file Gamepads for programs
 */

#include <async.h>
#include <errno.h>
#include <gamepad.h>
#include <gamepad_srv.h>
#include <loc.h>
#include <stdlib.h>

/** Get names of connected gamepads.
 *
 * @param rnames Place to store a new array, the caller frees it and the names
 * @param rcount Place to store their number
 * @return EOK on success or an error code
 */
errno_t gamepad_list(char ***rnames, size_t *rcount)
{
	category_id_t category;
	service_id_t *services;
	char **names;
	size_t count;
	size_t found = 0;
	errno_t rc;

	*rnames = NULL;
	*rcount = 0;
	rc = loc_category_get_id(GAMEPAD_CATEGORY, &category, 0);
	if (rc != EOK)
		return rc;
	rc = loc_category_get_svcs(category, &services, &count);
	if (rc != EOK)
		return rc;
	names = calloc(count + 1, sizeof(char *));
	if (names == NULL) {
		free(services);
		return ENOMEM;
	}
	for (size_t i = 0; i < count; i++) {
		if (loc_service_get_name(services[i], &names[found]) == EOK)
			found++;
	}
	free(services);
	*rnames = names;
	*rcount = found;
	return EOK;
}

/** Open a gamepad.
 *
 * @param name Name from gamepad_list()
 * @param rpad Place to store it
 * @return EOK on success or an error code
 */
errno_t gamepad_open(const char *name, gamepad_t **rpad)
{
	gamepad_t *pad = calloc(1, sizeof(gamepad_t));
	service_id_t service;
	errno_t rc;

	if (pad == NULL)
		return ENOMEM;
	rc = loc_service_get_id(name, &service, 0);
	if (rc == EOK) {
		pad->sess = loc_service_connect(service, INTERFACE_DDF, 0);
		if (pad->sess == NULL)
			rc = EIO;
	}
	if (rc != EOK) {
		free(pad);
		return rc;
	}
	*rpad = pad;
	return EOK;
}

/** Close a gamepad, NULL is allowed. */
void gamepad_close(gamepad_t *pad)
{
	if (pad == NULL)
		return;
	(void) async_hangup(pad->sess);
	free(pad);
}

/** Ask the driver for a structure. */
static errno_t ask(gamepad_t *pad, gamepad_request_t request, void *data,
    size_t size)
{
	async_exch_t *exch = async_exchange_begin(pad->sess);
	ipc_call_t call;
	errno_t rc;
	errno_t result;
	aid_t id;

	if (exch == NULL)
		return ENOMEM;
	id = async_send_0(exch, request, &call);
	rc = async_data_read_start(exch, data, size);
	async_exchange_end(exch);
	async_wait_for(id, &result);
	return rc != EOK ? rc : result;
}

/** Get what the gamepad is.
 *
 * @return EOK on success, another value also if it was disconnected
 */
errno_t gamepad_get_info(gamepad_t *pad, gamepad_info_t *info)
{
	return ask(pad, GAMEPAD_GET_INFO, info, sizeof(*info));
}

/** Get what is pressed now.
 *
 * @return EOK on success, another value also if it was disconnected
 */
errno_t gamepad_get_state(gamepad_t *pad, gamepad_state_t *state)
{
	return ask(pad, GAMEPAD_GET_STATE, state, sizeof(*state));
}

/** Shake the gamepad until this is called again.
 *
 * @param pad    The gamepad
 * @param strong Speed of the heavy motor from 0 to 255
 * @param weak   Speed of the light motor from 0 to 255
 * @return EOK on success, ENOTSUP if it cannot do it
 */
errno_t gamepad_rumble(gamepad_t *pad, unsigned strong, unsigned weak)
{
	async_exch_t *exch = async_exchange_begin(pad->sess);
	errno_t rc;

	if (exch == NULL)
		return ENOMEM;
	rc = async_req_2_0(exch, GAMEPAD_RUMBLE, strong, weak);
	async_exchange_end(exch);
	return rc;
}

/** @}
 */
