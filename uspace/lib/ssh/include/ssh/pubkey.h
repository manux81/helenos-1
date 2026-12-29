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
 * @file Public keys and their signatures
 */

#ifndef SSH_PUBKEY_H
#define SSH_PUBKEY_H

#include <ssh/buf.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum {
	pubkey_max_size = 2048
};

/** Algorithm of signatures and type of keys which it belongs to */
typedef struct {
	const char *alg;
	const char *type;
} pubkey_alg_t;

/** Supported algorithms from the best one, the last one is NULL */
extern const pubkey_alg_t pubkey_algs[];

extern const char *pubkey_type(const char *);
extern bool pubkey_verify(const char *, const uint8_t *, size_t,
    const uint8_t *, size_t, const uint8_t *, size_t);
extern void pubkey_fingerprint(const uint8_t *, size_t, char *, size_t);

#endif

/** @}
 */
