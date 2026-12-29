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
 * @file Questions for the user
 */

#include <io/keycode.h>
#include <mbedtls/platform_util.h>
#include <ssh/prompt.h>
#include <stdio.h>
#include <stdlib.h>
#include <str.h>

enum {
	max_line = 512
};

static console_ctrl_t *console;

/** Find out if there is a keyboard, input can also be from a file. */
bool prompt_open(void)
{
	if (console == NULL)
		console = console_init(stdin, stderr);
	return console != NULL;
}

/** Get the console with the keyboard or @c NULL. */
console_ctrl_t *prompt_console(void)
{
	return prompt_open() ? console : NULL;
}

/** Ask for a line.
 *
 * @param prompt Question
 * @param visible Show what the user types
 * @return Text for prompt_free(), or @c NULL if the user has canceled it or if
 *         there is no keyboard
 */
char *prompt_line(const char *prompt, bool visible)
{
	cons_event_t event;
	char *line;
	size_t size = 0;

	if (!prompt_open())
		return NULL;
	line = calloc(1, max_line);
	if (line == NULL)
		return NULL;
	fprintf(stderr, "%s", prompt);
	fflush(stderr);

	while (console_get_event(console, &event) == EOK) {
		kbd_event_t *key = &event.ev.key;

		if (event.type != CEV_KEY || key->type != KEY_PRESS)
			continue;
		if ((key->mods & KM_CTRL) != 0) {
			if (key->key == KC_C || key->key == KC_D)
				break;
		} else if (key->key == KC_ENTER || key->key == KC_NENTER) {
			fprintf(stderr, "\n");
			fflush(stderr);
			return line;
		} else if (key->key == KC_BACKSPACE) {
			if (size == 0)
				continue;
			/* Remove all bytes of the last character */
			while (size > 0 && (line[--size] & 0xc0) == 0x80)
				;
			line[size] = '\0';
			if (visible)
				fprintf(stderr, "\b \b");
		} else if (key->c >= ' ') {
			if (chr_encode(key->c, line, &size, max_line - 1) != EOK)
				continue;
			line[size] = '\0';
			if (visible)
				fprintf(stderr, "%lc", (wint_t) key->c);
		}
		fflush(stderr);
	}
	fprintf(stderr, "\n");
	fflush(stderr);
	prompt_free(line);
	return NULL;
}

/** Free a line, it could be a password. */
void prompt_free(char *line)
{
	if (line != NULL)
		mbedtls_platform_zeroize(line, max_line);
	free(line);
}

/** Ask a question, only the whole "yes" is an agreement. */
bool prompt_confirm(const char *question)
{
	const char *prompt = question;

	while (true) {
		char *line = prompt_line(prompt, true);
		bool yes;
		bool no;

		if (line == NULL)
			return false;
		yes = str_casecmp(line, "yes") == 0;
		no = str_casecmp(line, "no") == 0;
		prompt_free(line);
		if (yes || no)
			return yes;
		prompt = "Please type yes or no: ";
	}
}

/** Find out if Ctrl-C was pressed, it does not wait. Other keys are lost. */
bool prompt_canceled(void)
{
	cons_event_t event;
	usec_t timeout = 1;

	while (prompt_open() && console_get_event_timeout(console, &event,
	    &timeout) == EOK) {
		if (event.type == CEV_KEY && event.ev.key.type == KEY_PRESS &&
		    (event.ev.key.mods & KM_CTRL) != 0 &&
		    event.ev.key.key == KC_C)
			return true;
		timeout = 1;
	}
	return false;
}

/** @}
 */
