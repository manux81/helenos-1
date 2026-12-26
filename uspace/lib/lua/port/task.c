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

/** @addtogroup lua
 * @{
 */
/**
 * @file Running of programs
 */

#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <task.h>
#include "port.h"

/** Run a program and wait for it.
 *
 * There is no shell, the command is only divided to words. Double quotes can
 * be used around those with spaces.
 *
 * @param command Path of the program and its arguments, NULL asks if commands
 *                can be run
 * @return Exit code, 127 if the program could not be started
 */
int port_system(const char *command)
{
	const char *argv[32];
	char *copy;
	char *c;
	int argc = 0;
	task_id_t id;
	task_wait_t wait;
	task_exit_t texit;
	int retval;
	errno_t rc;

	if (command == NULL)
		return 1;
	copy = strdup(command);
	if (copy == NULL)
		return 127;

	c = copy;
	while (argc < 31) {
		while (*c == ' ')
			c++;
		if (*c == '\0')
			break;

		char end = *c == '"' ? '"' : ' ';

		if (end == '"')
			c++;
		argv[argc++] = c;
		while (*c != '\0' && *c != end)
			c++;
		if (*c != '\0')
			*c++ = '\0';
	}
	argv[argc] = NULL;

	rc = argc > 0 ? task_spawnv(&id, &wait, argv[0], argv) : ENOENT;
	free(copy);
	if (rc != EOK)
		return 127;
	if (task_wait(&wait, &texit, &retval) != EOK ||
	    texit != TASK_EXIT_NORMAL)
		return 126;
	return retval;
}

/** @}
 */
