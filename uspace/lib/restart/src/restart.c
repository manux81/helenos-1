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

/** @addtogroup librestart
 * @{
 */
/**
 * @file Description how to start a program again
 *
 * It is a text with one item on a line, first the directory and then
 * arguments. Backslashes and ends of lines are written as two characters.
 */

#include <errno.h>
#include <loader/pcb.h>
#include <mem.h>
#include <restart.h>
#include <stdlib.h>
#include <str.h>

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

/** Describe how to start a program.
 *
 * @param cwd Directory or @c NULL if it does not matter
 * @param argv Program and its arguments, the last one is @c NULL
 * @return New string or @c NULL if out of memory
 */
char *restart_format(const char *cwd, const char *const *argv)
{
	size_t size = put_item(NULL, cwd != NULL ? cwd : "");
	size_t pos;
	char *text;

	for (size_t i = 0; argv[i] != NULL; i++)
		size += put_item(NULL, argv[i]);
	text = malloc(size + 1);
	if (text == NULL)
		return NULL;
	pos = put_item(text, cwd != NULL ? cwd : "");
	for (size_t i = 0; argv[i] != NULL; i++)
		pos += put_item(text + pos, argv[i]);
	text[pos] = '\0';
	return text;
}

/** Describe how this program was started.
 *
 * @return New string or @c NULL if out of memory or if it is not known
 */
char *restart_format_self(void)
{
	if (__pcb == NULL || __pcb->argc < 1 || __pcb->argv == NULL)
		return NULL;
	/* The loader terminates arguments by a null pointer */
	return restart_format(__pcb->cwd,
	    (const char *const *) __pcb->argv);
}

/** Take one item from the text.
 *
 * @param text Position in the text, it is moved after the item
 * @return New string or @c NULL if out of memory
 */
static char *get_item(const char **text)
{
	const char *src = *text;
	char *item = malloc(str_size(src) + 1);
	size_t len = 0;

	if (item == NULL)
		return NULL;
	while (*src != '\0' && *src != '\n') {
		if (*src == '\\' && src[1] != '\0') {
			src++;
			item[len++] = *src == 'n' ? '\n' : *src;
		} else {
			item[len++] = *src;
		}
		src++;
	}
	item[len] = '\0';
	*text = *src == '\n' ? src + 1 : src;
	return item;
}

/** Read a description.
 *
 * @param text Result of restart_format()
 * @param rrestart Place to store new structure
 * @return EOK on success, EINVAL if there is no program or ENOMEM
 */
errno_t restart_parse(const char *text, restart_t **rrestart)
{
	restart_t *restart = calloc(1, sizeof(restart_t));
	size_t lines = 0;

	if (restart == NULL)
		return ENOMEM;
	for (const char *c = text; *c != '\0'; c++)
		lines += *c == '\n';
	if (lines < 2) {
		free(restart);
		return EINVAL;
	}

	restart->argv = calloc(lines, sizeof(char *));
	restart->cwd = get_item(&text);
	if (restart->argv == NULL || restart->cwd == NULL)
		goto error;
	while (restart->argc < lines - 1) {
		restart->argv[restart->argc] = get_item(&text);
		if (restart->argv[restart->argc] == NULL)
			goto error;
		restart->argc++;
	}
	*rrestart = restart;
	return EOK;
error:
	restart_free(restart);
	return ENOMEM;
}

/** Free a structure from restart_parse(), it can be @c NULL. */
void restart_free(restart_t *restart)
{
	if (restart == NULL)
		return;
	if (restart->argv != NULL) {
		for (size_t i = 0; i < restart->argc; i++)
			free(restart->argv[i]);
	}
	free(restart->argv);
	free(restart->cwd);
	free(restart);
}

/** @}
 */
