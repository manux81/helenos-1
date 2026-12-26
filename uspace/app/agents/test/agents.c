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

#include <pcut/pcut.h>
#include <stdio.h>
#include <str.h>
#include "../json.h"
#include "../strbuf.h"

PCUT_INIT;

/** Members of an object */
PCUT_TEST(json_object)
{
	json_t *v = json_parse(" {\"a\": \"x\", \"b\":[1, -2.5e3,true ,null],"
	    "\"c\":{\"d\":7}} ");

	PCUT_ASSERT_NOT_NULL(v);
	PCUT_ASSERT_STR_EQUALS("x", json_str(v, "a"));
	PCUT_ASSERT_STR_EQUALS("", json_str(v, "b"));
	PCUT_ASSERT_STR_EQUALS("", json_str(v, "none"));
	PCUT_ASSERT_INT_EQUALS(7, json_int(json_get(v, "c"), "d", 0));
	PCUT_ASSERT_INT_EQUALS(5, json_int(v, "a", 5));
	PCUT_ASSERT_NULL(json_get(NULL, "a"));
	json_free(v);
}

/** Escape sequences and characters outside of the basic plane */
PCUT_TEST(json_escape)
{
	json_t *v = json_parse("{\"s\":\"\\u00e8\\n\\\"\\/\\ud83d\\ude00"
	    "\\ud83dx\"}");

	PCUT_ASSERT_NOT_NULL(v);
	PCUT_ASSERT_STR_EQUALS("\xc3\xa8\n\"/\xf0\x9f\x98\x80\xef\xbf\xbdx",
	    json_str(v, "s"));
	json_free(v);
}

/** What is written can be read again */
PCUT_TEST(json_round_trip)
{
	const char *text = "{\"a\":[1,\"\\\"\\\\\\n\\u0001\",{}],\"b\":false}";
	json_t *v = json_parse(text);
	strbuf_t sb = { 0 };

	PCUT_ASSERT_NOT_NULL(v);
	json_write(v, &sb);
	PCUT_ASSERT_STR_EQUALS(text, strbuf_get(&sb));
	strbuf_free(&sb);
	json_free(v);
}

/** Texts which are not valid */
PCUT_TEST(json_invalid)
{
	static const char *const texts[] = {
		"", "{", "[1,", "[1,]", "{\"a\"}", "{\"a\":}", "\"abc",
		"\"\\u12\"", "\"\\x\"", "tru", "1 2", "{a:1}", "-", "\"a\nb\""
	};
	char deep[300];

	for (size_t i = 0; i < sizeof(texts) / sizeof(texts[0]); i++)
		PCUT_ASSERT_NULL(json_parse(texts[i]));

	/* Too many levels must not exhaust the stack */
	for (size_t i = 0; i < sizeof(deep) - 1; i++)
		deep[i] = '[';
	deep[sizeof(deep) - 1] = '\0';
	PCUT_ASSERT_NULL(json_parse(deep));
}

/** Bytes which are not UTF-8 are replaced */
PCUT_TEST(strbuf_json)
{
	strbuf_t sb = { 0 };

	strbuf_json(&sb, "a\xff" "b?\t\xc3\xa8?");
	PCUT_ASSERT_STR_EQUALS("\"a\\ufffdb?\\t\xc3\xa8?\"", strbuf_get(&sb));
	strbuf_free(&sb);
}

PCUT_MAIN();
