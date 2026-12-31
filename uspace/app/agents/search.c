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
 * @file Searching for applications, settings, files and actions
 *
 * Everything is read in the background to an index in memory, the window only
 * looks there. Values of settings are read and changed in the background too.
 */

#include <clipboard.h>
#include <ctype.h>
#include <deskcfg.h>
#include <dirent.h>
#include <errno.h>
#include <fibril.h>
#include <macros.h>
#include <math.h>
#include <mem.h>
#include <settings.h>
#include <stdio.h>
#include <stdlib.h>
#include <str.h>
#include <vfs/vfs.h>
#include "accounts.h"
#include "agent.h"
#include "search.h"
#include <strbuf.h>
#include "tools.h"

#define MENUS "/cfg/toaru/"
#define PAGES "/usr/share/lua/settings"
#define SETTINGS "/app/lua -g /usr/share/lua/settings.lua"
#define VOLUMES "/vol"

enum {
	max_files = 4000,
	max_depth = 6,
	max_words = 8,
	max_recent = 8,
	/** Files among results, there can be many with similar names */
	max_shown_files = 4,
	line_size = 512
};

typedef struct {
	found_type_t type;
	char *title;
	char *text;
	char *icon;
	char *key;
	char *command;
	/** Other words which find it, in lower case */
	char *words;
	const setting_t *setting;
	char *value;
} entry_t;

typedef struct {
	entry_t *entries;
	size_t count;
	size_t capacity;
	size_t files;
} index_t;

typedef struct {
	const entry_t *entry;
	int score;
} match_t;

/** Other names of settings */
static const struct {
	const char *key;
	const char *words;
} synonyms[] = {
	{ "appearance.theme", "mode turn on color colour style night day" },
	{ "appearance.accent", "colour" },
	{ "desktop.background", "wallpaper picture image" },
	{ "sound.volume", "audio loudness louder quieter mute speakers "
	    "increase decrease" },
	{ "keyboard.layout", "language keys" },
	{ "mouse.natural_scroll", "scroll wheel" },
	{ "mouse.left_handed", "buttons swap" },
	{ "network.dns", "internet name" }
};

unsigned search_version;

static index_t found;
static bool running;
static bool again;
static char *recent[max_recent];
static bool recent_loaded;

/** Values of settings which are shown */
static struct {
	char setting[48];
	setting_value_t value;
	bool known;
} values[16];
static size_t nvalues;
static bool values_running;
static bool values_again;

/** The last value which should be set */
static char set_key[48];
static char set_value[setting_text_size];
static bool set_running;

/*
 * Index
 */

static void index_free(index_t *index)
{
	for (size_t i = 0; i < index->count; i++) {
		entry_t *e = &index->entries[i];

		free(e->title);
		free(e->text);
		free(e->icon);
		free(e->key);
		free(e->command);
		free(e->words);
		free(e->value);
	}
	free(index->entries);
	*index = (index_t) { 0 };
}

static char *copy_lower(const char *text)
{
	char *copy = str_dup(text);

	for (char *c = copy; c != NULL && *c != '\0'; c++)
		*c = tolower(*c);
	return copy;
}

/** Add an entry, all texts are copied. */
static entry_t *index_add(index_t *index, found_type_t type, const char *title,
    const char *text, const char *icon, const char *key, const char *command,
    const char *words)
{
	entry_t *e;

	if (index->count == index->capacity) {
		size_t capacity = max(2 * index->capacity, (size_t) 128);

		e = realloc(index->entries, capacity * sizeof(entry_t));
		if (e == NULL)
			return NULL;
		index->entries = e;
		index->capacity = capacity;
	}

	e = &index->entries[index->count];
	*e = (entry_t) {
		.type = type,
		.title = str_dup(title),
		.text = str_dup(text),
		.icon = str_dup(icon),
		.key = str_dup(key),
		.command = str_dup(command),
		.words = copy_lower(words)
	};
	index->count++;
	if (e->title == NULL || e->text == NULL || e->icon == NULL ||
	    e->key == NULL || e->command == NULL || e->words == NULL) {
		free(e->title);
		free(e->text);
		free(e->icon);
		free(e->key);
		free(e->command);
		free(e->words);
		index->count--;
		return NULL;
	}
	return e;
}

static bool index_has(const index_t *index, const char *key)
{
	for (size_t i = 0; i < index->count; i++) {
		if (str_cmp(index->entries[i].key, key) == 0)
			return true;
	}
	return false;
}

static bool ends_with(const char *name, const char *end)
{
	size_t size = str_size(name);
	size_t len = str_size(end);

	return size > len && str_casecmp(name + size - len, end) == 0;
}

static void cut_line(char *line)
{
	char *end = str_chr(line, '\n');

	if (end != NULL)
		*end = '\0';
}

/** Add programs from a menu of the desktop. */
static void add_menu(index_t *index, const char *name, const char *text)
{
	char line[line_size];
	char path[64];
	FILE *f;

	(void) snprintf(path, sizeof(path), MENUS "%s", name);
	f = fopen(path, "r");
	if (f == NULL)
		return;
	while (fgets(line, sizeof(line), f) != NULL) {
		char command[line_size + 24];
		char program[96], extension[256];
		char *icon, *title;

		cut_line(line);
		if (line[0] == ':' || line[0] == '&' || line[0] == '-')
			continue;
		icon = str_chr(line, ',');
		title = icon != NULL ? str_chr(icon + 1, ',') : NULL;
		if (title == NULL)
			continue;
		*icon++ = '\0';
		*title++ = '\0';
		if (str_lcmp(line, "terminal ", 9) == 0) {
			(void) snprintf(command, sizeof(command),
			    "/app/terminal -c %s", line + 9);
		} else {
			str_cpy(command, sizeof(command), line);
		}
		(void) deskcfg_get_program(command, program, sizeof(program));
		/* It is found as the application which extends it */
		if (deskcfg_load_extension(program, extension,
		    sizeof(extension)) == EOK)
			continue;
		if (!index_has(index, command)) {
			(void) index_add(index, found_program, title, text,
			    icon, command, command, "");
		}
	}
	fclose(f);
}

/** Get a value from a text like name = "value". */
static bool get_quoted(const char *line, const char *name, char *out,
    size_t size)
{
	const char *start = str_str(line, name);
	const char *end;

	if (start == NULL)
		return false;
	start += str_size(name);
	end = str_chr(start, '"');
	if (end == NULL || (size_t) (end - start) >= size)
		return false;
	str_ncpy(out, size, start, end - start);
	return true;
}

/** Add pages of the settings. */
static void add_pages(index_t *index)
{
	struct dirent *entry;
	DIR *dir = opendir(PAGES);

	if (dir == NULL)
		return;
	while ((entry = readdir(dir)) != NULL) {
		char line[line_size], path[320], command[320];
		char name[64] = "", icon[32] = "", words[160] = "";
		FILE *f;

		if (!ends_with(entry->d_name, ".lua"))
			continue;
		(void) snprintf(path, sizeof(path), PAGES "/%s", entry->d_name);
		f = fopen(path, "r");
		if (f == NULL)
			continue;
		while (fgets(line, sizeof(line), f) != NULL) {
			if (name[0] == '\0' && (str_lcmp(line, "return {", 8) ==
			    0 || str_lcmp(line, "local M = {", 11) == 0) &&
			    get_quoted(line, "name = \"", name, sizeof(name)))
				(void) get_quoted(line, "icon = \"", icon,
				    sizeof(icon));
			(void) get_quoted(line, "keywords = \"", words,
			    sizeof(words));
		}
		fclose(f);
		if (name[0] == '\0')
			continue;
		(void) snprintf(command, sizeof(command), SETTINGS " %.*s",
		    (int) str_size(entry->d_name) - 4, entry->d_name);
		str_append(words, sizeof(words), " settings");
		(void) index_add(index, found_page, name, "Settings", icon,
		    command, command, words);
	}
	closedir(dir);
}

static const char *setting_icon(const char *key)
{
	static const char *const icons[][2] = {
		{ "appearance.", "palette" }, { "desktop.", "desktop" },
		{ "multitasking.", "windows" }, { "keyboard.", "keyboard" },
		{ "mouse.", "mouse" }, { "sound.", "sound" },
		{ "network.", "network" }, { "privacy.", "shield" }
	};

	for (size_t i = 0; i < sizeof(icons) / sizeof(icons[0]); i++) {
		if (str_lcmp(key, icons[i][0], str_length(icons[i][0])) == 0)
			return icons[i][1];
	}
	return "star";
}

static void add_setting(index_t *index, const setting_t *setting)
{
	const char *dot = str_chr(setting->key, '.');
	const char *icon = setting_icon(setting->key);
	setting_choice_t *choices;
	char command[128], words[256], key[128], title[136];
	size_t count;
	entry_t *e;

	(void) snprintf(command, sizeof(command), SETTINGS " %.*s",
	    dot != NULL ? (int) (dot - setting->key) : 0, setting->key);
	(void) snprintf(words, sizeof(words), "settings %s %s", setting->key,
	    setting->text != NULL ? setting->text : "");
	for (size_t i = 0; i < sizeof(synonyms) / sizeof(synonyms[0]); i++) {
		if (str_cmp(synonyms[i].key, setting->key) == 0) {
			str_append(words, sizeof(words), " ");
			str_append(words, sizeof(words), synonyms[i].words);
		}
	}

	if (!setting->sensitive && setting->type == setting_choice) {
		if (settings_choices(setting, &choices, &count) != EOK)
			return;
		for (size_t i = 0; i < count; i++) {
			(void) snprintf(key, sizeof(key), "%s=%s", setting->key,
			    choices[i].value);
			(void) snprintf(title, sizeof(title), "%s: %s",
			    setting->name, choices[i].name);
			e = index_add(index, found_choice, title, "Action",
			    icon, key, command, words);
			if (e != NULL) {
				e->setting = setting;
				e->value = str_dup(choices[i].value);
			}
		}
		free(choices);
		return;
	}
	e = index_add(index, setting->sensitive || (setting->type !=
	    setting_bool && setting->type != setting_int) ? found_page :
	    setting->type == setting_bool ? found_switch : found_number,
	    setting->name, "Settings", icon, setting->key, command, words);
	if (e != NULL)
		e->setting = setting;
}

/** Add applications and commands which are on a disk. */
static void add_apps(index_t *index, const char *volume)
{
	char path[800], line[line_size], command[830];
	struct dirent *entry;
	DIR *dir;

	(void) snprintf(path, sizeof(path), VOLUMES "/%s/uspace", volume);
	dir = opendir(path);
	if (dir == NULL)
		return;
	while ((entry = readdir(dir)) != NULL) {
		char title[96] = "", icon[32] = "", extends[96] = "";
		char used[320];
		const char *start, *end;
		FILE *f;

		(void) snprintf(path, sizeof(path), VOLUMES "/%s/uspace/%s/"
		    "%s.lua", volume, entry->d_name, entry->d_name);
		f = fopen(path, "r");
		if (f == NULL)
			continue;
		if (fgets(line, sizeof(line), f) == NULL)
			line[0] = '\0';
		fclose(f);
		start = str_str(line, "App: ");
		if (start != NULL) {
			start += 5;
			end = start;
			while (*end != '\0' && *end != ',' && *end != ']')
				end++;
			while (end > start && end[-1] == ' ')
				end--;
			str_ncpy(title, sizeof(title), start, end - start);
		}
		start = str_str(line, "Icon: ");
		if (start != NULL) {
			start += 6;
			end = start;
			while (isalnum(*end) || *end == '-')
				end++;
			str_ncpy(icon, sizeof(icon), start, end - start);
		}
		start = str_str(line, ", Extends: ");
		end = str_str(line, " ]]");
		if (start != NULL && end != NULL && end > start + 11)
			str_ncpy(extends, sizeof(extends), start + 11, end -
			    start - 11);
		/* The original one is used and it is in the menu */
		if (extends[0] != '\0' && deskcfg_load_extension(extends, used,
		    sizeof(used)) != EOK)
			continue;
		if (title[0] == '\0') {
			str_ncpy(title, sizeof(title), entry->d_name,
			    str_size(entry->d_name));
		}
		(void) snprintf(command, sizeof(command), "/app/lua -g \"%s\"",
		    path);
		(void) index_add(index, found_program, title, "My application",
		    icon[0] != '\0' ? icon : "applications-generic", command,
		    command, entry->d_name);
	}
	closedir(dir);
}

/** Get the program which opens a file. */
static void file_command(const char *path, char *command, size_t size)
{
	static const char *const pictures[] = {
		".pdf", ".png", ".jpg", ".jpeg", ".bmp", ".gif", ".tga"
	};
	static const char *const texts[] = {
		".txt", ".md", ".c", ".h", ".conf", ".cfg", ".log", ".csv",
		".json", ".sh", ".py", ".html", ".ini", ".xml"
	};

	for (size_t i = 0; i < sizeof(pictures) / sizeof(pictures[0]); i++) {
		if (ends_with(path, pictures[i])) {
			(void) snprintf(command, size, "/app/preview \"%s\"",
			    path);
			return;
		}
	}
	if (ends_with(path, ".lua")) {
		(void) snprintf(command, size, "/app/lua -g "
		    "/usr/share/lua/editor.lua \"%s\"", path);
		return;
	}
	for (size_t i = 0; i < sizeof(texts) / sizeof(texts[0]); i++) {
		if (ends_with(path, texts[i])) {
			(void) snprintf(command, size, "/app/lite \"%s\"",
			    path);
			return;
		}
	}
	/* Show where it is */
	(void) snprintf(command, size, "/app/toaru/file-browser \"%.*s\"",
	    (int) (str_rchr(path, '/') - path), path);
}

/** Directories of the system on disks of the user */
static bool is_hidden(const char *name, unsigned depth)
{
	static const char *const names[] = {
		"agents", "appdata", "apps", "commands", "history", "preview",
		"print", "startup", "system volume information",
		"uspace"
	};

	if (name[0] == '.')
		return true;
	for (size_t i = 0; depth == 0 && i < sizeof(names) / sizeof(names[0]);
	    i++) {
		if (str_casecmp(name, names[i]) == 0)
			return true;
	}
	return false;
}

static void add_files(index_t *index, const char *parent, unsigned depth)
{
	char path[400], command[480];
	struct dirent *entry;
	vfs_stat_t stat;
	DIR *dir = opendir(parent);

	if (dir == NULL)
		return;
	while (index->files < max_files && (entry = readdir(dir)) != NULL) {
		if (is_hidden(entry->d_name, depth) || snprintf(path,
		    sizeof(path), "%s/%s", parent, entry->d_name) >=
		    (int) sizeof(path) || str_chr(path, '"') != NULL ||
		    vfs_stat_path(path, &stat) != EOK)
			continue;
		index->files++;
		if (stat.is_directory) {
			(void) snprintf(command, sizeof(command),
			    "/app/toaru/file-browser \"%s\"", path);
		} else {
			file_command(path, command, sizeof(command));
		}
		(void) index_add(index, stat.is_directory ? found_directory :
		    found_file, entry->d_name, parent, stat.is_directory ?
		    "folder" : ends_with(path, ".pdf") ? "pdf" :
		    str_lcmp(command, "/app/preview", 12) == 0 ? "image" :
		    "file", path, command, "");
		if (stat.is_directory && depth < max_depth)
			add_files(index, path, depth + 1);
	}
	closedir(dir);
}

static void add_volumes(index_t *index, bool files)
{
	struct dirent *entry;
	char path[320];
	DIR *dir = opendir(VOLUMES);

	if (dir == NULL)
		return;
	while ((entry = readdir(dir)) != NULL) {
		/* The system itself */
		if (str_cmp(entry->d_name, "HelenOS-CD") == 0)
			continue;
		(void) snprintf(path, sizeof(path), VOLUMES "/%s",
		    entry->d_name);
		if (files)
			add_files(index, path, 0);
		else
			add_apps(index, entry->d_name);
	}
	closedir(dir);
}

static char *recent_path(void)
{
	char *path;

	return asprintf(&path, "%s/recent.txt", accounts_path()) < 0 ? NULL :
	    path;
}

static void load_recent(void)
{
	char line[line_size];
	char *path = recent_path();
	FILE *f = path != NULL ? fopen(path, "r") : NULL;

	free(path);
	recent_loaded = true;
	if (f == NULL)
		return;
	for (int i = 0; i < max_recent && fgets(line, sizeof(line), f) != NULL;
	    i++) {
		cut_line(line);
		if (recent[i] == NULL)
			recent[i] = str_dup(line);
	}
	fclose(f);
}

static errno_t index_fibril(void *arg)
{
	const setting_t *setting;
	index_t fresh;

	(void) arg;
	do {
		again = false;
		fresh = (index_t) { 0 };
		(void) index_add(&fresh, found_program, "App.ai", "Application",
		    "applications-generic", "/app/lua -g "
		    "/usr/share/lua/app-ai.lua", "/app/lua -g "
		    "/usr/share/lua/app-ai.lua", "applications library");
		(void) index_add(&fresh, found_program, "Settings",
		    "Application", "config", SETTINGS, SETTINGS,
		    "preferences options configuration");
		add_menu(&fresh, "panel.menu", "Application");
		add_menu(&fresh, "development.menu", "Development");
		(void) index_add(&fresh, found_program,
		    "Restart or Shut Down", "Action", "power",
		    "/app/shutdown-dlg", "/app/shutdown-dlg",
		    "power off reboot turn off");
		(void) index_add(&fresh, found_arrange,
		    "Arrange Windows Side by Side", "Action", "windows",
		    "arrange", "", "tile split snap my layout");
		(void) index_add(&fresh, found_minimize, "Show Desktop",
		    "Action", "desktop", "minimize", "",
		    "minimize hide all windows");
		add_pages(&fresh);
		for (size_t i = 0; (setting = settings_at(i)) != NULL; i++)
			add_setting(&fresh, setting);
		add_volumes(&fresh, false);
		if (!recent_loaded)
			load_recent();
		if (found.count == 0) {
			/* Files can take long */
			found = fresh;
			search_version++;
			agent_changes++;
			again = true;
			continue;
		}
		add_volumes(&fresh, true);
		index_free(&found);
		found = fresh;
		search_version++;
		agent_changes++;
	} while (again);
	running = false;
	return EOK;
}

/** Read everything again in the background. */
void search_refresh(void)
{
	fid_t fid;

	if (running)
		return;
	fid = fibril_create(index_fibril, NULL);
	if (fid == 0)
		return;
	running = true;
	fibril_add_ready(fid);
}

/** Wait until disks are ready and read them. */
static errno_t start_fibril(void *arg)
{
	(void) arg;
	fibril_sleep(3);
	search_refresh();
	return EOK;
}

void search_start(void)
{
	fid_t fid = fibril_create(start_fibril, NULL);

	if (fid != 0)
		fibril_add_ready(fid);
}

/*
 * Calculator
 */

typedef struct {
	const char *pos;
	bool failed;
	/** There is something to calculate */
	bool operation;
	unsigned depth;
} calc_t;

static double calc_sum(calc_t *);

static void calc_space(calc_t *c)
{
	while (*c->pos == ' ')
		c->pos++;
}

static double calc_value(calc_t *c)
{
	double value = 0;
	double digit = 0.1;
	bool any = false;

	calc_space(c);
	if (*c->pos == '-' || *c->pos == '(') {
		bool minus = *c->pos++ == '-';

		if (++c->depth > 32) {
			c->failed = true;
			return 0;
		}
		value = minus ? -calc_value(c) : calc_sum(c);
		c->depth--;
		calc_space(c);
		if (!minus && *c->pos++ != ')')
			c->failed = true;
		return value;
	}
	for (; isdigit(*c->pos); c->pos++, any = true)
		value = 10 * value + (*c->pos - '0');
	if (*c->pos == '.' || *c->pos == ',') {
		c->pos++;
		for (; isdigit(*c->pos); c->pos++, any = true) {
			value += digit * (*c->pos - '0');
			digit /= 10;
		}
	}
	if (!any)
		c->failed = true;
	return value;
}

static double calc_product(calc_t *c)
{
	double value = calc_value(c);

	while (!c->failed) {
		char op;
		double other;

		calc_space(c);
		op = *c->pos;
		if (op != '*' && op != '/' && op != 'x' && op != '%')
			break;
		c->pos++;
		c->operation = true;
		other = calc_value(c);
		if (op == '*' || op == 'x')
			value *= other;
		else if (other == 0)
			c->failed = true;
		else
			value = op == '/' ? value / other : fmod(value, other);
	}
	return value;
}

static double calc_sum(calc_t *c)
{
	double value = calc_product(c);

	while (!c->failed) {
		char op;

		calc_space(c);
		op = *c->pos;
		if (op != '+' && op != '-')
			break;
		c->pos++;
		c->operation = true;
		value += op == '+' ? calc_product(c) : -calc_product(c);
	}
	return value;
}

/** Calculate a text like 2 * (3 + 4). */
static bool calculate(const char *text, char *out, size_t size)
{
	calc_t c = { .pos = text };
	double value = calc_sum(&c);
	char *end;

	calc_space(&c);
	if (*c.pos == '=')
		c.pos++;
	calc_space(&c);
	if (c.failed || !c.operation || *c.pos != '\0' || value > 1e15 ||
	    value < -1e15)
		return false;
	(void) snprintf(out, size, "%.6f", value);
	/* Zeros after the point mean nothing */
	if (str_chr(out, '.') != NULL) {
		end = out + str_size(out);
		while (end[-1] == '0')
			*--end = '\0';
		if (end[-1] == '.')
			end[-1] = '\0';
	}
	if (str_cmp(out, "-0") == 0)
		str_cpy(out, size, "0");
	return true;
}

/*
 * Searching
 */

/** Find how well a word matches a text. */
static int match_word(const char *text, const char *word)
{
	size_t len = str_size(word);
	int best = 0;

	for (size_t i = 0; text[i] != '\0'; i++) {
		size_t j;

		j = 0;
		while (j < len && tolower(text[i + j]) == word[j])
			j++;
		if (j < len)
			continue;
		if (i == 0)
			return 100;
		/* The beginning of a word is better than its middle */
		if (!isalnum(text[i - 1]))
			best = 80;
		else if (best == 0 && len > 1)
			best = 45;
	}
	return best;
}

static int recent_score(const char *key)
{
	for (int i = 0; i < max_recent; i++) {
		if (recent[i] != NULL && str_cmp(recent[i], key) == 0)
			return 16 - i;
	}
	return 0;
}

static bool is_number(const char *word)
{
	if (*word == '\0')
		return false;
	while (isdigit(*word))
		word++;
	return *word == '\0' || (word[0] == '%' && word[1] == '\0');
}

/** Get score of an entry, zero if it does not match. */
static int entry_score(const entry_t *e, char words[][64], int count)
{
	static const int kinds[] = {
		[found_program] = 12, [found_page] = 8, [found_switch] = 7,
		[found_number] = 9, [found_choice] = 7, [found_file] = 0,
		[found_directory] = 2, [found_arrange] = 10,
		[found_minimize] = 10
	};
	int sum = 0, used = 0;

	for (int i = 0; i < count; i++) {
		int score = match_word(e->title, words[i]);

		if (score == 0 && match_word(e->words, words[i]) >= 80)
			score = 40;
		if (score == 0) {
			/* A new value of the setting */
			if (e->type == found_number && is_number(words[i]))
				continue;
			return 0;
		}
		sum += score;
		used++;
	}
	if (used == 0)
		return 0;
	return sum / used + kinds[e->type] + recent_score(e->key);
}

static void copy_entry(const entry_t *e, found_t *out)
{
	*out = (found_t) { .type = e->type };
	str_cpy(out->title, sizeof(out->title), e->title);
	str_cpy(out->text, sizeof(out->text), e->text);
	str_cpy(out->icon, sizeof(out->icon), e->icon);
	str_cpy(out->key, sizeof(out->key), e->key);
	str_cpy(out->command, sizeof(out->command), e->command);
	if (e->setting == NULL)
		return;
	str_cpy(out->setting, sizeof(out->setting), e->setting->key);
	out->min = e->setting->min;
	out->max = e->setting->max;
	if (e->setting->unit != NULL)
		str_cpy(out->unit, sizeof(out->unit), e->setting->unit);
	if (e->value != NULL)
		str_cpy(out->value, sizeof(out->value), e->value);
}

static int compare(const void *a, const void *b)
{
	const match_t *x = a;
	const match_t *y = b;

	if (x->score != y->score)
		return y->score - x->score;
	return str_casecmp(x->entry->title, y->entry->title);
}

/** Get recent things, or some useful ones if there are not enough of them. */
static size_t find_recent(found_t *out, size_t max)
{
	static const char *const usual[] = {
		"/app/toaru/file-browser /", "/app/terminal -c /app/bdsh",
		SETTINGS, "/app/lua -g /usr/share/lua/app-ai.lua"
	};
	size_t n = 0;

	for (size_t i = 0; i < max_recent + sizeof(usual) / sizeof(usual[0]) &&
	    n < max; i++) {
		const char *key = i < max_recent ? recent[i] :
		    usual[i - max_recent];
		bool known = key == NULL || (i >= max_recent && n >= 5);

		for (size_t j = 0; j < n && !known; j++)
			known = str_cmp(out[j].key, key) == 0;
		for (size_t j = 0; j < found.count && !known; j++) {
			if (str_cmp(found.entries[j].key, key) != 0)
				continue;
			copy_entry(&found.entries[j], &out[n++]);
			known = true;
		}
	}
	return n;
}

static void add_ask(const char *text, found_t *out)
{
	*out = (found_t) { .type = found_ask, .icon = "star" };
	(void) snprintf(out->title, sizeof(out->title), "Ask: %s", text);
	str_cpy(out->text, sizeof(out->text), account_any() ? "Agent" :
	    "Agent, connect an AI account first");
}

/** Find what matches a text.
 *
 * @param text Text of the user
 * @param windows Open windows
 * @param count Number of windows
 * @param out Place to store what was found
 * @param max Maximum number of results, at least three
 * @return Number of results
 */
size_t search_find(const char *text, const search_window_t *windows,
    size_t count, found_t *out, size_t max)
{
	char words[max_words][64] = { 0 };
	int nwords = 0;
	size_t files = 0, n = 0, nmatches = 0;
	match_t *matches;
	bool question;
	char result[64];
	long number = -1;

	while (*text == ' ')
		text++;
	if (*text == '\0')
		return find_recent(out, max);

	const char *c = text;

	while (*c != '\0' && nwords < max_words) {
		size_t len = 0;

		for (; *c != '\0' && *c != ' '; c++) {
			if (len + 1 < sizeof(words[0]))
				words[nwords][len++] = tolower(*c);
		}
		if (len > 0)
			nwords++;
		while (*c == ' ')
			c++;
	}
	question = nwords >= 5 || text[str_size(text) - 1] == '?';

	if (calculate(text, result, sizeof(result))) {
		out[n] = (found_t) { .type = found_result, .icon =
		    "calculator" };
		(void) snprintf(out[n].title, sizeof(out[n].title), "= %s",
		    result);
		str_cpy(out[n].value, sizeof(out[n].value), result);
		str_cpy(out[n].text, sizeof(out[n].text), "Calculator");
		n++;
	}
	if (question && account_any())
		add_ask(text, &out[n++]);

	matches = calloc(found.count + 1, sizeof(match_t));
	for (size_t i = 0; matches != NULL && i < found.count; i++) {
		int score = entry_score(&found.entries[i], words, nwords);

		if (score > 0) {
			matches[nmatches++] = (match_t) {
				&found.entries[i], score
			};
		}
	}
	if (nmatches > 1)
		qsort(matches, nmatches, sizeof(match_t), compare);

	for (int i = 0; i < nwords; i++) {
		if (is_number(words[i]))
			number = strtol(words[i], NULL, 10);
	}
	/* One place is for the agent */
	for (size_t i = 0; i < nmatches && n + 1 < max; i++) {
		const entry_t *e = matches[i].entry;

		if ((e->type == found_file || e->type == found_directory) &&
		    files++ >= max_shown_files)
			continue;
		copy_entry(e, &out[n]);
		if (e->type == found_number && number >= 0) {
			out[n].wanted = true;
			out[n].number = min(max(number, out[n].min),
			    out[n].max);
			(void) snprintf(out[n].title, sizeof(out[n].title),
			    "Set %s to %ld%s", e->title, out[n].number,
			    out[n].unit);
			str_cpy(out[n].text, sizeof(out[n].text), "Action");
		}
		n++;
	}
	free(matches);

	for (size_t i = 0; i < count && n + 1 < max; i++) {
		bool match = true;

		for (int j = 0; j < nwords && match; j++)
			match = match_word(windows[i].title, words[j]) > 0;
		if (!match)
			continue;
		out[n] = (found_t) { .type = found_window, .icon = "windows",
			.window = windows[i].id };
		str_cpy(out[n].title, sizeof(out[n].title), windows[i].title);
		str_cpy(out[n].text, sizeof(out[n].text), "Open window");
		n++;
	}

	if (!question || !account_any())
		add_ask(text, &out[n++]);
	return n;
}

static errno_t recent_fibril(void *arg)
{
	strbuf_t text = { 0 };
	char *path = recent_path();

	(void) arg;
	for (int i = 0; i < max_recent; i++) {
		if (recent[i] != NULL)
			strbuf_printf(&text, "%s\n", recent[i]);
	}
	if (path != NULL && !text.failed && accounts_persistent())
		(void) file_store(path, strbuf_get(&text), text.len);
	strbuf_free(&text);
	free(path);
	return EOK;
}

/** Remember that something was used. */
void search_used(const found_t *item)
{
	char *key;
	int i;
	fid_t fid;

	if (item->key[0] == '\0')
		return;
	key = str_dup(item->key);
	if (key == NULL)
		return;
	for (i = 0; i < max_recent - 1; i++) {
		if (recent[i] == NULL || str_cmp(recent[i], key) == 0)
			break;
	}
	free(recent[i]);
	for (; i > 0; i--)
		recent[i] = recent[i - 1];
	recent[0] = key;
	fid = fibril_create(recent_fibril, NULL);
	if (fid != 0)
		fibril_add_ready(fid);
}

/*
 * Values of settings
 */

static errno_t values_fibril(void *arg)
{
	(void) arg;
	do {
		values_again = false;
		for (size_t i = 0; i < nvalues && !values_again; i++) {
			const setting_t *s = settings_find(values[i].setting);
			setting_value_t value = { 0 };

			if (s == NULL || settings_get(s, &value) != EOK ||
			    values_again)
				continue;
			values[i].value = value;
			values[i].known = true;
			agent_changes++;
		}
	} while (values_again);
	values_running = false;
	return EOK;
}

/** Start to read values of settings which are shown. */
void search_load(const found_t *items, size_t count)
{
	fid_t fid;

	nvalues = 0;
	for (size_t i = 0; i < count && nvalues < sizeof(values) /
	    sizeof(values[0]); i++) {
		if (items[i].setting[0] == '\0' || items[i].type == found_page)
			continue;
		str_cpy(values[nvalues].setting, sizeof(values[0].setting),
		    items[i].setting);
		values[nvalues++].known = false;
	}
	values_again = true;
	if (nvalues == 0 || values_running)
		return;
	fid = fibril_create(values_fibril, NULL);
	if (fid == 0)
		return;
	values_running = true;
	fibril_add_ready(fid);
}

/** Copy values which are known already. */
void search_values(found_t *items, size_t count)
{
	for (size_t i = 0; i < count; i++) {
		found_t *item = &items[i];

		for (size_t j = 0; j < nvalues; j++) {
			if (!values[j].known || item->type == found_page ||
			    str_cmp(values[j].setting, item->setting) != 0)
				continue;
			item->known = true;
			if (item->type == found_choice) {
				item->number = str_cmp(values[j].value.text,
				    item->value) == 0;
			} else if (!item->wanted) {
				item->number = values[j].value.number;
			}
		}
	}
}

static errno_t set_fibril(void *arg)
{
	char key[sizeof(set_key)];
	char text[sizeof(set_value)];
	setting_value_t value;

	(void) arg;
	/* Another value can come while this one is being set */
	while (set_key[0] != '\0') {
		const setting_t *s;

		str_cpy(key, sizeof(key), set_key);
		str_cpy(text, sizeof(text), set_value);
		set_key[0] = '\0';
		s = settings_find(key);
		if (s != NULL && settings_parse(s, text, &value) == EOK &&
		    settings_set(s, &value) == EOK) {
			for (size_t i = 0; i < nvalues; i++) {
				if (str_cmp(values[i].setting, key) == 0 &&
				    set_key[0] == '\0') {
					values[i].value = value;
					values[i].known = true;
				}
			}
		}
		agent_changes++;
	}
	set_running = false;
	return EOK;
}

/** Change a setting in the background. */
void search_set(const char *key, const char *value)
{
	fid_t fid;

	str_cpy(set_key, sizeof(set_key), key);
	str_cpy(set_value, sizeof(set_value), value);
	if (set_running)
		return;
	fid = fibril_create(set_fibril, NULL);
	if (fid == 0)
		return;
	set_running = true;
	fibril_add_ready(fid);
}

bool search_copy(const char *text)
{
	return clipboard_put_str(text) == EOK;
}

/** @}
 */
