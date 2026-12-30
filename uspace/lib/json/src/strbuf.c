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

/** @addtogroup libjson
 * @{
 */
/**
 * @file String which grows
 */

#include <mem.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <str.h>
#include <strbuf.h>

/** Copy a text.
 *
 * Unlike str_dup() it keeps line ends and other control characters.
 */
char *text_dup(const char *text)
{
	size_t size = str_size(text) + 1;
	char *copy = malloc(size);

	if (copy != NULL)
		memcpy(copy, text, size);
	return copy;
}

/** Append bytes. */
void strbuf_add_bytes(strbuf_t *sb, const char *data, size_t len)
{
	if (sb->failed)
		return;

	if (sb->len + len + 1 > sb->size) {
		size_t size = sb->size > 0 ? sb->size : 128;
		char *str;

		while (size < sb->len + len + 1)
			size *= 2;
		str = realloc(sb->str, size);
		if (str == NULL) {
			sb->failed = true;
			return;
		}
		sb->str = str;
		sb->size = size;
	}

	memcpy(sb->str + sb->len, data, len);
	sb->len += len;
	sb->str[sb->len] = '\0';
}

/** Append a string. */
void strbuf_add(strbuf_t *sb, const char *str)
{
	strbuf_add_bytes(sb, str, str_size(str));
}

/** Append formatted text. */
void strbuf_printf(strbuf_t *sb, const char *fmt, ...)
{
	va_list ap;
	char *str;
	int n;

	va_start(ap, fmt);
	n = vasprintf(&str, fmt, ap);
	va_end(ap);

	if (n < 0) {
		sb->failed = true;
		return;
	}
	strbuf_add(sb, str);
	free(str);
}

/** Append a string as a JSON string, including quotes.
 *
 * Bytes which are not valid UTF-8 are replaced.
 */
void strbuf_json(strbuf_t *sb, const char *str)
{
	size_t size = str_size(str);
	size_t off = 0;
	size_t start;
	char32_t c;
	char esc[8];
	bool bad;

	strbuf_add_bytes(sb, "\"", 1);
	while (off < size) {
		start = off;
		c = str_decode(str, &off, size);
		if (off <= start)
			break;
		/* Question mark is also returned for invalid bytes */
		bad = c == U_SPECIAL && (off != start + 1 || str[start] != '?');
		if (c == '"' || c == '\\') {
			esc[0] = '\\';
			esc[1] = (char) c;
			strbuf_add_bytes(sb, esc, 2);
		} else if (c == '\n') {
			strbuf_add_bytes(sb, "\\n", 2);
		} else if (c == '\t') {
			strbuf_add_bytes(sb, "\\t", 2);
		} else if (c < 0x20 || c == 0x7f || bad) {
			(void) snprintf(esc, sizeof(esc), "\\u%04x",
			    bad ? 0xfffd : (unsigned) c);
			strbuf_add_bytes(sb, esc, 6);
		} else {
			strbuf_add_bytes(sb, str + start, off - start);
		}
	}
	strbuf_add_bytes(sb, "\"", 1);
}

/** Make the string empty, but keep its memory. */
void strbuf_clear(strbuf_t *sb)
{
	sb->len = 0;
	sb->failed = false;
	if (sb->str != NULL)
		sb->str[0] = '\0';
}

/** Free memory. */
void strbuf_free(strbuf_t *sb)
{
	free(sb->str);
	memset(sb, 0, sizeof(*sb));
}

/** Get the string, never @c NULL. */
const char *strbuf_get(const strbuf_t *sb)
{
	return sb->str != NULL ? sb->str : "";
}

/** @}
 */
