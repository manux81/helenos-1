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
 * @file Placing of windows to parts of the display
 *
 * The display server does it, but it does not remember its configuration.
 */

#include <deskcfg.h>
#include <display.h>
#include <errno.h>
#include <io/keycode.h>
#include <stdio.h>
#include <stdlib.h>
#include <str.h>
#include "../private/settings.h"

static const struct {
	const char *name;
	uint16_t key;
} keys[] = {
	{ "Left", KC_LEFT }, { "Right", KC_RIGHT }, { "Up", KC_UP },
	{ "Down", KC_DOWN }, { "Enter", KC_ENTER },
	{ "Backspace", KC_BACKSPACE }, { "Delete", KC_DELETE },
	{ "Space", KC_SPACE }, { "Tab", KC_TAB }, { "Home", KC_HOME },
	{ "End", KC_END }, { "PageUp", KC_PAGE_UP },
	{ "PageDown", KC_PAGE_DOWN }, { "Insert", KC_INSERT },
	{ "-", KC_MINUS }, { "=", KC_EQUALS }, { ",", KC_COMMA },
	{ ".", KC_PERIOD }, { "/", KC_SLASH }, { "`", KC_BACKTICK },
	{ "1", KC_1 }, { "2", KC_2 }, { "3", KC_3 }, { "4", KC_4 },
	{ "5", KC_5 }, { "6", KC_6 }, { "7", KC_7 }, { "8", KC_8 },
	{ "9", KC_9 }, { "0", KC_0 },
	{ "A", KC_A }, { "B", KC_B }, { "C", KC_C }, { "D", KC_D },
	{ "E", KC_E }, { "F", KC_F }, { "G", KC_G }, { "H", KC_H },
	{ "I", KC_I }, { "J", KC_J }, { "K", KC_K }, { "L", KC_L },
	{ "M", KC_M }, { "N", KC_N }, { "O", KC_O }, { "P", KC_P },
	{ "Q", KC_Q }, { "R", KC_R }, { "S", KC_S }, { "T", KC_T },
	{ "U", KC_U }, { "V", KC_V }, { "W", KC_W }, { "X", KC_X },
	{ "Y", KC_Y }, { "Z", KC_Z },
	{ "F1", KC_F1 }, { "F2", KC_F2 }, { "F3", KC_F3 }, { "F4", KC_F4 },
	{ "F5", KC_F5 }, { "F6", KC_F6 }, { "F7", KC_F7 }, { "F8", KC_F8 },
	{ "F9", KC_F9 }, { "F10", KC_F10 }, { "F11", KC_F11 },
	{ "F12", KC_F12 }
};

static const struct {
	const char *name;
	unsigned bit;
} mods[] = {
	{ "Ctrl+", display_snap_ctrl },
	{ "Alt+", display_snap_alt },
	{ "Shift+", display_snap_shift }
};

/** Keys of settings with shortcuts, in the order of display_snap_t */
static const char *const shortcuts[display_snap_limit] = {
	[display_snap_left] = "windows.left_half",
	[display_snap_right] = "windows.right_half",
	[display_snap_top] = "windows.top_half",
	[display_snap_bottom] = "windows.bottom_half",
	[display_snap_top_left] = "windows.top_left",
	[display_snap_top_right] = "windows.top_right",
	[display_snap_bottom_left] = "windows.bottom_left",
	[display_snap_bottom_right] = "windows.bottom_right",
	[display_snap_first_third] = "windows.first_third",
	[display_snap_center_third] = "windows.center_third",
	[display_snap_last_third] = "windows.last_third",
	[display_snap_first_two_thirds] = "windows.first_two_thirds",
	[display_snap_last_two_thirds] = "windows.last_two_thirds",
	[display_snap_maximize] = "windows.maximize",
	[display_snap_almost_maximize] = "windows.almost_maximize",
	[display_snap_maximize_height] = "windows.maximize_height",
	[display_snap_larger] = "windows.larger",
	[display_snap_smaller] = "windows.smaller",
	[display_snap_center] = "windows.center",
	[display_snap_restore] = "windows.restore"
};

static void format_key(const display_snap_key_t *key, char *text, size_t size)
{
	text[0] = '\0';
	if (key->key == 0)
		return;
	for (size_t i = 0; i < sizeof(mods) / sizeof(mods[0]); i++) {
		if ((key->mods & mods[i].bit) != 0)
			str_append(text, size, mods[i].name);
	}
	for (size_t i = 0; i < sizeof(keys) / sizeof(keys[0]); i++) {
		if (keys[i].key == key->key)
			str_append(text, size, keys[i].name);
	}
}

/** Read a shortcut like Ctrl+Alt+Left, an empty text is none. */
static errno_t parse_key(const char *text, display_snap_key_t *key)
{
	bool found;

	key->key = 0;
	key->mods = 0;
	if (text[0] == '\0')
		return EOK;
	do {
		found = false;
		for (size_t i = 0; i < sizeof(mods) / sizeof(mods[0]); i++) {
			size_t length = str_length(mods[i].name);

			if (str_lcasecmp(text, mods[i].name, length) == 0) {
				key->mods |= mods[i].bit;
				text += length;
				found = true;
			}
		}
	} while (found);
	for (size_t i = 0; i < sizeof(keys) / sizeof(keys[0]); i++) {
		if (str_casecmp(text, keys[i].name) == 0)
			key->key = keys[i].key;
	}
	/* Without Ctrl or Alt it could not be written any more */
	if (key->key == 0 ||
	    (key->mods & (display_snap_ctrl | display_snap_alt)) == 0)
		return EINVAL;
	return EOK;
}

static bool load_flag(const char *key)
{
	char text[16];

	return deskcfg_load_value(key, text, sizeof(text)) != EOK ||
	    str_cmp(text, "true") == 0;
}

/** Shortcuts go to programs until this process ends the pause */
static bool paused;

/** Read the configuration of the user. */
static void load(display_snap_config_t *config)
{
	char text[64];

	display_snap_defaults(config);
	config->drag = load_flag("windows.snap");
	config->shortcuts = load_flag("windows.shortcuts");
	config->cycle = load_flag("windows.cycle");
	if (deskcfg_load_value("windows.gap", text, sizeof(text)) == EOK)
		config->gap = strtol(text, NULL, 10);
	for (unsigned i = 0; i < display_snap_limit; i++) {
		display_snap_key_t key;

		if (deskcfg_load_value(shortcuts[i], text, sizeof(text)) ==
		    EOK && parse_key(text, &key) == EOK)
			config->keys[i] = key;
	}
}

/** Give the configuration to the display server. */
static errno_t use(void)
{
	display_snap_config_t config;
	display_t *display;
	errno_t rc = display_open(DISPLAY_DEFAULT, &display);

	if (rc != EOK)
		return rc;
	load(&config);
	if (paused)
		config.shortcuts = false;
	rc = display_set_snap(display, &config);
	display_close(display);
	return rc;
}

static errno_t save(const char *key, const char *text)
{
	errno_t rc = deskcfg_save_value(key, text);

	return rc == EOK ? use() : rc;
}

static errno_t get_snap(setting_value_t *value)
{
	value->number = load_flag("windows.snap");
	return EOK;
}

static errno_t set_snap(const setting_value_t *value)
{
	return save("windows.snap", value->number != 0 ? "true" : "false");
}

static errno_t get_shortcuts(setting_value_t *value)
{
	value->number = load_flag("windows.shortcuts");
	return EOK;
}

static errno_t set_shortcuts(const setting_value_t *value)
{
	return save("windows.shortcuts", value->number != 0 ? "true" :
	    "false");
}

static errno_t get_pause(setting_value_t *value)
{
	value->number = paused;
	return EOK;
}

/** This is not saved, the user has not turned off shortcuts. */
static errno_t set_pause(const setting_value_t *value)
{
	paused = value->number != 0;
	return use();
}

static errno_t get_cycle(setting_value_t *value)
{
	value->number = load_flag("windows.cycle");
	return EOK;
}

static errno_t set_cycle(const setting_value_t *value)
{
	return save("windows.cycle", value->number != 0 ? "true" : "false");
}

static errno_t get_gap(setting_value_t *value)
{
	display_snap_config_t config;

	load(&config);
	value->number = config.gap;
	return EOK;
}

static errno_t set_gap(const setting_value_t *value)
{
	char text[16];

	(void) snprintf(text, sizeof(text), "%ld", value->number);
	return save("windows.gap", text);
}

static errno_t get_key(display_snap_t where, setting_value_t *value)
{
	display_snap_config_t config;

	load(&config);
	format_key(&config.keys[where], value->text, sizeof(value->text));
	return EOK;
}

static errno_t set_key(display_snap_t where, const setting_value_t *value)
{
	display_snap_config_t config;
	display_snap_key_t key;
	char text[64];
	errno_t rc = parse_key(value->text, &key);

	if (rc != EOK)
		return rc;

	/* The last one who gets a shortcut has it */
	load(&config);
	for (unsigned i = 0; i < display_snap_limit && key.key != 0; i++) {
		if (i != where && config.keys[i].key == key.key &&
		    config.keys[i].mods == key.mods) {
			rc = deskcfg_save_value(shortcuts[i], "");
			if (rc != EOK)
				return rc;
		}
	}
	format_key(&key, text, sizeof(text));
	return save(shortcuts[where], text);
}

/** Functions of settings do not get their key */
#define SHORTCUT(where) \
	static errno_t get_##where(setting_value_t *value) \
	{ \
		return get_key(display_snap_##where, value); \
	} \
	static errno_t set_##where(const setting_value_t *value) \
	{ \
		return set_key(display_snap_##where, value); \
	}

SHORTCUT(left)
SHORTCUT(right)
SHORTCUT(top)
SHORTCUT(bottom)
SHORTCUT(top_left)
SHORTCUT(top_right)
SHORTCUT(bottom_left)
SHORTCUT(bottom_right)
SHORTCUT(first_third)
SHORTCUT(center_third)
SHORTCUT(last_third)
SHORTCUT(first_two_thirds)
SHORTCUT(last_two_thirds)
SHORTCUT(maximize)
SHORTCUT(almost_maximize)
SHORTCUT(maximize_height)
SHORTCUT(larger)
SHORTCUT(smaller)
SHORTCUT(center)
SHORTCUT(restore)

#define SHORTCUT_SETTING(where, id, title) \
	{ \
		.key = "windows." id, \
		.name = title, \
		.text = "Shortcut, for example Ctrl+Alt+Left, or nothing", \
		.type = setting_text, \
		.get = get_##where, \
		.set = set_##where \
	}

const setting_t settings_windows[] = {
	{
		.key = "windows.snap",
		.name = "Snap windows by dragging",
		.text = "To an edge for a half, to a corner for a quarter, "
		    "to the top to maximize, to the bottom for a third",
		.type = setting_bool,
		.get = get_snap,
		.set = set_snap,
		/* All the others are used with it */
		.start = use
	},
	{
		.key = "windows.shortcuts",
		.name = "Use shortcuts",
		.text = "They work in all programs",
		.type = setting_bool,
		.get = get_shortcuts,
		.set = set_shortcuts
	},
	{
		.key = "windows.pause",
		.name = "Pause shortcuts",
		.text = "Programs get their keys while a new one is chosen",
		.type = setting_bool,
		.get = get_pause,
		.set = set_pause
	},
	{
		.key = "windows.cycle",
		.name = "Repeat to change size",
		.text = "The same shortcut again makes a half two thirds and "
		    "then one third",
		.type = setting_bool,
		.get = get_cycle,
		.set = set_cycle
	},
	{
		.key = "windows.gap",
		.name = "Gaps between windows",
		.text = "Space around windows which are placed",
		.type = setting_int,
		.min = 0,
		.max = 40,
		.unit = " px",
		.get = get_gap,
		.set = set_gap
	},
	SHORTCUT_SETTING(left, "left_half", "Left half"),
	SHORTCUT_SETTING(right, "right_half", "Right half"),
	SHORTCUT_SETTING(top, "top_half", "Top half"),
	SHORTCUT_SETTING(bottom, "bottom_half", "Bottom half"),
	SHORTCUT_SETTING(top_left, "top_left", "Top left"),
	SHORTCUT_SETTING(top_right, "top_right", "Top right"),
	SHORTCUT_SETTING(bottom_left, "bottom_left", "Bottom left"),
	SHORTCUT_SETTING(bottom_right, "bottom_right", "Bottom right"),
	SHORTCUT_SETTING(first_third, "first_third", "First third"),
	SHORTCUT_SETTING(center_third, "center_third", "Center third"),
	SHORTCUT_SETTING(last_third, "last_third", "Last third"),
	SHORTCUT_SETTING(first_two_thirds, "first_two_thirds", "First two thirds"),
	SHORTCUT_SETTING(last_two_thirds, "last_two_thirds", "Last two thirds"),
	SHORTCUT_SETTING(maximize, "maximize", "Maximize"),
	SHORTCUT_SETTING(almost_maximize, "almost_maximize", "Almost maximize"),
	SHORTCUT_SETTING(maximize_height, "maximize_height", "Maximize height"),
	SHORTCUT_SETTING(larger, "larger", "Make larger"),
	SHORTCUT_SETTING(smaller, "smaller", "Make smaller"),
	SHORTCUT_SETTING(center, "center", "Center"),
	SHORTCUT_SETTING(restore, "restore", "Restore"),
	{ .key = NULL }
};

/** @}
 */
