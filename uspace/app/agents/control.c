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
 * @file Commands of running applications
 *
 * Agents use applications by their commands, see port.h. What an application
 * says that it only reads is done without asking, the user has to allow
 * everything else.
 */

#include <errno.h>
#include <inttypes.h>
#include <port.h>
#include <stdio.h>
#include <stdlib.h>
#include <str.h>
#include <str_error.h>
#include "control.h"

/** Find the application, explain it if it is not possible. */
static bool find_app(const json_t *args, port_app_t *app, strbuf_t *out)
{
	char *problem;
	errno_t rc = port_find(json_str(args, "app"), app, &problem);

	if (rc == EOK)
		return true;
	strbuf_add(out, problem != NULL ? problem : str_error(rc));
	free(problem);
	return false;
}

/** Explain an error if the application has not done it. */
static void explain(errno_t rc, strbuf_t *out)
{
	strbuf_add(out, rc == EPERM ? "This application cannot be controlled "
	    "by others." : rc == ENOENT ? "It does not have any commands." :
	    str_error(rc));
}

/** Get arguments of the command. */
static void get_args(const json_t *args, port_arg_t *list,
    port_request_t *request)
{
	const json_t *arg = json_get(args, "arguments");

	request->command = json_str(args, "command");
	request->args = list;
	request->nargs = 0;
	arg = arg != NULL ? arg->child : NULL;
	for (; arg != NULL && request->nargs < port_max_args;
	    arg = arg->next) {
		list[request->nargs].name = json_str(arg, "name");
		list[request->nargs++].value = json_str(arg, "value");
	}
}

/** Decide what is going to be done, see tool_plan(). */
bool control_plan(const json_t *args, tool_plan_t *plan, strbuf_t *out)
{
	const char *action = json_str(args, "action");
	port_arg_t list[port_max_args];
	port_request_t request;
	port_app_t app;
	char *commands;
	errno_t rc;

	if (str_cmp(action, "list") == 0) {
		(void) snprintf(plan->summary, sizeof(plan->summary),
		    "Looking at running applications");
		return true;
	}
	if (!find_app(args, &app, out))
		return false;
	/* Do not ask the user about something that cannot be done */
	rc = port_describe(&app, &commands);
	if (rc != EOK) {
		explain(rc, out);
		return false;
	}
	free(commands);
	if (str_cmp(action, "describe") == 0) {
		(void) snprintf(plan->summary, sizeof(plan->summary),
		    "Looking at commands of %s", app.name);
		return true;
	}
	if (str_cmp(action, "call") != 0) {
		strbuf_add(out, "Unknown action.");
		return false;
	}

	get_args(args, list, &request);
	if (port_is_read(&app, request.command)) {
		(void) snprintf(plan->summary, sizeof(plan->summary),
		    "Reading %s from %s", request.command, app.name);
		return true;
	}
	plan->ask = true;
	(void) snprintf(plan->summary, sizeof(plan->summary), "%s in %s",
	    request.command, app.name);
	for (size_t i = 0; i < request.nargs; i++) {
		strbuf_printf(&plan->detail, "%s: %s\n", request.args[i].name,
		    request.args[i].value);
	}
	return true;
}

static bool list_apps(strbuf_t *out)
{
	port_app_t *apps;
	size_t count;
	errno_t rc = port_list(&apps, &count);

	if (rc != EOK) {
		strbuf_add(out, str_error(rc));
		return false;
	}
	for (size_t i = 0; i < count; i++) {
		strbuf_printf(out, "%" PRIu64 "\t%s\n", apps[i].task,
		    apps[i].name);
	}
	if (count == 0)
		strbuf_add(out, "No applications are running.");
	free(apps);
	return true;
}

/** Do it, see tool_run(). */
bool control_run(const json_t *args, strbuf_t *out)
{
	const char *action = json_str(args, "action");
	port_arg_t list[port_max_args];
	port_request_t request;
	port_app_t app;
	char *answer = NULL;
	errno_t rc;

	if (str_cmp(action, "list") == 0)
		return list_apps(out);
	/* It could end while the user was thinking */
	if (!find_app(args, &app, out))
		return false;
	if (str_cmp(action, "describe") == 0) {
		rc = port_describe(&app, &answer);
	} else {
		get_args(args, list, &request);
		rc = port_run(&app, &request, &answer);
	}
	if (answer != NULL) {
		strbuf_add(out, answer);
	} else if (rc != EOK) {
		explain(rc, out);
	}
	free(answer);
	return rc == EOK;
}

/** @}
 */
