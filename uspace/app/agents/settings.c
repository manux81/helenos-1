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

/** @addtogroup agents
 * @{
 */
/**
 * @file Settings of the system for agents
 *
 * They are the same as in the application Settings, see libsettings. The user
 * has to allow each change.
 */

#include <errno.h>
#include <settings.h>
#include <stdio.h>
#include <stdlib.h>
#include <str.h>
#include <str_error.h>
#include "settings.h"

/** Describe a setting and its current value. */
static void describe(const setting_t *setting, strbuf_t *out)
{
	setting_choice_t *choices;
	setting_value_t value;
	char text[setting_text_size];
	size_t count;
	errno_t rc = settings_get(setting, &value);

	settings_format(setting, &value, text, sizeof(text));
	strbuf_printf(out, "%s (%s) = %s\n  %s. %s.\n", setting->key,
	    settings_type_name(setting->type), rc == EOK ? text :
	    rc == ENOENT ? "not available on this computer" : str_error(rc),
	    setting->name, setting->text);
	if (setting->type == setting_int) {
		strbuf_printf(out, "  From %ld to %ld.\n", setting->min,
		    setting->max);
	}
	if (setting->type == setting_choice &&
	    settings_choices(setting, &choices, &count) == EOK) {
		strbuf_add(out, "  One of:");
		for (size_t i = 0; i < count; i++) {
			strbuf_printf(out, "%s %s", i > 0 ? "," : "",
			    choices[i].value);
		}
		strbuf_add(out, "\n");
		free(choices);
	}
}

/** Find the setting which the agent wants.
 *
 * @param args Arguments from the agent
 * @param out Message for the agent if there is none
 */
static const setting_t *get_setting(const json_t *args, strbuf_t *out)
{
	const setting_t *setting = settings_find(json_str(args, "key"));

	if (setting == NULL) {
		strbuf_add(out, "There is no such setting, use the action list "
		    "to see all of them.");
	}
	return setting;
}

/** Say what is going to be done.
 *
 * @param args Arguments from the agent
 * @param plan Place to store it
 * @param out Message for the agent if it is not possible
 * @return @c true if it is possible
 */
bool settings_plan(const json_t *args, tool_plan_t *plan, strbuf_t *out)
{
	const char *action = json_str(args, "action");
	const setting_t *setting;
	setting_value_t value;
	char text[setting_text_size];

	if (str_cmp(action, "list") == 0) {
		(void) snprintf(plan->summary, sizeof(plan->summary),
		    "Looking at settings");
		return true;
	}

	setting = get_setting(args, out);
	if (setting == NULL)
		return false;
	if (str_cmp(action, "get") == 0) {
		(void) snprintf(plan->summary, sizeof(plan->summary),
		    "Looking at the setting %s", setting->name);
		return true;
	}
	if (str_cmp(action, "set") != 0 ||
	    settings_parse(setting, json_str(args, "value"), &value) != EOK) {
		strbuf_add(out, "The action or the value is wrong.");
		return false;
	}
	plan->ask = true;
	plan->always_ask = setting->sensitive;
	(void) snprintf(plan->summary, sizeof(plan->summary),
	    "Change the setting %s", setting->name);
	settings_format(setting, &value, text, sizeof(text));
	strbuf_printf(&plan->detail, "+ %s\n%s.\n", text, setting->text);
	if (settings_get(setting, &value) == EOK) {
		settings_format(setting, &value, text, sizeof(text));
		strbuf_printf(&plan->detail, "It is %s now.\n",
		    text[0] != '\0' ? text : "empty");
	}
	return true;
}

/** Do what the user has allowed.
 *
 * @param args Arguments from the agent
 * @param out Result for the agent
 * @return @c true on success
 */
bool settings_run(const json_t *args, strbuf_t *out)
{
	const char *action = json_str(args, "action");
	const setting_t *setting;
	setting_value_t value;
	errno_t rc;

	if (str_cmp(action, "list") == 0) {
		for (size_t i = 0; (setting = settings_at(i)) != NULL; i++)
			describe(setting, out);
		return true;
	}
	setting = get_setting(args, out);
	if (setting == NULL)
		return false;
	if (str_cmp(action, "set") == 0) {
		rc = settings_parse(setting, json_str(args, "value"), &value);
		if (rc == EOK)
			rc = settings_set(setting, &value);
		if (rc != EOK) {
			strbuf_printf(out, "It was not changed: %s\n",
			    str_error(rc));
			return false;
		}
	}
	describe(setting, out);
	return true;
}

/** @}
 */
