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

/** @addtogroup rx
 * @{
 */
/**
 * @file Do commands in running applications
 *
 * It has the name of the program which did it with ARexx on Amiga.
 */

#include <errno.h>
#include <inttypes.h>
#include <port.h>
#include <stdio.h>
#include <stdlib.h>
#include <str.h>
#include <str_error.h>

#define NAME "rx"

static void print_syntax(void)
{
	printf("Control running applications by their commands.\n"
	    "Syntax:\n"
	    "  %s                   show running applications\n"
	    "  %s <app>             show commands of an application\n"
	    "  %s <app> <command> [<argument>=<value>...]\n\n"
	    "<app> is a number, a name or a part of it.\n"
	    "Example: %s Calculator press button=7\n",
	    NAME, NAME, NAME, NAME);
}

static int list(void)
{
	port_app_t *apps;
	size_t count;
	errno_t rc = port_list(&apps, &count);

	if (rc != EOK) {
		printf(NAME ": the desktop is not running (%s)\n",
		    str_error(rc));
		return 1;
	}
	for (size_t i = 0; i < count; i++) {
		printf("%6" PRIu64 "  %s%s\n", apps[i].task, apps[i].name,
		    apps[i].port ? "" : apps[i].menu != 0 ? "  (only menu)" :
		    "  (no commands)");
	}
	free(apps);
	return 0;
}

/** Take the next part of a text. */
static char *next_part(char **text, char end)
{
	char *part = *text;
	char *pos = str_chr(part, end);

	if (pos != NULL)
		*pos++ = '\0';
	else
		pos = part + str_size(part);
	*text = pos;
	return part;
}

static int describe(const port_app_t *app)
{
	char *answer;
	char *text;
	errno_t rc = port_describe(app, &answer);

	if (rc != EOK) {
		printf(NAME ": %s\n", rc == EPERM ?
		    "this application cannot be controlled by others" :
		    rc == ENOENT ? "it does not have any commands" :
		    str_error(rc));
		return 1;
	}
	text = answer;
	while (*text != '\0') {
		char *line = next_part(&text, '\n');
		char *name;

		(void) next_part(&line, '\t');
		name = next_part(&line, '\t');
		printf("%s(%s)", name, next_part(&line, '\t'));
		printf("\n    %s\n", line);
	}
	free(answer);
	return 0;
}

int main(int argc, char *argv[])
{
	port_arg_t args[port_max_args];
	port_request_t request = { .args = args };
	port_app_t app;
	char *answer;
	errno_t rc;

	if (argc == 1)
		return list();
	if (argv[1][0] == '-' || argc > port_max_args + 3) {
		print_syntax();
		return str_cmp(argv[1], "--help") == 0 ? 0 : 1;
	}
	rc = port_find(argv[1], &app, &answer);
	if (rc != EOK) {
		printf(NAME ": %s\n", answer != NULL ? answer :
		    str_error(rc));
		return 1;
	}
	if (argc == 2)
		return describe(&app);

	request.command = argv[2];
	for (int i = 3; i < argc; i++) {
		char *value = str_chr(argv[i], '=');

		if (value == NULL) {
			print_syntax();
			return 1;
		}
		*value++ = '\0';
		args[request.nargs].name = argv[i];
		args[request.nargs++].value = value;
	}
	rc = port_run(&app, &request, &answer);
	if (answer != NULL)
		printf("%s\n", answer);
	else if (rc != EOK)
		printf(NAME ": %s\n", str_error(rc));
	free(answer);
	return rc == EOK ? 0 : 1;
}

/** @}
 */
