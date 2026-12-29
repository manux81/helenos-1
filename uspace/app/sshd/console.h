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

/** @addtogroup sshd
 * @{
 */
/**
 * @file Terminal of a client
 */

#ifndef SSHD_CONSOLE_H
#define SSHD_CONSOLE_H

#include <async.h>
#include <errno.h>
#include <io/con_srv.h>
#include <loc.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct console console_t;

/** Send output of programs, it can wait until the client reads it */
typedef errno_t (*console_send_t)(void *, bool, const void *, size_t);

/** The program has read some input, the client can send more */
typedef void (*console_taken_t)(void *, size_t);

typedef struct {
	console_send_t send;
	console_taken_t taken;
	void *arg;
	/** Size of the terminal, zeros if programs have only files */
	unsigned cols;
	unsigned rows;
} console_params_t;

extern errno_t console_server_init(void);
extern errno_t console_create(const console_params_t *, console_t **);
extern void console_destroy(console_t *);
extern void console_put_input(console_t *, const uint8_t *, size_t);
extern void console_end_input(console_t *);
extern void console_abort(console_t *);
extern void console_resize(console_t *, unsigned, unsigned);
extern void console_reset(console_t *);
extern errno_t console_open(console_t *, int *, int *);

#endif

/** @}
 */
