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

#include <errno.h>
#include <mem.h>
#include <stdlib.h>
#include <str.h>
#include "body.h"

enum {
	/* Some servers send very long policies */
	max_line = 32768,
	max_headers = 200
};

/** Initialize receiving of a response.
 *
 * @param body Response
 * @param read Function which reads from the connection
 * @param arg Argument to @a read
 */
void body_init(body_t *body, body_read_t read, void *arg)
{
	memset(body, 0, sizeof(*body));
	body->read = read;
	body->arg = arg;
}

/** Free what was received with the response. */
void body_fini(body_t *body)
{
	free(body->location);
	body->location = NULL;
}

/** Make sure that there is at least one byte in the buffer.
 *
 * @param body Response
 * @return EOK on success, EIO if the connection was closed
 */
static errno_t body_fill(body_t *body)
{
	errno_t rc;

	if (body->pos < body->len)
		return EOK;

	body->pos = 0;
	body->len = 0;
	rc = body->read(body->arg, body->buf, sizeof(body->buf), &body->len);
	if (rc != EOK)
		return rc;
	return body->len > 0 ? EOK : EIO;
}

/** Read a line without its end.
 *
 * @param body Response
 * @param line Buffer
 * @param size Size of the buffer
 * @return EOK on success, ELIMIT if the line is too long
 */
static errno_t body_line(body_t *body, char *line, size_t size)
{
	size_t n = 0;
	errno_t rc;

	while (true) {
		rc = body_fill(body);
		if (rc != EOK)
			return rc;

		char c = body->buf[body->pos++];
		if (c == '\n')
			break;
		if (n + 1 >= size)
			return ELIMIT;
		line[n++] = c;
	}

	if (n > 0 && line[n - 1] == '\r')
		n--;
	line[n] = '\0';
	return EOK;
}

/** Get value of a header.
 *
 * @param line Line with a header
 * @param name Name of the header
 * @return Value or @c NULL if it is another header
 */
static const char *header_value(const char *line, const char *name)
{
	size_t len = str_size(name);

	if (str_lcasecmp(line, name, str_length(name)) != 0 || line[len] != ':')
		return NULL;

	line += len + 1;
	while (*line == ' ' || *line == '\t')
		line++;
	return line;
}

/** Receive status and headers.
 *
 * @param body Response
 * @param head @c true if the response has no body whatever headers say
 * @param rstatus Place to store status code
 * @return EOK on success or an error code
 */
errno_t body_start(body_t *body, bool head, int *rstatus)
{
	char *line;
	const char *value;
	uint64_t length;
	errno_t rc;
	int status;

	line = malloc(max_line);
	if (line == NULL)
		return ENOMEM;

again:
	rc = body_line(body, line, max_line);
	if (rc != EOK)
		goto finish;

	/* HTTP/1.1 200 OK */
	if (str_lcmp(line, "HTTP/1.", 7) != 0 || str_size(line) < 12 ||
	    line[8] != ' ') {
		rc = EINVAL;
		goto finish;
	}

	status = 0;
	for (int i = 9; i < 12; i++) {
		if (line[i] < '0' || line[i] > '9') {
			rc = EINVAL;
			goto finish;
		}
		status = status * 10 + (line[i] - '0');
	}

	/* It has to be asked for in HTTP/1.0 */
	body->keep_alive = line[7] != '0';
	body->chunked = false;
	body->until_close = true;
	body->more_chunks = false;
	body->left = 0;
	body->length = 0;
	body->done = false;
	body_fini(body);

	for (int i = 0;; i++) {
		if (i >= max_headers) {
			rc = ELIMIT;
			goto finish;
		}

		rc = body_line(body, line, max_line);
		if (rc != EOK)
			goto finish;
		if (line[0] == '\0')
			break;

		if (body->header != NULL && (status >= 200 || status == 101)) {
			char *colon = str_chr(line, ':');

			if (colon != NULL) {
				value = colon + 1;
				while (*value == ' ' || *value == '\t')
					value++;
				*colon = '\0';
				body->header(body->header_arg, line, value);
				*colon = ':';
			}
		}

		value = header_value(line, "Transfer-Encoding");
		if (value != NULL) {
			if (str_casecmp(value, "chunked") != 0) {
				rc = ENOTSUP;
				goto finish;
			}
			body->chunked = true;
			body->until_close = false;
		}

		value = header_value(line, "Location");
		if (value != NULL && body->location == NULL) {
			body->location = str_dup(value);
			if (body->location == NULL) {
				rc = ENOMEM;
				goto finish;
			}
		}

		value = header_value(line, "Connection");
		if (value != NULL && str_casecmp(value, "close") == 0)
			body->keep_alive = false;

		value = header_value(line, "Content-Length");
		if (value != NULL) {
			if (str_uint64_t(value, NULL, 10, true, &length) !=
			    EOK) {
				rc = EINVAL;
				goto finish;
			}
			body->left = length;
			body->length = length;
			body->until_close = false;
		}
	}

	/* Interim response, the final one follows. After 101 there is another
	 * protocol, its data are read until the connection is closed.
	 */
	if (status >= 100 && status < 200 && status != 101)
		goto again;

	if (body->chunked)
		body->left = 0;
	if (body->until_close)
		body->keep_alive = false;
	if (head || status == 204 || status == 304 || (!body->chunked &&
	    !body->until_close && body->left == 0))
		body->done = true;

	*rstatus = status;
	rc = EOK;
finish:
	free(line);
	return rc;
}

/** Start the next chunk.
 *
 * @param body Response
 * @return EOK on success or an error code
 */
static errno_t body_chunk(body_t *body)
{
	char line[256];
	uint64_t size;
	errno_t rc;
	char *end;

	if (body->more_chunks) {
		rc = body_line(body, line, sizeof(line));
		if (rc != EOK)
			return rc;
		if (line[0] != '\0')
			return EINVAL;
	}

	rc = body_line(body, line, sizeof(line));
	if (rc != EOK)
		return rc;

	/* Extensions may follow the size */
	end = str_chr(line, ';');
	if (end != NULL)
		*end = '\0';
	end = str_chr(line, ' ');
	if (end != NULL)
		*end = '\0';
	if (str_uint64_t(line, NULL, 16, true, &size) != EOK)
		return EINVAL;

	body->left = size;
	body->more_chunks = true;
	if (size > 0)
		return EOK;

	/* Skip the trailer */
	for (int i = 0; i < max_headers; i++) {
		rc = body_line(body, line, sizeof(line));
		if (rc != EOK)
			return rc;
		if (line[0] == '\0') {
			body->done = true;
			return EOK;
		}
	}

	return ELIMIT;
}

/** Read from the body.
 *
 * Returns as soon as there are some data.
 *
 * @param body Response
 * @param data Buffer
 * @param size Size of the buffer
 * @param rn Place to store number of bytes, zero at the end of the body
 * @return EOK on success, EIO if the connection was closed too early
 */
errno_t body_get(body_t *body, void *data, size_t size, size_t *rn)
{
	errno_t rc;
	size_t n;

	*rn = 0;
	if (body->done || size == 0)
		return EOK;

	if (body->chunked && body->left == 0) {
		rc = body_chunk(body);
		if (rc != EOK || body->done)
			return rc;
	}

	if (body->pos >= body->len) {
		rc = body_fill(body);
		if (rc == EIO && body->until_close && body->len == 0) {
			body->done = true;
			return EOK;
		}
		if (rc != EOK)
			return rc;
	}

	n = body->len - body->pos;
	if (n > size)
		n = size;
	if (!body->until_close && n > body->left)
		n = body->left;

	memcpy(data, body->buf + body->pos, n);
	body->pos += n;
	if (!body->until_close) {
		body->left -= n;
		if (body->left == 0 && !body->chunked)
			body->done = true;
	}

	*rn = n;
	return EOK;
}

/** @}
 */
