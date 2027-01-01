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

/** @addtogroup startup
 * @{
 */
/**
 * @file Startup manager
 *
 * The desktop starts it when it is ready. It waits for the disk with
 * configuration, starts chosen applications without waiting for them and then
 * remembers positions of their windows.
 *
 * Nothing is started twice, even if the desktop or this program is started
 * again. An application which fails again and again is disabled, and when the
 * whole system did not survive starting of applications, they are left out
 * the next time.
 */

#include <deskcfg.h>
#include <display.h>
#include <errno.h>
#include <fibril.h>
#include <fibril_synch.h>
#include <inttypes.h>
#include <settings.h>
#include <stats.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <str.h>
#include <str_error.h>
#include <task.h>
#include <toaru/theme.h>
#include <types/display/wndparams.h>
#include <vfs/vfs.h>
#include <wndmgt.h>

#define NAME "startup"

/** Tasks which were started since the start of the system */
#define RUNNING "/tmp/startup.run"

#define LUA "/app/lua"
#define ORGANIZE "/usr/share/lua/organize.lua"
#define SETTINGS "/usr/share/lua/settings.lua"

#define SOUND "/usr/share/sounds/startup.wav"
#define SOUND_MARK "/tmp/startup-sound"

enum {
	/** Time limits in tenths of a second */
	disk_steps = 600,
	/** The sound waits only 8 seconds for the disk, 10 for the card */
	sound_disk_steps = 80,
	sound_steps = 100,
	window_steps = 300,
	/** Application which has ended before did not start well, seconds */
	early_end = 15,
	/** The system has survived the start, seconds after the last one */
	settled = 10,
	/** It is safer not to start anything after so many times */
	max_unfinished = 3,
	/** Seconds between checks of positions */
	watch_interval = 3
};

/** Application that was started */
typedef struct {
	startup_entry_t entry;
	task_id_t task;
	task_wait_t wait;
	/** Zero if there is no window */
	sysarg_t window;
	/** The last known position, it is saved when it does not change */
	gfx_coord2_t pos;
	bool running;
	bool ended;
} app_t;

static app_t *apps;
static size_t app_count;
static wndmgt_t *wndmgt;

/** Files are written by one fibril at a time */
static FIBRIL_MUTEX_INITIALIZE(file_lock);

static bool is_running(task_id_t id)
{
	stats_task_t *stats = stats_get_task(id);

	free(stats);
	return stats != NULL;
}

/** Write which tasks were started. */
static void save_running(void)
{
	FILE *f;

	fibril_mutex_lock(&file_lock);
	f = fopen(RUNNING, "w");
	if (f != NULL) {
		(void) fprintf(f, "%" PRIu64 " " NAME "\n", task_get_id());
		for (size_t i = 0; i < app_count; i++) {
			if (apps[i].running) {
				(void) fprintf(f, "%" PRIu64 " %s\n",
				    apps[i].task, apps[i].entry.path);
			}
		}
		(void) fclose(f);
	}
	fibril_mutex_unlock(&file_lock);
}

/** Find out what is still running from the previous time.
 *
 * @return @c false if there is another manager
 */
static bool load_running(void)
{
	char line[300];
	FILE *f = fopen(RUNNING, "r");
	bool alone = true;

	if (f == NULL)
		return true;
	while (fgets(line, sizeof(line), f) != NULL) {
		char *path;
		task_id_t id = strtoull(line, &path, 10);
		size_t size = str_size(line);

		if (size > 0 && line[size - 1] == '\n')
			line[size - 1] = '\0';
		if (*path != ' ' || !is_running(id))
			continue;
		path++;
		if (str_cmp(path, NAME) == 0 && id != task_get_id())
			alone = false;
		for (size_t i = 0; i < app_count; i++) {
			if (str_cmp(apps[i].entry.path, path) == 0) {
				apps[i].task = id;
				apps[i].running = true;
			}
		}
	}
	(void) fclose(f);
	return alone;
}

static void save_state(const startup_entry_t *entry)
{
	errno_t rc;

	fibril_mutex_lock(&file_lock);
	rc = startup_save_state(entry);
	fibril_mutex_unlock(&file_lock);
	if (rc != EOK) {
		printf(NAME ": cannot save the state (%s)\n",
		    str_error(rc));
	}
}

/** Remember that an application did not start, disable it after more times. */
static void add_failure(startup_entry_t *entry)
{
	startup_entry_t now;

	entry->failures++;
	printf(NAME ": %s has failed %u times\n", entry->path,
	    entry->failures);
	save_state(entry);
	if (entry->failures < STARTUP_FAILURES)
		return;

	/* The user could have changed it meanwhile */
	fibril_mutex_lock(&file_lock);
	if (startup_find(entry->path, &now) == EOK && now.enabled) {
		now.enabled = false;
		now.failures = entry->failures;
		(void) startup_put(&now);
	}
	fibril_mutex_unlock(&file_lock);
}

/** Find window of a task.
 *
 * @param task Task
 * @param window Window which is expected or zero for any
 * @param pos Place to store its position
 * @return Window ID or zero
 */
static sysarg_t find_window(task_id_t task, sysarg_t window, gfx_coord2_t *pos)
{
	wndmgt_window_list_t *list;
	wndmgt_window_info_t *info;
	sysarg_t found = 0;

	if (wndmgt == NULL || wndmgt_get_window_list(wndmgt, &list) != EOK)
		return 0;
	for (size_t i = 0; i < list->nwindows && found == 0; i++) {
		if (window != 0 && list->windows[i] != window)
			continue;
		if (wndmgt_get_window_info(wndmgt, list->windows[i], &info) !=
		    EOK)
			continue;
		if (info->task_id == task &&
		    (info->flags & (wndf_popup | wndf_minimized)) == 0) {
			found = list->windows[i];
			*pos = info->pos;
		}
		wndmgt_free_window_info(info);
	}
	wndmgt_free_window_list(list);
	return found;
}

/** Wait for the window of an application and put it where it should be. */
static void place_window(app_t *app)
{
	startup_entry_t *entry = &app->entry;
	gfx_coord2_t pos = { 0, 0 };

	/* Widgets remember their places by themselves */
	if (entry->mode == startup_widget)
		return;
	for (int i = 0; i < window_steps && !app->ended; i++) {
		fibril_usleep(100000);
		app->window = find_window(app->task, 0, &pos);
		if (app->window != 0)
			break;
	}
	if (app->window == 0)
		return;

	if (entry->restore && entry->has_pos) {
		pos.x = entry->x;
		pos.y = entry->y;
		(void) wndmgt_move_window(wndmgt, app->window, &pos);
	}
	app->pos = pos;
	if (entry->mode == startup_minimized)
		(void) wndmgt_minimize_window(wndmgt, app->window);
}

/** Start an application.
 *
 * @param app Application
 * @return EOK on success or an error code
 */
static errno_t run(app_t *app)
{
	const char *path = app->entry.path;
	const char *args[5];
	int count = 0;

	if (str_size(path) > 4 && str_cmp(path + str_size(path) - 4,
	    ".lua") == 0) {
		args[count++] = LUA;
		args[count++] = "-g";
		if (app->entry.mode == startup_widget)
			args[count++] = "-w";
	}
	args[count++] = path;
	args[count] = NULL;
	return task_spawnv(&app->task, &app->wait, args[0], args);
}

/** Start one application and find out how it ends. */
static errno_t app_fibril(void *arg)
{
	app_t *app = arg;
	startup_entry_t *entry = &app->entry;
	task_exit_t texit = TASK_EXIT_UNEXPECTED;
	int retval = 0;
	struct timespec start;
	struct timespec end;
	errno_t rc;

	fibril_sleep(entry->delay);
	rc = run(app);
	if (rc != EOK) {
		printf(NAME ": cannot start %s (%s)\n", entry->path,
		    str_error(rc));
		app->ended = true;
		add_failure(entry);
		return EOK;
	}
	app->running = true;
	save_running();

	getuptime(&start);
	rc = task_wait(&app->wait, &texit, &retval);
	getuptime(&end);
	/* Programs with windows report success as soon as they are ready */
	while (is_running(app->task))
		fibril_sleep(2);
	app->running = false;
	app->ended = true;
	save_running();
	if (rc == EOK && (texit != TASK_EXIT_NORMAL || retval != 0) &&
	    end.tv_sec - start.tv_sec < early_end)
		add_failure(entry);
	return EOK;
}

static errno_t place_fibril(void *arg)
{
	app_t *app = arg;

	while (!app->running && !app->ended)
		fibril_usleep(100000);
	place_window(app);
	return EOK;
}

static bool add_fibril(errno_t (*func)(void *), void *arg)
{
	fid_t fid = fibril_create(func, arg);

	if (fid != 0)
		fibril_add_ready(fid);
	return fid != 0;
}

/** Save positions of windows which the user has moved. */
static void watch_windows(void)
{
	for (size_t i = 0; i < app_count; i++) {
		app_t *app = &apps[i];
		startup_entry_t *entry = &app->entry;
		gfx_coord2_t pos;

		if (!app->running || app->window == 0 || !entry->restore)
			continue;
		if (find_window(app->task, app->window, &pos) == 0)
			continue;
		if (pos.x != app->pos.x || pos.y != app->pos.y) {
			/* It can be still moving */
			app->pos = pos;
			continue;
		}
		if (entry->has_pos && entry->x == pos.x && entry->y == pos.y)
			continue;
		entry->has_pos = true;
		entry->x = pos.x;
		entry->y = pos.y;
		save_state(entry);
	}
}

/** Use the theme which the user has chosen if the desktop could not. */
static void apply_theme(void)
{
	display_info_t info;
	display_t *display;
	uint32_t value;

	if (deskcfg_load_appearance(&value) != EOK ||
	    display_open(DISPLAY_DEFAULT, &display) != EOK)
		return;
	if (display_get_info(display, &info) == EOK && (info.appearance & ~THEME_REVISION) != value)
		(void) display_set_appearance(display, value);
	display_close(display);
}

/** Tell the user why nothing has started. */
static void show_notice(void)
{
	(void) task_spawnl(NULL, NULL, LUA, LUA, "-g", SETTINGS, "startup",
	    "safe", NULL);
}

/** Find out if a program was removed.
 *
 * Nothing is known about programs on a disk which is not connected.
 */
static bool is_missing(const char *path)
{
	const char *end;
	vfs_stat_t stat;
	char *disk;
	errno_t rc;

	if (vfs_stat_path(path, &stat) != ENOENT)
		return false;
	if (str_lcmp(path, "/vol/", 5) != 0)
		return true;
	end = str_chr(path + 5, '/');
	if (end == NULL)
		return false;
	disk = str_ndup(path, end - path);
	if (disk == NULL)
		return false;
	rc = vfs_stat_path(disk, &stat);
	free(disk);
	return rc == EOK;
}

/** Load applications to start.
 *
 * @return EOK on success or an error code
 */
static errno_t load_apps(void)
{
	startup_entry_t *entries;
	size_t count;
	errno_t rc;

	rc = startup_load(&entries, &count);
	if (rc != EOK)
		return rc;
	apps = calloc(count + 1, sizeof(app_t));
	if (apps == NULL) {
		free(entries);
		return ENOMEM;
	}
	for (size_t i = 0; i < count; i++) {
		if (!entries[i].enabled)
			continue;
		if (is_missing(entries[i].path)) {
			/* It would only show an error after each start */
			printf(NAME ": %s does not exist, it is disabled\n",
			    entries[i].path);
			entries[i].enabled = false;
			(void) startup_put(&entries[i]);
			continue;
		}
		apps[app_count++].entry = entries[i];
	}
	free(entries);
	return EOK;
}

/** Do everything for one session of the desktop. */
/** Get the new path of an application from the old one.
 *
 * @param path Path, for example /vol/DATA/Apps/Name.lua
 * @return New string or @c NULL if it was not moved
 */
static char *moved_path(const char *path)
{
	static const char old_dir[] = "/Apps/";
	const char *start = str_str(path, old_dir);
	const char *name;
	const char *end;
	char *moved;
	vfs_stat_t stat;
	int len;

	if (start == NULL || str_lcmp(path, "/vol/", 5) != 0 ||
	    vfs_stat_path(path, &stat) == EOK)
		return NULL;
	name = start + sizeof(old_dir) - 1;
	end = str_rchr(name, '.');
	if (end == NULL)
		return NULL;
	len = end - name;
	if (asprintf(&moved, "%.*s/uspace/%.*s/%s", (int) (start - path), path,
	    len, name, name) < 0)
		return NULL;
	if (vfs_stat_path(moved, &stat) != EOK) {
		free(moved);
		return NULL;
	}
	return moved;
}

/** Move programs to their directories if they are where they used to be. */
static void organize(void)
{
	static const char *const old_dirs[] = { "Apps", "Commands", "History" };
	const char *dir = deskcfg_get_dir();
	const char *end = str_str(dir, "/AppData");
	startup_entry_t *entries;
	task_wait_t wait;
	task_exit_t texit;
	size_t count;
	bool found = false;
	char *disk;
	char *path;
	int retval;

	/* The directory can be written in capitals */
	if (end == NULL)
		end = str_str(dir, "/APPDATA");
	if (end == NULL || str_lcmp(dir, "/vol/", 5) != 0)
		return;
	disk = str_ndup(dir, end - dir);
	if (disk == NULL)
		return;
	for (size_t i = 0; i < sizeof(old_dirs) / sizeof(old_dirs[0]); i++) {
		vfs_stat_t stat;

		if (asprintf(&path, "%s/%s", disk, old_dirs[i]) < 0)
			continue;
		found |= vfs_stat_path(path, &stat) == EOK;
		free(path);
	}
	/* Files at the beginning of the disk are put in order only once */
	if (asprintf(&path, "%s/AppData/organize.txt", disk) >= 0) {
		vfs_stat_t stat;

		found |= vfs_stat_path(path, &stat) != EOK;
		free(path);
	}
	if (found && task_spawnl(NULL, &wait, LUA, LUA, ORGANIZE, disk,
	    NULL) == EOK)
		(void) task_wait(&wait, &texit, &retval);
	free(disk);

	if (startup_load(&entries, &count) != EOK)
		return;
	for (size_t i = 0; i < count; i++) {
		startup_entry_t entry = entries[i];

		path = moved_path(entry.path);
		if (path == NULL)
			continue;
		if (str_size(path) < sizeof(entry.path)) {
			str_cpy(entry.path, sizeof(entry.path), path);
			if (startup_put(&entry) == EOK)
				(void) startup_remove(entries[i].path);
		}
		free(path);
	}
	free(entries);
}

/** Play the sound of the system when the desktop has appeared.
 *
 * It is a process of its own, so that nothing waits for the sound card.
 */
static int play_sound(void)
{
	sound_volume_t volume;
	char text[16];
	task_id_t task;
	errno_t rc;
	int file;

	/* Not again if only the desktop has started again */
	if (vfs_lookup_open(SOUND_MARK, WALK_REGULAR | WALK_MUST_CREATE,
	    MODE_WRITE, &file) != EOK)
		return 0;
	(void) vfs_put(file);

	for (int i = 0; i < sound_disk_steps && deskcfg_open_dir() != EOK;
	    i++)
		fibril_usleep(100000);
	if (deskcfg_load_value("sound.startup", text, sizeof(text)) == EOK &&
	    str_cmp(text, "false") == 0)
		return 0;

	rc = sound_get_volume(NULL, &volume);
	for (int i = 0; i < sound_steps && rc != EOK; i++) {
		fibril_usleep(100000);
		rc = sound_get_volume(NULL, &volume);
	}
	if (rc != EOK)
		return 0;
	if (deskcfg_load_value("sound.volume", text, sizeof(text)) == EOK) {
		unsigned percent = atoi(text);

		if (percent <= 100)
			(void) sound_set_volume(NULL, percent, volume.mute);
	}
	rc = task_spawnl(&task, NULL, "/app/wavplay", "/app/wavplay", SOUND,
	    NULL);
	if (rc != EOK)
		printf(NAME ": cannot play the sound (%s)\n", str_error(rc));
	return 0;
}

static int run_session(void)
{
	unsigned unfinished;
	unsigned longest = 0;
	bool any = false;
	errno_t rc = ENOENT;

	for (int i = 0; i < disk_steps && rc != EOK; i++) {
		rc = deskcfg_open_dir();
		if (rc != EOK)
			fibril_usleep(100000);
	}
	if (rc != EOK) {
		printf(NAME ": there is no disk with configuration\n");
		return 0;
	}
	apply_theme();
	settings_restore();
	organize();

	rc = load_apps();
	if (rc != EOK) {
		printf(NAME ": cannot load configuration (%s)\n",
		    str_error(rc));
		return 1;
	}
	if (!load_running()) {
		printf(NAME ": it is already running\n");
		return 0;
	}
	save_running();
	if (app_count == 0)
		return 0;

	unfinished = startup_load_unfinished();
	if (unfinished >= max_unfinished) {
		(void) startup_save_unfinished(0);
		show_notice();
		return 0;
	}
	(void) startup_save_unfinished(unfinished + 1);

	if (wndmgt_open(WNDMGT_DEFAULT, NULL, NULL, &wndmgt) != EOK)
		wndmgt = NULL;
	for (size_t i = 0; i < app_count; i++) {
		/* It was started before the desktop has failed */
		if (apps[i].running)
			continue;
		if (!add_fibril(app_fibril, &apps[i]))
			continue;
		(void) add_fibril(place_fibril, &apps[i]);
		any = true;
		if (apps[i].entry.delay > longest)
			longest = apps[i].entry.delay;
	}
	fibril_sleep((any ? longest : 0) + settled);
	fibril_mutex_lock(&file_lock);
	(void) startup_save_unfinished(0);
	fibril_mutex_unlock(&file_lock);

	/* Those which did not end are all right */
	fibril_sleep(early_end);
	for (size_t i = 0; i < app_count; i++) {
		if (apps[i].running && apps[i].entry.failures > 0) {
			apps[i].entry.failures = 0;
			save_state(&apps[i].entry);
		}
	}

	while (true) {
		fibril_sleep(watch_interval);
		watch_windows();
	}
	return 0;
}

static int print_list(void)
{
	startup_entry_t *entries;
	size_t count;
	errno_t rc;

	rc = startup_load(&entries, &count);
	if (rc != EOK) {
		printf(NAME ": %s\n", str_error(rc));
		return 1;
	}
	if (count == 0)
		printf("No applications start with the desktop.\n");
	for (size_t i = 0; i < count; i++) {
		startup_entry_t *entry = &entries[i];

		printf("%-10s %-10s %4u s  %s\n", entry->enabled ? "enabled" :
		    entry->requested ? "waiting" : entry->failures >=
		    STARTUP_FAILURES ? "failing" : "disabled",
		    startup_mode_name(entry->mode), entry->delay, entry->path);
	}
	free(entries);
	return 0;
}

static int change(const char *action, const char *path)
{
	startup_entry_t entry;
	errno_t rc;

	if (str_cmp(action, "remove") == 0) {
		rc = startup_remove(path);
	} else {
		rc = startup_find(path, &entry);
		if (rc == EOK) {
			entry.enabled = str_cmp(action, "enable") == 0;
			entry.requested = false;
			if (entry.enabled)
				entry.failures = 0;
			rc = startup_put(&entry);
		}
	}
	if (rc != EOK) {
		printf(NAME ": %s: %s\n", path, str_error(rc));
		return 1;
	}
	return 0;
}

static void print_usage(void)
{
	printf("Applications which start with the desktop\n\n"
	    "Usage: " NAME " list\n"
	    "       " NAME " enable <path>\n"
	    "       " NAME " disable <path>\n"
	    "       " NAME " remove <path>\n\n"
	    "They are added in Settings or App.ai. The desktop runs "
	    "'" NAME " session'.\n");
}

int main(int argc, char *argv[])
{
	if (argc == 2 && str_cmp(argv[1], "session") == 0)
		return run_session();
	if (argc == 2 && str_cmp(argv[1], "sound") == 0)
		return play_sound();
	if (argc == 2 && str_cmp(argv[1], "list") == 0)
		return print_list();
	if (argc == 3 && (str_cmp(argv[1], "enable") == 0 ||
	    str_cmp(argv[1], "disable") == 0 ||
	    str_cmp(argv[1], "remove") == 0))
		return change(argv[1], argv[2]);
	print_usage();
	return argc == 2 && str_cmp(argv[1], "--help") == 0 ? 0 : 1;
}

/** @}
 */
