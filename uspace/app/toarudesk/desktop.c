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
#include <toaru/frame.h>
#include <toaru/graphics.h>
#include <toaru/helenos.h>
#include <toaru/icon_cache.h>
#include <toaru/menu.h>
#include <toaru/text.h>
#include <toaru/theme.h>
#include <toaru/vector.h>
#include <toaru/yutani.h>
#include "apps.h"

#define WALLPAPER     "/usr/share/wallpaper.jpg"
#define MENU_DIR      "/cfg/toaru/"
#define TERMINAL      "/app/terminal"
#define AGENTS        "/app/agents"
#define STARTUP       "/app/startup session"
#define SETTINGS      "/app/lua -g /usr/share/lua/settings.lua"

#define PANEL_HEIGHT  32
#define CLOCK_WIDTH   70
#define MAX_TASKS     16
#define MAX_APPS      24

#define DOCK_WIDTH    66
#define DOCK_GAP      10
#define DOCK_ITEM     62
#define DOCK_ITEM_MIN 40
#define DOCK_PAD      6

static yutani_t *yctx;
static yutani_window_t *background;
static yutani_window_t *panel;
static gfx_context_t *panel_ctx;
static sprite_t *panel_bg;
static struct TT_Font *font;
static struct TT_Font *bold;

/* Menus of the panel, from the left. The last one shows the clock. */
enum {
	menu_helenos,
	menu_apps,
	menu_devel,
	menu_clock,
	menu_count
};

static struct {
	const char *label;
	const char *icon;
	const char *file;
	struct MenuList *menu;
	int x;
	int width;
} menus[menu_count] = {
	{ .label = "HelenOS", .icon = "logo", .file = "helenos.menu" },
	{ .label = "Applications", .file = "panel.menu" },
	{ .label = "Development", .icon = "code", .file = "development.menu" },
	{ .width = CLOCK_WIDTH }
};

static int menu_hover = -1;

static struct toaru_wm_window tasks[MAX_TASKS];
static int ntasks;

/* Applications which are always in the dock */
static const struct {
	const char *label;
	const char *icon;
	const char *title; /* Part of the title of its windows */
	const char *cmd;
} pinned[] = {
	{ "Files", "folder", "File Browser", "/app/toaru/file-browser /" },
	{ "Terminal", "utilities-terminal", "Terminal", TERMINAL },
	{ "Editor", "code", "Text Editor", TERMINAL " -c /app/edit" },
	{ "Agents", "star", "Agents", AGENTS " -w" },
	{ "Settings", "config", "Settings", SETTINGS }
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
static int dock_item_h = DOCK_ITEM;

static void menu_launch(struct MenuEntry *self)
{
	struct MenuEntry_Normal *entry = (struct MenuEntry_Normal *)self;
	char cmd[256];

	if (strncmp(entry->action, "terminal ", 9) == 0)
		snprintf(cmd, sizeof(cmd), TERMINAL " -c %s", entry->action + 9);
	else
		snprintf(cmd, sizeof(cmd), "%s", entry->action);

	if (toaru_run(cmd) != 0)
		printf("toarudesk: cannot start '%s'\n", cmd);
}

/** Get pinned application which owns the window, -1 if there is none. */
static int task_pinned(const char *title)
{
	for (int i = 0; i < NPINNED; i++) {
		if (strstr(title, pinned[i].title) != NULL)
			return i;
	}
	return -1;
}

/*
 * Panel
 */

static int panel_at(int x)
{
	for (int i = 0; i < menu_count; i++) {
		if (x >= menus[i].x && x < menus[i].x + menus[i].width)
			return i;
	}
	return -1;
}

/** Compute positions of items in the panel. */
static void panel_layout(void)
{
	int x = 6;

	for (int i = 0; i < menu_clock; i++) {
		struct TT_Font *f = i == menu_helenos ? bold : font;

		tt_set_size(f, 13);
		menus[i].x = x;
		menus[i].width = tt_string_width(f, menus[i].label) +
		    (menus[i].icon != NULL ? 26 : 0) +
		    (i != menu_helenos ? 18 : 0) + 24;
		x += menus[i].width + 9;
	}

	/* The longest date, so that the item does not move as time passes */
	tt_set_size(font, 13);
	menus[menu_clock].width = tt_string_width(font, "Wed 28 Dec 00:00") + 24;
	menus[menu_clock].x = panel->width - menus[menu_clock].width - 6;
}

static void panel_draw(void)
{
	const uint32_t text = THEME_OPAQUE(THEME_TEXT);
	time_t now = time(NULL);
	char str[32];

	draw_sprite(panel_ctx, panel_bg, 0, 0);

	for (int i = 0; i < menu_count; i++) {
		bool open = menus[i].menu != NULL && menus[i].menu->window != NULL;
		struct TT_Font *f = i == menu_helenos ? bold : font;
		int x = menus[i].x;

		if (open || i == menu_hover) {
			toaru_vec_box(panel_ctx, x, 4, menus[i].width,
			    PANEL_HEIGHT - 9, 6, open ? THEME_ALPHA(THEME_HOVER, 0x38) : THEME_ALPHA(THEME_HOVER, 0x1c),
			    open ? THEME_ALPHA(THEME_HOVER, 0x38) : THEME_ALPHA(THEME_HOVER, 0x1c));
		}

		tt_set_size(f, 13);
		if (i == menu_clock) {
			strftime(str, sizeof(str), "%a %d %b %H:%M",
			    localtime(&now));
			tt_draw_string(panel_ctx, f, x + (menus[i].width -
			    tt_string_width(f, str)) / 2, 20, str, text);
			continue;
		}

		int end = x + menus[i].width;
		x += 12;
		if (menus[i].icon != NULL) {
			(void) toaru_vec_icon(panel_ctx, menus[i].icon, x - 2, 6,
			    19, THEME_OPAQUE(THEME_ACCENT));
			x += 26;
		}
		tt_draw_string(panel_ctx, f, x, 20, menus[i].label, text);
		if (i != menu_helenos) {
			(void) toaru_vec_icon(panel_ctx, "down", end - 25, 9,
			    14, text);
		}
		if (i < menu_clock - 1) {
			draw_rectangle(panel_ctx, end + 4, 8, 1,
			    PANEL_HEIGHT - 17, THEME_OPAQUE(THEME_BORDER));
		}
	}

	flip(panel_ctx);
	yutani_flip(yctx, panel);
}

/*
 * Dock
 */

static void dock_draw_item(int i)
{
	int y = DOCK_PAD + i * dock_item_h;
	bool labels = dock_item_h >= 54;
	float icon_y = y + (labels ? 8 : (dock_item_h - 26) / 2);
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

		/* Name of the application follows name of the document */
		label = strstr(task->title, " - ");
		label = label != NULL ? label + 3 : task->title;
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

		toaru_vec_box(dock_ctx, 1.5f, y + (dock_item_h - h) / 2, 3, h,
		    1.5f, THEME_OPAQUE(THEME_ACCENT), THEME_OPAQUE(THEME_ACCENT));
	}

	if (!toaru_vec_icon(dock_ctx, icon, (DOCK_WIDTH - 26) / 2, icon_y, 26,
	    THEME_OPAQUE(THEME_TEXT))) {
		draw_sprite_scaled(dock_ctx, icon_get_48(icon),
		    (DOCK_WIDTH - 26) / 2, icon_y, 26, 26);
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

	if ((int)dock->height != dock_height()) {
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
	} else if (toaru_run(pinned[item].cmd) != 0) {
		printf("toarudesk: cannot start '%s'\n", pinned[item].cmd);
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
 * Events
 */

/** Show installed applications in the menu, they may have changed. */
static void apps_update(void)
{
	struct MenuList *menu = menus[menu_apps].menu;
	static app_t apps[MAX_APPS];
	static size_t fixed;
	int count;

	if (menu == NULL)
		return;
	if (fixed == 0)
		fixed = menu->entries->length;
	while (menu->entries->length > fixed) {
		node_t *node = list_pop(menu->entries);

		menu_free_entry(node->value);
		free(node);
	}

	count = apps_find(apps, MAX_APPS);
	if (count > 0)
		menu_insert(menu, menu_create_separator());
	for (int i = 0; i < count; i++) {
		menu_insert(menu, menu_create_normal(apps[i].icon, apps[i].cmd,
		    apps[i].name, menu_launch));
	}
}

/** Close all menus but one. */
static void menus_close(int except)
{
	for (int i = 0; i < menu_count; i++) {
		if (i != except && menus[i].menu != NULL &&
		    menus[i].menu->window != NULL)
			menu_definitely_close(menus[i].menu);
	}
}

static bool menus_open(void)
{
	for (int i = 0; i < menu_count; i++) {
		if (menus[i].menu != NULL && menus[i].menu->window != NULL)
			return true;
	}
	return false;
}

static void menu_toggle(int i)
{
	struct MenuList *menu = menus[i].menu;
	int center = menus[i].x + menus[i].width / 2;
	int w, h, x;

	menus_close(i);
	if (menu == NULL)
		return;
	if (menu->window != NULL) {
		menu_definitely_close(menu);
		return;
	}

	if (i == menu_apps)
		apps_update();
	menu_calculate_dimensions(menu, &h, &w);
	x = center - w / 2;
	if (x < 4)
		x = 4;
	if (x + w > (int)panel->width - 4)
		x = panel->width - w - 4;
	menu->flags |= MENU_FLAG_TAIL_POSITION;
	menu->tail_offset = center - x;
	menu_show_at(menu, panel, x, PANEL_HEIGHT);
}

static bool panel_mouse(struct yutani_msg_window_mouse_event *me)
{
	bool leave = me->command == YUTANI_MOUSE_EVENT_LEAVE;
	int item = leave ? -1 : panel_at(me->new_x);
	bool changed = item != menu_hover;

	menu_hover = item;

	if (me->command == YUTANI_MOUSE_EVENT_DOWN) {
		if (item >= 0)
			menu_toggle(item);
		else
			menus_close(-1);
		return true;
	}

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
		menus_close(-1);
		if (item >= 0)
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

/** Show a menu when the right button is pressed on the background. */
static void background_mouse(struct yutani_msg_window_mouse_event *me)
{
	static struct MenuList *menu;
	static struct MenuEntry *arrange;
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
	if (menu == NULL) {
		menu = menu_create();
		menu_insert(menu, menu_create_normal("new",
		    SETTINGS " widgets", "Add Widget...", menu_launch));
		arrange = menu_create_normal("widgets", "", "Arrange Widgets",
		    arrange_widgets);
		menu_insert(menu, arrange);
		menu_insert(menu, menu_create_separator());
		menu_insert(menu, menu_create_normal("image",
		    SETTINGS " appearance", "Change Appearance...",
		    menu_launch));
		menu_insert(menu, menu_create_normal("power",
		    SETTINGS " startup", "Startup Applications...",
		    menu_launch));
	} else if (menu->window != NULL) {
		menu_definitely_close(menu);
	}
	menu_update_title(arrange, (theme_appearance() & THEME_ARRANGE) != 0 ?
	    "Done Arranging" : "Arrange Widgets");
	menu_show_at(menu, background, me->new_x, me->new_y);
}

static int background_load(void)
{
	gfx_context_t *ctx = init_graphics_yutani(background);
	sprite_t image;

	draw_fill(ctx, rgb(50, 60, 80));
	memset(&image, 0, sizeof(image));
	if (load_sprite(&image, WALLPAPER) != 0 || image.width == 0) {
		printf("toarudesk: cannot load %s\n", WALLPAPER);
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
	return 0;
}

int main(int argc, char *argv[])
{
	unsigned drawn_theme = theme_version;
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

	for (int i = 0; i < menu_clock; i++) {
		char path[64];

		snprintf(path, sizeof(path), MENU_DIR "%s", menus[i].file);
		struct MenuSet *set = menu_set_from_description(path,
		    menu_launch);
		if (set != NULL) {
			menus[i].menu = menu_set_get_root(set);
			menus[i].menu->flags = MENU_FLAG_BUBBLE_CENTER;
		} else {
			printf("toarudesk: cannot load %s\n", path);
		}
	}

	struct MenuList *clockmenu = menu_create();
	clockmenu->flags = MENU_FLAG_BUBBLE_RIGHT;
	struct MenuEntry *clk = menu_create_separator();
	clk->height = 140;
	clk->rwidth = 148;
	clk->vtable = &clock_vtable;
	menu_insert(clockmenu, clk);
	menus[menu_clock].menu = clockmenu;

	panel_layout();
	panel_draw();

	dock = yutani_window_create(yctx, DOCK_WIDTH, dock_height());
	yutani_set_stack(yctx, dock, YUTANI_ZORDER_TOP);
	yutani_window_advertise(yctx, dock, (char *)"Dock");
	yutani_window_move(yctx, dock, DOCK_GAP, PANEL_HEIGHT + DOCK_GAP);
	dock_ctx = init_graphics_yutani_double_buffer(dock);

	if (toaru_wm_open() == 0)
		ntasks = toaru_wm_list(tasks, MAX_TASKS);
	dock_update();

	/* The prompt is a program of its own, it can fail without us */
	if (toaru_run(AGENTS) != 0)
		printf("toarudesk: cannot start '%s'\n", AGENTS);
	if (toaru_run(STARTUP) != 0)
		printf("toarudesk: cannot start '%s'\n", STARTUP);

	while (true) {
		bool redraw = false;

		if (toaru_wait(250)) {
			yutani_msg_t *m = yutani_poll(yctx);

			while (m != NULL) {
				bool in_menu = menus_open();

				menu_process_event(yctx, m);
				if (in_menu && !menus_open())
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
		}

		time_t now = time(NULL);
		if (now != last) {
			/* The panel does not show seconds */
			if (now / 60 != last / 60)
				redraw = true;
			last = now;
			if (clockmenu->window != NULL)
				menu_force_redraw(clockmenu);
		}

		if (redraw)
			panel_draw();
	}
}
