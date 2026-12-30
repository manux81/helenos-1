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

/** @addtogroup libport
 * @{
 */
/**
 * @file Commands for other programs
 */

#include <async.h>
#include <inttypes.h>
#include <loc.h>
#include <macros.h>
#include <port.h>
#include <restart.h>
#include <stdio.h>
#include <stdlib.h>
#include <str.h>
#include "../private/port.h"

/** Write a command as text. */
static char *format(const port_request_t *request)
{
	const char *args[2 * port_max_args + 2] = { "" };
	size_t count = 1;

	for (size_t i = 0; i < request->nargs && i < port_max_args; i++) {
		args[count++] = request->args[i].name;
		args[count++] = request->args[i].value;
	}
	args[count] = NULL;
	return restart_format(request->command, args);
}

/** Get the whole answer.
 *
 * @param sess Session
 * @param size Its size
 * @param ranswer Place to store new string
 */
static errno_t get_answer(async_sess_t *sess, size_t size, char **ranswer)
{
	char *answer = malloc(size + 1);
	size_t pos = 0;
	errno_t rc = EOK;

	if (answer == NULL)
		return ENOMEM;
	while (rc == EOK && pos < size) {
		size_t part = min(size - pos, (size_t) DATA_XFER_LIMIT);
		async_exch_t *exch = async_exchange_begin(sess);
		aid_t req = async_send_1(exch, PORT_ANSWER, pos, NULL);
		errno_t retval;

		rc = async_data_read_start(exch, answer + pos, part);
		async_exchange_end(exch);
		async_wait_for(req, &retval);
		if (rc == EOK)
			rc = retval;
		pos += part;
	}
	if (rc != EOK) {
		free(answer);
		return rc;
	}
	answer[size] = '\0';
	*ranswer = answer;
	return EOK;
}

/** Do a command in another program and wait for it.
 *
 * @param task Program
 * @param request Command
 * @param answer Place to store new string, it can be @c NULL
 * @return EOK on success, ENOENT if the program does not have a port or an
 *         error code from the program
 */
errno_t port_call(task_id_t task, const port_request_t *request, char **answer)
{
	char name[40];
	service_id_t sid;
	async_sess_t *sess;
	async_exch_t *exch;
	ipc_call_t reply;
	aid_t req;
	char *text;
	errno_t rc;
	errno_t retval;

	*answer = NULL;
	(void) snprintf(name, sizeof(name), PORT_SERVICE, task);
	rc = loc_service_get_id(name, &sid, 0);
	if (rc != EOK)
		return rc;
	text = format(request);
	if (text == NULL)
		return ENOMEM;
	if (str_size(text) > DATA_XFER_LIMIT) {
		free(text);
		return ELIMIT;
	}
	sess = loc_service_connect(sid, INTERFACE_PORT, 0);
	if (sess == NULL) {
		free(text);
		return ENOENT;
	}

	exch = async_exchange_begin(sess);
	req = async_send_0(exch, PORT_RUN, &reply);
	rc = async_data_write_start(exch, text, str_size(text));
	async_exchange_end(exch);
	free(text);
	async_wait_for(req, &retval);
	if (rc == EOK)
		rc = retval;
	if (rc == EOK && ipc_get_arg1(&reply) > 0)
		rc = get_answer(sess, ipc_get_arg1(&reply), answer);
	if (rc == EOK)
		rc = (errno_t) ipc_get_arg2(&reply);
	async_hangup(sess);
	return rc;
}

/** @}
 */
