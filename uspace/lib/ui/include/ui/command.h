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

/** @addtogroup libui
 * @{
 */
/**
 * @file Commands for other programs
 */

#ifndef _UI_COMMAND_H
#define _UI_COMMAND_H

#include <errno.h>
#include <gfx/coord.h>
#include <port.h>
#include <stdbool.h>
#include <stddef.h>
#include <types/ui/ui.h>
#include <types/ui/window.h>

/** Command which the application offers to agents and other programs */
typedef struct ui_command {
	const char *name;
	/** Names of arguments separated by commas */
	const char *args;
	/** Explanation, one line */
	const char *text;
	/** It does not change anything */
	bool read;
	/** Do it, called with the UI lock. See @c port_handler_t. */
	port_handler_t run;
} ui_command_t;

extern void ui_set_commands(ui_t *, const ui_command_t *, size_t, void *);
extern char *ui_port_add_window(char *, ui_window_t *);
extern char *ui_port_add_part(char *, const gfx_rect_t *, const char *,
    const char *);

#endif

/** @}
 */
