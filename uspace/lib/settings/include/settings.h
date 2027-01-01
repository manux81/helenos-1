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
 * @file Settings of the system
 *
 * Everybody who reads or changes a setting does it here: the application
 * Settings, programs in Lua, agents and the command settings. Each setting has
 * a key like "appearance.theme", a type, and functions which talk to the part of
 * the system that it belongs to. New ones are added to a table in one of the
 * files in src.
 */

#ifndef LIBSETTINGS_SETTINGS_H
#define LIBSETTINGS_SETTINGS_H

#include <errno.h>
#include <stdbool.h>
#include <stddef.h>

typedef enum {
	setting_bool,
	/** Number from @c min to @c max */
	setting_int,
	/** One of values from settings_choices() */
	setting_choice,
	/** Color "#rrggbb" or an empty string for the usual one */
	setting_color,
	setting_text
} setting_type_t;

enum {
	setting_text_size = 256
};

/** Value of a setting, its type says which field is used */
typedef struct {
	/** Zero or one for setting_bool */
	long number;
	/** For setting_choice, setting_color and setting_text */
	char text[setting_text_size];
} setting_value_t;

/** Possible value of setting_choice */
typedef struct {
	char value[64];
	/** For the user */
	char name[64];
} setting_choice_t;

/** Description of a setting */
typedef struct {
	const char *key;
	/** For the user */
	const char *name;
	const char *text;
	setting_type_t type;
	long min;
	long max;
	const char *unit;
	/** It can make the computer less safe, always ask the user */
	bool sensitive;
	/** Allocate the list of possible values */
	errno_t (*choices)(setting_choice_t **, size_t *);
	errno_t (*get)(setting_value_t *);
	errno_t (*set)(const setting_value_t *);
	/** It has to be set again after the system starts */
	bool restore;
	/** Called after the system starts, if setting it again is not enough */
	errno_t (*start)(void);
} setting_t;

extern const setting_t *settings_at(size_t);
extern const setting_t *settings_find(const char *);
extern errno_t settings_choices(const setting_t *, setting_choice_t **,
    size_t *);
extern errno_t settings_get(const setting_t *, setting_value_t *);
extern errno_t settings_set(const setting_t *, const setting_value_t *);
extern const char *settings_type_name(setting_type_t);
extern void settings_format(const setting_t *, const setting_value_t *, char *,
    size_t);
extern errno_t settings_parse(const setting_t *, const char *,
    setting_value_t *);
extern void settings_restore(void);

/** Configuration of the desktop, read by the desktop itself */
typedef struct {
	/** Path of a picture, "#rrggbb" or an empty string for the usual one */
	char background[setting_text_size];
	bool dock_right;
	/** 0 small, 1 medium, 2 large */
	int dock_size;
	bool dock_labels;
	bool clock_12h;
	bool clock_date;
	bool clock_seconds;
	bool panel_menus;
} settings_desktop_t;

extern void settings_desktop(settings_desktop_t *);

/** Device whose volume can be changed */
typedef struct {
	char device[128];
	unsigned item;
	char name[64];
	unsigned level;
	unsigned max;
} sound_level_t;

/** Volume of a program or of everything */
typedef struct {
	/** From 0 to 100 */
	unsigned percent;
	bool mute;
	/** The highest sample since the last question, from 0 to 1000 */
	unsigned peak;
} sound_volume_t;

extern errno_t sound_get_volume(const char *, sound_volume_t *);
extern errno_t sound_set_volume(const char *, unsigned, bool);
extern errno_t sound_programs(char ***, size_t *);
extern errno_t sound_levels(sound_level_t **, size_t *);
extern errno_t sound_set_level(const char *, unsigned, unsigned);
extern errno_t sound_devices(char ***, size_t *);

/** Account of a service with AI, without its keys */
typedef struct {
	unsigned id;
	bool ready;
	bool current;
	char name[64];
	char model[96];
	char user[96];
} agents_account_t;

extern errno_t agents_accounts(agents_account_t **, size_t *);
extern errno_t agents_select(unsigned);
extern errno_t agents_forget(unsigned);
extern errno_t agents_show_accounts(void);

#endif

/** @}
 */
