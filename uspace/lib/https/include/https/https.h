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
 * @file Client of HTTP over TLS
 *
 * Certificates of servers are always verified. There is no way to turn it
 * off, only a file with other trusted certificates can be given. HTTP without
 * TLS can be used only for servers in the local network, unless the caller
 * allows it for public data.
 */

#ifndef _HTTPS_HTTPS_H
#define _HTTPS_HTTPS_H

#include <errno.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/** Size of a body that is not known in advance */
#define HTTPS_UNKNOWN_SIZE UINT64_MAX

enum {
	https_sha1_size = 20,
	https_sha256_size = 32
};

/** Connection to a server */
typedef struct https https_t;

/** Called for each header of a response: argument, name and value */
typedef void (*https_header_t)(void *, const char *, const char *);

/** Parameters of a connection */
typedef struct {
	/** Host name, must be the same as in the certificate */
	const char *host;
	uint16_t port;
	/** Connect to this address instead of finding it by the name, or
	 * @c NULL
	 */
	const char *address;
	/** Do not use TLS, only for private addresses */
	bool plain;
	/** Allow @c plain for all addresses, never use it for secrets */
	bool plain_public;
	/** File with trusted certificates (PEM) or @c NULL for the system one */
	const char *ca_file;
	/** Encodings of the body which the caller can decode, for example
	 * "gzip", or @c NULL if the body has to be sent as it is
	 */
	const char *encodings;
	/** Seconds without data after which the connection fails */
	unsigned timeout;
	/** If not @c NULL, the operation is stopped when it becomes true */
	const volatile bool *cancel;
} https_params_t;

/** Address of a web page */
typedef struct {
	char *host;
	uint16_t port;
	/** It is http, not https */
	bool plain;
	/** Path and query as they are sent to the server */
	char *target;
} https_url_t;

extern void https_params_init(https_params_t *);
extern errno_t https_connect(const https_params_t *, https_t **, char *,
    size_t);
extern errno_t https_request(https_t *, const char *, const char *,
    const char *, const void *, size_t, int *);
extern errno_t https_request_begin(https_t *, const char *, const char *,
    const char *, uint64_t);
extern errno_t https_request_data(https_t *, const void *, size_t);
extern errno_t https_request_end(https_t *, int *);
extern errno_t https_send(https_t *, const void *, size_t);
extern errno_t https_read(https_t *, void *, size_t, size_t *);
extern const char *https_location(https_t *);
extern bool https_length(https_t *, uint64_t *);
extern bool https_reusable(https_t *);
extern void https_set_headers(https_t *, https_header_t, void *);
extern void https_set_cancel(https_t *, const volatile bool *);
extern const char *https_error(https_t *);
extern void https_close(https_t *);

extern errno_t https_url_parse(const char *, https_url_t *);
extern errno_t https_url_follow(https_url_t *, const char *);
extern void https_url_fini(https_url_t *);

extern errno_t https_random(void *, size_t);
extern errno_t https_sha1(const void *, size_t, uint8_t *);
extern errno_t https_sha256(const void *, size_t, uint8_t *);
extern size_t https_base64url(const void *, size_t, char *, size_t);

#endif

/** @}
 */
