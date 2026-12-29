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

#ifndef TOK_H
#define TOK_H

#include <errno.h>
#include <stdbool.h>
#include <stddef.h>

typedef enum {
	TOKTYPE_TEXT,
	TOKTYPE_PIPE,
	TOKTYPE_SPACE,
	TOKTYPE_SEMI,
	TOKTYPE_AND,
	TOKTYPE_OR,
	TOKTYPE_IN,
	TOKTYPE_OUT,
	TOKTYPE_APPEND
} token_type_t;

typedef struct {
	char *text;
	size_t byte_start;
	size_t char_start;
	size_t byte_length;
	size_t char_length;
	token_type_t type;
} token_t;

typedef struct {
	const char *in;
	char *outbuf;
	token_t *outtok;
	size_t outtok_size;
} tokenizer_t;

/** Simple commands and their following operators. All strings are owned
 * by the tokenizer, so keep it alive as long as the command list.
 */
typedef struct {
	char **argv;
	char *input;
	char *output;
	bool append;
	token_type_t next;
} command_t;

typedef struct {
	command_t *commands;
	size_t count;
	char **args;
} command_list_t;

extern errno_t tok_parse(token_t *, size_t, command_list_t *);
extern void tok_list_fini(command_list_t *);
extern errno_t tok_init(tokenizer_t *, const char *, token_t *, size_t);
extern void tok_fini(tokenizer_t *);
extern errno_t tok_tokenize(tokenizer_t *, size_t *);
extern errno_t tok_tokenize_partial(tokenizer_t *, size_t *);
extern bool tok_separator(token_type_t);
extern bool tok_redirection(token_type_t);
extern char *tok_escape(const char *);

#endif
