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

/** @addtogroup libport
 * @{
 */
/**
 * @file Commands as text, each item is on its own line
 */

#include <stdlib.h>
#include <str.h>
#include "../private/port.h"

/** Add an item to the text.
 *
 * @param text Place where it is written or @c NULL to find out its size
 * @param item Item
 * @return Size of the item with the end of the line
 */
static size_t put_item(char *text, const char *item)
{
	size_t size = 0;

	for (; *item != '\0'; item++) {
		bool special = *item == '\\' || *item == '\n';

		if (text != NULL) {
			if (special)
				text[size] = '\\';
			text[size + special] = *item == '\n' ? 'n' : *item;
		}
		size += special ? 2 : 1;
	}
	if (text != NULL)
		text[size] = '\n';
	return size + 1;
}

/** Write a command.
 *
 * @return New string or @c NULL if out of memory
 */
char *port_format(const port_request_t *request)
{
	size_t size = put_item(NULL, request->command);
	size_t pos;
	char *text;

	for (size_t i = 0; i < request->nargs; i++) {
		size += put_item(NULL, request->args[i].name);
		size += put_item(NULL, request->args[i].value);
	}
	text = malloc(size + 1);
	if (text == NULL)
		return NULL;
	pos = put_item(text, request->command);
	for (size_t i = 0; i < request->nargs; i++) {
		pos += put_item(text + pos, request->args[i].name);
		pos += put_item(text + pos, request->args[i].value);
	}
	text[pos] = '\0';
	return text;
}

/** Take the next item from the text, it is changed in its place. */
static const char *take_item(char **text)
{
	char *item = *text;
	char *src = item;
	char *dst = item;

	while (*src != '\0' && *src != '\n') {
		if (*src == '\\' && src[1] != '\0') {
			src++;
			*dst++ = *src == 'n' ? '\n' : *src;
		} else {
			*dst++ = *src;
		}
		src++;
	}
	*text = *src == '\n' ? src + 1 : src;
	*dst = '\0';
	return item;
}

/** Read a command.
 *
 * @param text Result of port_format(), it has to exist while the command is
 *             used
 * @param args Place for port_max_args arguments
 * @param request Place to store the command
 */
void port_parse(char *text, port_arg_t *args, port_request_t *request)
{
	request->command = take_item(&text);
	request->args = args;
	request->nargs = 0;
	while (*text != '\0' && request->nargs < port_max_args) {
		args[request->nargs].name = take_item(&text);
		args[request->nargs++].value = take_item(&text);
	}
}

/** @}
 */
