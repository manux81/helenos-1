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

/** @addtogroup libdeskcfg
 * @{
 */
/**
 * @file Applications which take the place of a part of the system
 *
 * An application of the user can extend one of the system. The desktop then
 * opens it instead of the original one, which stays on the disk and can be
 * used again at any time.
 */

#include <deskcfg.h>
#include <errno.h>
#include <stdio.h>
#include <str.h>
#include <vfs/vfs.h>

#define LUA       "/app/lua -g "
#define TERMINAL  "/app/terminal -c "
#define SCRIPTS   "/usr/share/lua/"

static const char *skip(const char *text, const char *start)
{
	return str_lcmp(text, start, str_length(start)) == 0 ?
	    text + str_size(start) : text;
}

/** Get the program which a command starts.
 *
 * It is a file in /app, or a script of the system.
 *
 * @param command Command
 * @param program Place to store its path
 * @param size Size of @a program
 * @return Arguments, a part of @a command
 */
const char *deskcfg_get_program(const char *command, char *program,
    size_t size)
{
	const char *start = skip(skip(command, TERMINAL), "terminal ");
	const char *script = skip(start, LUA);
	const char *end;

	if (str_lcmp(script, SCRIPTS, str_length(SCRIPTS)) == 0)
		start = script;
	end = str_chr(start, ' ');
	if (end == NULL)
		end = start + str_size(start);
	str_ncpy(program, size, start, end - start);
	return end;
}

/** Find the application which takes the place of a program.
 *
 * @param program Path of the program of the system
 * @param path Place to store the path of the application
 * @param size Size of @a path
 * @return EOK on success, ENOENT if the original one should be used
 */
errno_t deskcfg_load_extension(const char *program, char *path, size_t size)
{
	vfs_stat_t stat;
	char name[128];
	errno_t rc;

	(void) snprintf(name, sizeof(name), "extension %s", program);
	rc = deskcfg_load_value(name, path, size);
	if (rc != EOK)
		return rc;
	/* It could be deleted, or its disk is not here */
	return vfs_stat_path(path, &stat) == EOK && stat.is_file ? EOK :
	    ENOENT;
}

/** Let an application take the place of a program.
 *
 * @param program Path of the program of the system
 * @param path Path of the application or @c NULL to use the original one
 * @return EOK on success or an error code
 */
errno_t deskcfg_save_extension(const char *program, const char *path)
{
	char name[128];

	(void) snprintf(name, sizeof(name), "extension %s", program);
	return deskcfg_save_value(name, path);
}

/** Get the command which should be used instead of one of the system.
 *
 * @param command Command
 * @param out Place to store the new one, or the same if nothing extends it
 * @param size Size of @a out
 */
void deskcfg_resolve(const char *command, char *out, size_t size)
{
	char program[96];
	char path[256];
	const char *args = deskcfg_get_program(command, program,
	    sizeof(program));

	if (deskcfg_load_extension(program, path, sizeof(path)) == EOK)
		(void) snprintf(out, size, LUA "\"%s\"%s", path, args);
	else
		str_cpy(out, size, command);
}

/** @}
 */
