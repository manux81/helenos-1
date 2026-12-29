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
 * @file Data in messages, RFC 4251
 */

#include <mbedtls/platform_util.h>
#include <mem.h>
#include <ssh/buf.h>
#include <stdlib.h>
#include <str.h>

void buf_init(buf_t *buf)
{
	memset(buf, 0, sizeof(*buf));
}

/** Free a message, it could contain a password. */
void buf_fini(buf_t *buf)
{
	if (buf->data != NULL)
		mbedtls_platform_zeroize(buf->data, buf->capacity);
	free(buf->data);
	buf_init(buf);
}

void buf_raw(buf_t *buf, const void *data, size_t size)
{
	if (buf->failed)
		return;
	if (size > buf->capacity - buf->size) {
		size_t capacity = 2 * (buf->size + size) + 64;
		uint8_t *bigger = malloc(capacity);

		if (bigger == NULL) {
			buf->failed = true;
			return;
		}
		if (buf->data != NULL) {
			memcpy(bigger, buf->data, buf->size);
			mbedtls_platform_zeroize(buf->data, buf->capacity);
			free(buf->data);
		}
		buf->data = bigger;
		buf->capacity = capacity;
	}
	if (size > 0)
		memcpy(buf->data + buf->size, data, size);
	buf->size += size;
}

void buf_u8(buf_t *buf, uint8_t value)
{
	buf_raw(buf, &value, 1);
}

void buf_u32(buf_t *buf, uint32_t value)
{
	uint8_t data[4] = { value >> 24, value >> 16, value >> 8, value };

	buf_raw(buf, data, sizeof(data));
}

void buf_string(buf_t *buf, const void *data, size_t size)
{
	buf_u32(buf, size);
	buf_raw(buf, data, size);
}

void buf_text(buf_t *buf, const char *text)
{
	buf_string(buf, text, str_size(text));
}

/** Add a number which is not negative, from its most significant byte. */
void buf_mpint(buf_t *buf, const uint8_t *data, size_t size)
{
	while (size > 0 && *data == 0) {
		data++;
		size--;
	}
	/* The first bit would be a sign */
	if (size > 0 && (*data & 0x80) != 0) {
		buf_u32(buf, size + 1);
		buf_u8(buf, 0);
	} else {
		buf_u32(buf, size);
	}
	buf_raw(buf, data, size);
}

void reader_init(reader_t *reader, const void *data, size_t size)
{
	reader->data = data;
	reader->left = size;
	reader->failed = false;
}

/** Take bytes from a message.
 *
 * @return Pointer to them or @c NULL if there are not so many
 */
const uint8_t *read_raw(reader_t *reader, size_t size)
{
	const uint8_t *data = reader->data;

	if (reader->failed || size > reader->left) {
		reader->failed = true;
		return NULL;
	}
	reader->data += size;
	reader->left -= size;
	return data;
}

uint8_t read_u8(reader_t *reader)
{
	const uint8_t *data = read_raw(reader, 1);

	return data != NULL ? *data : 0;
}

uint32_t read_u32(reader_t *reader)
{
	const uint8_t *data = read_raw(reader, 4);

	if (data == NULL)
		return 0;
	return (uint32_t) data[0] << 24 | (uint32_t) data[1] << 16 |
	    (uint32_t) data[2] << 8 | data[3];
}

/** Take a string.
 *
 * @param reader Message
 * @param size Place to store its size
 * @return Its bytes, an empty string if the message is too short
 */
const uint8_t *read_string(reader_t *reader, size_t *size)
{
	const uint8_t *data;

	*size = read_u32(reader);
	data = read_raw(reader, *size);
	if (data == NULL) {
		*size = 0;
		return (const uint8_t *) "";
	}
	return data;
}

/** Take a string and compare it with a text. */
bool read_is_text(reader_t *reader, const char *text)
{
	size_t size;
	const uint8_t *data = read_string(reader, &size);

	return !reader->failed && size == str_size(text) &&
	    memcmp(data, text, size) == 0;
}

/** Copy a text from the server so that it can be printed.
 *
 * @param text Place for the text
 * @param text_size Its size
 * @param data Text without zero at the end
 * @param size Its size
 */
void copy_text(char *text, size_t text_size, const uint8_t *data, size_t size)
{
	size_t n = 0;

	for (size_t i = 0; i < size && n + 1 < text_size; i++) {
		if (data[i] == '\r')
			continue;
		if ((data[i] < 0x20 && data[i] != '\n' && data[i] != '\t') ||
		    data[i] == 0x7f)
			text[n++] = '?';
		else
			text[n++] = data[i];
	}
	text[n] = '\0';
}

/** @}
 */
