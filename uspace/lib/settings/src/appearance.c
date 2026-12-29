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
 * @file Theme of the desktop, the display server keeps it
 */

#include <deskcfg.h>
#include <display.h>
#include <errno.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <str.h>
#include <toaru/theme.h>
#include "../private/settings.h"

static errno_t get_appearance(uint32_t *value)
{
	display_info_t info;
	display_t *display;
	errno_t rc;

	rc = display_open(DISPLAY_DEFAULT, &display);
	if (rc != EOK)
		return rc;
	rc = display_get_info(display, &info);
	display_close(display);
	*value = info.appearance;
	return rc;
}

/** Change some bits and save the result. */
static errno_t change_appearance(uint32_t mask, uint32_t value)
{
	display_info_t info;
	display_t *display;
	errno_t rc;

	rc = display_open(DISPLAY_DEFAULT, &display);
	if (rc != EOK)
		return rc;
	rc = display_get_info(display, &info);
	if (rc == EOK) {
		value |= info.appearance & ~mask;
		rc = display_set_appearance(display, value);
	}
	display_close(display);
	return rc == EOK ? deskcfg_save_appearance(value &
	    ~(THEME_ARRANGE | THEME_REVISION)) : rc;
}

static errno_t theme_choices(setting_choice_t **list, size_t *count)
{
	static const setting_choice_t themes[] = {
		{ "dark", "Dark" }, { "light", "Light" }
	};

	return choices_copy(themes, 2, list, count);
}

static errno_t get_theme(setting_value_t *value)
{
	uint32_t appearance;
	errno_t rc = get_appearance(&appearance);

	if (rc == EOK) {
		str_cpy(value->text, sizeof(value->text),
		    (appearance & THEME_LIGHT) != 0 ? "light" : "dark");
	}
	return rc;
}

static errno_t set_theme(const setting_value_t *value)
{
	return change_appearance(THEME_LIGHT,
	    str_cmp(value->text, "light") == 0 ? THEME_LIGHT : 0);
}

static errno_t get_accent(setting_value_t *value)
{
	uint32_t appearance;
	errno_t rc = get_appearance(&appearance);

	if (rc == EOK && appearance >> 8 != 0) {
		(void) snprintf(value->text, sizeof(value->text), "#%06" PRIx32,
		    appearance >> 8);
	}
	return rc;
}

static errno_t set_accent(const setting_value_t *value)
{
	uint32_t color = value->text[0] == '#' ?
	    strtoul(value->text + 1, NULL, 16) : 0;

	return change_appearance(0xffffff00, color << 8);
}

const setting_t settings_appearance[] = {
	{
		.key = "appearance.theme",
		.name = "Theme",
		.text = "All windows change at once",
		.type = setting_choice,
		.choices = theme_choices,
		.get = get_theme,
		.set = set_theme
	},
	{
		.key = "appearance.accent",
		.name = "Accent color",
		.text = "Color of selected and important things",
		.type = setting_color,
		.get = get_accent,
		.set = set_accent
	},
	{ .key = NULL }
};

/** @}
 */
