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
 * @file Commands which applications offer to other programs
 *
 * Every application with a window has a port. Agents, scripts and the command
 * rx use it to find out what the application can do and to do it, without
 * moving the mouse. The idea is from ARexx on Amiga.
 *
 * A command has a name and arguments, which are texts with names. The answer
 * is a text too. Every port has the command "describe". Its answer has a line
 * for each command with fields separated by tabs: "read" if it changes nothing
 * or "change", name, names of arguments separated by commas, explanation.
 */

#ifndef LIBPORT_PORT_H
#define LIBPORT_PORT_H

#include <errno.h>
#include <stdbool.h>
#include <stddef.h>
#include <task.h>

#define PORT_DESCRIBE "describe"

enum {
	port_max_args = 24,
	port_name_size = 128
};

/** Argument of a command */
typedef struct {
	const char *name;
	const char *value;
} port_arg_t;

/** Command from another program */
typedef struct {
	const char *command;
	const port_arg_t *args;
	size_t nargs;
} port_request_t;

/** Function which does a command.
 *
 * It is called in a fibril of the client. The answer is a new string, it
 * explains the problem if the function returns an error.
 */
typedef errno_t (*port_handler_t)(void *, const port_request_t *, char **);

/** Running application */
typedef struct {
	task_id_t task;
	/** Title of its first window */
	char name[port_name_size];
	sysarg_t window;
	/** Its window with a menu or zero */
	sysarg_t menu;
	/** It has a port, otherwise there is only the menu */
	bool port;
} port_app_t;

extern errno_t port_start(port_handler_t, void *);
extern errno_t port_refuse(void);
extern const char *port_get(const port_request_t *, const char *);

extern errno_t port_call(task_id_t, const port_request_t *, char **);

extern errno_t port_list(port_app_t **, size_t *);
extern errno_t port_find(const char *, port_app_t *, char **);
extern errno_t port_describe(const port_app_t *, char **);
extern bool port_is_read(const port_app_t *, const char *);
extern errno_t port_run(const port_app_t *, const port_request_t *, char **);

#endif

/** @}
 */
