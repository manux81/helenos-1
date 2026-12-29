/*
 * Copyright (c) 2008 Tim Post
 * Copyright (c) 2011 Jiri Svoboda
 * Copyright (c) 2011 Martin Sucha
 * Copyright (c) 2018 Matthieu Riolo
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
#include <stdio.h>
#include <stdlib.h>
#include <str.h>
#include "entry.h"
#include "input.h"
#include "util.h"

void help_cmd_clear(unsigned int level)
{
	printf("clear     Clear the terminal. Ctrl-L keeps the current line.\n");
}

int cmd_clear(char **argv, cliuser_t *usr)
{
	if (argv[1]) {
		help_cmd_clear(HELP_SHORT);
		return CMD_FAILURE;
	}
	input_clear();
	return CMD_SUCCESS;
}

static const char *const colors[] = {
	[COLOR_BLUE] = "blue",
	[COLOR_GREEN] = "green",
	[COLOR_CYAN] = "cyan",
	[COLOR_RED] = "red",
	[COLOR_MAGENTA] = "magenta",
	[COLOR_YELLOW] = "yellow",
	[COLOR_WHITE] = "white"
};

void help_cmd_color(unsigned int level)
{
	printf("color [auto|off|blue|green|cyan|red|magenta|yellow|white]\n");
	if (level == HELP_LONG)
		printf("Choose the prompt color, restore automatic colors or turn them off.\n"
		    "A failed command makes the next prompt red.\n");
}

int cmd_color(char **argv, cliuser_t *usr)
{
	if (!argv[1]) {
		printf("Shell colors %s\n", input_colors() ? "on" : "off");
		for (unsigned i = COLOR_BLUE; i <= COLOR_WHITE; i++) {
			input_color(i);
			printf("  %s", colors[i]);
		}
		input_color(COLOR_BLACK);
		printf("\n");
		return CMD_SUCCESS;
	}
	if (!argv[2]) {
		if (!str_cmp(argv[1], "off") || !str_cmp(argv[1], "auto") ||
		    !str_cmp(argv[1], "on")) {
			input_set_color(str_cmp(argv[1], "off") != 0, COLOR_CYAN);
			return CMD_SUCCESS;
		}
		for (unsigned i = COLOR_BLUE; i <= COLOR_WHITE; i++) {
			if (!str_cmp(argv[1], colors[i])) {
				input_set_color(true, i);
				return CMD_SUCCESS;
			}
		}
	}
	help_cmd_color(HELP_SHORT);
	return CMD_FAILURE;
}

void help_cmd_history(unsigned int level)
{
	printf("history [count | -c | -w file | -r file]\n");
	if (level == HELP_LONG)
		printf("List recent commands, clear the session (-c), write commands (-w)\n"
		    "or read them without executing them (-r). Ctrl-R searches history.\n");
}

static bool history_load(tinput_t *ti, FILE *file)
{
	char line[STR_BOUNDS(INPUT_MAX_SIZE) + 2];
	while (fgets(line, sizeof(line), file)) {
		size_t len = str_size(line);
		while (len && (line[len - 1] == '\n' || line[len - 1] == '\r'))
			line[--len] = '\0';
		if (tinput_history_append(ti, line) != EOK)
			return false;
	}
	return !ferror(file);
}

static bool history_save(tinput_t *ti, FILE *file)
{
	for (size_t i = 1; i <= tinput_history_size(ti); i++) {
		if (fprintf(file, "%s\n", tinput_history_get(ti, i)) < 0)
			return false;
	}
	return fflush(file) == 0 && !ferror(file);
}

int cmd_history(char **argv, cliuser_t *usr)
{
	tinput_t *ti = input_editor();
	size_t n;
	size_t count;
	unsigned argc = cli_count_args(argv);

	/* There is none if the shell runs only one command */
	if (ti == NULL)
		return CMD_SUCCESS;
	n = tinput_history_size(ti);
	count = n;

	if (argc == 2 && !str_cmp(argv[1], "-c")) {
		tinput_history_clear(ti);
		return CMD_SUCCESS;
	}
	if (argc == 3 && (!str_cmp(argv[1], "-w") || !str_cmp(argv[1], "-r"))) {
		bool write = !str_cmp(argv[1], "-w");
		FILE *file = fopen(argv[2], write ? "w" : "r");
		if (file) {
			bool ok = write ? history_save(ti, file) : history_load(ti, file);
			if (fclose(file) == 0 && ok)
				return CMD_SUCCESS;
		}
		fprintf(stderr, "history: Cannot %s %s\n", write ? "write" : "read", argv[2]);
		return CMD_FAILURE;
	}
	if (argc > 2 || (argc == 2 &&
	    str_size_t(argv[1], NULL, 10, true, &count) != EOK)) {
		help_cmd_history(HELP_SHORT);
		return CMD_FAILURE;
	}
	for (size_t i = count < n ? n - count + 1 : 1; i <= n; i++)
		printf("%4zu  %s\n", i, tinput_history_get(ti, i));
	return CMD_SUCCESS;
}
