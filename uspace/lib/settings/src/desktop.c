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
 * @file Desktop: background, dock and top bar
 *
 * These settings are only in the file with configuration, the desktop reads
 * them by settings_desktop() when it is told that something has changed.
 */

#include <deskcfg.h>
#include <display.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <str.h>
#include <toaru/theme.h>
#include <vfs/vfs.h>
#include "../private/settings.h"

/** Tell the desktop to read its configuration again. */
static errno_t announce(void)
{
	display_info_t info;
	display_t *display;
	uint32_t revision;
	errno_t rc;

	rc = display_open(DISPLAY_DEFAULT, &display);
	if (rc != EOK)
		return rc;
	rc = display_get_info(display, &info);
	if (rc == EOK) {
		revision = (info.appearance + THEME_REVISION_STEP) &
		    THEME_REVISION;
		rc = display_set_appearance(display, revision |
		    (info.appearance & ~THEME_REVISION));
	}
	display_close(display);
	return rc;
}

static void load(const char *key, const char *usual, char *buf, size_t size)
{
	if (deskcfg_load_value(key, buf, size) != EOK)
		str_cpy(buf, size, usual);
}

static errno_t save(const char *key, const char *text)
{
	errno_t rc = deskcfg_save_value(key, text);

	return rc == EOK ? announce() : rc;
}

/** Read a setting of type setting_bool. */
static bool load_flag(const char *key, bool usual)
{
	char text[16];

	load(key, usual ? "true" : "false", text, sizeof(text));
	return str_cmp(text, "true") == 0;
}

static errno_t dock_position_choices(setting_choice_t **list, size_t *count)
{
	static const setting_choice_t values[] = {
		{ "left", "Left" },
		{ "right", "Right" }
	};

	return choices_copy(values, 2, list, count);
}

static errno_t dock_size_choices(setting_choice_t **list, size_t *count)
{
	static const setting_choice_t values[] = {
		{ "small", "Small" },
		{ "medium", "Medium" },
		{ "large", "Large" }
	};

	return choices_copy(values, 3, list, count);
}

static errno_t clock_format_choices(setting_choice_t **list, size_t *count)
{
	static const setting_choice_t values[] = {
		{ "24h", "24 hours" },
		{ "12h", "AM / PM" }
	};

	return choices_copy(values, 2, list, count);
}

static errno_t get_background(setting_value_t *value)
{
	load("desktop.background", "", value->text, sizeof(value->text));
	return EOK;
}

static errno_t set_background(const setting_value_t *value)
{
	vfs_stat_t stat;

	/* Another program would find out too late */
	if (value->text[0] != '\0' && value->text[0] != '#' &&
	    (vfs_stat_path(value->text, &stat) != EOK || !stat.is_file))
		return ENOENT;
	return save("desktop.background", value->text);
}

static errno_t get_dock_position(setting_value_t *value)
{
	load("desktop.dock_position", "left", value->text, sizeof(value->text));
	return EOK;
}

static errno_t set_dock_position(const setting_value_t *value)
{
	return save("desktop.dock_position", value->text);
}

static errno_t get_dock_size(setting_value_t *value)
{
	load("desktop.dock_size", "medium", value->text, sizeof(value->text));
	return EOK;
}

static errno_t set_dock_size(const setting_value_t *value)
{
	return save("desktop.dock_size", value->text);
}

static errno_t get_dock_labels(setting_value_t *value)
{
	value->number = load_flag("desktop.dock_labels", true);
	return EOK;
}

static errno_t set_dock_labels(const setting_value_t *value)
{
	return save("desktop.dock_labels",
	    value->number != 0 ? "true" : "false");
}

static errno_t get_clock_format(setting_value_t *value)
{
	load("desktop.clock_format", "24h", value->text, sizeof(value->text));
	return EOK;
}

static errno_t set_clock_format(const setting_value_t *value)
{
	return save("desktop.clock_format", value->text);
}

static errno_t get_clock_date(setting_value_t *value)
{
	value->number = load_flag("desktop.clock_date", true);
	return EOK;
}

static errno_t set_clock_date(const setting_value_t *value)
{
	return save("desktop.clock_date",
	    value->number != 0 ? "true" : "false");
}

static errno_t get_clock_seconds(setting_value_t *value)
{
	value->number = load_flag("desktop.clock_seconds", false);
	return EOK;
}

static errno_t set_clock_seconds(const setting_value_t *value)
{
	return save("desktop.clock_seconds",
	    value->number != 0 ? "true" : "false");
}

static errno_t get_panel_menus(setting_value_t *value)
{
	value->number = load_flag("multitasking.panel_menus", true);
	return EOK;
}

static errno_t set_panel_menus(const setting_value_t *value)
{
	return save("multitasking.panel_menus",
	    value->number != 0 ? "true" : "false");
}

static errno_t get_reopen(setting_value_t *value)
{
	value->number = load_flag(SESSION_SETTING, true);
	return EOK;
}

static errno_t set_reopen(const setting_value_t *value)
{
	return save(SESSION_SETTING, value->number ? "true" : "false");
}

/** Get the whole configuration of the desktop. */
void settings_desktop(settings_desktop_t *config)
{
	char text[16];

	load("desktop.background", "", config->background,
	    sizeof(config->background));
	load("desktop.dock_position", "left", text, sizeof(text));
	config->dock_right = str_cmp(text, "right") == 0;
	load("desktop.dock_size", "medium", text, sizeof(text));
	config->dock_size = str_cmp(text, "small") == 0 ? 0 :
	    str_cmp(text, "large") == 0 ? 2 : 1;
	load("desktop.clock_format", "24h", text, sizeof(text));
	config->clock_12h = str_cmp(text, "12h") == 0;
	config->dock_labels = load_flag("desktop.dock_labels", true);
	config->clock_date = load_flag("desktop.clock_date", true);
	config->clock_seconds = load_flag("desktop.clock_seconds", false);
	config->panel_menus = load_flag("multitasking.panel_menus", true);
}

const setting_t settings_desktop_items[] = {
	{
		.key = "desktop.background",
		.name = "Background",
		.text = "Path of a picture, a color like #204060, or "
		    "nothing for the usual one",
		.type = setting_text,
		.get = get_background,
		.set = set_background
	},
	{
		.key = "desktop.dock_position",
		.name = "Dock position",
		.text = "Side of the screen",
		.type = setting_choice,
		.choices = dock_position_choices,
		.get = get_dock_position,
		.set = set_dock_position
	},
	{
		.key = "desktop.dock_size",
		.name = "Dock size",
		.text = "Size of its icons",
		.type = setting_choice,
		.choices = dock_size_choices,
		.get = get_dock_size,
		.set = set_dock_size
	},
	{
		.key = "desktop.dock_labels",
		.name = "Names in the dock",
		.text = "Show names below icons",
		.type = setting_bool,
		.get = get_dock_labels,
		.set = set_dock_labels
	},
	{
		.key = "desktop.clock_format",
		.name = "Time format",
		.text = "In the top bar",
		.type = setting_choice,
		.choices = clock_format_choices,
		.get = get_clock_format,
		.set = set_clock_format
	},
	{
		.key = "desktop.clock_date",
		.name = "Date in the clock",
		.text = "Show the day in the top bar",
		.type = setting_bool,
		.get = get_clock_date,
		.set = set_clock_date
	},
	{
		.key = "desktop.clock_seconds",
		.name = "Seconds in the clock",
		.text = "Show seconds in the top bar",
		.type = setting_bool,
		.get = get_clock_seconds,
		.set = set_clock_seconds
	},
	{
		.key = "desktop.reopen",
		.name = "Reopen windows after start",
		.text = "Remember open windows with their contents and open "
		    "them again when the desktop starts",
		.type = setting_bool,
		.get = get_reopen,
		.set = set_reopen
	},
	{
		.key = "multitasking.panel_menus",
		.name = "Menus in the top bar",
		.text = "Show menus of the active window in the top bar. "
		    "Programs opened from now follow it",
		.type = setting_bool,
		.get = get_panel_menus,
		.set = set_panel_menus
	},
	{ .key = NULL }
};

/** @}
 */
