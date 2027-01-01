/*
 * Desktop of HelenOS
 *
 * Wallpaper, panel and dock. This is an ordinary client of the ToaruOS window
 * API (Yutani), which lib/toaru implements on top of the HelenOS display
 * server. The panel follows the look of apps/panel.c, lib/panel_clock.c and
 * lib/panel_windowlist.c from ToaruOS.
 *
 * Copyright (C) 2012-2021 K. Lange, released under the terms of the
 * NCSA / University of Illinois License - see lib/toaru/LICENSE.toaru
 */
#include <math.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <sys/time.h>
#include <deskcfg.h>
#include <fibril.h>
#include <settings.h>
#include <toaru/frame.h>
#include <toaru/graphics.h>
#include <toaru/helenos.h>
#include <toaru/icon_cache.h>
#include <toaru/menu.h>
#include <toaru/text.h>
#include <toaru/theme.h>
#include <toaru/vector.h>
#include <toaru/yutani.h>

#define WALLPAPER     "/usr/share/wallpaper.jpg"
#define MENU_DIR      "/cfg/toaru/"
#define TERMINAL      "/app/terminal"
#define AGENTS        "/app/agents"
#define STARTUP       "/app/startup session"
#define STARTUP_SOUND "/app/startup sound"
#define PIECES        "/app/pieces"
#define SETTINGS      "/app/lua -g /usr/share/lua/settings.lua"
#define ABOUT         "/app/lua -g /usr/share/lua/about.lua"

#define PANEL_HEIGHT  32
#define MAX_TASKS     16

/** Free space at sides of rows with volumes */
#define VOLUME_PAD    16

#define DOCK_GAP      10
#define DOCK_WIDTH    (dock_icon + 40)
/** Usual height of an item */
#define DOCK_ITEM     (dock_icon + (config.dock_labels ? 36 : 22))
#define DOCK_ITEM_MIN (dock_icon + 14)
#define DOCK_PAD      6

/** What the user has chosen in Settings */
static settings_desktop_t config;
static int dock_icon = 26;

static yutani_t *yctx;
static yutani_window_t *background;
static yutani_window_t *panel;
static gfx_context_t *panel_ctx;
static sprite_t *panel_bg;
static struct TT_Font *font;
static struct TT_Font *bold;

/* Items of the panel: the system, the active application and its menus */
enum {
	bar_helenos,
	bar_clock,
	bar_sound,
	bar_app,
	/** The first menu of the application */
	bar_menus,
	bar_max = 16
};

static struct {
	char label[64];
	struct MenuList *menu;
	int x;
	int width;
} bar[bar_max] = {
	{ .label = "HelenOS" }
};

static int bar_count = bar_menus;
static int bar_hover = -1;
/** The panel has to be made again when no menu is open */
static bool bar_changed = true;

/** Window whose menus are in the panel, zero for the desktop itself */
static unsigned long active;
/** The menu of that window as it came from the program */
static char *active_menu;

/** Programs for developers, opened from the dock */
static struct MenuList *devel_menu;

/** Most programs in the menu with volumes */
#define SOUND_PROGRAMS 8

/** Row in the menu with volumes */
typedef struct {
	struct MenuEntry;
	/** Name for the sound server, empty for everything */
	char name[160];
	sound_volume_t volume;
	/** Loudness which is drawn */
	float meter;
	/** The user has changed the volume, the server does not know it yet */
	bool changed;
} volume_row_t;

/** Sound, a fibril of its own asks the server so that nobody waits for it */
static struct {
	/** There is something which can play */
	bool present;
	/** It has to be drawn again */
	bool redraw;
	/** Volume of everything and of programs, the first @c count are used */
	volume_row_t rows[1 + SOUND_PROGRAMS];
	int count;
	struct MenuList *menu;
} sound = { .count = 1 };

static void sound_icon_draw(int);
static void sound_menu_make(void);
static bool menu_is_open(struct MenuList *);

static struct toaru_wm_window tasks[MAX_TASKS];
static int ntasks;

/* Applications which are always in the dock */
static const struct {
	const char *label;
	const char *icon;
	const char *title; /* Part of the title of its windows */
	const char *cmd;
} pinned[] = {
	{ "App.ai", "widgets", "App.ai",
	    "/app/lua -g /usr/share/lua/app-ai.lua" },
	{ "Browser", "network", " - Browser", "/app/lua -g /usr/share/lua/browser.lua" },
	{ "Files", "folder", "File Browser", "/app/toaru/file-browser /" },
	{ "Terminal", "utilities-terminal", "Terminal", TERMINAL },
	{ "Editor", "code", "Text Editor", "/app/lite" },
	{ "Agents", "star", "Agents", AGENTS " -w" },
	{ "Settings", "config", "Settings", SETTINGS },
	/* It opens a menu */
	{ "Develop", "develop", NULL, NULL }
};

#define NPINNED ((int)(sizeof(pinned) / sizeof(pinned[0])))

/* Dock: pinned applications followed by other windows (index to tasks) */
static yutani_window_t *dock;
static gfx_context_t *dock_ctx;
/** The dock without items, they are drawn again one by one */
static uint32_t *dock_back;
static int dock_other[MAX_TASKS];
static int dock_count = NPINNED;
static int dock_hover = -1;
/** Item under the pointer, the dock may still show the previous one */
static int dock_pointed = -1;
static int dock_item_h;

/** Start an application, or what the user has instead of it. */
static void launch(const char *command)
{
	char cmd[512];

	deskcfg_resolve(command, cmd, sizeof(cmd));
	if (toaru_run(cmd) != 0)
		printf("toarudesk: cannot start '%s'\n", cmd);
}

static void menu_launch(struct MenuEntry *self)
{
	struct MenuEntry_Normal *entry = (struct MenuEntry_Normal *)self;
	char cmd[256];

	if (strncmp(entry->action, "terminal ", 9) == 0)
		snprintf(cmd, sizeof(cmd), TERMINAL " -c %s", entry->action + 9);
	else
		snprintf(cmd, sizeof(cmd), "%s", entry->action);

	launch(cmd);
}

/** Get pinned application which owns the window, -1 if there is none. */
static int task_pinned(const char *title)
{
	for (int i = 0; i < NPINNED; i++) {
		if (pinned[i].title != NULL &&
		    strstr(title, pinned[i].title) != NULL)
			return i;
	}
	return -1;
}

/*
 * Panel
 */

static int panel_at(int x)
{
	for (int i = 0; i < bar_count; i++) {
		if (x >= bar[i].x && x < bar[i].x + bar[i].width)
			return i;
	}
	return -1;
}

static struct TT_Font *bar_font(int i)
{
	return i == bar_helenos || i == bar_app ? bold : font;
}

/** Compute positions of items in the panel. */
static void panel_layout(void)
{
	char longest[32];
	int x = 6;
	int right;

	/* The longest date, so that the item does not move as time passes */
	tt_set_size(font, 13);
	(void) snprintf(longest, sizeof(longest), "%s00:00%s%s",
	    config.clock_date ? "Wed 28 Dec " : "", config.clock_seconds ?
	    ":00" : "", config.clock_12h ? " AM" : "");
	bar[bar_clock].width = tt_string_width(font, longest) + 24;
	bar[bar_clock].x = panel->width - bar[bar_clock].width - 6;
	bar[bar_sound].width = sound.present ? 34 : 0;
	bar[bar_sound].x = bar[bar_clock].x - bar[bar_sound].width;
	right = bar[bar_sound].x;

	for (int i = 0; i < bar_count; i++) {
		if (i == bar_clock || i == bar_sound)
			continue;
		tt_set_size(bar_font(i), 13);
		bar[i].x = x;
		bar[i].width = tt_string_width(bar_font(i), bar[i].label) +
		    (i == bar_helenos ? 50 : 22);
		x += bar[i].width + (i == bar_helenos ? 9 : 0);

		/* Menus that do not fit are left out */
		if (x > right)
			bar[i].width = 0;
	}
}

static void panel_draw(void)
{
	const uint32_t text = THEME_OPAQUE(THEME_TEXT);
	time_t now = time(NULL);
	char str[32];

	draw_sprite(panel_ctx, panel_bg, 0, 0);

	for (int i = 0; i < bar_count; i++) {
		bool open = bar[i].menu != NULL && bar[i].menu->window != NULL;
		struct TT_Font *f = bar_font(i);
		int x = bar[i].x;

		if (bar[i].width == 0)
			continue;
		if (open || i == bar_hover) {
			uint32_t color = THEME_ALPHA(THEME_HOVER,
			    open ? 0x38 : 0x1c);

			toaru_vec_box(panel_ctx, x, 4, bar[i].width,
			    PANEL_HEIGHT - 9, 6, color, color);
		}

		tt_set_size(f, 13);
		if (i == bar_clock) {
			struct tm *tm = localtime(&now);

			str[0] = '\0';
			if (config.clock_date)
				strftime(str, sizeof(str), "%a %d %b ", tm);
			strftime(str + strlen(str), sizeof(str) - strlen(str),
			    config.clock_12h ? config.clock_seconds ?
			    "%I:%M:%S %p" : "%I:%M %p" : config.clock_seconds ?
			    "%H:%M:%S" : "%H:%M", tm);
			tt_draw_string(panel_ctx, f, x + (bar[i].width -
			    tt_string_width(f, str)) / 2, 20, str, text);
			continue;
		}

		if (i == bar_sound) {
			sound_icon_draw(x + 7);
			continue;
		}

		if (i == bar_helenos) {
			(void) toaru_vec_icon(panel_ctx, "logo", x + 10, 6, 19,
			    THEME_OPAQUE(THEME_ACCENT));
			draw_rectangle(panel_ctx, x + bar[i].width + 4, 8, 1,
			    PANEL_HEIGHT - 17, THEME_OPAQUE(THEME_BORDER));
			x += 27;
		}
		tt_draw_string(panel_ctx, f, x + 11, 20, bar[i].label, text);
	}

	flip(panel_ctx);
	yutani_flip(yctx, panel);
}

/*
 * Dock
 */

/** Name of the application follows name of the document in the title. */
static const char *task_name(const char *title)
{
	const char *name = title;
	const char *next;

	while ((next = strstr(name, " - ")) != NULL)
		name = next + 3;
	return name;
}

static void dock_draw_item(int i)
{
	int y = DOCK_PAD + i * dock_item_h;
	bool labels = config.dock_labels && dock_item_h >= dock_icon + 28;
	float icon_y = y + (labels ? 8 : (dock_item_h - dock_icon) / 2);
	const char *label;
	const char *icon;
	bool running = false;
	bool focused = false;

	if (i < NPINNED) {
		label = pinned[i].label;
		icon = pinned[i].icon;
		for (int j = 0; j < ntasks; j++) {
			if (task_pinned(tasks[j].title) != i)
				continue;
			running = true;
			focused |= tasks[j].focused;
		}
	} else {
		struct toaru_wm_window *task = &tasks[dock_other[i - NPINNED]];

		label = task_name(task->title);
		icon = toaru_icon_for_title(task->title);
		running = true;
		focused = task->focused;
	}

	if (focused || i == dock_hover) {
		toaru_vec_box(dock_ctx, 6, y + 1, DOCK_WIDTH - 12,
		    dock_item_h - 2, 7, focused ? THEME_ALPHA(THEME_HOVER, 0x24) : THEME_ALPHA(THEME_HOVER, 0x14),
		    focused ? THEME_ALPHA(THEME_HOVER, 0x24) : THEME_ALPHA(THEME_HOVER, 0x14));
	}

	/* Mark on the left side, long if the window is active */
	if (running) {
		int h = focused ? dock_item_h - 18 : 6;

		toaru_vec_box(dock_ctx, config.dock_right ? DOCK_WIDTH - 4.5f :
		    1.5f, y + (dock_item_h - h) / 2, 3, h,
		    1.5f, THEME_OPAQUE(THEME_ACCENT), THEME_OPAQUE(THEME_ACCENT));
	}

	if (!toaru_vec_icon(dock_ctx, icon, (DOCK_WIDTH - dock_icon) / 2, icon_y,
	    dock_icon,
	    THEME_OPAQUE(THEME_TEXT))) {
		draw_sprite_scaled(dock_ctx, icon_get_48(icon),
		    (DOCK_WIDTH - dock_icon) / 2, icon_y, dock_icon,
		    dock_icon);
	}

	if (labels) {
		int w;
		char word[64];

		/* The first word is better than a title which was cut */
		tt_set_size(font, 11);
		if (tt_string_width(font, label) > DOCK_WIDTH - 10) {
			snprintf(word, sizeof(word), "%s", label);
			word[strcspn(word, " ")] = '\0';
			label = word;
		}

		char *s = tt_ellipsify(label, 11, font, DOCK_WIDTH - 10, &w);

		tt_draw_string(dock_ctx, font, (DOCK_WIDTH - w) / 2,
		    y + dock_item_h - 11, s, THEME_OPAQUE(THEME_TEXT));
		free(s);
	}
}

static int dock_height(void)
{
	return dock_count * dock_item_h + 2 * DOCK_PAD;
}

static void dock_draw(void)
{
	float w = DOCK_WIDTH - 1;
	float h = dock->height - 1;

	draw_fill(dock_ctx, rgba(0, 0, 0, 0));
	toaru_vec_box(dock_ctx, 0.5f, 0.5f, w, h, 9, THEME_ALPHA(THEME_TITLE, 0xee), THEME_ALPHA(THEME_PANEL, 0xee));
	toaru_vec_outline(dock_ctx, 0.5f, 0.5f, w, h, 9, 1,
	    THEME_OPAQUE(THEME_BORDER));

	if (dock_count > NPINNED) {
		draw_rectangle(dock_ctx, 12, DOCK_PAD + NPINNED * dock_item_h - 1,
		    DOCK_WIDTH - 24, 1, THEME_OPAQUE(THEME_BORDER));
	}

	free(dock_back);
	dock_back = malloc(dock_ctx->size);
	if (dock_back != NULL)
		memcpy(dock_back, dock_ctx->backbuffer, dock_ctx->size);

	for (int i = 0; i < dock_count; i++)
		dock_draw_item(i);

	flip(dock_ctx);
	yutani_flip(yctx, dock);
}

/** Draw one item again, the rest of the dock is not touched. */
static void dock_redraw_item(int i)
{
	size_t start;

	if (i < 0 || i >= dock_count)
		return;
	start = (size_t)(DOCK_PAD + i * dock_item_h) * dock_ctx->stride;
	memcpy(dock_ctx->backbuffer + start, (uint8_t *)dock_back + start,
	    (size_t)dock_item_h * dock_ctx->stride);
	dock_draw_item(i);
}

/** Highlight the item under the pointer.
 *
 * It is called when there are no more events, therefore items that the pointer
 * has already left do not flash one after another.
 */
static void dock_update_hover(void)
{
	int old = dock_hover;
	int first;
	int last;

	if (dock_pointed == old)
		return;
	dock_hover = dock_pointed;
	if (dock_back == NULL) {
		dock_draw();
		return;
	}

	dock_redraw_item(old);
	dock_redraw_item(dock_hover);
	flip(dock_ctx);

	/* Show both items at once */
	first = old < 0 || (dock_hover >= 0 && dock_hover < old) ?
	    dock_hover : old;
	last = old > dock_hover ? old : dock_hover;
	yutani_flip_region(yctx, dock, 0, DOCK_PAD + first * dock_item_h,
	    DOCK_WIDTH, (last - first + 1) * dock_item_h);
}

/** Update the dock after list of windows has changed. */
static void dock_update(void)
{
	int avail = (int)yctx->display_height - PANEL_HEIGHT - 2 * DOCK_GAP -
	    2 * DOCK_PAD - 1;

	dock_count = NPINNED;
	for (int i = 0; i < ntasks; i++) {
		if (task_pinned(tasks[i].title) < 0)
			dock_other[dock_count++ - NPINNED] = i;
	}

	/* The list starts with the last used window, keep items in place */
	for (int i = 1; i < dock_count - NPINNED; i++) {
		int task = dock_other[i];
		int j = i;

		for (; j > 0 && tasks[dock_other[j - 1]].id > tasks[task].id; j--)
			dock_other[j] = dock_other[j - 1];
		dock_other[j] = task;
	}

	/* Make items smaller, then leave out those that do not fit */
	dock_item_h = avail / dock_count;
	if (dock_item_h > DOCK_ITEM)
		dock_item_h = DOCK_ITEM;
	if (dock_item_h < DOCK_ITEM_MIN) {
		dock_item_h = DOCK_ITEM_MIN;
		if (dock_count > avail / dock_item_h)
			dock_count = avail / dock_item_h;
	}

	if ((int)dock->height != dock_height() ||
	    (int)dock->width != DOCK_WIDTH) {
		yutani_window_resize_accept(yctx, dock, DOCK_WIDTH,
		    dock_height());
		reinit_graphics_yutani(dock_ctx, dock);
		dock_draw();
		yutani_window_resize_done(yctx, dock);
	} else {
		dock_draw();
	}
}

static void dock_activate(int item)
{
	int first = -1;
	int next = -1;
	bool seen = false;

	if (item >= NPINNED) {
		toaru_wm_activate(tasks[dock_other[item - NPINNED]].id);
		return;
	}

	if (pinned[item].cmd == NULL) {
		if (devel_menu != NULL) {
			int w, h;

			menu_calculate_dimensions(devel_menu, &h, &w);
			menu_show_at(devel_menu, dock, config.dock_right ?
			    -w - 4 : DOCK_WIDTH + 4, DOCK_PAD + item *
			    dock_item_h);
		}
		return;
	}

	/* Go through windows of the application, start it if it has none */
	for (int i = 0; i < ntasks; i++) {
		if (task_pinned(tasks[i].title) != item)
			continue;
		if (first < 0)
			first = i;
		if (seen && next < 0)
			next = i;
		seen |= tasks[i].focused;
	}

	if (first >= 0) {
		toaru_wm_activate(tasks[next >= 0 ? next : first].id);
	} else {
		launch(pinned[item].cmd);
	}
}

/*
 * Analog clock shown in a menu
 */

static void clock_line(gfx_context_t *ctx, int offset, double r, double ir,
    double a, double b, uint32_t color, float thickness)
{
	double theta = (a / b) * 2.0 * M_PI;
	struct gfx_point v = {
		74 + sin(theta) * ir, 70 + offset - cos(theta) * ir
	};
	struct gfx_point w = {
		74 + sin(theta) * r, 70 + offset - cos(theta) * r
	};

	draw_line_aa_points(ctx, &v, &w, color, thickness);
}

static void clock_render(gfx_context_t *ctx, struct MenuEntry *self,
    int offset)
{
	time_t now = time(NULL);
	struct tm tm = *localtime(&now);
	uint32_t line = THEME_OPAQUE(THEME_TEXT);

	self->offset = offset;
	toaru_vec_box(ctx, 5, offset + 1, 138, 138, 69,
	    THEME_OPAQUE(THEME_RAISED), THEME_OPAQUE(THEME_PAPER));
	toaru_vec_outline(ctx, 5, offset + 1, 138, 138, 69, 1.5f,
	    THEME_OPAQUE(THEME_BORDER));

	for (int i = 0; i < 60; i++) {
		clock_line(ctx, offset, 65, (i % 5) ? 63 : 58, i, 60, line,
		    (i % 5) ? 0.3 : 1.0);
	}

	tt_set_size(font, 12);
	for (int i = 1; i <= 12; i++) {
		char num[4];
		double theta = (i / 12.0) * 2.0 * M_PI;

		snprintf(num, sizeof(num), "%d", i);
		tt_draw_string(ctx, font,
		    74 + sin(theta) * 49 - tt_string_width(font, num) / 2,
		    70 + offset - cos(theta) * 49 + 5, num, line);
	}

	double min = tm.tm_min + tm.tm_sec / 60.0;
	double hour = (tm.tm_hour % 12) + min / 60.0;

	clock_line(ctx, offset, 36, 0, hour, 12, line, 2.0);
	clock_line(ctx, offset, 54, 0, min, 60, line, 1.5);
	clock_line(ctx, offset, 60, -12, tm.tm_sec, 60, THEME_OPAQUE(THEME_ACCENT), 0.6);
}

static struct MenuEntryVTable clock_vtable = {
	.methods = 3,
	.renderer = clock_render
};

/*
 * Volume in the panel
 */

/** Draw how loud it is. */
static void sound_icon_draw(int x)
{
	const sound_volume_t *v = &sound.rows[0].volume;
	const uint32_t color = sound.rows[0].meter > 0.02f ?
	    THEME_OPAQUE(THEME_ACCENT) : THEME_OPAQUE(THEME_TEXT);

	(void) toaru_vec_icon(panel_ctx, v->mute || v->percent == 0 ? "mute" :
	    "sound", x, 6, 20, color);
}

/** Get text which the user understands from the name of a source. */
static const char *volume_title(const volume_row_t *row)
{
	const char *colon = strchr(row->name, ':');
	const char *slash = strrchr(row->name, '/');

	if (row->name[0] == '\0')
		return "Volume";
	/* Some programs are called as the file which they play */
	if (slash != NULL && slash[1] != '\0')
		return slash + 1;
	return colon != NULL ? colon + 1 : row->name;
}

static void volume_render(gfx_context_t *ctx, struct MenuEntry *self,
    int offset)
{
	volume_row_t *row = (volume_row_t *)self;
	int track = ctx->width - 2 * VOLUME_PAD;
	int level = track * (int)row->volume.percent / 100;
	int meter = level * row->meter;
	uint32_t text = THEME_OPAQUE(THEME_TEXT);
	uint32_t dim = THEME_OPAQUE(THEME_TEXT_DIM);
	uint32_t off = THEME_OPAQUE(THEME_BORDER);
	uint32_t on = THEME_ALPHA(THEME_ACCENT, row->volume.mute ? 0x40 : 0x80);
	uint32_t live = THEME_OPAQUE(THEME_ACCENT);
	char percent[16];

	self->offset = offset;
	(void) snprintf(percent, sizeof(percent), "%u%%", row->volume.percent);
	tt_set_size(font, 13);
	tt_draw_string(ctx, font, VOLUME_PAD, offset + 18, volume_title(row),
	    row->volume.mute ? dim : text);
	tt_draw_string(ctx, font, ctx->width - VOLUME_PAD -
	    tt_string_width(font, percent), offset + 18, percent, dim);

	toaru_vec_box(ctx, VOLUME_PAD, offset + 31, track, 6, 3, off, off);
	if (level > 5)
		toaru_vec_box(ctx, VOLUME_PAD, offset + 31, level, 6, 3, on, on);
	/* What is heard now */
	if (meter > 5 && !row->volume.mute)
		toaru_vec_box(ctx, VOLUME_PAD, offset + 31, meter, 6, 3, live,
		    live);
	toaru_vec_box(ctx, VOLUME_PAD + level - 7, offset + 27, 14, 14, 7, text,
	    text);
}

static void volume_change(volume_row_t *row, int percent)
{
	percent = percent < 0 ? 0 : percent > 100 ? 100 : percent;
	if (percent == (int)row->volume.percent && !row->volume.mute)
		return;
	row->volume.percent = percent;
	row->volume.mute = false;
	row->changed = true;
	sound.redraw = true;
}

/** Change the volume by the wheel, which scrolls naturally. */
static bool volume_scroll(volume_row_t *row, unsigned buttons)
{
	int percent = row->volume.percent;

	if (buttons & YUTANI_MOUSE_SCROLL_UP)
		volume_change(row, percent + 5);
	else if (buttons & YUTANI_MOUSE_SCROLL_DOWN)
		volume_change(row, percent - 5);
	else
		return false;
	return true;
}

static int volume_mouse(struct MenuEntry *self,
    struct yutani_msg_window_mouse_event *me)
{
	volume_row_t *row = (volume_row_t *)self;
	int track = self->width - 2 * VOLUME_PAD;

	if (volume_scroll(row, me->buttons))
		return 1;
	if (!(me->buttons & YUTANI_MOUSE_BUTTON_LEFT) || track <= 0)
		return 0;
	volume_change(row, (me->new_x - VOLUME_PAD) * 100 / track);
	return 1;
}

static struct MenuEntryVTable volume_vtable = {
	.methods = 5,
	.renderer = volume_render,
	.mouse_event = volume_mouse
};

static void mute_toggle(struct MenuEntry *self)
{
	volume_row_t *row = &sound.rows[0];

	row->volume.mute = !row->volume.mute;
	row->changed = true;
	sound.redraw = true;
}

/** Make the menu, rows belong to us and not to it. */
static void sound_menu_make(void)
{
	const bool mute = sound.rows[0].volume.mute;
	node_t *node;

	if (sound.menu == NULL)
		sound.menu = menu_create();
	while ((node = list_pop(sound.menu->entries)) != NULL) {
		struct MenuEntry *entry = node->value;

		if (entry->vtable != &volume_vtable)
			menu_free_entry(entry);
		free(node);
	}
	for (int i = 0; i < sound.count; i++) {
		volume_row_t *row = &sound.rows[i];

		row->_type = MenuEntry_Slider;
		row->height = 48;
		row->rwidth = 260;
		row->vtable = &volume_vtable;
		menu_insert(sound.menu, (struct MenuEntry *)row);
		if (i == 0 && sound.count > 1)
			menu_insert(sound.menu, menu_create_separator());
	}
	menu_insert(sound.menu, menu_create_separator());
	menu_insert(sound.menu, menu_create_normal(mute ? "sound" : "mute", "",
	    mute ? "Turn Sound On" : "Mute", mute_toggle));
	menu_insert(sound.menu, menu_create_normal("music",
	    "/app/lua -g /usr/share/lua/music.lua", "Music", menu_launch));
	menu_insert(sound.menu, menu_create_normal("config",
	    SETTINGS " sound", "Sound Settings...", menu_launch));
	bar[bar_sound].menu = sound.menu;
}

/** Ask the server about one row, and tell it what the user wants. */
static bool sound_row_update(volume_row_t *row)
{
	const char *name = row->name[0] != '\0' ? row->name : NULL;
	sound_volume_t now;
	float high;

	if (row->changed) {
		row->changed = false;
		(void) sound_set_volume(name, row->volume.percent,
		    row->volume.mute);
		if (name == NULL) {
			char text[16];

			(void) snprintf(text, sizeof(text), "%u",
			    row->volume.percent);
			(void) deskcfg_save_value("sound.volume", text);
		}
	}
	if (sound_get_volume(name, &now) != EOK)
		return false;
	high = now.peak / 1000.0f;
	if (high < row->meter * 0.7f)
		high = row->meter * 0.7f;
	if (high < 0.01f)
		high = 0;
	if (high != row->meter || (!row->changed &&
	    (now.percent != row->volume.percent ||
	    now.mute != row->volume.mute)))
		sound.redraw = true;
	row->meter = high;
	/* The user may have moved it while we waited */
	if (!row->changed)
		row->volume = now;
	return true;
}

/** Find programs which play, the menu is not open. */
static void sound_find_programs(void)
{
	char **names;
	size_t count;
	int used = 1;

	if (sound_programs(&names, &count) != EOK)
		return;
	for (size_t i = 0; i < count; i++) {
		if (used <= SOUND_PROGRAMS) {
			volume_row_t *row = &sound.rows[used++];

			if (strcmp(row->name, names[i]) != 0) {
				row->meter = 0;
				row->changed = false;
			}
			(void) snprintf(row->name, sizeof(row->name), "%s",
			    names[i]);
		}
		free(names[i]);
	}
	free(names);
	if (!menu_is_open(sound.menu))
		sound.count = used;
}

/** Watch the sound server all the time. */
static errno_t sound_watch(void *arg)
{
	while (true) {
		bool open = menu_is_open(sound.menu);
		bool present;

		if (!open)
			sound_find_programs();
		present = sound_row_update(&sound.rows[0]);
		for (int i = 1; i < sound.count; i++) {
			if (!sound_row_update(&sound.rows[i]))
				sound.rows[i].meter = 0;
		}
		if (present != sound.present) {
			sound.present = present;
			bar_changed = true;
		}
		/* The meter moves while somebody looks at it */
		fibril_usleep(open ? 60000 : sound.rows[0].meter > 0 ?
		    300000 : 1000000);
	}
	return EOK;
}

/*
 * Events
 */

static bool menu_is_open(struct MenuList *menu)
{
	return menu != NULL && menu->window != NULL;
}

/** Close all menus but one. */
static void menus_close(int except)
{
	for (int i = 0; i < bar_count; i++) {
		if (i != except && menu_is_open(bar[i].menu))
			menu_definitely_close(bar[i].menu);
	}
	if (menu_is_open(devel_menu))
		menu_definitely_close(devel_menu);
}

/** Get the open menu of the panel, -1 if there is none. */
static int bar_open(void)
{
	for (int i = 0; i < bar_count; i++) {
		if (menu_is_open(bar[i].menu))
			return i;
	}
	return -1;
}

static void menu_toggle(int i)
{
	struct MenuList *menu;
	int w, h, x;

	if (i == bar_sound && !menu_is_open(sound.menu))
		sound_menu_make();
	menu = bar[i].menu;

	menus_close(i);
	if (menu == NULL)
		return;
	if (menu->window != NULL) {
		menu_definitely_close(menu);
		return;
	}

	menu_calculate_dimensions(menu, &h, &w);
	x = bar[i].x;
	if (x + w > (int)panel->width - 4)
		x = panel->width - w - 4;
	menu_show_at(menu, panel, x, PANEL_HEIGHT + 1);
}

static bool panel_mouse(struct yutani_msg_window_mouse_event *me)
{
	bool leave = me->command == YUTANI_MOUSE_EVENT_LEAVE;
	int item = leave ? -1 : panel_at(me->new_x);
	bool changed = item != bar_hover;
	int open = bar_open();

	bar_hover = item;

	if (item == bar_sound && volume_scroll(&sound.rows[0], me->buttons))
		return true;

	if (me->command == YUTANI_MOUSE_EVENT_DOWN) {
		if (item >= 0)
			menu_toggle(item);
		else
			menus_close(-1);
		return true;
	}

	/* Go from one menu to another without a click */
	if (changed && item >= 0 && open >= 0 && item != open)
		menu_toggle(item);
	return changed;
}

static void dock_mouse(struct yutani_msg_window_mouse_event *me)
{
	bool leave = me->command == YUTANI_MOUSE_EVENT_LEAVE;
	int item = -1;

	if (!leave && me->new_y >= DOCK_PAD &&
	    me->new_y < DOCK_PAD + dock_count * dock_item_h)
		item = (me->new_y - DOCK_PAD) / dock_item_h;

	dock_pointed = item;

	if (me->command == YUTANI_MOUSE_EVENT_DOWN) {
		bool devel = menu_is_open(devel_menu);

		menus_close(-1);
		if (item >= 0 && !(devel && item < NPINNED &&
		    pinned[item].cmd == NULL))
			dock_activate(item);
	}
}

/** Prepare blurred strip of the wallpaper behind the panel. */
static void panel_back(void)
{
	gfx_context_t *ctx = init_graphics_yutani(background);

	if (panel_bg == NULL) {
		panel_bg = create_sprite(ctx->width, PANEL_HEIGHT,
		    ALPHA_OPAQUE);
	}
	for (int y = 0; y < PANEL_HEIGHT; y++) {
		memcpy(&SPRITE(panel_bg, 0, y), &GFX(ctx, 0, y),
		    ctx->width * sizeof(uint32_t));
	}

	gfx_context_t *pctx = init_graphics_sprite(panel_bg);
	blur_context_box(pctx, 20);
	blur_context_box(pctx, 20);
	toaru_vec_box(pctx, 0, 0, pctx->width, PANEL_HEIGHT, 0, THEME_ALPHA(THEME_TITLE, 0xc0),
	    THEME_ALPHA(THEME_PANEL, 0xc0));
	draw_rectangle(pctx, 0, PANEL_HEIGHT - 1, pctx->width, 1,
	    THEME_OPAQUE(THEME_LINE));
	free(pctx);
	free(ctx);
}

static void arrange_widgets(struct MenuEntry *self)
{
	(void) toaru_set_appearance(theme_appearance() ^ THEME_ARRANGE);
}

/** Fill the menu of the desktop itself. */
static void desktop_menu(struct MenuList *menu)
{
	menu_insert(menu, menu_create_normal("new", SETTINGS " widgets",
	    "Add Widget...", menu_launch));
	menu_insert(menu, menu_create_normal("widgets", "",
	    (theme_appearance() & THEME_ARRANGE) != 0 ? "Done Arranging" :
	    "Arrange Widgets", arrange_widgets));
	menu_insert(menu, menu_create_separator());
	menu_insert(menu, menu_create_normal("image", SETTINGS " appearance",
	    "Change Appearance...", menu_launch));
	menu_insert(menu, menu_create_normal("power", SETTINGS " startup",
	    "Startup Applications...", menu_launch));
}

static void menu_empty(struct MenuList *menu)
{
	while (menu->entries->length > 0) {
		node_t *node = list_pop(menu->entries);

		menu_free_entry(node->value);
		free(node);
	}
}

/** Show a menu when the right button is pressed on the background. */
static void background_mouse(struct yutani_msg_window_mouse_event *me)
{
	static struct MenuList *menu;
	static bool pressed;
	bool now = (me->buttons & YUTANI_MOUSE_BUTTON_RIGHT) != 0;

	if (me->command == YUTANI_MOUSE_EVENT_DOWN)
		menus_close(-1);
	if (now == pressed)
		return;
	pressed = now;
	if (!now)
		return;

	menus_close(-1);
	if (menu == NULL)
		menu = menu_create();
	else if (menu->window != NULL)
		menu_definitely_close(menu);
	menu_empty(menu);
	desktop_menu(menu);
	menu_show_at(menu, background, me->new_x, me->new_y);
}

/*
 * Menus of the active application
 */

static void app_minimize(struct MenuEntry *self)
{
	toaru_wm_minimize(active);
}

static void app_close(struct MenuEntry *self)
{
	toaru_wm_close(active);
}

/** Pass the selected entry to the program. */
static void app_select(struct MenuEntry *self)
{
	struct MenuEntry_Normal *entry = (struct MenuEntry_Normal *)self;

	/* Windows opened by the program should be above it */
	toaru_wm_activate(active);
	toaru_wm_select(active, strtoul(entry->action, NULL, 10));
}

/** Take text up to the separator, the string is changed. */
static char *next_part(char **p, char separator)
{
	char *start = *p;
	char *end = strchr(start, separator);

	if (end == NULL) {
		*p = start + strlen(start);
	} else {
		*end = '\0';
		*p = end + 1;
	}
	return start;
}

/** Text of a menu, marks of formatting are not used there. */
static void plain_text(char *text)
{
	for (; *text != '\0'; text++) {
		if (*text == '<')
			*text = '(';
		else if (*text == '>')
			*text = ')';
	}
}

/** Make menus of the application, see display_window_set_menu().
 *
 * @return Item "About", which is not in any menu, or NULL
 */
static struct MenuEntry *bar_parse(char *text)
{
	struct MenuEntry *about = NULL;
	struct MenuList *menu = NULL;
	int number = 0;

	while (*text != '\0') {
		char *line = next_part(&text, '\n');
		struct MenuEntry *entry;
		char action[16];

		if (*line == '=') {
			if (bar_count == bar_max)
				return about;
			menu = menu_create();
			bar[bar_count].menu = menu;
			snprintf(bar[bar_count].label,
			    sizeof(bar[bar_count].label), "%s", line + 1);
			bar_count++;
			continue;
		}
		number++;
		if (menu == NULL)
			continue;
		if (strcmp(line, "-") == 0) {
			menu_insert(menu, menu_create_separator());
			continue;
		}

		char *flags = next_part(&line, '\t');
		char *icon = next_part(&line, '\t');
		char *shortcut = next_part(&line, '\t');

		snprintf(action, sizeof(action), "%d", number);
		plain_text(line);
		plain_text(shortcut);
		if (strchr(flags, 't') != NULL) {
			entry = menu_create_toggle(action, line,
			    strchr(flags, 'c') != NULL, app_select);
		} else {
			entry = menu_create_normal(*icon != '\0' ? icon : NULL,
			    action, line, app_select);
		}
		if (*shortcut != '\0')
			menu_update_shortcut(entry, shortcut);
		if (strchr(flags, 'd') != NULL)
			menu_update_enabled(entry, 0);
		/* It belongs to the menu with the name of the application */
		if (strncmp(line, "About ", 6) == 0 && about == NULL) {
			about = entry;
			continue;
		}
		menu_insert(menu, entry);
	}
	return about;
}

/** Remove separators and menus that were left without their items. */
static void bar_tidy(void)
{
	for (int i = bar_menus; i < bar_count; i++) {
		list_t *entries = bar[i].menu->entries;

		while (entries->tail != NULL &&
		    ((struct MenuEntry *) entries->tail->value)->_type ==
		    MenuEntry_Separator) {
			node_t *node = list_pop(entries);

			menu_free_entry(node->value);
			free(node);
		}
		if (entries->length > 0)
			continue;
		free(bar[i].menu->entries);
		free(bar[i].menu);
		for (int k = i; k + 1 < bar_count; k++)
			bar[k] = bar[k + 1];
		bar_count--;
		bar[bar_count].menu = NULL;
		i--;
	}
}

/** Find the active window and get its menu. */
static void active_update(void)
{
	unsigned long window = 0;
	const char *title = "Desktop";
	char *menu;

	for (int i = 0; i < ntasks; i++) {
		/* The focus is elsewhere while a menu is open */
		if (tasks[i].focused || (window == 0 && !tasks[i].minimized &&
		    tasks[i].id == active)) {
			int pin = task_pinned(tasks[i].title);

			window = tasks[i].id;
			title = pin >= 0 ? pinned[pin].label :
			    task_name(tasks[i].title);
			if (tasks[i].focused)
				break;
		}
	}

	menu = window != 0 ? toaru_wm_menu(window) : NULL;
	if (window == active && strcmp(title, bar[bar_app].label) == 0 &&
	    strcmp(menu != NULL ? menu : "",
	    active_menu != NULL ? active_menu : "") == 0) {
		free(menu);
		return;
	}

	if (window != active)
		menus_close(-1);
	active = window;
	snprintf(bar[bar_app].label, sizeof(bar[bar_app].label), "%s", title);
	free(active_menu);
	active_menu = menu;
	bar_changed = true;
}

/** Make the part of the panel which belongs to the application. */
static void bar_update(void)
{
	struct MenuEntry *about = NULL;
	struct MenuList *menu;
	char *text;

	for (int i = bar_app; i < bar_count; i++) {
		if (bar[i].menu != NULL) {
			menu_empty(bar[i].menu);
			free(bar[i].menu->entries);
			free(bar[i].menu);
		}
		bar[i].menu = NULL;
	}
	bar_count = bar_menus;
	bar_changed = false;

	text = active_menu != NULL ? strdup(active_menu) : NULL;
	if (text != NULL)
		about = bar_parse(text);
	free(text);
	bar_tidy();

	menu = menu_create();
	bar[bar_app].menu = menu;
	if (active == 0) {
		desktop_menu(menu);
	} else {
		if (about == NULL && strncmp(bar[bar_app].label, "About ",
		    6) != 0) {
			char action[160];
			char label[80];

			snprintf(action, sizeof(action), ABOUT " %s",
			    bar[bar_app].label);
			snprintf(label, sizeof(label), "About %s",
			    bar[bar_app].label);
			about = menu_create_normal("info", action, label,
			    menu_launch);
		}
		if (about != NULL) {
			menu_insert(menu, about);
			menu_insert(menu, menu_create_separator());
		}
		menu_insert(menu, menu_create_normal("down", "", "Minimize",
		    app_minimize));
		menu_insert(menu, menu_create_normal("close", "",
		    "Close Window", app_close));
	}

	panel_layout();
}

/** Load a menu from a file. */
static struct MenuList *menu_load(const char *path)
{
	struct MenuSet *set = menu_set_from_description(path, menu_launch);

	if (set == NULL) {
		printf("toarudesk: cannot load %s\n", path);
		return NULL;
	}
	return menu_set_get_root(set);
}

/** Draw the background, a picture or a color. */
static void background_load(void)
{
	gfx_context_t *ctx = init_graphics_yutani(background);
	bool chosen = config.background[0] == '/';
	const char *path = chosen ? config.background : WALLPAPER;
	sprite_t image;

	draw_fill(ctx, rgb(50, 60, 80));
	memset(&image, 0, sizeof(image));
	if (config.background[0] == '#') {
		draw_fill(ctx, 0xff000000 | (strtoul(config.background + 1,
		    NULL, 16) & 0xffffff));
	} else if ((load_sprite(&image, path) != 0 || image.width == 0) &&
	    (!chosen || load_sprite(&image, WALLPAPER) != 0 ||
	    image.width == 0)) {
		printf("toarudesk: cannot load %s\n", path);
	} else {
		/* Cover the screen, keeping the aspect ratio */
		double sx = (double)ctx->width / image.width;
		double sy = (double)ctx->height / image.height;
		double s = (sx > sy) ? sx : sy;
		int w = image.width * s + 1;
		int h = image.height * s + 1;

		draw_sprite_scaled(ctx, &image, (ctx->width - w) / 2,
		    (ctx->height - h) / 2, w, h);
		free(image.bitmap);
	}

	free(ctx);
	panel_back();
}

static void dock_move(void)
{
	yutani_window_move(yctx, dock, config.dock_right ?
	    (int)yctx->display_width - DOCK_WIDTH - DOCK_GAP : DOCK_GAP,
	    PANEL_HEIGHT + DOCK_GAP);
}

/** Read the configuration, sizes of the dock depend on it. */
static void config_load(void)
{
	static const int icons[] = { 20, 26, 34 };

	settings_desktop(&config);
	dock_icon = icons[config.dock_size];
}

/** Use a new configuration. */
static void config_update(void)
{
	settings_desktop_t old = config;

	config_load();
	if (memcmp(&old, &config, sizeof(config)) == 0)
		return;
	if (strcmp(old.background, config.background) != 0) {
		background_load();
		yutani_flip(yctx, background);
	}
	if (old.panel_menus != config.panel_menus)
		toaru_wm_show_menus(config.panel_menus);

	menus_close(-1);
	free(dock_back);
	dock_back = NULL;
	dock_update();
	dock_move();
	yutani_flip(yctx, dock);
	bar_changed = true;
}

int main(int argc, char *argv[])
{
	unsigned drawn_theme = theme_version;
	uint32_t arranging = 0;
	uint32_t appearance;
	time_t last = 0;

	yctx = yutani_init();
	if (yctx == NULL) {
		printf("toarudesk: cannot connect to display server\n");
		return 1;
	}

	font = tt_font_from_shm("sans-serif");
	bold = tt_font_from_shm("sans-serif.bold");
	if (font == NULL || bold == NULL) {
		printf("toarudesk: cannot load font\n");
		return 1;
	}

	memset(&config, 0, sizeof(config));
	config_load();
	dock_item_h = DOCK_ITEM;

	/* If the disk is not there yet, the startup manager does it later */
	if (deskcfg_load_appearance(&appearance) == EOK) {
		(void) toaru_set_appearance(appearance);
		/* There is no window yet which could get the event */
		(void) theme_apply(appearance);
	}

	background = yutani_window_create(yctx, yctx->display_width,
	    yctx->display_height);
	yutani_set_stack(yctx, background, YUTANI_ZORDER_BOTTOM);
	yutani_window_advertise(yctx, background, (char *)"Desktop");
	background_load();
	yutani_flip(yctx, background);

	panel = yutani_window_create(yctx, yctx->display_width, PANEL_HEIGHT);
	yutani_set_stack(yctx, panel, YUTANI_ZORDER_TOP);
	yutani_window_advertise(yctx, panel, (char *)"Panel");
	panel_ctx = init_graphics_yutani_double_buffer(panel);

	bar[bar_helenos].menu = menu_load(MENU_DIR "helenos.menu");
	devel_menu = menu_load(MENU_DIR "development.menu");

	struct MenuList *clockmenu = menu_create();
	struct MenuEntry *clk = menu_create_separator();
	clk->height = 140;
	clk->rwidth = 148;
	clk->vtable = &clock_vtable;
	menu_insert(clockmenu, clk);
	bar[bar_clock].menu = clockmenu;

	dock = yutani_window_create(yctx, DOCK_WIDTH, dock_height());
	yutani_set_stack(yctx, dock, YUTANI_ZORDER_TOP);
	yutani_window_advertise(yctx, dock, (char *)"Dock");
	dock_move();
	dock_ctx = init_graphics_yutani_double_buffer(dock);

	if (toaru_wm_open() == 0) {
		toaru_wm_show_menus(config.panel_menus);
		ntasks = toaru_wm_list(tasks, MAX_TASKS);
	}
	dock_update();
	active_update();
	bar_update();
	panel_draw();

	/* The prompt is a program of its own, it can fail without us */
	if (toaru_run(AGENTS) != 0)
		printf("toarudesk: cannot start '%s'\n", AGENTS);
	if (toaru_run(PIECES) != 0)
		printf("toarudesk: cannot start '%s'\n", PIECES);
	if (toaru_run(STARTUP_SOUND) != 0)
		printf("toarudesk: cannot start '%s'\n", STARTUP_SOUND);
	if (toaru_run(STARTUP) != 0)
		printf("toarudesk: cannot start '%s'\n", STARTUP);

	fid_t watch = fibril_create(sound_watch, NULL);

	if (watch != 0)
		fibril_add_ready(watch);

	while (true) {
		bool redraw = false;

		if (toaru_wait(menu_is_open(sound.menu) ? 50 : 250)) {
			yutani_msg_t *m = yutani_poll(yctx);

			while (m != NULL) {
				bool in_menu = bar_open() >= 0;

				menu_process_event(yctx, m);
				if (in_menu && bar_open() < 0)
					redraw = true;

				if (m->type == YUTANI_MSG_WINDOW_MOUSE_EVENT) {
					struct yutani_msg_window_mouse_event *me =
					    (void *)m->data;
					if (me->wid == panel->wid)
						redraw |= panel_mouse(me);
					else if (me->wid == background->wid)
						background_mouse(me);
					else if (me->wid == dock->wid)
						dock_mouse(me);
				}
				free(m);
				m = yutani_poll_async(yctx);
			}
		}

		if (theme_version != drawn_theme) {
			drawn_theme = theme_version;
			config_update();
			panel_back();
			free(dock_back);
			dock_back = NULL;
			dock_update();
			redraw = true;
		}

		dock_update_hover();

		if (toaru_wm_changed()) {
			ntasks = toaru_wm_list(tasks, MAX_TASKS);
			dock_update();
			active_update();
		}
		if ((theme_appearance() & THEME_ARRANGE) != arranging) {
			arranging = theme_appearance() & THEME_ARRANGE;
			bar_changed |= active == 0;
		}
		if (bar_changed && bar_open() < 0) {
			bar_update();
			redraw = true;
		}

		time_t now = time(NULL);
		if (now != last) {
			if (config.clock_seconds || now / 60 != last / 60)
				redraw = true;
			last = now;
			if (clockmenu->window != NULL)
				menu_force_redraw(clockmenu);
		}

		if (sound.redraw) {
			sound.redraw = false;
			if (menu_is_open(sound.menu))
				menu_force_redraw(sound.menu);
			redraw = true;
		}

		if (redraw)
			panel_draw();
	}
}
