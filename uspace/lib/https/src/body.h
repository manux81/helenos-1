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

/** @addtogroup libhttps
 * @{
 */
/**
 * @file Framing of HTTP/1.1 responses
 */

#ifndef _HTTPS_PRIVATE_BODY_H
#define _HTTPS_PRIVATE_BODY_H

#include <errno.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/** Reads some bytes, zero bytes means end of the stream. */
typedef errno_t (*body_read_t)(void *, void *, size_t, size_t *);

/** Response being received */
typedef struct {
	body_read_t read;
	void *arg;
	/** Data which were received, but not used yet */
	uint8_t buf[16384];
	size_t pos;
	size_t len;
	/** Bytes left in the body or in the current chunk */
	uint64_t left;
	/** Length of the whole body if it is known */
	uint64_t length;
	/** Called for each header or @c NULL */
	void (*header)(void *, const char *, const char *);
	void *header_arg;
	/** Header Location or @c NULL */
	char *location;
	bool chunked;
	/** The body ends when the connection is closed */
	bool until_close;
	/** Not the first chunk, there is a line end before the next one */
	bool more_chunks;
	bool done;
	/** The server does not close the connection after the response */
	bool keep_alive;
} body_t;

extern void body_init(body_t *, body_read_t, void *);
extern void body_fini(body_t *);
extern errno_t body_start(body_t *, bool, int *);
extern errno_t body_get(body_t *, void *, size_t, size_t *);

#endif

/** @}
 */
