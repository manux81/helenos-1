/*
 * Copyright (c) 2014 Vojtech Horky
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
#include <str.h>
#include <stdlib.h>

#include "../tok.h"
#include <pcut/pcut.h>

PCUT_INIT;

#define MAX_TOKENS 32
#define MAX_INPUT 256
static tokenizer_t tokenizer;
static token_t tokens[MAX_TOKENS];
static char input_buffer[MAX_INPUT];

/* Tokenize the input, asserts that number of tokens is okay. */
static void prepare(const char *input, size_t expected_token_count)
{
	str_cpy(input_buffer, MAX_INPUT, input);

	errno_t rc = tok_init(&tokenizer, input_buffer, tokens, MAX_TOKENS);
	PCUT_ASSERT_ERRNO_VAL(EOK, rc);

	size_t token_count;
	rc = tok_tokenize(&tokenizer, &token_count);
	PCUT_ASSERT_ERRNO_VAL(EOK, rc);

	PCUT_ASSERT_INT_EQUALS(expected_token_count, token_count);
}

#define ASSERT_TOKEN(index, token_type, token_text) \
	do { \
		PCUT_ASSERT_INT_EQUALS(token_type, tokens[index].type); \
		PCUT_ASSERT_STR_EQUALS(token_text, tokens[index].text); \
	} while (0)

PCUT_TEST_SUITE(tokenizer);

PCUT_TEST_AFTER
{
	/* Destroy the tokenizer. */
	tok_fini(&tokenizer);
}

PCUT_TEST(empty_input)
{
	prepare("", 0);
}

PCUT_TEST(only_spaces)
{
	prepare("   ", 1);

	ASSERT_TOKEN(0, TOKTYPE_SPACE, "   ");
}

PCUT_TEST(two_text_tokens)
{
	prepare("alpha  bravo", 3);

	ASSERT_TOKEN(0, TOKTYPE_TEXT, "alpha");
	ASSERT_TOKEN(1, TOKTYPE_SPACE, "  ");
	ASSERT_TOKEN(2, TOKTYPE_TEXT, "bravo");
}

PCUT_TEST(quoted_arguments)
{
	prepare("alias l='ls -1' \"a b\" '' 'don''t' x\\ y", 11);
	ASSERT_TOKEN(2, TOKTYPE_TEXT, "l=ls -1");
	ASSERT_TOKEN(4, TOKTYPE_TEXT, "a b");
	ASSERT_TOKEN(6, TOKTYPE_TEXT, "");
	ASSERT_TOKEN(8, TOKTYPE_TEXT, "don't");
	ASSERT_TOKEN(10, TOKTYPE_TEXT, "x y");
}

PCUT_TEST(completion_with_open_quote)
{
	const char *s = "cd 'città blu";
	size_t n;
	PCUT_ASSERT_ERRNO_VAL(EOK, tok_init(&tokenizer, s, tokens, MAX_TOKENS));
	PCUT_ASSERT_ERRNO_VAL(EINVAL, tok_tokenize(&tokenizer, &n));
	PCUT_ASSERT_ERRNO_VAL(EOK, tok_tokenize_partial(&tokenizer, &n));
	PCUT_ASSERT_INT_EQUALS(3, n);
	ASSERT_TOKEN(2, TOKTYPE_TEXT, "città blu");
	PCUT_ASSERT_INT_EQUALS(3, tokens[2].char_start);
	PCUT_ASSERT_INT_EQUALS(10, tokens[2].char_length);
	PCUT_ASSERT_INT_EQUALS(11, tokens[2].byte_length);
}

PCUT_TEST(completion_escapes_operators)
{
	const char *name = "a b;c|'x'&&>é";
	char *escaped = tok_escape(name);
	PCUT_ASSERT_NOT_NULL(escaped);
	prepare(escaped, 1);
	free(escaped);
	ASSERT_TOKEN(0, TOKTYPE_TEXT, name);
}

PCUT_TEST(pipeline_and_conditionals)
{
	command_list_t list;
	prepare("a<in|b>>out&&c||d;e", 13);
	PCUT_ASSERT_ERRNO_VAL(EOK, tok_parse(tokens, 13, &list));
	PCUT_ASSERT_INT_EQUALS(5, list.count);
	PCUT_ASSERT_STR_EQUALS("in", list.commands[0].input);
	PCUT_ASSERT_INT_EQUALS(TOKTYPE_PIPE, list.commands[0].next);
	PCUT_ASSERT_STR_EQUALS("out", list.commands[1].output);
	PCUT_ASSERT_TRUE(list.commands[1].append);
	PCUT_ASSERT_INT_EQUALS(TOKTYPE_AND, list.commands[1].next);
	PCUT_ASSERT_INT_EQUALS(TOKTYPE_OR, list.commands[2].next);
	PCUT_ASSERT_INT_EQUALS(TOKTYPE_SEMI, list.commands[3].next);
	PCUT_ASSERT_STR_EQUALS("e", list.commands[4].argv[0]);
	PCUT_ASSERT_NULL(list.commands[4].argv[1]);
	tok_list_fini(&list);
}

PCUT_TEST(original_redirection)
{
	command_list_t list;
	prepare("from a | cat | to 'x y'", 13);
	PCUT_ASSERT_ERRNO_VAL(EOK, tok_parse(tokens, 13, &list));
	PCUT_ASSERT_INT_EQUALS(1, list.count);
	PCUT_ASSERT_STR_EQUALS("a", list.commands[0].input);
	PCUT_ASSERT_STR_EQUALS("x y", list.commands[0].output);
	PCUT_ASSERT_STR_EQUALS("cat", list.commands[0].argv[0]);
	tok_list_fini(&list);
}

PCUT_TEST(invalid_syntax)
{
	const char *invalid[] = {
		"a &&", "a; | b", "a > b > c", "a | b < c", "a || || b",
		"a > b | c", "from a |", "| b", "a >"
	};
	PCUT_ASSERT_ERRNO_VAL(EOK, tok_init(&tokenizer, "", tokens, MAX_TOKENS));
	for (size_t i = 0; i < sizeof(invalid) / sizeof(invalid[0]); i++) {
		command_list_t list;
		size_t n;
		tok_fini(&tokenizer);
		PCUT_ASSERT_ERRNO_VAL(EOK, tok_init(&tokenizer, invalid[i],
		    tokens, MAX_TOKENS));
		PCUT_ASSERT_ERRNO_VAL(EOK, tok_tokenize(&tokenizer, &n));
		PCUT_ASSERT_ERRNO_VAL(EINVAL, tok_parse(tokens, n, &list));
	}
}

PCUT_IMPORT(commands);

PCUT_MAIN();
