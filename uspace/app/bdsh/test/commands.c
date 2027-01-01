/*
 * Copyright (c) 2027 HelenOS contributors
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
#include <pcut/pcut.h>
#include <stdio.h>
#include <task.h>

PCUT_INIT;

PCUT_TEST_SUITE(commands);

/** Exercise parsing, command dispatch and the exit status seen by a caller. */
static void check_command(const char *line, int expected, const char *output)
{
	const char *const args[] = { "/app/bdsh", "-c", line, NULL };
	task_id_t id;
	task_wait_t wait;
	task_exit_t exit_type;
	int status;
	char buf[256];
	FILE *file = tmpfile();
	PCUT_ASSERT_NOT_NULL(file);

	int fd = fileno(file);
	PCUT_ASSERT_ERRNO_VAL(EOK, task_spawnvf(&id, &wait, args[0], args,
	    fileno(stdin), fd, fd));
	PCUT_ASSERT_ERRNO_VAL(EOK, task_wait(&wait, &exit_type, &status));
	rewind(file);
	size_t n = fread(buf, 1, sizeof(buf) - 1, file);
	buf[n] = '\0';
	PCUT_ASSERT_FALSE(ferror(file));
	fclose(file);

	PCUT_ASSERT_INT_EQUALS(TASK_EXIT_NORMAL, exit_type);
	PCUT_ASSERT_INT_EQUALS(expected, status);
	PCUT_ASSERT_STR_EQUALS(output, buf);
}

PCUT_TEST(alias_overrides_module)
{
	check_command("alias ls=uls uls='lua -e \"print(arg[0])\"'; help ls; "
	    "ls 'a;b'; unalias ls; ls -1 /app/bdsh", 0,
	    "ls is an alias for 'uls'.\na;b\n/app/bdsh\n");
}

PCUT_TEST(alias_redefinition)
{
	check_command("alias ls='echo first'; ls; alias ls='echo second'; "
	    "ls 'a b'; alias ls", 0, "first\nsecond a b\nls='echo second'\n");
}

PCUT_TEST(normal_nonzero_exit)
{
	check_command("lua -e 'print(\"different\") os.exit(1)'", 1,
	    "different\n");
	check_command("alias compare='lua -e \"os.exit(2)\"'; compare", 2, "");
}

PCUT_TEST(exit_status_conditions)
{
	check_command("lua -e 'os.exit(1)' && echo equal || echo different",
	    0, "different\n");
	check_command("lua -e 'os.exit(0)' && echo equal || echo different",
	    0, "equal\n");
}

PCUT_TEST(nonzero_exit_in_pipeline)
{
	check_command("lua -e 'print(\"different\") os.exit(1)' | cat",
	    0, "different\n");
}

PCUT_EXPORT(commands);
