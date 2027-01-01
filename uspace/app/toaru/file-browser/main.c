/*
 * Ported to HelenOS from ToaruOS apps/file-browser.c, see lib/toaru/LICENSE.toaru
 */
/**
 * @brief Graphical file browser
 * @file apps/file-browser.c
 *
 * Based on the original Python implementation and inspired by
 * Nautilus and Thunar. Also provides a "wallpaper" mode for
 * managing the desktop backgrond.
 *
 * @copyright
 * This file is part of ToaruOS and is released under the terms
 * of the NCSA / University of Illinois License - see LICENSE.md
 * Copyright (C) 2018-2026 K. Lange
 */
#include <clipboard.h>
#include <io/keycode.h>
#include <stdio.h>
#include <stdlib.h>
#include <str.h>
#include <string.h>
#include <sys/fswait.h>
#include <sys/time.h>
#include <toaru/decorations.h>
#include <toaru/frame.h>
#include <toaru/helenos.h>
#include <toaru/icon_cache.h>
#include <toaru/label.h>
#include <toaru/menu.h>
#include <toaru/text.h>
#include <toaru/theme.h>
#include <toaru/yutani.h>
#include <ui/fileview.h>
#include "paste.h"

#define APPLICATION_TITLE "File Browser"
#define WALLPAPER_PATH "/usr/share/wallpaper.jpg"
#define STATUS_HEIGHT 30

static ui_file_view_t view;
static yutani_t *yctx;
static yutani_window_t *main_window;
static gfx_context_t *ctx;
static bool application_running = true;
static bool is_desktop_background;
static bool is_picker_dialog;
static int menu_bar_height = MENU_BAR_HEIGHT;
static sprite_t *wallpaper_buffer;
static sprite_t *wallpaper_old;
static uint64_t timer;
static uint64_t last_click;
static int last_click_offset = -1;
static int drag_offset = -1;
static int drag_x, drag_y;
static bool drag_active;
static bool scrolling;
static bool ctrl_held;
static char title[512];
static struct TT_Font *tt_font_thin;
static struct MenuEntry *hidden_entry;
static struct MenuEntry * _menu_entry_show_icons = NULL;
static struct MenuEntry * _menu_entry_show_tiles = NULL;
static struct MenuEntry * _menu_entry_show_list  = NULL;
static struct MenuEntry * _menu_entry_up = NULL;
static struct MenuEntry * _menu_entry_up_ctx_a = NULL;
static struct MenuEntry * _menu_entry_up_ctx_b = NULL;

/* Menu bar entries */
static struct menu_bar menu_bar = {0};
static int menu_is_shared = 0; /* The menu bar is in the panel of the desktop */
static struct menu_bar_entries menu_entries[] = {
	{"File", "file"}, /* 0 */
	{"Edit", "edit"}, /* 1 */
	{"View", "view"}, /* 2 */
	{"Go", "go"},     /* 3 */
	{"Help", "help"}, /* 4 */
	{NULL, NULL},
};

/* Right click context menu */
static struct MenuList * context_menu = NULL;
static struct MenuList * directory_context_menu = NULL;

static uint64_t precise_current_time(void) {
	struct timeval t;
	gettimeofday(&t, NULL);

	time_t sec_diff = t.tv_sec;
	suseconds_t usec_diff = t.tv_usec;

	return (uint64_t)((uint64_t)sec_diff * 1000LL + usec_diff / 1000);
}

static uint64_t precise_time_since(uint64_t start_time) {

	uint64_t now = precise_current_time();
	uint64_t diff = now - start_time; /* Milliseconds */

	return diff;
}


/** The wallpaper also supports .launcher shortcuts. */
struct shortcut {
	char title[256];
	char icon[256];
	char command[1024];
};

static struct shortcut *shortcuts;

static void read_shortcuts(void)
{
	free(shortcuts);
	shortcuts = calloc(view.visible, sizeof(*shortcuts));
	if (!shortcuts)
		return;
	for (int i = 0; i < view.visible; ++i) {
		ui_file_item_t *item = view.items[i];
		const char *ext = str_rchr(item->name, '.');
		if (item->directory || !ext || str_casecmp(ext, ".launcher"))
			continue;
		char *path = ui_file_view_path(view.dir, item->name);
		FILE *file = path ? fopen(path, "r") : NULL;
		free(path);
		if (!file)
			continue;

		char line[1024];
		struct shortcut *s = &shortcuts[i];
		while (fgets(line, sizeof(line), file)) {
			line[strcspn(line, "\r\n")] = '\0';
			if (str_test_prefix(line, "title="))
				str_cpy(s->title, sizeof(s->title), line + 6);
			else if (str_test_prefix(line, "icon="))
				str_cpy(s->icon, sizeof(s->icon), line + 5);
			else if (str_test_prefix(line, "run="))
				str_cpy(s->command, sizeof(s->command), line + 4);
		}
		fclose(file);
	}
}

static void draw_desktop(void)
{
	uint64_t elapsed = precise_time_since(timer);
	if (wallpaper_old && elapsed > 1000) {
		sprite_free(wallpaper_old);
		wallpaper_old = NULL;
	}
	if (wallpaper_old) {
		draw_sprite(ctx, wallpaper_old, 0, 0);
		draw_sprite_alpha(ctx, wallpaper_buffer, 0, 0, (float) elapsed / 1000);
	} else {
		draw_sprite(ctx, wallpaper_buffer, 0, 0);
	}

	view.columns = 1;
	view.top = 54;
	view.left = 20;
	view.row = 80;
	view.cell = 100;
	view.height = ctx->height;
	view.maximum = view.top + view.row * view.visible - view.height;
	if (view.maximum < 0)
		view.maximum = 0;
	if (view.scroll > view.maximum)
		view.scroll = view.maximum;
	if (view.scroll < 0)
		view.scroll = 0;
	for (int i = 0; i < view.visible; ++i) {
		int y = view.top + i * view.row - view.scroll;
		if (y < 0 || y >= view.height)
			continue;
		ui_file_item_t *item = view.items[i];
		struct shortcut *s = shortcuts ? &shortcuts[i] : NULL;
		const char *name = s && *s->title ? s->title : item->name;
		sprite_t *icon = icon_get_48(s && *s->icon ? s->icon : item->icon);
		int width;
		char *label = tt_ellipsify((char *) name, 13, tt_font_thin, 92, &width);
		if (item->selected || i == view.hover)
			draw_rounded_rectangle(ctx, 20, y, 100, 78, 8, THEME_OPAQUE(THEME_SELECT));
		draw_sprite(ctx, icon, 46, y + 2);
		tt_draw_string_shadow(ctx, tt_font_thin, label, 13, 70 - width / 2,
		    y + 54, rgb(255,255,255), rgb(0,0,0), 4);
		free(label);
	}
}

static void draw_status(int x, int y, int w)
{
	char text[512], size[40];
	int count = 0;
	uint64_t bytes = 0;
	ui_file_item_t *selected = NULL;

	for (int i = 0; i < view.visible; i++) {
		if (view.items[i]->selected) {
			count++;
			selected = view.items[i];
			if (!selected->directory)
				bytes += selected->size;
		}
	}
	ui_file_view_size(size, sizeof(size), bytes);
	if (drag_active)
		strcpy(text, "Drop the files on another window");
	else if (count == 1)
		snprintf(text, sizeof(text), "%s   ·   %s", selected->name,
		    selected->directory ? selected->kind : size);
	else if (count)
		snprintf(text, sizeof(text), "%d selected   ·   %s", count, size);
	else
		snprintf(text, sizeof(text), "%d item%s", view.visible,
		    view.visible == 1 ? "" : "s");

	draw_rectangle_solid(ctx, x, y, w, STATUS_HEIGHT, THEME_OPAQUE(THEME_FACE));
	draw_rectangle_solid(ctx, x, y, w, 1, THEME_OPAQUE(THEME_LINE));
	toaru_text_draw_fit(ctx, toaru_font_sans, 13, x + 16, y + 20,
	    w - 32, text, THEME_TEXT_DIM);
}

static void update_title(void)
{
	char next[sizeof(title)];
	bool root = !strcmp(view.dir, "/");
	if (is_picker_dialog)
		strcpy(next, "Open File");
	else
		snprintf(next, sizeof(next), "%s - " APPLICATION_TITLE,
		    root ? "Home" : str_rchr(view.dir, '/') + 1);
	if (strcmp(next, title)) {
		strcpy(title, next);
		yutani_window_advertise_icon(yctx, main_window, title, "folder");
	}
	if (_menu_entry_up) {
		menu_update_enabled(_menu_entry_up, !root);
		menu_update_toggle_state(_menu_entry_show_icons, view.mode == ui_fv_grid);
		menu_update_toggle_state(_menu_entry_show_tiles, view.mode == ui_fv_tiles);
		menu_update_toggle_state(_menu_entry_show_list, view.mode == ui_fv_list);
		menu_update_toggle_state(hidden_entry, view.hidden);
	}
	if (_menu_entry_up_ctx_a)
		menu_update_enabled(_menu_entry_up_ctx_a, !root);
	if (_menu_entry_up_ctx_b)
		menu_update_enabled(_menu_entry_up_ctx_b, !root);
}

static void redraw_window(void)
{
	if (is_desktop_background) {
		draw_desktop();
	} else {
		struct decor_bounds bounds;
		decor_get_bounds(main_window, &bounds);
		int x = bounds.left_width;
		int y = bounds.top_height + menu_bar_height;
		int w = ctx->width - bounds.width;
		int h = ctx->height - bounds.height - menu_bar_height - STATUS_HEIGHT;

		update_title();
		render_decorations(main_window, ctx, title);
		if (menu_is_shared)
			menu_bar_share(&menu_bar, main_window);
		if (menu_bar_height) {
			menu_bar.x = x;
			menu_bar.y = bounds.top_height;
			menu_bar.width = w;
			menu_bar.window = main_window;
			menu_bar_render(&menu_bar, ctx);
		}
		ui_file_view_layout(&view, w, h);
		ui_file_view_draw(&view, &GFX(ctx, x, y), ctx->stride);
		draw_status(x, y + h, w);
	}
	flip(ctx);
	yutani_flip(yctx, main_window);
}

/**
 * Loads and bakes the wallpaper to the appropriate size.
 */
static void draw_background(int width, int height) {

	/* If the wallpaper is already loaded, free it. */
	if (wallpaper_buffer) {
		if (wallpaper_old) {
			sprite_free(wallpaper_old);
		}
		wallpaper_old = wallpaper_buffer;
		timer = precise_current_time();
	}

	/* Open the wallpaper */
	sprite_t * wallpaper = malloc(sizeof(sprite_t));

	char * wallpaper_path = WALLPAPER_PATH;
	int free_it = 0;
	char * home = "/";
	if (home) {
		char tmp[512];
		sprintf(tmp, "%s/.wallpaper.conf", home);
		FILE * c = fopen(tmp, "r");
		if (c) {
			char line[1024];
			while (!feof(c)) {
				fgets(line, 1024, c);
				char * nl = strchr(line, '\n');
				if (nl) *nl = '\0';
				if (line[0] == ';') {
					continue;
				}
				if (strstr(line, "wallpaper=") == line) {
					free_it = 1;
					wallpaper_path = strdup(line+strlen("wallpaper="));
					break;
				}
			}
			fclose(c);
		}
	}

	load_sprite(wallpaper, wallpaper_path);

	if (free_it) {
		free(wallpaper_path);
	}

	/* Create a new buffer to hold the baked wallpaper */
	wallpaper_buffer = create_sprite(width, height, 0);
	gfx_context_t * ctx = init_graphics_sprite(wallpaper_buffer);

	/* Calculate the appropriate scaled size to fit the screen. */
	float x = (float)width / (float)wallpaper->width;
	float y = (float)height / (float)wallpaper->height;

	int nh = (int)(x * (float)wallpaper->height);
	int nw = (int)(y * (float)wallpaper->width);

	/* Clear to black to avoid odd transparency issues along edges */
	draw_fill(ctx, rgb(0,0,0));

	/* Scale the wallpaper into the buffer. */
	if (nw == wallpaper->width && nh == wallpaper->height) {
		/* No scaling necessary */
		draw_sprite(ctx, wallpaper, 0, 0);
	} else if (nw >= width) {
		/* Scaled wallpaper is wider, height should match. */
		draw_sprite_scaled(ctx, wallpaper, ((int)width - nw) / 2, 0, nw+2, height);
	} else {
		/* Scaled wallpaper is taller, width should match. */
		draw_sprite_scaled(ctx, wallpaper, 0, ((int)height - nh) / 2, width+2, nh);
	}

	/* Free the original wallpaper. */
	sprite_free(wallpaper);
	free(ctx);
}

static void resize_finish(int w, int h)
{
	if (w < 380 || h < 300) {
		yutani_window_resize_offer(yctx, main_window, w < 380 ? 380 : w,
		    h < 300 ? 300 : h);
		return;
	}
	yutani_window_resize_accept(yctx, main_window, w, h);
	reinit_graphics_yutani(ctx, main_window);
	if (is_desktop_background)
		draw_background(w, h);
	redraw_window();
	yutani_window_resize_done(yctx, main_window);
	yutani_flip(yctx, main_window);
}

static void _menu_action_exit(struct MenuEntry *entry)
{
	application_running = false;
}

static void _menu_action_navigate(struct MenuEntry *entry)
{
	struct MenuEntry_Normal *normal = (void *) entry;
	(void) ui_file_view_go(&view, normal->action);
	redraw_window();
}

static void _menu_action_up(struct MenuEntry *entry)
{
	ui_file_view_action(&view, ui_fv_up);
	redraw_window();
}

static void _menu_action_refresh(struct MenuEntry *entry)
{
	(void) ui_file_view_go(&view, view.dir);
	if (is_desktop_background)
		read_shortcuts();
	redraw_window();
}

/** Paths for the clipboard and drag and drop. */
static char *selected_paths(bool directories)
{
	size_t size = 1;
	for (int i = 0; i < view.visible; i++) {
		ui_file_item_t *item = view.items[i];
		if (item->selected && (directories || !item->directory))
			size += strlen(view.dir) + strlen(item->name) + 2;
	}
	if (size == 1)
		return NULL;
	char *text = malloc(size);
	if (!text)
		return NULL;
	size_t pos = 0;
	for (int i = 0; i < view.visible; i++) {
		ui_file_item_t *item = view.items[i];
		if (item->selected && (directories || !item->directory))
			pos += snprintf(text + pos, size - pos, "%s%s%s%s",
			    pos ? "\n" : "", view.dir, strcmp(view.dir, "/") ? "/" : "", item->name);
	}
	return text;
}

static void _menu_action_copy(struct MenuEntry *entry)
{
	char *paths = selected_paths(true);
	if (paths)
		(void) clipboard_put_str(paths);
	free(paths);
}

static void _menu_action_paste(struct MenuEntry *entry)
{
	paste_files(view.dir);
}

/* Help > About File Browser */
static void _menu_action_about(struct MenuEntry * entry) {
	/* Show About dialog */
	char coords[50];
	snprintf(coords, 50, "%d,%d", (int)main_window->x + (int)main_window->width / 2, (int)main_window->y + (int)main_window->height / 2);
	char *args[] = {
		"/app/toaru/about-dialog",
		"--title-about", APPLICATION_TITLE,
		"--logo", "folder",
		"--icon", "star",
		"--name", "ToaruOS " APPLICATION_TITLE,
		"--at", coords,
		"--",
		"© 2018-2026 K. Lange",
		"-",
		"Part of ToaruOS, which is free software",
		"released under the NCSA/University of Illinois",
		"license.",
		NULL
	};
	toaru_spawn(args);
	redraw_window();
}

static void launch_application_menu(struct MenuEntry *self)
{
	struct MenuEntry_Normal *normal = (void *) self;
	(void) toaru_run(normal->action);
}

static void launch(char **args)
{
	if (toaru_spawn(args))
		view.error = "Cannot start the application";
}

static void open_file(int index)
{
	ui_file_item_t *item = view.items[index];

	if (item->directory && !is_desktop_background) {
		(void) ui_file_view_go(&view, item->name);
		return;
	}
	if (is_picker_dialog) {
		if (!item->selected)
			ui_file_view_select(&view, index, false);
		char *paths = selected_paths(false);
		if (paths) {
			puts(paths);
			application_running = false;
			free(paths);
		}
		return;
	}

	char *path = ui_file_view_path(view.dir, item->name);
	const char *ext = str_rchr(item->name, '.');
	if (!path)
		return;
	if (item->directory)
		launch((char *[]) { "/app/toaru/file-browser", path, NULL });
	else if (shortcuts && *shortcuts[index].command)
		(void) toaru_run(shortcuts[index].command);
	else if (ext && !str_casecmp(ext, ".lua"))
		launch((char *[]) { "/app/lua", "-g", "/usr/share/lua/editor.lua", path, NULL });
	else if (!strcmp(item->icon, "music"))
		launch((char *[]) { "/app/lua", "-g", "/usr/share/lua/music.lua", path, NULL });
	else if (!strcmp(item->icon, "image") || !strcmp(item->icon, "pdf"))
		launch((char *[]) { "/app/preview", path, NULL });
	else if (ext && !str_casecmp(ext, ".ttf"))
		launch((char *[]) { "/app/toaru/font-preview", path, NULL });
	else
		launch((char *[]) { "/app/lite", path, NULL });
	free(path);
}

static void _menu_action_open(struct MenuEntry *entry)
{
	for (int i = 0; i < view.visible; ++i) {
		if (!view.items[i]->selected)
			continue;
		bool navigate = view.items[i]->directory;
		open_file(i);
		if (navigate || is_picker_dialog)
			break;
	}
	redraw_window();
}

static void _menu_action_edit(struct MenuEntry *entry)
{
	for (int i = 0; i < view.visible; ++i) {
		if (view.items[i]->selected && !view.items[i]->directory) {
			char *path = ui_file_view_path(view.dir, view.items[i]->name);
			if (path)
				launch((char *[]) { "/app/lite", path, NULL });
			free(path);
		}
	}
}

static void _menu_action_preview(struct MenuEntry *entry)
{
	char **args = calloc(view.visible + 2, sizeof(char *));
	if (!args)
		return;
	int n = 1;
	args[0] = "/app/preview";
	for (int i = 0; i < view.visible; ++i) {
		if (view.items[i]->selected && !view.items[i]->directory) {
			args[n] = ui_file_view_path(view.dir, view.items[i]->name);
			if (args[n])
				n++;
		}
	}
	if (n > 1)
		launch(args);
	while (n > 1)
		free(args[--n]);
	free(args);
}

static void _menu_action_print(struct MenuEntry *entry)
{
	for (int i = 0; i < view.visible; ++i) {
		if (view.items[i]->selected && !view.items[i]->directory) {
			char *path = ui_file_view_path(view.dir, view.items[i]->name);
			if (path)
				launch((char *[]) { "/app/lua", "-g", "/usr/share/lua/print-file.lua", path, NULL });
			free(path);
		}
	}
}

static void _menu_action_toggle_hidden(struct MenuEntry *entry)
{
	view.hidden = !view.hidden;
	ui_file_view_filter(&view);
	redraw_window();
}

static void _menu_action_select_all(struct MenuEntry *entry)
{
	for (int i = 0; i < view.visible; ++i)
		view.items[i]->selected = true;
	redraw_window();
}

static void _menu_action_view_mode(struct MenuEntry *entry)
{
	struct MenuEntry_Normal *normal = (void *) entry;
	view.mode = !strcmp(normal->action, "icons") ? ui_fv_grid :
	    !strcmp(normal->action, "tiles") ? ui_fv_tiles : ui_fv_list;
	view.scroll = 0;
	redraw_window();
}

static void redraw_window_callback(struct menu_bar *self)
{
	redraw_window();
}

/** Translate the keys handled by the shared directory view. */
static int keycode(unsigned key)
{
	switch (key) {
	case KEY_PAGE_UP: return KC_PAGE_UP;
	case KEY_PAGE_DOWN: return KC_PAGE_DOWN;
	case KEY_ARROW_UP: return KC_UP;
	case KEY_ARROW_DOWN: return KC_DOWN;
	case KEY_ARROW_LEFT: return KC_LEFT;
	case KEY_ARROW_RIGHT: return KC_RIGHT;
	case KEY_HOME: return KC_HOME;
	case KEY_END: return KC_END;
	case KEY_DEL: return KC_DELETE;
	case KEY_BACKSPACE: return KC_BACKSPACE;
	case KEY_ESCAPE: return KC_ESCAPE;
	case KEY_F5: return KC_F5;
	case '\n': return KC_ENTER;
	case 'f': return KC_F;
	case 'l': return KC_L;
	case 'h': return KC_H;
	case 'a': return KC_A;
	case 'w': return KC_W;
	case 'c': return KC_C;
	case 'x': return KC_X;
	case 'v': return KC_V;
	default: return 0;
	}
}

static void keyboard(key_event_t *event)
{
	bool ctrl = event->modifiers & YUTANI_KEY_MODIFIER_CTRL;
	bool alt = event->modifiers & YUTANI_KEY_MODIFIER_ALT;
	unsigned key = event->keycode;
	ctrl_held = ctrl;
	if (event->action != KEY_ACTION_DOWN)
		return;
	if (!is_desktop_background && ui_file_view_key(&view, keycode(key),
	    event->key, ctrl, alt)) {
		last_click_offset = -1;
		return;
	}
	if (is_desktop_background && (key == KEY_ARROW_UP || key == KEY_ARROW_DOWN))
		ui_file_view_move(&view, key == KEY_ARROW_UP ? -1 : 1);
	else if (key == '\n')
		_menu_action_open(NULL);
	else if (ctrl && key == 'a')
		_menu_action_select_all(NULL);
	else if (ctrl && key == 'c')
		_menu_action_copy(NULL);
	else if (ctrl && key == 'v')
		_menu_action_paste(NULL);
	else if (key == KEY_ESCAPE && is_picker_dialog)
		application_running = false;
	else if (key == 'q' && !is_desktop_background)
		application_running = false;
	else if (alt && menu_bar_height) {
		const char *keys = "fevgh";
		const char *p = key && key < 128 ? strchr(keys, key) : NULL;
		if (p)
			menu_bar_show_menu(yctx, main_window, &menu_bar, -1, &menu_entries[p - keys]);
	}
}

static void show_context_menu(struct yutani_msg_window_mouse_event *me, int hit)
{
	if (context_menu->window || directory_context_menu->window || is_picker_dialog)
		return;
	if (hit >= 0 && !view.items[hit]->selected)
		ui_file_view_select(&view, hit, false);
	menu_show_at(hit >= 0 ? context_menu : directory_context_menu, main_window,
	    me->new_x, me->new_y);
}

static bool mouse(struct yutani_msg_window_mouse_event *me)
{
	int x = me->new_x, y = me->new_y;
	int hit = ui_fv_none;
	bool release = me->command == YUTANI_MOUSE_EVENT_RAISE ||
	    me->command == YUTANI_MOUSE_EVENT_CLICK;
	bool redraw = false;

	if (!is_desktop_background) {
		struct decor_bounds b;
		decor_get_bounds(main_window, &b);
		x -= b.left_width;
		y -= b.top_height + menu_bar_height;
		hit = ui_file_view_hit(&view, x, y);
	} else if (x >= view.left && y >= view.top) {
		hit = (y - view.top + view.scroll) / view.row;
		if (x >= view.left + view.cell || hit >= view.visible)
			hit = ui_fv_space;
	}
	if (me->command == YUTANI_MOUSE_EVENT_LEAVE)
		hit = ui_fv_none;
	if (scrolling) {
		if (release)
			scrolling = false;
		else
			ui_file_view_scroll(&view, y);
		return true;
	}
	if (me->command == YUTANI_MOUSE_EVENT_DRAG && drag_offset >= 0 &&
	    !drag_active && abs(me->new_x - drag_x) + abs(me->new_y - drag_y) > 12) {
		if (drag_offset < view.visible && !view.items[drag_offset]->selected)
			ui_file_view_select(&view, drag_offset, false);
		drag_active = true;
		return true;
	}
	if (release) {
		drag_offset = -1;
		if (drag_active) {
			if (me->new_x < 0 || me->new_y < 0 || me->new_x >= (int) main_window->width ||
			    me->new_y >= (int) main_window->height) {
				char *paths = selected_paths(false);
				if (paths)
					toaru_drop(main_window->wid, me->new_x, me->new_y, paths);
				free(paths);
			}
			drag_active = false;
			return true;
		}
	}
	if (me->buttons & (YUTANI_MOUSE_SCROLL_UP | YUTANI_MOUSE_SCROLL_DOWN)) {
		view.scroll += me->buttons & YUTANI_MOUSE_SCROLL_UP ? -120 : 120;
		last_click_offset = -1;
		return true;
	}
	if (hit != view.hover) {
		view.hover = hit;
		redraw = true;
	}
	if (me->buttons & YUTANI_MOUSE_BUTTON_RIGHT && (hit >= 0 || hit == ui_fv_space)) {
		show_context_menu(me, hit);
		return true;
	}
	if (me->command == YUTANI_MOUSE_EVENT_DOWN) {
		if (hit == ui_fv_scrollbar) {
			ui_file_view_scroll(&view, y);
			scrolling = true;
			return true;
		}
		drag_offset = hit >= 0 && !is_picker_dialog ? hit : -1;
		drag_x = me->new_x;
		drag_y = me->new_y;
	}
	if (!release || hit == ui_fv_none || (me->command == YUTANI_MOUSE_EVENT_RAISE &&
	    abs(me->new_x - me->old_x) + abs(me->new_y - me->old_y) >= 10))
		return redraw;

	if (hit >= 0) {
		if (view.editing == ui_fv_location)
			ui_file_view_action(&view, ui_fv_none);
		if (last_click_offset == hit && precise_time_since(last_click) < 400) {
			open_file(hit);
			last_click_offset = -1;
		} else {
			last_click = precise_current_time();
			last_click_offset = hit;
			ui_file_view_select(&view, hit, ctrl_held ||
			    (me->modifiers & YUTANI_KEY_MODIFIER_CTRL));
		}
	} else {
		last_click_offset = -1;
		if (hit == ui_fv_space)
			ui_file_view_select(&view, -1, false);
		else if (hit == ui_fv_search && view.editing == ui_fv_search)
			ui_file_view_action(&view, ui_fv_none);
		else if (hit != ui_fv_location || view.editing != ui_fv_search)
			ui_file_view_action(&view, hit);
	}
	return true;
}

int main(int argc, char * argv[]) {

	yctx = yutani_init();
	init_decorations();

	tt_font_thin = tt_font_from_shm("sans-serif");

	int arg_ind = 1;

	if (argc > 1 && !strcmp(argv[1], "--wallpaper")) {
		is_desktop_background = 1;
		menu_bar_height = 0;
		draw_background(yctx->display_width, yctx->display_height);
		main_window = yutani_window_create_flags(yctx, yctx->display_width, yctx->display_height, YUTANI_WINDOW_FLAG_NO_STEAL_FOCUS);
		yutani_window_move(yctx, main_window, 0, 0);
		yutani_set_stack(yctx, main_window, YUTANI_ZORDER_BOTTOM);
		arg_ind++;
		char * home = "/";
		if (home) {
			char * pid_path;
			asprintf(&pid_path, "%s/.wallpaper.pid", home);
			FILE * f = fopen(pid_path, "w");
			free(pid_path);
			if (f) {
				fprintf(f, "%d\n", 0);
				fclose(f);
			}
		}
	} else if (argc > 1 && !strcmp(argv[1], "--picker")) {
		is_picker_dialog = 1;
		menu_bar_height = 0;
		main_window = yutani_window_create_flags(yctx, 640, 400,  YUTANI_WINDOW_FLAG_DIALOG_ANIMATION);
		main_window->decorator_flags |= DECOR_FLAG_NO_MAXIMIZE;
		yutani_window_move(yctx, main_window, yctx->display_width / 2 - main_window->width / 2, yctx->display_height / 2 - main_window->height / 2);

		arg_ind++;
	} else {
		main_window = yutani_window_create(yctx, 900, 590);
		yutani_window_move(yctx, main_window, yctx->display_width / 2 - main_window->width / 2, yctx->display_height / 2 - main_window->height / 2);

	}

	ctx = init_graphics_yutani_double_buffer(main_window);
	const char *start = arg_ind < argc ? argv[arg_ind] : ".";
	if (ui_file_view_init(&view, start, NULL) != EOK &&
	    ui_file_view_init(&view, "/", NULL) != EOK)
		return 1;
	if (is_picker_dialog)
		view.mode = ui_fv_list;
	if (is_desktop_background)
		read_shortcuts();

	if (menu_bar_height) {
		menu_bar.entries = menu_entries;
		menu_bar.redraw_callback = redraw_window_callback;

		menu_bar.set = menu_set_create();

		struct MenuList * m = menu_create(); /* File */
		menu_insert(m, menu_create_normal("exit",NULL,"Exit", _menu_action_exit));
		menu_set_insert(menu_bar.set, "file", m);

		m = menu_create();
		menu_insert(m, menu_create_normal("copy",NULL,"Copy",_menu_action_copy));
		menu_insert(m, menu_create_normal("paste",NULL,"Paste",_menu_action_paste));
		menu_insert(m, menu_create_separator());
		menu_insert(m, menu_create_normal(NULL,NULL,"Select all",_menu_action_select_all));
		menu_set_insert(menu_bar.set, "edit", m);

		m = menu_create();
		menu_insert(m, menu_create_normal("refresh",NULL,"Refresh", _menu_action_refresh));
		menu_insert(m, menu_create_separator());
		menu_insert(m, (_menu_entry_show_icons = menu_create_toggle("icons","Show Icons", view.mode == ui_fv_grid, _menu_action_view_mode)));
		menu_insert(m, (_menu_entry_show_tiles = menu_create_toggle("tiles","Show Tiles", view.mode == ui_fv_tiles, _menu_action_view_mode)));
		menu_insert(m, (_menu_entry_show_list  = menu_create_toggle("list", "Show List",  view.mode == ui_fv_list,  _menu_action_view_mode)));
		menu_insert(m, menu_create_separator());
		menu_insert(m, hidden_entry = menu_create_toggle(NULL,"Show Hidden Files", 0, _menu_action_toggle_hidden));
		menu_set_insert(menu_bar.set, "view", m);

		m = menu_create(); /* Go */
		menu_insert(m, menu_create_normal("home","/","Home",_menu_action_navigate));
		menu_insert(m, menu_create_normal("drive-harddisk","/vol","Volumes",_menu_action_navigate));
		menu_insert(m, (_menu_entry_up = menu_create_normal("up",NULL,"Up",_menu_action_up)));
		menu_set_insert(menu_bar.set, "go", m);

		m = menu_create();
		menu_insert(m, menu_create_normal("star",NULL,"About " APPLICATION_TITLE,_menu_action_about));
		menu_set_insert(menu_bar.set, "help", m);
		if (menu_bar_share(&menu_bar, main_window)) {
			menu_bar_height = 0;
			menu_is_shared = 1;
		}
	}

	context_menu = menu_create(); /* Right-click menu */
	menu_insert(context_menu, menu_create_normal(NULL,NULL,"Open",_menu_action_open));
	menu_insert(context_menu, menu_create_normal("image",NULL,"Open With Preview",_menu_action_preview));
	menu_insert(context_menu, menu_create_normal(NULL,NULL,"Edit",_menu_action_edit));
	menu_insert(context_menu, menu_create_normal("print",NULL,"Print...",_menu_action_print));
	menu_insert(context_menu, menu_create_separator());
	menu_insert(context_menu, menu_create_normal("copy",NULL,"Copy",_menu_action_copy));
	menu_insert(context_menu, menu_create_normal("paste",NULL,"Paste",_menu_action_paste));
	if (!is_desktop_background) {
		menu_insert(context_menu, menu_create_separator());
		menu_insert(context_menu, (_menu_entry_up_ctx_a = menu_create_normal("up",NULL,"Up",_menu_action_up)));
	}
	menu_insert(context_menu, menu_create_normal("refresh",NULL,"Refresh",_menu_action_refresh));
	menu_insert(context_menu, menu_create_normal("utilities-terminal","/app/terminal","Open Terminal",launch_application_menu));

	directory_context_menu = menu_create(); /* the other right click menu */
	menu_insert(directory_context_menu, menu_create_normal("paste",NULL,"Paste",_menu_action_paste));
	menu_insert(directory_context_menu, menu_create_separator());
	if (!is_desktop_background) {
		menu_insert(directory_context_menu, (_menu_entry_up_ctx_b = menu_create_normal("up",NULL,"Up",_menu_action_up)));
	}
	menu_insert(directory_context_menu, menu_create_normal("refresh",NULL,"Refresh",_menu_action_refresh));
	menu_insert(directory_context_menu, menu_create_normal("utilities-terminal","/app/terminal","Open Terminal",launch_application_menu));


	redraw_window();
	while (application_running) {
		int fds[1] = {0};
		int index = fswait2(1, fds, wallpaper_old ? 10 : 200);
		if (paste_done) {
			paste_done = 0;
			_menu_action_refresh(NULL);
		}
		if (index == 1) {
			if (wallpaper_old)
				redraw_window();
			continue;
		}

		bool redraw = false;
		yutani_msg_t *m = yutani_poll(yctx);
		while (m) {
			if (menu_process_event(yctx, m))
				redraw = true;
			switch (m->type) {
			case YUTANI_MSG_WELCOME:
				if (is_desktop_background)
					yutani_window_resize_offer(yctx, main_window,
					    yctx->display_width, yctx->display_height);
				break;
			case YUTANI_MSG_KEY_EVENT: {
				struct yutani_msg_key_event *ke = (void *) m->data;
				if (ke->wid == main_window->wid) {
					keyboard(&ke->event);
					redraw = true;
				}
				break;
			}
			case YUTANI_MSG_WINDOW_FOCUS_CHANGE: {
				struct yutani_msg_window_focus_change *wf = (void *) m->data;
				if (wf->wid == main_window->wid) {
					main_window->focused = wf->focused;
					ctrl_held = false;
					redraw = true;
				}
				break;
			}
			case YUTANI_MSG_RESIZE_OFFER: {
				struct yutani_msg_window_resize *wr = (void *) m->data;
				if (wr->wid == main_window->wid)
					resize_finish(wr->width, wr->height);
				break;
			}
			case YUTANI_MSG_WINDOW_MOUSE_EVENT: {
				struct yutani_msg_window_mouse_event *me = (void *) m->data;
				if (me->wid != main_window->wid)
					break;
				if (!is_desktop_background) {
					int action = decor_handle_event(yctx, m);
					if (action == DECOR_CLOSE)
						application_running = false;
					else if (action == DECOR_RIGHT)
						decor_show_default_menu(main_window, main_window->x + me->new_x,
						    main_window->y + me->new_y);
				}
				if (menu_bar_height && !drag_active)
					menu_bar_mouse_event(yctx, main_window, &menu_bar, me, me->new_x, me->new_y);
				if (mouse(me))
					redraw = true;
				break;
			}
			case YUTANI_MSG_WINDOW_MENU:
				menu_bar_shared_select(&menu_bar, ((struct yutani_msg_window_menu *)m->data)->item);
				redraw = true;
				break;
			case YUTANI_MSG_WINDOW_CLOSE:
			case YUTANI_MSG_SESSION_END:
				application_running = false;
				break;
			}
			free(m);
			m = yutani_poll_async(yctx);
		}
		if (redraw || wallpaper_old)
			redraw_window();
	}
	ui_file_view_fini(&view);
	free(shortcuts);
	return 0;
}
