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

/** @addtogroup settings
 * @{
 */
/**
 * @file Read and change settings of the system in a terminal or a script
 */

#include <errno.h>
#include <settings.h>
#include <stdio.h>
#include <stdlib.h>
#include <str.h>
#include <str_error.h>
#include <task.h>

#define NAME "settings"

static void print_syntax(void)
{
	printf("Syntax:\n"
	    "\t" NAME "                    Open the application Settings\n"
	    "\t" NAME " list               Print all settings and values\n"
	    "\t" NAME " get <key>          Print a value\n"
	    "\t" NAME " set <key> <value>  Change a value\n");
}

/** Print value of a setting or the reason why it is not known. */
static errno_t print_value(const setting_t *setting)
{
	setting_value_t value;
	char text[setting_text_size];
	errno_t rc = settings_get(setting, &value);

	if (rc != EOK) {
		printf("(%s)", rc == ENOENT ? "not available" : str_error(rc));
		return rc;
	}
	settings_format(setting, &value, text, sizeof(text));
	printf("%s", text);
	return EOK;
}

static void print_choices(const setting_t *setting)
{
	setting_choice_t *list;
	size_t count;

	if (settings_choices(setting, &list, &count) != EOK)
		return;
	for (size_t i = 0; i < count; i++)
		printf("%s%s", i == 0 ? "    one of: " : ", ", list[i].value);
	printf("\n");
	free(list);
}

static void print_all(void)
{
	const setting_t *setting;

	for (size_t i = 0; (setting = settings_at(i)) != NULL; i++) {
		printf("%s = ", setting->key);
		(void) print_value(setting);
		printf("\n    %s. %s.\n", setting->name, setting->text);
		if (setting->type == setting_choice) {
			print_choices(setting);
		} else if (setting->type == setting_int) {
			printf("    from %ld to %ld %s\n", setting->min,
			    setting->max, setting->unit != NULL ?
			    setting->unit : "");
		}
	}
}

int main(int argc, char *argv[])
{
	const setting_t *setting = NULL;
	setting_value_t value;
	errno_t rc;

	if (argc < 2) {
		rc = task_spawnl(NULL, NULL, "/app/lua", "/app/lua", "-g",
		    "/usr/share/lua/settings.lua", NULL);
		return rc == EOK ? 0 : 1;
	}
	if (argc == 2 && str_cmp(argv[1], "list") == 0) {
		print_all();
		return 0;
	}
	if (!(argc == 3 && str_cmp(argv[1], "get") == 0) &&
	    !(argc == 4 && str_cmp(argv[1], "set") == 0)) {
		print_syntax();
		return 1;
	}

	setting = settings_find(argv[2]);
	if (setting == NULL) {
		printf(NAME ": There is no setting %s.\n", argv[2]);
		return 1;
	}
	if (argc == 3) {
		rc = print_value(setting);
		printf("\n");
		return rc == EOK ? 0 : 1;
	}

	rc = settings_parse(setting, argv[3], &value);
	if (rc == EOK)
		rc = settings_set(setting, &value);
	if (rc != EOK) {
		printf(NAME ": Cannot change %s (%s).\n", argv[2],
		    str_error(rc));
		return 1;
	}
	return 0;
}

/** @}
 */
