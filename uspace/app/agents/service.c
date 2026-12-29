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
 * @file Only one instance of the application runs
 */

#include <async.h>
#include <clipboard.h>
#include <errno.h>
#include <loc.h>
#include <stdio.h>
#include <stdlib.h>
#include <str.h>
#include <str_error.h>
#include "agent.h"
#include "service.h"

#define SERVICE_NAME "desktop/agents"

/** The only request, a text for an agent follows */
enum {
	service_ask = IPC_FIRST_USER_METHOD
};

enum {
	max_text = 4000
};

/** The window should be shown */
bool service_show;
/** Text for a new conversation or @c NULL, the reader frees it */
char *service_prompt;

/** Somebody has connected, to show the window or to ask an agent. */
static void service_conn(ipc_call_t *icall, void *arg)
{
	ipc_call_t call;
	bool asked = false;
	char *text;
	errno_t rc;

	(void) arg;
	async_accept_0(icall);

	while (async_get_call(&call) && ipc_get_imethod(&call)) {
		if (ipc_get_imethod(&call) != service_ask) {
			async_answer_0(&call, ENOTSUP);
			continue;
		}
		asked = true;
		rc = async_data_write_accept((void **) &text, true, 1, max_text, 0,
		    NULL);
		if (rc == EOK) {
			free(service_prompt);
			service_prompt = text;
			agent_changes++;
		}
		async_answer_0(&call, rc);
	}
	async_answer_0(&call, EOK);
	if (!asked) {
		service_show = true;
		agent_changes++;
	}
}

char *clipboard_text(void)
{
	char *text;

	return clipboard_get_str(&text) == EOK ? text : NULL;
}

/** Give a text to the running instance. */
static errno_t send_text(async_sess_t *sess, const char *text)
{
	async_exch_t *exch = async_exchange_begin(sess);
	ipc_call_t answer;
	aid_t req = async_send_0(exch, service_ask, &answer);
	errno_t rc = async_data_write_start(exch, text, str_size(text));
	errno_t result;

	async_exchange_end(exch);
	async_wait_for(req, &result);
	return rc != EOK ? rc : result;
}

/** Ask the running instance to show its window.
 *
 * @param text Start a conversation with this text, or @c NULL
 * @return @c true if there is one
 */
bool service_call(const char *text)
{
	async_sess_t *sess;
	service_id_t sid;
	errno_t rc = EOK;

	if (loc_service_get_id(SERVICE_NAME, &sid, 0) != EOK)
		return false;
	sess = loc_service_connect(sid, INTERFACE_ANY, 0);
	if (sess == NULL)
		return false;
	if (text != NULL)
		rc = send_text(sess, text);
	if (rc != EOK)
		printf("agents: cannot send the text: %s\n", str_error(rc));
	(void) async_hangup(sess);
	return true;
}

/** Let other instances find this one. */
void service_start(void)
{
	loc_srv_t *srv;
	service_id_t sid;

	async_set_fallback_port_handler(service_conn, NULL);
	if (loc_server_register("agents", &srv) != EOK ||
	    loc_service_register(srv, SERVICE_NAME, fallback_port_id, &sid) !=
	    EOK)
		printf("agents: cannot register service\n");
}

/** @}
 */
