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
 * @file Port of an application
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

static port_handler_t port_handler;
static void *port_arg;

/** Get an argument of a command.
 *
 * @return Its value or @c NULL if it is missing
 */
const char *port_get(const port_request_t *request, const char *name)
{
	for (size_t i = 0; i < request->nargs; i++) {
		if (str_cmp(request->args[i].name, name) == 0)
			return request->args[i].value;
	}
	return NULL;
}

/** Do a command from a client.
 *
 * @param answer Answer to the previous one, it is replaced
 * @return Result for the client
 */
static errno_t run(char **answer)
{
	port_arg_t args[port_max_args];
	port_request_t request = { .args = args };
	restart_t *text;
	char *data;
	errno_t rc;

	free(*answer);
	*answer = NULL;
	rc = async_data_write_accept((void **) &data, true, 0,
	    DATA_XFER_LIMIT, 0, NULL);
	if (rc != EOK)
		return rc;
	/* It is written in the same way as arguments of programs */
	rc = restart_parse(data, &text);
	free(data);
	if (rc != EOK)
		return rc;
	request.command = text->cwd;
	for (size_t i = 1; i + 1 < text->argc && request.nargs <
	    port_max_args; i += 2) {
		args[request.nargs].name = text->argv[i];
		args[request.nargs++].value = text->argv[i + 1];
	}
	rc = port_handler(port_arg, &request, answer);
	restart_free(text);
	return rc;
}

/** Send a part of the answer. */
static errno_t send_answer(const char *answer, size_t pos)
{
	size_t length = answer != NULL ? str_size(answer) : 0;
	ipc_call_t call;
	size_t size;

	if (!async_data_read_receive(&call, &size)) {
		async_answer_0(&call, EINVAL);
		return EINVAL;
	}
	if (pos >= length) {
		async_answer_0(&call, ENOENT);
		return ENOENT;
	}
	return async_data_read_finalize(&call, answer + pos,
	    min(size, length - pos));
}

static void port_connection(ipc_call_t *icall, void *arg)
{
	char *answer = NULL;
	ipc_call_t call;
	errno_t rc;

	async_accept_0(icall);
	while (true) {
		async_get_call(&call);
		if (ipc_get_imethod(&call) == 0) {
			async_answer_0(&call, EOK);
			break;
		}
		switch (ipc_get_imethod(&call)) {
		case PORT_RUN:
			rc = run(&answer);
			/* The answer is needed also after an error */
			async_answer_2(&call, EOK, answer != NULL ?
			    str_size(answer) : 0, (sysarg_t) rc);
			break;
		case PORT_ANSWER:
			async_answer_0(&call, send_answer(answer,
			    ipc_get_arg1(&call)));
			break;
		default:
			async_answer_0(&call, ENOTSUP);
		}
	}
	free(answer);
}

/** Open the port of this program.
 *
 * @param handler Function which does commands
 * @param arg Its argument
 * @return EOK on success, EEXIST if it is open or an error code
 */
errno_t port_start(port_handler_t handler, void *arg)
{
	char name[40];
	loc_srv_t *srv;
	service_id_t sid;
	port_id_t port;
	errno_t rc;

	if (port_handler != NULL)
		return EEXIST;
	port_handler = handler;
	port_arg = arg;
	(void) snprintf(name, sizeof(name), PORT_SERVICE, task_get_id());
	rc = async_create_port(INTERFACE_PORT, port_connection, NULL, &port);
	if (rc == EOK)
		rc = loc_server_register("port", &srv);
	if (rc == EOK)
		rc = loc_service_register(srv, name, port, &sid);
	return rc;
}

static errno_t refuse(void *arg, const port_request_t *request, char **answer)
{
	*answer = str_dup("This program cannot be controlled by others.");
	return EPERM;
}

/** Do not let others control this program, not even by its menu.
 *
 * It is meant for programs where the user allows something to others.
 *
 * @return EOK on success or an error code
 */
errno_t port_refuse(void)
{
	return port_start(refuse, NULL);
}

/** @}
 */
