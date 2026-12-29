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
#include <settings.h>
#include <settings_agents.h>
#include <stdio.h>
#include <stdlib.h>
#include <str.h>
#include <str_error.h>
#include "agent.h"
#include "service.h"

#define SERVICE_NAME AGENTS_SERVICE

enum {
	max_text = 4000
};

/** The window should be shown */
bool service_show;
/** The window with accounts should be shown */
bool service_accounts;
/** Text for a new conversation or @c NULL, the reader frees it */
char *service_prompt;

/** Send accounts without their keys. */
static void send_accounts(ipc_call_t *icall)
{
	agents_account_t *list;
	ipc_call_t call;
	size_t size;
	errno_t rc;

	if (!async_data_read_receive(&call, &size)) {
		async_answer_0(&call, EREFUSED);
		async_answer_0(icall, EREFUSED);
		return;
	}
	list = calloc(acct_count, sizeof(agents_account_t));
	if (list == NULL || size < acct_count * sizeof(agents_account_t)) {
		rc = list == NULL ? ENOMEM : ELIMIT;
		free(list);
		async_answer_0(&call, rc);
		async_answer_0(icall, rc);
		return;
	}
	for (unsigned i = 0; i < acct_count; i++) {
		const account_t *acct = &accounts[i];

		list[i].id = i;
		list[i].ready = account_ready(i);
		list[i].current = account_current == (acct_id_t) i;
		str_cpy(list[i].name, sizeof(list[i].name), acct->label);
		if (acct->model.name != NULL) {
			str_cpy(list[i].model, sizeof(list[i].model),
			    acct->model.name);
		}
		if (acct->user != NULL || acct->host != NULL) {
			str_cpy(list[i].user, sizeof(list[i].user),
			    acct->user != NULL ? acct->user : i == acct_other ?
			    acct->host : "");
		}
	}
	rc = async_data_read_finalize(&call, list,
	    acct_count * sizeof(agents_account_t));
	free(list);
	async_answer_1(icall, rc, acct_count);
}

/** Do what the system settings want. */
static void settings_request(ipc_call_t *call)
{
	sysarg_t id = ipc_get_arg1(call);

	switch (ipc_get_imethod(call)) {
	case AGENTS_GET_ACCOUNTS:
		send_accounts(call);
		return;
	case AGENTS_SELECT:
		if (id >= acct_count || !account_ready(id)) {
			async_answer_0(call, ENOENT);
			return;
		}
		account_select(id);
		break;
	case AGENTS_FORGET:
		if (id >= acct_count) {
			async_answer_0(call, ENOENT);
			return;
		}
		account_forget(id);
		break;
	case AGENTS_SHOW_ACCOUNTS:
		service_accounts = true;
		break;
	default:
		async_answer_0(call, ENOTSUP);
		return;
	}
	agent_changes++;
	async_answer_0(call, EOK);
}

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
		asked = true;
		if (ipc_get_imethod(&call) != AGENTS_ASK) {
			settings_request(&call);
			continue;
		}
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
	aid_t req = async_send_0(exch, AGENTS_ASK, &answer);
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
