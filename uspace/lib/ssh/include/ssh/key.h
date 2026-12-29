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

/** @addtogroup libssh
 * @{
 */
/**
 * @file Private keys
 */

#ifndef SSH_KEY_H
#define SSH_KEY_H

#include <errno.h>
#include <mbedtls/pk.h>
#include <ssh/buf.h>
#include <ssh/transport.h>
#include <stdbool.h>

/** Key ECDSA with the curve P-256 */
typedef struct {
	mbedtls_pk_context pk;
	/** Public key in the form for messages */
	buf_t public;
} user_key_t;

#define KEY_ALGORITHM "ecdsa-sha2-nistp256"

#define KEY_FILE "id_ecdsa"
#define KEY_FILE_HOST "host_ecdsa"

extern errno_t key_load(user_key_t *, const char *, const char **);
extern void key_free(user_key_t *);
extern errno_t key_create(const char *);
extern errno_t key_line(const user_key_t *, const char *, char *, size_t);
extern errno_t key_sign(ssh_t *, user_key_t *, const buf_t *, buf_t *);

#endif

/** @}
 */
