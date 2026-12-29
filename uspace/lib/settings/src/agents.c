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

/** @addtogroup libsettings
 * @{
 */
/**
 * @file Accounts of agents, the program /app/agents keeps them with their keys
 */

#include <async.h>
#include <errno.h>
#include <loc.h>
#include <settings_agents.h>
#include <stdio.h>
#include <stdlib.h>
#include <str.h>
#include "../private/settings.h"

enum {
	max_accounts = 32
};

static async_sess_t *agents_connect(void)
{
	service_id_t sid;

	if (loc_service_get_id(AGENTS_SERVICE, &sid, 0) != EOK)
		return NULL;
	return loc_service_connect(sid, INTERFACE_ANY, 0);
}

static errno_t agents_request(sysarg_t method, sysarg_t arg)
{
	async_sess_t *sess = agents_connect();
	async_exch_t *exch;
	errno_t rc;

	if (sess == NULL)
		return ENOENT;
	exch = async_exchange_begin(sess);
	rc = async_req_1_0(exch, method, arg);
	async_exchange_end(exch);
	(void) async_hangup(sess);
	return rc;
}

/** Get all services with AI and accounts there.
 *
 * @param raccounts Place to store new array
 * @param rcount Place to store its size
 * @return EOK on success, ENOENT if agents are not running or an error code
 */
errno_t agents_accounts(agents_account_t **raccounts, size_t *rcount)
{
	async_sess_t *sess = agents_connect();
	agents_account_t *accounts;
	async_exch_t *exch;
	ipc_call_t answer;
	aid_t req;
	errno_t rc;
	errno_t retval;

	if (sess == NULL)
		return ENOENT;
	accounts = calloc(max_accounts, sizeof(agents_account_t));
	if (accounts == NULL) {
		(void) async_hangup(sess);
		return ENOMEM;
	}
	exch = async_exchange_begin(sess);
	req = async_send_0(exch, AGENTS_GET_ACCOUNTS, &answer);
	rc = async_data_read_start(exch, accounts,
	    max_accounts * sizeof(agents_account_t));
	async_exchange_end(exch);
	async_wait_for(req, &retval);
	(void) async_hangup(sess);
	if (rc == EOK)
		rc = retval;
	if (rc != EOK) {
		free(accounts);
		return rc;
	}
	*rcount = ipc_get_arg1(&answer);
	if (*rcount > max_accounts)
		*rcount = max_accounts;
	*raccounts = accounts;
	return EOK;
}

/** Use an account for new conversations. */
errno_t agents_select(unsigned id)
{
	return agents_request(AGENTS_SELECT, id);
}

/** Sign out and forget the key. */
errno_t agents_forget(unsigned id)
{
	return agents_request(AGENTS_FORGET, id);
}

/** Open the window where the user can sign in. */
errno_t agents_show_accounts(void)
{
	return agents_request(AGENTS_SHOW_ACCOUNTS, 0);
}

static errno_t service_choices(setting_choice_t **list, size_t *count)
{
	agents_account_t *accounts;
	size_t all;
	errno_t rc = agents_accounts(&accounts, &all);

	if (rc != EOK)
		return rc;
	*count = 0;
	*list = calloc(all + 1, sizeof(setting_choice_t));
	for (size_t i = 0; *list != NULL && i < all; i++) {
		setting_choice_t *choice = &(*list)[*count];

		if (!accounts[i].ready)
			continue;
		str_cpy(choice->value, sizeof(choice->value), accounts[i].name);
		str_cpy(choice->name, sizeof(choice->name), accounts[i].name);
		(*count)++;
	}
	free(accounts);
	return *list != NULL ? EOK : ENOMEM;
}

static errno_t get_service(setting_value_t *value)
{
	agents_account_t *accounts;
	size_t count;
	errno_t rc = agents_accounts(&accounts, &count);

	if (rc != EOK)
		return rc;
	for (size_t i = 0; i < count; i++) {
		if (accounts[i].current && accounts[i].ready) {
			str_cpy(value->text, sizeof(value->text),
			    accounts[i].name);
		}
	}
	free(accounts);
	return EOK;
}

static errno_t set_service(const setting_value_t *value)
{
	agents_account_t *accounts;
	size_t count;
	errno_t rc = agents_accounts(&accounts, &count);

	if (rc != EOK)
		return rc;
	rc = EINVAL;
	for (size_t i = 0; i < count; i++) {
		if (accounts[i].ready &&
		    str_cmp(accounts[i].name, value->text) == 0) {
			rc = agents_select(accounts[i].id);
			break;
		}
	}
	free(accounts);
	return rc;
}

const setting_t settings_agents[] = {
	{
		.key = "agents.service",
		.name = "AI service",
		.text = "New conversations with agents use it",
		.type = setting_choice,
		.sensitive = true,
		.choices = service_choices,
		.get = get_service,
		.set = set_service
	},
	{ .key = NULL }
};

/** @}
 */
