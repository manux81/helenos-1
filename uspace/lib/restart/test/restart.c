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

#include <mem.h>
#include <pcut/pcut.h>
#include <restart.h>
#include <stdlib.h>
#include <str.h>

PCUT_INIT;

PCUT_TEST_SUITE(restart);

/** Everything is the same after it was formatted and parsed */
PCUT_TEST(format_parse)
{
	const char *args[] = {
		"/app/x", "", "two\nlines", "back\\slash\\n", "\xc3\xa8", NULL
	};
	char *text = restart_format("/a b", args);
	restart_t *restart;

	PCUT_ASSERT_NOT_NULL(text);
	PCUT_ASSERT_ERRNO_VAL(EOK, restart_parse(text, &restart));
	PCUT_ASSERT_STR_EQUALS("/a b", restart->cwd);
	PCUT_ASSERT_INT_EQUALS(5, (int) restart->argc);
	for (int i = 0; i < 5; i++)
		PCUT_ASSERT_STR_EQUALS(args[i], restart->argv[i]);
	PCUT_ASSERT_NULL(restart->argv[5]);
	restart_free(restart);
	free(text);
}

/** There has to be a program */
PCUT_TEST(parse_invalid)
{
	restart_t *restart;

	PCUT_ASSERT_ERRNO_VAL(EINVAL, restart_parse("", &restart));
	PCUT_ASSERT_ERRNO_VAL(EINVAL, restart_parse("/\n", &restart));
}

/** Description of the test itself */
PCUT_TEST(format_self)
{
	char *text = restart_format_self();
	restart_t *restart;

	PCUT_ASSERT_NOT_NULL(text);
	PCUT_ASSERT_ERRNO_VAL(EOK, restart_parse(text, &restart));
	restart_free(restart);
	free(text);
}

PCUT_EXPORT(restart);
