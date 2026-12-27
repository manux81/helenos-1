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

#include <errno.h>
#include <https/https.h>
#include <mem.h>
#include <pcut/pcut.h>
#include <str.h>
#include "../src/body.h"

PCUT_INIT;

PCUT_TEST_SUITE(https);

/** Server which sends given text in pieces of given size */
typedef struct {
	const char *text;
	size_t pos;
	size_t piece;
} server_t;

static errno_t server_read(void *arg, void *data, size_t size, size_t *rn)
{
	server_t *server = arg;
	size_t n = str_size(server->text) - server->pos;

	if (n > server->piece)
		n = server->piece;
	if (n > size)
		n = size;
	memcpy(data, server->text + server->pos, n);
	server->pos += n;
	*rn = n;
	return EOK;
}

/** Receive the response, @a text must be big enough */
static errno_t receive(const char *response, size_t piece, int *status,
    char *text)
{
	server_t server = { response, 0, piece };
	static body_t body;
	size_t len = 0;
	size_t n;
	errno_t rc;

	text[0] = '\0';
	body_init(&body, server_read, &server);
	rc = body_start(&body, false, status);
	while (rc == EOK) {
		rc = body_get(&body, text + len, 7, &n);
		if (n == 0)
			break;
		len += n;
		text[len] = '\0';
	}
	body_fini(&body);
	return rc;
}

/** Response with known length */
PCUT_TEST(length)
{
	char text[256];
	int status = 0;

	for (size_t piece = 1; piece < 80; piece += 13) {
		PCUT_ASSERT_ERRNO_VAL(EOK, receive("HTTP/1.1 200 OK\r\n"
		    "content-LENGTH:  12\r\n\r\nHello world!garbage", piece,
		    &status, text));
		PCUT_ASSERT_INT_EQUALS(200, status);
		PCUT_ASSERT_STR_EQUALS("Hello world!", text);
	}
}

/** Response in chunks, after an interim one */
PCUT_TEST(chunked)
{
	char text[256];
	int status = 0;

	for (size_t piece = 1; piece < 80; piece += 13) {
		PCUT_ASSERT_ERRNO_VAL(EOK, receive("HTTP/1.1 100 Continue\r\n"
		    "\r\nHTTP/1.1 429 Slow down\r\nTransfer-Encoding: chunked"
		    "\r\n\r\n5\r\nHello\r\nA;x=y\r\n, big worl\r\n2\r\nd!\r\n"
		    "0\r\nTrailer: x\r\n\r\n", piece, &status, text));
		PCUT_ASSERT_INT_EQUALS(429, status);
		PCUT_ASSERT_STR_EQUALS("Hello, big world!", text);
	}
}

/** Response which ends when the connection is closed */
PCUT_TEST(until_close)
{
	char text[256];
	int status = 0;

	PCUT_ASSERT_ERRNO_VAL(EOK, receive("HTTP/1.0 200 OK\r\n\r\nabc", 100,
	    &status, text));
	PCUT_ASSERT_STR_EQUALS("abc", text);
}

/** Truncated and malformed responses are errors */
PCUT_TEST(malformed)
{
	char text[256];
	int status = 0;

	PCUT_ASSERT_ERRNO_VAL(EIO, receive("HTTP/1.1 200 OK\r\n"
	    "Content-Length: 12\r\n\r\nHello", 100, &status, text));
	PCUT_ASSERT_ERRNO_VAL(EIO, receive("HTTP/1.1 200 OK\r\n"
	    "Transfer-Encoding: chunked\r\n\r\n5\r\nHel", 100, &status, text));
	PCUT_ASSERT_ERRNO_VAL(EINVAL, receive("HTTP/1.1 200 OK\r\n"
	    "Transfer-Encoding: chunked\r\n\r\nxyz\r\nHel", 100, &status,
	    text));
	PCUT_ASSERT_ERRNO_VAL(EINVAL, receive("SSH-2.0\r\n\r\n", 100, &status,
	    text));
	PCUT_ASSERT_ERRNO_VAL(EIO, receive("", 100, &status, text));
}

/** Known values of the hash and of the encoding (RFC 7636, appendix B) */
PCUT_TEST(pkce)
{
	uint8_t hash[https_sha256_size];
	char text[64];
	const char *verifier = "dBjftJeZ4CVP-mB92K27uhbUJU1p1r_wW1gFWFOEjXk";

	PCUT_ASSERT_ERRNO_VAL(EOK, https_sha256(verifier, str_size(verifier),
	    hash));
	PCUT_ASSERT_INT_EQUALS(43, https_base64url(hash, sizeof(hash), text,
	    sizeof(text)));
	PCUT_ASSERT_STR_EQUALS("E9Melhoa2OwvFrEMTJguCHaoeK1t8URWbuGJSstw-cM",
	    text);
	PCUT_ASSERT_INT_EQUALS(0, https_base64url(hash, sizeof(hash), text, 43));
}

PCUT_EXPORT(https);
