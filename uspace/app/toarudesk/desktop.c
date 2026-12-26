/*
 * ToaruOS desktop for HelenOS
 *
 * Wallpaper and panel. This is an ordinary client of the ToaruOS window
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
#include <toaru/frame.h>
#include <toaru/graphics.h>
#include <toaru/helenos.h>
#include <toaru/icon_cache.h>
#include <toaru/menu.h>
#include <toaru/text.h>
#include <toaru/vector.h>
#include <toaru/yutani.h>

#define WALLPAPER     "/usr/share/wallpaper.jpg"
#define MENU_FILE     "/cfg/toaru/panel.menu"
#define TERMINAL      "/app/terminal"

#define PANEL_HEIGHT  27
#define APPS_WIDTH    130
#define CLOCK_WIDTH   90
#define TASK_MAX      180
#define MAX_TASKS     16

static yutani_t *yctx;
static yutani_window_t *background;
static yutani_window_t *panel;
static gfx_context_t *panel_ctx;
static sprite_t *panel_bg;
static struct TT_Font *font;

static struct MenuList *appmenu;
static struct MenuList *clockmenu;

static struct toaru_wm_window tasks[MAX_TASKS];
static int ntasks;
static int task_hover = -1;
static bool apps_hover;
static bool clock_hover;

static sprite_t *task_icon(const char *title)
{
	return icon_get_48(toaru_icon_for_title(title));
}

static void menu_launch(struct MenuEntry *self)
{
	struct MenuEntry_Normal *entry = (struct MenuEntry_Normal *)self;
	char cmd[256];

	if (strcmp(entry->action, "about-toaru") == 0) {
		char *const args[] = {
			(char *)"/app/toaru/about-dialog",
			(char *)"--title-about", (char *)"ToaruOS",
			(char *)"--icon", (char *)"star",
			(char *)"--name", (char *)"ToaruOS",
			(char *)"--logo", (char *)"/usr/share/logo_login.png",
			(char *)"--",
			(char *)"© 2011-2026 K. Lange, et al.",
			(char *)"-",
			(char *)"Desktop and applications from ToaruOS,",
			(char *)"running on HelenOS.",
			(char *)"-",
			(char *)"NCSA / University of Illinois License",
			NULL
		};
		(void) toaru_spawn(args);
		return;
	}

	if (strncmp(entry->action, "terminal ", 9) == 0)
		snprintf(cmd, sizeof(cmd), TERMINAL " -c %s", entry->action + 9);
	else
		snprintf(cmd, sizeof(cmd), "%s", entry->action);

	if (toaru_run(cmd) != 0)
		printf("toarudesk: cannot start '%s'\n", cmd);
}

static int task_width(void)
{
	int avail = panel->width - APPS_WIDTH - CLOCK_WIDTH - 20;
	int w = ntasks > 0 ? avail / ntasks : TASK_MAX;

	return w > TASK_MAX ? TASK_MAX : w;
}

static int task_at(int x)
{
	int i = x - APPS_WIDTH - 10;

	if (i < 0)
		return -1;
	i /= task_width();
	return i < ntasks ? i : -1;
}

static void highlight(int x, int w, bool active, bool hover)
{
	if (active || hover) {
		toaru_vec_box(panel_ctx, x + 3, 3, w - 6, PANEL_HEIGHT - 6, 7,
		    active ? 0x70ffffff : 0x38ffffff,
		    active ? 0x40ffffff : 0x18ffffff);
	}
}

static void panel_draw(void)
{
	uint32_t white = rgb(255, 255, 255);
	time_t now = time(NULL);
	char str[16];
	int w;

	draw_sprite(panel_ctx, panel_bg, 0, 0);

	highlight(0, APPS_WIDTH, appmenu != NULL && appmenu->window != NULL,
	    apps_hover);
	tt_set_size(font, 16);
	w = tt_string_width(font, "Applications");
	tt_draw_string(panel_ctx, font, (APPS_WIDTH - w) / 2, 20,
	    "Applications", white);

	int tw = task_width();
	for (int i = 0; i < ntasks; i++) {
		int x = APPS_WIDTH + 10 + i * tw;
		gfx_context_t *sub = init_graphics_subregion(panel_ctx, x, 0,
		    tw - 4, PANEL_HEIGHT - 1);

		if (tasks[i].focused) {
			toaru_vec_box(sub, 1, 2, sub->width - 2, PANEL_HEIGHT - 5,
			    4, 0xff3585f5, 0xff1b62d6);
			toaru_vec_outline(sub, 1.5f, 2.5f, sub->width - 3,
			    PANEL_HEIGHT - 6, 3.5f, 1, 0x28ffffff);
		} else if (i == task_hover) {
			toaru_vec_box(sub, 1, 2, sub->width - 2, PANEL_HEIGHT - 5,
			    7, 0x40ffffff, 0x1cffffff);
		}

		if (tw > 90) {
			draw_sprite_scaled_alpha(sub, task_icon(tasks[i].title),
			    sub->width - 26, 4, 18, 18,
			    tasks[i].focused ? 1.0 : 0.7);
		}
		char *s = tt_ellipsify(tasks[i].title, 14, font,
		    tw > 90 ? tw - 42 : tw - 18, NULL);
		tt_draw_string_shadow(sub, font, s, 14, 9, 4, white,
		    rgb(0, 0, 0), 2);
		free(s);
		free(sub);
	}

	highlight(panel->width - CLOCK_WIDTH, CLOCK_WIDTH,
	    clockmenu->window != NULL, clock_hover);
	strftime(str, sizeof(str), "%H:%M:%S", localtime(&now));
	tt_set_size(font, 16);
	w = tt_string_width(font, str);
	tt_draw_string(panel_ctx, font, panel->width - CLOCK_WIDTH +
	    (CLOCK_WIDTH - w) / 2, 20, str, white);

	flip(panel_ctx);
	yutani_flip(yctx, panel);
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
	uint32_t black = rgb(0, 0, 0);

	self->offset = offset;
	draw_rounded_rectangle(ctx, 4, offset, 140, 140, 70, black);
	draw_rounded_rectangle(ctx, 6, offset + 2, 136, 136, 68,
	    rgb(255, 255, 255));

	for (int i = 0; i < 60; i++) {
		clock_line(ctx, offset, 65, (i % 5) ? 63 : 58, i, 60, black,
		    (i % 5) ? 0.3 : 1.0);
	}

	tt_set_size(font, 12);
	for (int i = 1; i <= 12; i++) {
		char num[4];
		double theta = (i / 12.0) * 2.0 * M_PI;

		snprintf(num, sizeof(num), "%d", i);
		tt_draw_string(ctx, font,
		    74 + sin(theta) * 49 - tt_string_width(font, num) / 2,
		    70 + offset - cos(theta) * 49 + 5, num, black);
	}

	double min = tm.tm_min + tm.tm_sec / 60.0;
	double hour = (tm.tm_hour % 12) + min / 60.0;

	clock_line(ctx, offset, 36, 0, hour, 12, black, 2.0);
	clock_line(ctx, offset, 54, 0, min, 60, black, 1.5);
	clock_line(ctx, offset, 60, -12, tm.tm_sec, 60, rgb(240, 0, 0), 0.6);
}

static struct MenuEntryVTable clock_vtable = {
	.methods = 3,
	.renderer = clock_render
};

/*
 * Events
 */

static void menu_toggle(struct MenuList *menu, int center)
{
	struct MenuList *other = (menu == appmenu) ? clockmenu : appmenu;
	int w, h, x;

	if (menu == NULL)
		return;
	if (other != NULL && other->window != NULL)
		menu_definitely_close(other);
	if (menu->window != NULL) {
		menu_definitely_close(menu);
		return;
	}

	menu_calculate_dimensions(menu, &h, &w);
	x = center - w / 2;
	if (x < 0)
		x = 0;
	if (x + w > (int)panel->width)
		x = panel->width - w;
	menu->flags |= MENU_FLAG_TAIL_POSITION;
	menu->tail_offset = center - x;
	menu_show_at(menu, panel, x, PANEL_HEIGHT);
}

static bool panel_mouse(struct yutani_msg_window_mouse_event *me)
{
	bool leave = me->command == YUTANI_MOUSE_EVENT_LEAVE;
	bool apps = !leave && me->new_x < APPS_WIDTH;
	bool clk = !leave && me->new_x >= (int)panel->width - CLOCK_WIDTH;
	int task = leave ? -1 : task_at(me->new_x);
	bool changed = apps != apps_hover || clk != clock_hover ||
	    task != task_hover;

	apps_hover = apps;
	clock_hover = clk;
	task_hover = task;

	if (me->command == YUTANI_MOUSE_EVENT_DOWN) {
		if (apps) {
			menu_toggle(appmenu, APPS_WIDTH / 2);
		} else if (clk) {
			menu_toggle(clockmenu, panel->width - CLOCK_WIDTH / 2);
		} else {
			if (appmenu != NULL && appmenu->window != NULL)
				menu_definitely_close(appmenu);
			if (clockmenu->window != NULL)
				menu_definitely_close(clockmenu);
			if (task >= 0)
				toaru_wm_activate(tasks[task].id);
		}
		return true;
	}

	return changed;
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

	/* Blurred, darkened strip of the wallpaper behind the panel */
	panel_bg = create_sprite(ctx->width, PANEL_HEIGHT, ALPHA_OPAQUE);
	for (int y = 0; y < PANEL_HEIGHT; y++) {
		memcpy(&SPRITE(panel_bg, 0, y), &GFX(ctx, 0, y),
		    ctx->width * sizeof(uint32_t));
	}
	gfx_context_t *pctx = init_graphics_sprite(panel_bg);
	blur_context_box(pctx, 20);
	blur_context_box(pctx, 20);
	toaru_vec_box(pctx, 0, 0, pctx->width, PANEL_HEIGHT, 0, 0x60081020,
	    0xb0040a18);
	toaru_vec_box(pctx, 0, PANEL_HEIGHT - 1, pctx->width, 1, 0, 0x30ffffff,
	    0x30ffffff);
	free(pctx);
	free(ctx);
	return 0;
}

int main(int argc, char *argv[])
{
	time_t last = 0;

	yctx = yutani_init();
	if (yctx == NULL) {
		printf("toarudesk: cannot connect to display server\n");
		return 1;
	}

	font = tt_font_from_shm("sans-serif");
	if (font == NULL) {
		printf("toarudesk: cannot load font\n");
		return 1;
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

	struct MenuSet *set = menu_set_from_description(MENU_FILE, menu_launch);
	if (set != NULL) {
		appmenu = menu_set_get_root(set);
		appmenu->flags = MENU_FLAG_BUBBLE_CENTER;
	} else {
		printf("toarudesk: cannot load %s\n", MENU_FILE);
	}

	clockmenu = menu_create();
	clockmenu->flags = MENU_FLAG_BUBBLE_RIGHT;
	struct MenuEntry *clk = menu_create_separator();
	clk->height = 140;
	clk->rwidth = 148;
	clk->vtable = &clock_vtable;
	menu_insert(clockmenu, clk);

	if (toaru_wm_open() == 0)
		ntasks = toaru_wm_list(tasks, MAX_TASKS);

	while (true) {
		bool redraw = false;

		if (toaru_wait(250)) {
			yutani_msg_t *m = yutani_poll(yctx);

			while (m != NULL) {
				bool in_menu = appmenu != NULL &&
				    appmenu->window != NULL;

				menu_process_event(yctx, m);
				if (in_menu && appmenu->window == NULL)
					redraw = true;

				if (m->type == YUTANI_MSG_WINDOW_MOUSE_EVENT) {
					struct yutani_msg_window_mouse_event *me =
					    (void *)m->data;
					if (me->wid == panel->wid)
						redraw |= panel_mouse(me);
				}
				free(m);
				m = yutani_poll_async(yctx);
			}
		}

		if (toaru_wm_changed()) {
			ntasks = toaru_wm_list(tasks, MAX_TASKS);
			redraw = true;
		}

		time_t now = time(NULL);
		if (now != last) {
			last = now;
			redraw = true;
			if (clockmenu->window != NULL)
				menu_force_redraw(clockmenu);
		}

		if (redraw)
			panel_draw();
	}
}
