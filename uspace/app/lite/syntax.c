/*
 * Copyright (c) 2026 HelenOS contributors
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

/** @addtogroup lite
 * @{
 */
/**
 * @file Tokenization of C and Lua source
 */

#include <ctype.h>
#include <mem.h>
#include <stdbool.h>
#include <str.h>
#include "syntax.h"

static const char *const c_words[] = {
	"auto", "break", "case", "char", "const", "continue", "default",
	"do", "double", "else", "enum", "extern", "float", "for", "goto",
	"if", "inline", "int", "long", "register", "restrict", "return",
	"short", "signed", "sizeof", "static", "struct", "switch", "typedef",
	"union", "unsigned", "void", "volatile", "while", "_Bool", "bool",
	"true", "false", "NULL", "EOK", NULL
};

static const char *const lua_words[] = {
	"and", "break", "do", "else", "elseif", "end", "false", "for",
	"function", "goto", "if", "in", "local", "nil", "not", "or",
	"repeat", "return", "then", "true", "until", "while", NULL
};

language_t syntax_language(const char *path)
{
	const char *ext = str_rchr(path, '.');

	if (ext != NULL) {
		if (str_casecmp(ext, ".c") == 0 || str_casecmp(ext, ".h") == 0)
			return lang_c;
		if (str_casecmp(ext, ".lua") == 0)
			return lang_lua;
	}
	return lang_text;
}

static bool keyword(language_t lang, const char *word, size_t len)
{
	const char *const *words = lang == lang_c ? c_words : lua_words;

	if (lang == lang_c && len > 2 && memcmp(word + len - 2, "_t", 2) == 0)
		return true;
	for (size_t i = 0; words[i] != NULL; i++) {
		if (str_size(words[i]) == len && memcmp(word, words[i], len) == 0)
			return true;
	}
	return false;
}

/** Find the end of a Lua long bracket, possibly with equals signs. */
static size_t bracket(const char *s, size_t pos, size_t end, char c)
{
	size_t i = pos + 1;

	if (pos >= end || s[pos] != c)
		return 0;
	while (i < end && s[i] == '=')
		i++;
	return i < end && s[i] == c ? i + 1 - pos : 0;
}

/** Return a token and advance to its end, never past the end of the line. */
token_t syntax_next(language_t lang, syntax_t *state, const char *s,
    size_t end, size_t *pos)
{
	size_t start = *pos;
	size_t i = start;
	unsigned char c = s[i];
	bool comment = lang == lang_lua && i + 1 < end && c == '-' &&
	    s[i + 1] == '-';
	token_t token = tok_normal;

	if (lang == lang_text) {
		*pos = end;
		return tok_normal;
	}

	if (state->block == tok_normal && lang == lang_lua) {
		if (comment)
			i += 2;
		state->level = bracket(s, i, end, '[');
		if (state->level != 0) {
			state->block = comment ? tok_comment : tok_string;
			i += state->level;
		} else if (comment) {
			*pos = end;
			return tok_comment;
		}
	}
	if (state->block == tok_normal && lang == lang_c && c == '/' &&
	    i + 1 < end) {
		if (s[i + 1] == '/') {
			*pos = end;
			return tok_comment;
		}
		if (s[i + 1] == '*') {
			state->block = tok_comment;
			i += 2;
		}
	}

	if (state->block != tok_normal) {
		token = state->block;
		while (i < end) {
			if (lang == lang_c ? i + 1 < end && s[i] == '*' &&
			    s[i + 1] == '/' :
			    bracket(s, i, end, ']') == state->level) {
				i += lang == lang_c ? 2 : state->level;
				*state = (syntax_t) { 0 };
				break;
			}
			i++;
		}
	} else if (c == '"' || c == '\'') {
		token = tok_string;
		i++;
		while (i < end) {
			if (s[i] == '\\' && i + 1 < end)
				i += 2;
			else if (s[i++] == c)
				break;
		}
	} else if (isdigit(c)) {
		token = tok_number;
		do {
			i++;
		} while (i < end && (isalnum((unsigned char) s[i]) ||
		    s[i] == '.'));
	} else if (isalpha(c) || c == '_' || (lang == lang_c && c == '#')) {
		i++;
		while (i < end && (isalnum((unsigned char) s[i]) ||
		    s[i] == '_'))
			i++;
		if (c == '#')
			token = tok_directive;
		else if (keyword(lang, s + start, i - start))
			token = tok_keyword;
		else if (i < end && s[i] == '(')
			token = tok_function;
	} else {
		(void) str_decode(s, &i, end);
	}
	*pos = i;
	return token;
}

/** @}
 */
