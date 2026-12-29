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

#include <stdio.h>
#include <stdlib.h>
#include <str.h>
#include <io/console.h>
#include <io/style.h>
#include <io/color.h>
#include <macros.h>
#include <errno.h>
#include <stdbool.h>
#include <loader/pcb.h>
#include <restart.h>
#include <tinput.h>
#include <adt/odict.h>

#include "config.h"
#include "compl.h"
#include "util.h"
#include "scli.h"
#include "input.h"
#include "errors.h"
#include "exec.h"
#include "tok.h"

extern volatile unsigned int cli_quit;

/** Text input field. */
static tinput_t *tinput;
static console_ctrl_t *console;
static FILE *console_in;
static FILE *console_out;
static bool indexed;
static bool use_color = true;
static console_color_t prompt_color = COLOR_CYAN;

typedef struct alias_chain {
	const char *name;
	const struct alias_chain *parent;
} alias_chain_t;

static errno_t execute(const char *, cliuser_t *, iostate_t *, const alias_chain_t *);

/** Expand the alias once per chain. Quote the already parsed arguments
 * before reparsing so a filename cannot become an operator.
 */
static errno_t run_command(char **argv, cliuser_t *usr, iostate_t *io,
    const alias_chain_t *chain)
{
	odlink_t *link = odict_find_eq(&alias_dict, argv[0], NULL);
	size_t depth = 0;
	for (const alias_chain_t *p = chain; p; p = p->parent) {
		if (!str_cmp(p->name, argv[0]))
			link = NULL;
		depth++;
	}
	if (link) {
		if (depth >= HUBS_MAX) {
			cli_error(CL_EFAIL, "Too many nested aliases");
			return ELIMIT;
		}
		alias_t *alias = odict_get_instance(link, alias_t, odict);
		size_t len = str_size(alias->value) + 1;
		for (size_t i = 1; argv[i]; i++)
			len += 2 * str_size(argv[i]) + 3;
		char *line = malloc(len);
		if (!line)
			return ENOMEM;
		str_cpy(line, len, alias->value);
		for (size_t i = 1; argv[i]; i++) {
			char *escaped = tok_escape(argv[i]);
			if (!escaped) {
				free(line);
				return ENOMEM;
			}
			str_append(line, len, " ");
			str_append(line, len, *escaped ? escaped : "''");
			free(escaped);
		}
		alias_chain_t current = { argv[0], chain };
		errno_t rc = execute(line, usr, io, &current);
		free(line);
		return rc;
	}

	int id = is_builtin(argv[0]);
	if (id >= 0)
		return run_builtin(id, argv, usr, io) == CMD_SUCCESS ? EOK : EINVAL;
	id = is_module(argv[0]);
	if (id >= 0)
		return run_module(id, argv, io) == CMD_SUCCESS ? EOK : EINVAL;
	return try_exec(argv[0], argv, io) == 0 ? EOK : EINVAL;
}

/** HelenOS has no streaming pipe. Hand completed output to the next
 * command through an anonymous file. At most two stages are open at once.
 */
static errno_t pipeline(command_t *cmd, command_t *last, cliuser_t *usr,
    iostate_t *base, const alias_chain_t *chain)
{
	FILE *in = NULL;
	FILE *out = NULL;
	errno_t rc = EIO;
	if (cmd->input) {
		in = fopen(cmd->input, "r");
		if (!in) {
			cli_error(CL_EFAIL, "Cannot read %s", cmd->input);
			return EIO;
		}
	}

	for (; cmd <= last; cmd++) {
		if (cmd != last || cmd->output) {
			out = cmd != last ? tmpfile() :
			    fopen(cmd->output, cmd->append ? "a" : "w");
			if (!out) {
				cli_error(CL_EFAIL, "Cannot write %s",
				    cmd->output ? cmd->output : "temporary file");
				rc = EIO;
				break;
			}
		}

		iostate_t io = *base;
		if (in)
			io.stdin = in;
		if (out)
			io.stdout = out;
		fflush(base->stdout);
		rc = run_command(cmd->argv, usr, &io, chain);
		if (in) {
			fclose(in);
			in = NULL;
		}
		if (out && (fflush(out) != 0 || ferror(out))) {
			cli_error(CL_EFAIL, "Error writing command output");
			rc = EIO;
		}
		if (rc != EOK || cli_quit || cmd == last)
			break;
		if (fseek(out, 0, SEEK_SET) != 0) {
			rc = EIO;
			break;
		}
		in = out;
		out = NULL;
	}
	if (in)
		fclose(in);
	if (out && fclose(out) != 0)
		rc = EIO;
	return rc;
}

static errno_t execute(const char *line, cliuser_t *usr, iostate_t *io,
    const alias_chain_t *chain)
{
	size_t count;
	tokenizer_t tok;
	command_list_t list;
	size_t limit = min(str_size(line) + 1, WORD_MAX);
	token_t *tokens = calloc(limit, sizeof(token_t));
	if (tokens == NULL)
		return ENOMEM;

	errno_t rc = tok_init(&tok, line, tokens, limit);
	if (rc == EOK)
		rc = tok_tokenize(&tok, &count);
	if (rc == EOK)
		rc = tok_parse(tokens, count, &list);
	free(tokens);
	if (rc != EOK) {
		cli_error(CL_EFAIL, "%s", rc == EINVAL ?
		    "Check quotes, command separators and redirection paths" :
		    "Cannot parse command line");
		tok_fini(&tok);
		return rc;
	}

	token_type_t op = TOKTYPE_SEMI;
	for (size_t i = 0; i < list.count && !cli_quit; i++) {
		command_t *first = &list.commands[i];
		while (list.commands[i].next == TOKTYPE_PIPE)
			i++;
		command_t *last = &list.commands[i];
		if (op == TOKTYPE_SEMI || (op == TOKTYPE_AND && rc == EOK) ||
		    (op == TOKTYPE_OR && rc != EOK))
			rc = pipeline(first, last, usr, io, chain);
		op = last->next;
	}

	tok_list_fini(&list);
	tok_fini(&tok);
	return rc;
}

errno_t process_input(cliuser_t *usr)
{
	if (!usr->line)
		return EINVAL;
	errno_t rc = execute(usr->line, usr, get_iostate(), NULL);
	free(usr->line);
	usr->line = NULL;
	return rc;
}

/** Color the line without doing a filesystem lookup on every keystroke. */
static void highlight(const char32_t *line, uint8_t *colors)
{
	bool command = true;
	bool start = true;
	char32_t quote = 0;
	uint8_t color = 0;

	for (size_t i = 0; line[i]; i++) {
		char32_t c = line[i];
		if (quote) {
			colors[i] = COLOR_YELLOW;
			if (c == quote)
				quote = 0;
		} else if (c == '\'' || c == '"') {
			quote = c;
			colors[i] = COLOR_YELLOW;
			command = start = false;
		} else if (c == ' ') {
			start = true;
		} else if (c == '|' || c == ';' || c == '>' || c == '<' ||
		    (c == '&' && line[i + 1] == '&')) {
			colors[i] = COLOR_MAGENTA;
			if (c == '&')
				colors[++i] = COLOR_MAGENTA;
			command = c != '>' && c != '<';
			start = true;
		} else {
			if (start)
				color = command ? COLOR_GREEN : (c == '-' ? COLOR_BLUE : 0);
			colors[i] = color;
			command = start = false;
		}
	}
}

/** Change console attributes only while writing to the original terminal. */
void input_color(console_color_t color)
{
	if (!indexed || !use_color || stdout != console_out)
		return;
	console_flush(console);
	if (color == COLOR_BLACK)
		console_set_style(console, STYLE_NORMAL);
	else
		console_set_color(console, COLOR_BLACK, color, CATTR_BRIGHT);
}

void input_set_color(bool enabled, console_color_t color)
{
	use_color = enabled;
	prompt_color = color;
}

bool input_colors(void)
{
	return indexed && use_color;
}

tinput_t *input_editor(void)
{
	return tinput;
}

/** Get the console or @c NULL if the shell runs only one command. */
console_ctrl_t *input_console(void)
{
	return console;
}

bool input_redirected(void)
{
	return stdin != console_in;
}

bool output_redirected(void)
{
	return stdout != console_out;
}

void input_clear(void)
{
	if (console && stdout == console_out) {
		console_flush(console);
		console_clear(console);
	}
}

/** Tell the terminal in which directory the shell should be started again. */
static void set_restart(const cliuser_t *usr)
{
	static bool supported = true;
	char *text;

	if (!supported)
		return;
	text = restart_format(usr->cwd, (const char *const *) __pcb->argv);
	if (text == NULL)
		return;
	(void) fflush(stdout);
	console_flush(console);
	supported = console_set_restart(console, text) != ENOTSUP;
	free(text);
}

void get_input(cliuser_t *usr)
{
	char *str;

	set_restart(usr);
	tinput_set_highlighter(tinput, usr->lasterr == EOK ? prompt_color :
	    COLOR_RED, input_colors() ? highlight : NULL);
	errno_t rc = tinput_set_prompt(tinput, usr->prompt);
	if (rc == EOK)
		rc = tinput_read(tinput, &str);
	if (rc != EOK) {
		if (rc == ENOENT)
			putchar('\n');
		else
			fprintf(stderr, "%s: Cannot read console input.\n", progname);
		cli_quit = 1;
		return;
	}

	const char *p = str;
	while (*p == ' ')
		p++;
	if (*p == '\0') {
		free(str);
		return;
	}
	usr->line = str;
}

int input_init(void)
{
	sysarg_t caps;
	tinput = tinput_new();
	if (!tinput)
		return 1;
	console = tinput_console(tinput);
	console_in = stdin;
	console_out = stdout;
	indexed = console_get_color_cap(console, &caps) == EOK &&
	    (caps & CONSOLE_CAP_INDEXED);
	tinput_set_shell_mode(tinput);
	tinput_set_compl_ops(tinput, &compl_ops);
	return 0;
}

void input_fini(void)
{
	tinput_destroy(tinput);
}
