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

/** @addtogroup libpdf
 * @{
 */
/**
 * @file Text of pages
 */

#include <pdf/pdf.h>
#include <stdlib.h>
#include <str.h>

/** Free text of a page. */
void pdf_text_fini(pdf_text_t *text)
{
	free(text->chars);
	text->chars = NULL;
	text->count = 0;
}

/** Get part of a text as a string.
 *
 * @param start First character
 * @param end Character after the last one
 * @return New string in UTF-8 or @c NULL if out of memory
 */
char *pdf_text_str(const pdf_text_t *text, size_t start, size_t end)
{
	size_t offs = 0;
	size_t size;
	char *str;

	if (end > text->count)
		end = text->count;
	if (start > end)
		start = end;
	size = (end - start) * 4 + 1;
	str = malloc(size);
	if (str == NULL)
		return NULL;
	for (size_t i = start; i < end; i++) {
		if (text->chars[i].unicode != 0)
			(void) chr_encode(text->chars[i].unicode, str, &offs,
			    size - 1);
	}
	str[offs] = '\0';
	return str;
}

/** Make character simpler so that small differences do not matter. */
static uint32_t fold(uint32_t c)
{
	if ((c >= 'A' && c <= 'Z') || (c >= 0xc0 && c <= 0xde && c != 0xd7) ||
	    (c >= 0x391 && c <= 0x3a9) || (c >= 0x410 && c <= 0x42f))
		return c + 32;
	if (c >= 0x400 && c <= 0x40f)
		return c + 80;
	/* Extended Latin letters are in pairs */
	if (c >= 0x100 && c <= 0x137)
		return c | 1;
	if (c == '\n' || c == '\t' || c == 0xa0)
		return ' ';
	if (c == 0x2019 || c == 0x2018)
		return '\'';
	if (c == 0x201c || c == 0x201d)
		return '"';
	if (c == 0x2010 || c == 0x2011 || c == 0x2013 || c == 0x2212)
		return '-';
	return c;
}

/** Find string in a text without regard to the case and ends of lines.
 *
 * @param str String in UTF-8
 * @param from Character from which to search
 * @param start Place to store the first character
 * @param end Place to store the character after the last one
 * @return @c true if it was found
 */
bool pdf_text_find(const pdf_text_t *text, const char *str, size_t from,
    size_t *start, size_t *end)
{
	for (size_t i = from; i < text->count; i++) {
		size_t offs = 0;
		size_t pos = i;
		bool found = false;

		while (true) {
			char32_t c = str_decode(str, &offs, STR_NO_LIMIT);
			uint32_t t;

			if (c == '\0') {
				found = pos > i;
				break;
			}
			c = fold(c);
			/* A word can be divided at the end of a line */
			while (pos > i && pos + 1 < text->count && c != '-' &&
			    c != ' ' && text->chars[pos].unicode == '-' &&
			    text->chars[pos + 1].unicode == '\n')
				pos += 2;
			if (pos >= text->count)
				break;
			t = fold(text->chars[pos].unicode);
			if (t != c)
				break;
			++pos;
			/* More spaces are the same as one */
			while (c == ' ' && pos < text->count &&
			    fold(text->chars[pos].unicode) == ' ')
				++pos;
		}
		if (found) {
			*start = i;
			*end = pos;
			return true;
		}
	}
	return false;
}

/** @}
 */
