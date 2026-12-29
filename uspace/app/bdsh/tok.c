/*
 * Copyright (c) 2011 Martin Sucha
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

#include <str.h>
#include <assert.h>
#include <stdlib.h>
#include <stddef.h>
#include <errno.h>

#include "tok.h"

errno_t tok_init(tokenizer_t *tok, const char *input, token_t *tokens,
    size_t max_tokens)
{
	tok->in = input;
	tok->outtok = tokens;
	tok->outtok_size = max_tokens;
	/* At most one extra terminator per token. Unquoting only shrinks text. */
	tok->outbuf = malloc(str_size(input) + max_tokens + 1);
	return tok->outbuf ? EOK : ENOMEM;
}

void tok_fini(tokenizer_t *tok)
{
	free(tok->outbuf);
}

bool tok_separator(token_type_t type)
{
	return type == TOKTYPE_PIPE || type == TOKTYPE_SEMI ||
	    type == TOKTYPE_AND || type == TOKTYPE_OR;
}

bool tok_redirection(token_type_t type)
{
	return type == TOKTYPE_IN || type == TOKTYPE_OUT || type == TOKTYPE_APPEND;
}

static token_type_t classify(const char *s)
{
	switch (*s) {
	case ' ':
	case '\t':
		return TOKTYPE_SPACE;
	case '|':
		return s[1] == '|' ? TOKTYPE_OR : TOKTYPE_PIPE;
	case '&':
		return s[1] == '&' ? TOKTYPE_AND : TOKTYPE_TEXT;
	case ';':
		return TOKTYPE_SEMI;
	case '<':
		return TOKTYPE_IN;
	case '>':
		return s[1] == '>' ? TOKTYPE_APPEND : TOKTYPE_OUT;
	default:
		return TOKTYPE_TEXT;
	}
}

static bool special(char c)
{
	return c == ' ' || c == '\t' || c == '\\' || c == '\'' || c == '"' ||
	    c == '|' || c == '&' || c == ';' || c == '<' || c == '>';
}

/** Quote completed names so they remain a single argument, even on reparse. */
char *tok_escape(const char *text)
{
	char *result = malloc(2 * str_size(text) + 1);
	if (!result)
		return NULL;
	char *out = result;
	while (*text) {
		if (special(*text))
			*out++ = '\\';
		*out++ = *text++;
	}
	*out = '\0';
	return result;
}

/** Operators and quoting use ASCII. Copy UTF-8 bytes intact and derive
 * character coordinates from the original text, including quotes.
 */
static errno_t tokenize(tokenizer_t *tok, size_t *count, bool partial)
{
	const char *p = tok->in;
	char *out = tok->outbuf;
	size_t pos = 0;
	*count = 0;

	while (*p) {
		if (*count == tok->outtok_size)
			return EOVERFLOW;
		token_t *t = &tok->outtok[(*count)++];
		const char *start = p;
		t->text = out;
		t->type = classify(p);

		if (t->type == TOKTYPE_TEXT) {
			char quote = 0;
			while (*p && (quote || classify(p) == TOKTYPE_TEXT)) {
				char c = *p++;
				if (quote && c == quote) {
					/* Bdsh uses two single quotes for a literal one. */
					if (c == '\'' && *p == '\'')
						*out++ = *p++;
					else
						quote = 0;
				} else if (!quote && (c == '\'' || c == '"')) {
					quote = c;
				} else if (c == '\\' && ((!quote && special(*p)) ||
				    (quote == '"' && (*p == '"' || *p == '\\')))) {
					*out++ = *p++;
				} else {
					*out++ = c;
				}
			}
			if (quote && !partial)
				return EINVAL;
		} else if (t->type == TOKTYPE_SPACE) {
			while (*p == ' ' || *p == '\t')
				*out++ = *p++;
		} else {
			*out++ = *p++;
			if (t->type == TOKTYPE_AND || t->type == TOKTYPE_OR ||
			    t->type == TOKTYPE_APPEND)
				*out++ = *p++;
		}

		*out++ = '\0';
		t->byte_start = start - tok->in;
		t->byte_length = p - start;
		t->char_start = pos;
		t->char_length = str_nlength(start, t->byte_length);
		pos += t->char_length;
	}
	return EOK;
}

errno_t tok_tokenize(tokenizer_t *tok, size_t *count)
{
	return tokenize(tok, count, false);
}

/** Completion also needs the last word when its quote is still open. */
errno_t tok_tokenize_partial(tokenizer_t *tok, size_t *count)
{
	return tokenize(tok, count, true);
}

void tok_list_fini(command_list_t *list)
{
	free(list->commands);
	free(list->args);
}

/** Group an entire line before opening files or running any commands.
 * Space tokens are kept by the lexer for interactive completion only.
 */
errno_t tok_parse(token_t *tokens, size_t count, command_list_t *list)
{
	size_t n = 0;
	size_t argc = 0;
	for (size_t i = 0; i < count; i++) {
		if (tokens[i].type != TOKTYPE_SPACE)
			tokens[n++] = tokens[i];
	}
	list->count = 0;
	list->commands = calloc(n / 2 + 1, sizeof(command_t));
	list->args = calloc(n + 1, sizeof(char *));
	if (!list->commands || !list->args) {
		tok_list_fini(list);
		return ENOMEM;
	}

	size_t i = 0;
	while (i < n) {
		command_t *cmd = &list->commands[list->count];
		cmd->argv = list->args + argc;
		bool piped = list->count && cmd[-1].next == TOKTYPE_PIPE;

		/* Preserve the original 'from file | cmd | to file' syntax. */
		if (!piped && i + 2 < n && tokens[i].type == TOKTYPE_TEXT &&
		    !str_cmp(tokens[i].text, "from") &&
		    tokens[i + 1].type == TOKTYPE_TEXT &&
		    tokens[i + 2].type == TOKTYPE_PIPE) {
			cmd->input = tokens[i + 1].text;
			i += 3;
		}

		while (i < n && !tok_separator(tokens[i].type)) {
			token_t *t = &tokens[i++];
			if (t->type == TOKTYPE_TEXT) {
				list->args[argc++] = t->text;
				continue;
			}
			if (i >= n || tokens[i].type != TOKTYPE_TEXT)
				goto invalid;
			if (t->type == TOKTYPE_IN) {
				if (piped || cmd->input)
					goto invalid;
				cmd->input = tokens[i++].text;
			} else {
				if (cmd->output)
					goto invalid;
				cmd->output = tokens[i++].text;
				cmd->append = t->type == TOKTYPE_APPEND;
			}
		}
		if (!cmd->argv[0] || !cmd->argv[0][0])
			goto invalid;
		list->args[argc++] = NULL;

		if (i + 2 < n && tokens[i].type == TOKTYPE_PIPE &&
		    tokens[i + 1].type == TOKTYPE_TEXT &&
		    !str_cmp(tokens[i + 1].text, "to") &&
		    tokens[i + 2].type == TOKTYPE_TEXT) {
			if (cmd->output)
				goto invalid;
			cmd->output = tokens[i + 2].text;
			i += 3;
			if (i < n && !tok_separator(tokens[i].type))
				goto invalid;
		}
		cmd->next = i < n ? tokens[i++].type : TOKTYPE_SEMI;
		if ((cmd->next == TOKTYPE_PIPE && cmd->output) ||
		    (i == n && cmd->next != TOKTYPE_SEMI))
			goto invalid;
		list->count++;
	}
	return EOK;

invalid:
	tok_list_fini(list);
	return EINVAL;
}
