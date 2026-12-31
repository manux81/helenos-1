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

/** @addtogroup libsettings
 * @{
 */
/**
 * @file Registry of settings
 */

#include <ctype.h>
#include <deskcfg.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <str.h>
#include "../private/settings.h"

static const setting_t *const tables[] = {
	settings_appearance,
	settings_desktop_items,
	settings_windows,
	settings_input,
	settings_sound,
	settings_network,
	settings_agents,
	settings_privacy
};

#define TABLE_COUNT (sizeof(tables) / sizeof(tables[0]))

/** Get a setting by its position.
 *
 * @param index Position from zero
 * @return Setting or @c NULL after the last one
 */
const setting_t *settings_at(size_t index)
{
	for (size_t i = 0; i < TABLE_COUNT; i++) {
		for (const setting_t *s = tables[i]; s->key != NULL; s++) {
			if (index-- == 0)
				return s;
		}
	}
	return NULL;
}

/** Find a setting, @c NULL if there is no such key. */
const setting_t *settings_find(const char *key)
{
	const setting_t *setting;

	for (size_t i = 0; (setting = settings_at(i)) != NULL; i++) {
		if (str_cmp(setting->key, key) == 0)
			break;
	}
	return setting;
}

/** Make a copy of a list of choices for the caller of settings_choices(). */
errno_t choices_copy(const setting_choice_t *list, size_t count,
    setting_choice_t **rlist, size_t *rcount)
{
	*rlist = calloc(count + 1, sizeof(setting_choice_t));
	if (*rlist == NULL)
		return ENOMEM;
	for (size_t i = 0; i < count; i++)
		(*rlist)[i] = list[i];
	*rcount = count;
	return EOK;
}

/** Get possible values.
 *
 * @param setting Setting of type setting_choice
 * @param rlist Place to store new array, to be freed by free()
 * @param rcount Place to store their number
 * @return EOK on success or an error code
 */
errno_t settings_choices(const setting_t *setting, setting_choice_t **rlist,
    size_t *rcount)
{
	if (setting->choices == NULL)
		return ENOTSUP;
	return setting->choices(rlist, rcount);
}

/** Get the current value.
 *
 * @param setting Setting
 * @param value Place to store it
 * @return EOK on success, ENOENT if this computer does not have it or an error
 *         code
 */
errno_t settings_get(const setting_t *setting, setting_value_t *value)
{
	value->number = 0;
	value->text[0] = '\0';
	return setting->get(value);
}

static bool is_color(const char *text)
{
	if (text[0] == '\0')
		return true;
	if (text[0] != '#' || str_size(text) != 7)
		return false;
	for (int i = 1; i < 7; i++) {
		if (!isxdigit((unsigned char) text[i]))
			return false;
	}
	return true;
}

static bool is_choice(const setting_t *setting, const char *text)
{
	setting_choice_t *list;
	size_t count;
	bool found = false;

	if (settings_choices(setting, &list, &count) != EOK)
		return false;
	for (size_t i = 0; i < count; i++)
		found |= str_cmp(list[i].value, text) == 0;
	free(list);
	return found;
}

/** Change a setting. It is used immediately and saved.
 *
 * @param setting Setting
 * @param value New value
 * @return EOK on success, EINVAL if the value is not possible or an error code
 */
errno_t settings_set(const setting_t *setting, const setting_value_t *value)
{
	bool valid = true;

	switch (setting->type) {
	case setting_bool:
		valid = value->number == 0 || value->number == 1;
		break;
	case setting_int:
		valid = value->number >= setting->min &&
		    value->number <= setting->max;
		break;
	case setting_choice:
		valid = is_choice(setting, value->text);
		break;
	case setting_color:
		valid = is_color(value->text);
		break;
	case setting_text:
		break;
	}
	return valid ? setting->set(value) : EINVAL;
}

const char *settings_type_name(setting_type_t type)
{
	static const char *const names[] = {
		[setting_bool] = "bool",
		[setting_int] = "int",
		[setting_choice] = "choice",
		[setting_color] = "color",
		[setting_text] = "text"
	};

	return names[type];
}

/** Write a value as a text. */
void settings_format(const setting_t *setting, const setting_value_t *value,
    char *buf, size_t size)
{
	switch (setting->type) {
	case setting_bool:
		str_cpy(buf, size, value->number != 0 ? "true" : "false");
		break;
	case setting_int:
		(void) snprintf(buf, size, "%ld", value->number);
		break;
	default:
		str_cpy(buf, size, value->text);
		break;
	}
}

/** Read a value from a text.
 *
 * @param setting Setting
 * @param text Text
 * @param value Place to store the value
 * @return EOK on success or EINVAL
 */
errno_t settings_parse(const setting_t *setting, const char *text,
    setting_value_t *value)
{
	char *end;

	value->number = 0;
	value->text[0] = '\0';
	switch (setting->type) {
	case setting_bool:
		if (str_cmp(text, "true") == 0 || str_cmp(text, "on") == 0)
			value->number = 1;
		else if (str_cmp(text, "false") != 0 &&
		    str_cmp(text, "off") != 0)
			return EINVAL;
		return EOK;
	case setting_int:
		value->number = strtol(text, &end, 10);
		return end != text && *end == '\0' ? EOK : EINVAL;
	default:
		if (str_size(text) >= sizeof(value->text))
			return EINVAL;
		str_cpy(value->text, sizeof(value->text), text);
		return EOK;
	}
}

/** Use settings of the user which servers of the system do not remember.
 *
 * It is called when the disk with configuration is available.
 */
void settings_restore(void)
{
	const setting_t *setting;
	setting_value_t value;
	char text[setting_text_size];

	for (size_t i = 0; (setting = settings_at(i)) != NULL; i++) {
		if (setting->start != NULL && setting->start() != EOK)
			printf("settings: cannot restore %s\n", setting->key);
		if (!setting->restore || deskcfg_load_value(setting->key, text,
		    sizeof(text)) != EOK)
			continue;
		if (settings_parse(setting, text, &value) != EOK ||
		    settings_set(setting, &value) != EOK)
			printf("settings: cannot restore %s\n", setting->key);
	}
}

/** @}
 */
