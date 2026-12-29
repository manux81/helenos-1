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

/** @addtogroup lua
 * @{
 */
/**
 * @file Windows and drawing for Lua
 *
 * This is only what cannot be done in Lua: windows, their events and drawing.
 * Controls are in ui.lua. Window is an object, its method draw() gives a
 * canvas which can be used until the window is shown by its method show().
 */

#include <clipboard.h>
#include <errno.h>
#include <fibril.h>
#include <lauxlib.h>
#include <lua.h>
#include <inttypes.h>
#include <math.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <toaru/menu.h>
#include <toaru/decorations.h>
#include <toaru/frame.h>
#include <toaru/graphics.h>
#include <toaru/helenos.h>
#include <toaru/label.h>
#include <toaru/theme.h>
#include <toaru/vector.h>
#include <toaru/yutani.h>
#include <vgfx/bitmap.h>
#include <vgfx/context.h>
#include <vgfx/fix.h>
#include <vgfx/path.h>
#include <vgfx/stroke.h>
#include "core.h"
#include "style.h"
#include "system.h"

#define WINDOW "helenos.window"
#define CANVAS "helenos.canvas"

enum {
	/** Greater positions are not visible and could overflow */
	max_position = 16000,
	max_image = 4096
};

/** Window */
typedef struct {
	/** NULL if it was closed */
	yutani_window_t *window;
	gfx_context_t *ctx;
	char title[128];
	int min_w;
	int min_h;
	bool resizable;
	/** It has no frame and can be transparent */
	bool widget;
	/** Size must be confirmed after drawing */
	bool resized;
	/** What background the program was made for */
	style_design_t design;
	/** Canvases are valid only until this changes */
	unsigned version;
} window_t;

/** Part of a window to which it is possible to draw */
typedef struct {
	window_t *window;
	unsigned version;
	/** The program draws a picture, its colors are not changed */
	bool own_colors;
	/** Visible part */
	gfx_context_t *ctx;
	/** Position of the visible part, not positive */
	int x;
	int y;
	/** Whole size */
	int w;
	int h;
} canvas_t;

static yutani_t *yctx;
/** Window with a menu and the item which was selected, zero if none was */
static yutani_wid_t menu_window;
static int menu_result;
/** Replace colors which are not from the theme */
static bool system_style = true;
/** Tell the author about them */
static bool check_style;

/** Make a pixel more transparent.
 *
 * @param pixel Pixel multiplied by its alpha
 * @param part How much of it stays, up to 255
 */
static void report_color(uint32_t color, uint32_t used);

static uint32_t fade(uint32_t pixel, unsigned part)
{
	uint32_t res = 0;

	if (part >= 255)
		return pixel;
	for (int shift = 0; shift < 32; shift += 8)
		res |= ((pixel >> shift & 0xff) * part / 255) << shift;
	return res;
}

/** Registry key of the table with windows by their numbers */
static const char windows_key = 'w';

static bool connect_desktop(void)
{
	if (yctx == NULL) {
		yctx = yutani_init();
		if (yctx != NULL)
			init_decorations();
	}
	return yctx != NULL;
}

static int fail_memory(lua_State *L)
{
	return luaL_error(L, "not enough memory");
}

/** Get a coordinate. */
static double get_pos(lua_State *L, int arg)
{
	double value = luaL_checknumber(L, arg);

	/* False for NaN too */
	if (!(value > -max_position))
		return -max_position;
	return value < max_position ? value : max_position;
}

static int get_int(lua_State *L, int arg)
{
	return floor(get_pos(L, arg));
}

static double get_opt(lua_State *L, int arg, double def)
{
	return lua_isnoneornil(L, arg) ? def : get_pos(L, arg);
}

/** Get a color, number 0xRRGGBB or text "#rrggbb" or "#rrggbbaa". */
uint32_t core_color(lua_State *L, int arg, uint32_t def)
{
	const char *text;
	char *end;
	size_t len;
	unsigned long value;

	if (lua_isnoneornil(L, arg))
		return THEME_OPAQUE(def);
	if (lua_type(L, arg) == LUA_TNUMBER) {
		uint32_t color = luaL_checkinteger(L, arg);

		return style_update(color & 0xffffff) |
		    (color > 0xffffff ? color & 0xff000000 : 0xff000000);
	}

	text = luaL_checklstring(L, arg, &len);
	if (text[0] == '#' && (len == 7 || len == 9)) {
		value = strtoul(text + 1, &end, 16);
		if (end == text + len) {
			return len == 7 ? THEME_OPAQUE(value) :
			    (value >> 8) | (value << 24);
		}
	}
	return luaL_argerror(L, arg, "color like \"#rrggbb\" expected");
}

static float get_size(lua_State *L, int arg)
{
	double size = get_opt(L, arg, 14);

	luaL_argcheck(L, size >= 4 && size <= 200, arg, "bad size of a text");
	return size;
}

static int get_font(lua_State *L, int arg)
{
	static const char *const names[] = { "sans", "mono", NULL };
	static const int fonts[] = { toaru_font_sans, toaru_font_mono };

	return fonts[luaL_checkoption(L, arg, "sans", names)];
}

/*
 * Windows
 */

static window_t *get_window(lua_State *L)
{
	window_t *w = luaL_checkudata(L, 1, WINDOW);

	if (w->window == NULL)
		luaL_error(L, "the window is closed");
	return w;
}

/** Get size of borders. */
static void get_bounds(window_t *w, struct decor_bounds *bounds)
{
	if (w->widget)
		memset(bounds, 0, sizeof(*bounds));
	else
		decor_get_bounds(w->window, bounds);
}

static void content_size(window_t *w, struct decor_bounds *bounds, int *rw,
    int *rh)
{
	get_bounds(w, bounds);
	*rw = (int) w->window->width - bounds->width;
	*rh = (int) w->window->height - bounds->height;
}

/** open(title, icon, width, height, resizable, widget, floating): create
 * a window
 *
 * A widget lies on the desktop, a floating window looks like it, but it is among
 * other windows.
 */
static int core_window(lua_State *L)
{
	const char *title = luaL_checkstring(L, 1);
	const char *icon = luaL_optstring(L, 2, "applications-generic");
	int width = get_int(L, 3);
	int height = get_int(L, 4);
	struct decor_bounds bounds;
	yutani_window_t *window;
	window_t *w;

	luaL_argcheck(L, width > 0, 3, "bad width");
	luaL_argcheck(L, height > 0, 4, "bad height");

	if (!connect_desktop())
		return luaL_error(L, "there is no desktop");

	w = lua_newuserdatauv(L, sizeof(window_t), 0);
	memset(w, 0, sizeof(*w));
	luaL_setmetatable(L, WINDOW);

	/* Size of borders is not known without a window */
	w->widget = lua_toboolean(L, 6) || lua_toboolean(L, 7);
	if (!w->widget) {
		decor_get_bounds(NULL, &bounds);
		width += bounds.width;
		height += bounds.height;
	}
	if (width > (int) yctx->display_width)
		width = yctx->display_width;
	if (height > (int) yctx->display_height)
		height = yctx->display_height;

	window = yutani_window_create(yctx, width, height);
	if (window == NULL)
		return luaL_error(L, "cannot create a window");
	w->window = window;
	w->ctx = init_graphics_yutani_double_buffer(window);
	w->resizable = lua_toboolean(L, 5);
	w->min_w = w->resizable && width > 200 ? 200 : width;
	w->min_h = w->resizable && height > 120 ? 120 : height;
	if (!w->resizable)
		window->decorator_flags |= DECOR_FLAG_NO_MAXIMIZE;
	/* Above the background and below all other windows */
	if (lua_toboolean(L, 6))
		yutani_set_stack(yctx, window, YUTANI_ZORDER_DESKTOP);

	snprintf(w->title, sizeof(w->title), "%s", title);
	yutani_window_advertise_icon(yctx, window, w->title, (char *) icon);
	yutani_window_move(yctx, window, ((int) yctx->display_width - width) / 2,
	    ((int) yctx->display_height - height) / 2);

	/* Events have only the number */
	lua_rawgetp(L, LUA_REGISTRYINDEX, &windows_key);
	lua_pushvalue(L, -2);
	lua_rawseti(L, -2, window->wid);
	lua_pop(L, 1);
	return 1;
}

static int window_close(lua_State *L)
{
	window_t *w = luaL_checkudata(L, 1, WINDOW);
	yutani_window_t *window = w->window;

	if (window == NULL)
		return 0;
	w->window = NULL;
	w->version++;

	if (lua_rawgetp(L, LUA_REGISTRYINDEX, &windows_key) == LUA_TTABLE) {
		lua_pushnil(L);
		lua_rawseti(L, -2, window->wid);
	}
	yutani_close(yctx, window);
	release_graphics_yutani(w->ctx);
	return 0;
}

static int window_size(lua_State *L)
{
	window_t *w = get_window(L);
	struct decor_bounds bounds;
	int width;
	int height;

	content_size(w, &bounds, &width, &height);
	lua_pushinteger(L, width);
	lua_pushinteger(L, height);
	return 2;
}

static int window_title(lua_State *L)
{
	window_t *w = get_window(L);

	snprintf(w->title, sizeof(w->title), "%s", luaL_checkstring(L, 2));
	yutani_window_advertise(yctx, w->window, w->title);
	return 0;
}

static int window_focus(lua_State *L)
{
	yutani_focus_window(yctx, get_window(L)->window->wid);
	return 0;
}

/** Make a canvas for a part of another one or of a window. */
static void push_canvas(lua_State *L, window_t *w, gfx_context_t *ctx, int x,
    int y, int width, int height)
{
	canvas_t *c = lua_newuserdatauv(L, sizeof(canvas_t), 1);
	int left = x < 0 ? 0 : x;
	int top = y < 0 ? 0 : y;
	int right = x + width < ctx->width ? x + width : ctx->width;
	int bottom = y + height < ctx->height ? y + height : ctx->height;

	memset(c, 0, sizeof(*c));
	luaL_setmetatable(L, CANVAS);
	if (right <= left || bottom <= top) {
		/* Nothing is visible */
		left = top = right = bottom = 0;
	}
	c->window = w;
	c->version = w->version;
	c->x = x - left;
	c->y = y - top;
	c->w = width > 0 ? width : 0;
	c->h = height > 0 ? height : 0;
	c->ctx = init_graphics_subregion(ctx, left, top, right - left,
	    bottom - top);
	if (c->ctx == NULL)
		fail_memory(L);
}

/** Start drawing the window, returns a canvas for its inside. */
static int window_draw(lua_State *L)
{
	window_t *w = get_window(L);
	struct decor_bounds bounds;
	int width;
	int height;

	w->version++;
	content_size(w, &bounds, &width, &height);
	push_canvas(L, w, w->ctx, bounds.left_width, bounds.top_height, width,
	    height);
	/* The canvas needs the window */
	lua_pushvalue(L, 1);
	lua_setiuservalue(L, -2, 1);
	return 1;
}

/** Cut corners of a widget, whatever was drawn there. */
static void round_corners(gfx_context_t *ctx)
{
	const double r = theme_radius_large;

	for (int y = 0; y < r && y < ctx->height; y++) {
		for (int x = 0; x < r && x < ctx->width; x++) {
			double dx = r - x - 0.5;
			double dy = r - y - 0.5;
			double part = r + 0.5 - sqrt(dx * dx + dy * dy);
			int right = ctx->width - 1 - x;
			int bottom = ctx->height - 1 - y;

			if (part >= 1)
				continue;
			if (part < 0)
				part = 0;
			GFX(ctx, x, y) = fade(GFX(ctx, x, y), part * 256);
			GFX(ctx, right, y) = fade(GFX(ctx, right, y), part * 256);
			GFX(ctx, x, bottom) = fade(GFX(ctx, x, bottom),
			    part * 256);
			GFX(ctx, right, bottom) = fade(GFX(ctx, right, bottom),
			    part * 256);
		}
	}
}

/** clear(color, own): draw the inside of a widget, the desktop can be seen through
 * it
 */
static int window_clear(lua_State *L)
{
	window_t *w = get_window(L);
	uint32_t color = core_color(L, 2, THEME_FACE);
	uint32_t pixel;

	if (system_style && !lua_toboolean(L, 3) &&
	    style_find(color & 0xffffff) == NULL) {
		if (check_style)
			report_color(color & 0xffffff, THEME_FACE);
		color = (color & 0xff000000) | THEME_FACE;
	}
	pixel = fade(THEME_OPAQUE(color), color >> 24);

	for (int y = 0; y < w->ctx->height; y++) {
		for (int x = 0; x < w->ctx->width; x++)
			GFX(w->ctx, x, y) = pixel;
	}
	return 0;
}

/** move(x, y) */
static int window_move(lua_State *L)
{
	window_t *w = get_window(L);

	yutani_window_move(yctx, w->window, get_int(L, 2), get_int(L, 3));
	return 0;
}

/** position(): returns x and y, or nothing if it is not known yet */
static int window_position(lua_State *L)
{
	window_t *w = get_window(L);
	int x;
	int y;

	if (!toaru_window_pos(w->window->wid, &x, &y))
		return 0;
	lua_pushinteger(L, x);
	lua_pushinteger(L, y);
	return 2;
}

/** drag(corner): the user moves the window until the button is released, or
 * changes its size
 */
static int window_drag(lua_State *L)
{
	window_t *w = get_window(L);

	if (lua_toboolean(L, 2)) {
		yutani_window_resize_start(yctx, w->window,
		    SCALE_DOWN_RIGHT);
	} else {
		yutani_window_drag_start(yctx, w->window);
	}
	return 0;
}

static void menu_selected(struct MenuEntry *entry)
{
	menu_result = strtol(((struct MenuEntry_Normal *) entry)->action, NULL,
	    10);
}

/** popup(items, x, y): show a menu, event "menu" says which item was selected.
 * Items are tables { text, icon, off } or false for a separator.
 */
static int window_popup(lua_State *L)
{
	window_t *w = get_window(L);
	int x = get_int(L, 3);
	int y = get_int(L, 4);
	static struct MenuList *menu;
	lua_Integer count;

	luaL_checktype(L, 2, LUA_TTABLE);
	count = luaL_len(L, 2);
	if (menu == NULL)
		menu = menu_create();
	else if (menu->window != NULL)
		menu_definitely_close(menu);
	while (menu->entries->length > 0) {
		node_t *node = list_pop(menu->entries);

		menu_free_entry(node->value);
		free(node);
	}
	for (lua_Integer i = 1; i <= count; i++) {
		struct MenuEntry *entry;
		const char *icon;
		char action[24];

		if (lua_rawgeti(L, 2, i) != LUA_TTABLE) {
			menu_insert(menu, menu_create_separator());
			lua_pop(L, 1);
			continue;
		}
		snprintf(action, sizeof(action), "%d", (int) i);
		lua_getfield(L, -1, "text");
		lua_getfield(L, -2, "icon");
		icon = lua_tostring(L, -1);
		entry = menu_create_normal(icon, action,
		    lua_tostring(L, -2) != NULL ? lua_tostring(L, -2) : "",
		    menu_selected);
		lua_getfield(L, -3, "off");
		if (lua_toboolean(L, -1))
			menu_update_enabled(entry, 0);
		menu_insert(menu, entry);
		lua_pop(L, 4);
	}
	menu_window = w->window->wid;
	menu_result = 0;
	menu_show_at(menu, w->window, x, y);
	return 0;
}

/** menus(text): set menus shown by the panel of the desktop, returns false if
 * nobody shows them. Event "panel" says which item was selected.
 */
static int window_menus(lua_State *L)
{
	window_t *w = get_window(L);

	lua_pushboolean(L, toaru_window_set_menu(w->window->wid,
	    luaL_checkstring(L, 2)));
	return 1;
}

/** Show what was drawn. */
static int window_show(lua_State *L)
{
	window_t *w = get_window(L);

	w->version++;
	if (w->widget)
		round_corners(w->ctx);
	else
		render_decorations(w->window, w->ctx, w->title);
	flip(w->ctx);
	if (w->resized) {
		w->resized = false;
		yutani_window_resize_done(yctx, w->window);
	}
	yutani_flip(yctx, w->window);
	return 0;
}

static const luaL_Reg window_methods[] = {
	{ "clear", window_clear },
	{ "move", window_move },
	{ "position", window_position },
	{ "drag", window_drag },
	{ "popup", window_popup },
	{ "menus", window_menus },
	{ "close", window_close },
	{ "size", window_size },
	{ "title", window_title },
	{ "focus", window_focus },
	{ "draw", window_draw },
	{ "show", window_show },
	{ NULL, NULL }
};

/*
 * Drawing
 */

static canvas_t *get_canvas(lua_State *L)
{
	canvas_t *c = luaL_checkudata(L, 1, CANVAS);

	if (c->ctx == NULL || c->window->window == NULL ||
	    c->version != c->window->version) {
		luaL_error(L, "it is possible to draw only while the window is "
		    "being drawn");
	}
	return c;
}

static int canvas_free(lua_State *L)
{
	canvas_t *c = luaL_checkudata(L, 1, CANVAS);

	free(c->ctx);
	c->ctx = NULL;
	return 0;
}

static int canvas_size(lua_State *L)
{
	canvas_t *c = get_canvas(L);

	lua_pushinteger(L, c->w);
	lua_pushinteger(L, c->h);
	return 2;
}

/** part(x, y, w, h): canvas for a rectangle, nothing is drawn outside */
static int canvas_part(lua_State *L)
{
	canvas_t *c = get_canvas(L);

	push_canvas(L, c->window, c->ctx, c->x + get_int(L, 2),
	    c->y + get_int(L, 3), get_int(L, 4), get_int(L, 5));
	((canvas_t *) lua_touserdata(L, -1))->own_colors = c->own_colors;
	lua_getiuservalue(L, 1, 1);
	lua_setiuservalue(L, -2, 1);
	return 1;
}

/** own_colors(): do not replace colors on this canvas by those of the system */
static int canvas_own_colors(lua_State *L)
{
	get_canvas(L)->own_colors = true;
	return 0;
}

/** Tell the author of a program about a color which is not from the theme. */
static void report_color(uint32_t color, uint32_t used)
{
	static uint32_t reported[16];
	static size_t count;

	for (size_t i = 0; i < count; i++) {
		if (reported[i] == color)
			return;
	}
	if (count == sizeof(reported) / sizeof(reported[0]))
		return;
	reported[count++] = color;
	printf("[Style] color 0x%06" PRIx32 " is not from the system theme, "
	    "ui.colors.%s was used instead of it\n", color,
	    style_find(used));
}

/** Get a color for drawing.
 *
 * Programs look like the rest of the system: colors which they have invented
 * are replaced by those of the theme with the same purpose.
 *
 * @param L Lua
 * @param c Canvas
 * @param arg Argument with the color
 * @param def Color if there is no argument
 * @param use What is drawn
 * @param w Width of a filled area, zero if it is not known
 * @param h Height of a filled area
 */
static uint32_t draw_color(lua_State *L, canvas_t *c, int arg, uint32_t def,
    style_use_t use, double w, double h)
{
	uint32_t color = core_color(L, arg, def);
	uint32_t rgb = color & 0xffffff;
	uint32_t result;
	style_size_t size = style_part;

	if (!system_style || c->own_colors || style_find(rgb) != NULL)
		return color;
	if (use == style_fill && w >= c->window->ctx->width * 0.7 && h >= 24) {
		size = h >= c->window->ctx->height * 0.6 &&
		    color >> 24 > 0xc0 ? style_window : style_wide;
	}
	result = style_replace(rgb, use, size, w, h,
	    &c->window->design);
	if (result == rgb)
		return color;
	if (check_style)
		report_color(rgb, result);
	return result | (color & 0xff000000);
}

/** Make sure that a text can be read where it is.
 *
 * @param L Lua
 * @param c Canvas
 * @param arg Argument with the color
 * @param x Horizontal position
 * @param y Vertical position, in the middle of the line
 * @param color Color of the text
 */
static uint32_t readable_color(lua_State *L, canvas_t *c, int arg, int x, int y,
    uint32_t color)
{
	uint32_t wanted = core_color(L, arg, THEME_TEXT);

	if (!system_style || c->own_colors || x < 0 || y < 0 ||
	    x >= c->ctx->width || y >= c->ctx->height)
		return color;
	/* Colors of the theme can be less visible on purpose */
	return style_readable(color, GFX(c->ctx, x, y), wanted == color ? 48 : 90);
}

/** Blend a color with a pixel. */
static uint32_t blend(uint32_t to, uint32_t color)
{
	if (to >> 24 != 0xff) {
		/* Widgets can be transparent, alpha is already in colors */
		return alpha_blend_rgba(to, fade(THEME_OPAQUE(color),
		    color >> 24));
	}

	uint32_t a = color >> 24;
	uint32_t res = 0;

	for (int shift = 0; shift < 24; shift += 8) {
		uint32_t from = (to >> shift) & 0xff;
		uint32_t part = (color >> shift) & 0xff;

		res |= ((from * (255 - a) + part * a + 127) / 255) << shift;
	}
	return 0xff000000 | res;
}

/** rect(x, y, w, h, color): fill a rectangle */
static int canvas_rect(lua_State *L)
{
	canvas_t *c = get_canvas(L);
	int left = c->x + get_int(L, 2);
	int top = c->y + get_int(L, 3);
	int right = left + get_int(L, 4);
	int bottom = top + get_int(L, 5);
	uint32_t color = draw_color(L, c, 6, THEME_TEXT, style_fill,
	    right - left, bottom - top);

	if (left < 0)
		left = 0;
	if (top < 0)
		top = 0;
	if (right > c->ctx->width)
		right = c->ctx->width;
	if (bottom > c->ctx->height)
		bottom = c->ctx->height;
	for (int y = top; y < bottom; y++) {
		uint32_t *row = &GFX(c->ctx, 0, y);

		for (int x = left; x < right; x++) {
			row[x] = color >> 24 == 0xff ? color :
			    blend(row[x], color);
		}
	}
	return 0;
}

/** Vector drawing in progress */
typedef struct {
	vgfx_context_t *ctx;
	vgfx_path_t *path;
} vector_t;

static vgfx_fix_t fix(double value)
{
	return value * VGFX_FIX(1);
}

static void vector_begin(lua_State *L, canvas_t *c, vector_t *v)
{
	vgfx_surface_t surface = {
		(uint32_t *) c->ctx->backbuffer, c->ctx->width, c->ctx->height,
		c->ctx->stride / 4
	};

	if (vgfx_bitmap_context_create(&surface, NULL, &v->ctx) != EOK)
		fail_memory(L);
	if (vgfx_path_create(&v->path) != EOK) {
		vgfx_context_destroy(v->ctx);
		fail_memory(L);
	}
	vgfx_translate(v->ctx, VGFX_FIX(c->x), VGFX_FIX(c->y));
}

static void vector_end(vector_t *v)
{
	vgfx_path_destroy(v->path);
	vgfx_context_destroy(v->ctx);
}

static void vector_stroke(vector_t *v, double width, uint32_t color)
{
	vgfx_stroke_style_t style;

	vgfx_stroke_style_init(&style);
	style.width = fix(width);
	style.cap = vgfx_cap_round;
	style.join = vgfx_join_round;
	(void) vgfx_set_stroke_style(v->ctx, &style);
	vgfx_set_stroke_color(v->ctx, color);
	(void) vgfx_stroke(v->ctx, v->path);
}

static double get_width(lua_State *L, int arg)
{
	double width = get_opt(L, arg, 1);

	luaL_argcheck(L, width > 0, arg, "bad width of a line");
	return width;
}

/** box(x, y, w, h, radius, color, bottom): fill with round corners */
static int canvas_box(lua_State *L)
{
	canvas_t *c = get_canvas(L);
	double x = c->x + get_pos(L, 2);
	double y = c->y + get_pos(L, 3);
	double w = get_pos(L, 4);
	double h = get_pos(L, 5);
	double r = get_pos(L, 6);
	uint32_t top = draw_color(L, c, 7, THEME_TEXT, style_fill, w, h);
	uint32_t bottom = lua_isnoneornil(L, 8) ? top :
	    draw_color(L, c, 8, 0, style_fill, w, h);

	if (c->ctx->width > 0)
		toaru_vec_box(c->ctx, x, y, w, h, r < 0 ? 0 : r, top, bottom);
	return 0;
}

/** frame(x, y, w, h, radius, color, width): outline of a box */
static int canvas_frame(lua_State *L)
{
	canvas_t *c = get_canvas(L);
	double x = c->x + get_pos(L, 2);
	double y = c->y + get_pos(L, 3);
	double w = get_pos(L, 4);
	double h = get_pos(L, 5);
	double r = get_pos(L, 6);
	uint32_t color = draw_color(L, c, 7, THEME_TEXT, style_line, 0, 0);
	double width = get_width(L, 8);

	/* The line is inside of the rectangle */
	if (c->ctx->width > 0) {
		toaru_vec_outline(c->ctx, x + width / 2, y + width / 2,
		    w - width, h - width, r < 0 ? 0 : r, width, color);
	}
	return 0;
}

/** line(x1, y1, x2, y2, color, width) */
static int canvas_line(lua_State *L)
{
	canvas_t *c = get_canvas(L);
	double x1 = get_pos(L, 2);
	double y1 = get_pos(L, 3);
	double x2 = get_pos(L, 4);
	double y2 = get_pos(L, 5);
	uint32_t color = draw_color(L, c, 6, THEME_TEXT, style_line, 0, 0);
	double width = get_width(L, 7);
	vector_t v;

	if (c->ctx->width == 0)
		return 0;
	vector_begin(L, c, &v);
	(void) vgfx_path_move_to(v.path, fix(x1), fix(y1));
	(void) vgfx_path_line_to(v.path, fix(x2), fix(y2));
	vector_stroke(&v, width, color);
	vector_end(&v);
	return 0;
}

/** Draw points from a table { x1, y1, x2, y2, ... }. */
static int draw_points(lua_State *L, bool fill)
{
	canvas_t *c = get_canvas(L);
	uint32_t color = draw_color(L, c, 3, THEME_TEXT,
	    fill ? style_fill : style_line, 0, 0);
	double width = fill ? 1 : get_width(L, 4);
	lua_Integer count;
	vector_t v;
	bool ok = true;

	luaL_checktype(L, 2, LUA_TTABLE);
	count = luaL_len(L, 2) / 2;
	if (count < 2 || c->ctx->width == 0)
		return 0;
	/* Errors cannot be raised later */
	for (lua_Integer i = 1; i <= 2 * count; i++) {
		ok &= lua_rawgeti(L, 2, i) == LUA_TNUMBER;
		lua_pop(L, 1);
	}
	luaL_argcheck(L, ok, 2, "numbers expected");

	vector_begin(L, c, &v);
	for (lua_Integer i = 0; i < count; i++) {
		double pos[2];

		for (int j = 0; j < 2; j++) {
			lua_rawgeti(L, 2, 2 * i + j + 1);
			pos[j] = get_pos(L, -1);
			lua_pop(L, 1);
		}
		if (i == 0)
			(void) vgfx_path_move_to(v.path, fix(pos[0]), fix(pos[1]));
		else
			(void) vgfx_path_line_to(v.path, fix(pos[0]), fix(pos[1]));
	}
	if (fill) {
		(void) vgfx_path_close(v.path);
		vgfx_set_fill_color(v.ctx, color);
		(void) vgfx_fill(v.ctx, v.path, vgfx_fill_nonzero);
	} else {
		vector_stroke(&v, width, color);
	}
	vector_end(&v);
	return 0;
}

/** polygon(points, color): fill a polygon */
static int canvas_polygon(lua_State *L)
{
	return draw_points(L, true);
}

/** lines(points, color, width): draw a line through all points */
static int canvas_lines(lua_State *L)
{
	return draw_points(L, false);
}

/** circle(x, y, radius, color, width): fill it, or draw its outline if there
 * is a width
 */
static int canvas_circle(lua_State *L)
{
	canvas_t *c = get_canvas(L);
	double x = get_pos(L, 2);
	double y = get_pos(L, 3);
	double r = get_pos(L, 4);
	uint32_t color = draw_color(L, c, 5, THEME_TEXT,
	    lua_isnoneornil(L, 6) ? style_fill : style_line, 2 * r, 2 * r);
	double width = get_width(L, 6);
	vector_t v;

	if (c->ctx->width == 0 || r <= 0)
		return 0;
	vector_begin(L, c, &v);
	(void) vgfx_path_ellipse(v.path, fix(x), fix(y), fix(r), fix(r));
	if (lua_isnoneornil(L, 6)) {
		vgfx_set_fill_color(v.ctx, color);
		(void) vgfx_fill(v.ctx, v.path, vgfx_fill_nonzero);
	} else {
		vector_stroke(&v, width, color);
	}
	vector_end(&v);
	return 0;
}

/** text(x, y, text, color, size, font, width): y is the top of the line, text
 * is shortened to the width. Returns the position after it.
 */
static int canvas_text(lua_State *L)
{
	canvas_t *c = get_canvas(L);
	int x = c->x + get_int(L, 2);
	int y = c->y + get_int(L, 3);
	size_t len;
	const char *text = luaL_checklstring(L, 4, &len);
	uint32_t color = draw_color(L, c, 5, THEME_TEXT, style_text, 0, 0);
	float size = get_size(L, 6);
	int font = get_font(L, 7);
	int width = get_opt(L, 8, 0);

	color = readable_color(L, c, 5, x, y + size / 2, color);
	/* The base line */
	y += size * 0.95f + 0.5f;
	if (width > 0) {
		toaru_text_draw_fit(c->ctx, font, size, x, y, width, text,
		    color);
		x += width;
	} else {
		x = toaru_text_draw(c->ctx, font, size, x, y, text, len, color);
	}
	lua_pushinteger(L, x - c->x);
	return 1;
}

/** icon(name, x, y, size, color): returns false if there is no such icon */
static int canvas_icon(lua_State *L)
{
	canvas_t *c = get_canvas(L);
	const char *name = luaL_checkstring(L, 2);
	double x = c->x + get_pos(L, 3);
	double y = c->y + get_pos(L, 4);
	double size = get_opt(L, 5, 24);
	uint32_t color = lua_isnoneornil(L, 6) ? 0 : draw_color(L, c, 6, 0,
	    style_text, 0, 0);

	luaL_argcheck(L, size > 0, 5, "bad size");
	if (color != 0)
		color = readable_color(L, c, 6, x + 1, y + 1, color);
	lua_pushboolean(L, c->ctx->width > 0 &&
	    toaru_vec_icon(c->ctx, name, x, y, size, color));
	return 1;
}

/** image(image, x, y, w, h) */
static int canvas_image(lua_State *L)
{
	canvas_t *c = get_canvas(L);
	core_image_t *image = luaL_checkudata(L, 2, CORE_IMAGE);
	int x = c->x + get_int(L, 3);
	int y = c->y + get_int(L, 4);
	int w = get_opt(L, 5, image->sprite.width);
	int h = get_opt(L, 6, image->sprite.height);

	if (w <= 0 || h <= 0 || c->ctx->width == 0)
		return 0;
	if (w == image->sprite.width && h == image->sprite.height)
		draw_sprite(c->ctx, &image->sprite, x, y);
	else
		draw_sprite_scaled(c->ctx, &image->sprite, x, y, w, h);
	return 0;
}

static const luaL_Reg canvas_methods[] = {
	{ "own_colors", canvas_own_colors },
	{ "size", canvas_size },
	{ "part", canvas_part },
	{ "rect", canvas_rect },
	{ "box", canvas_box },
	{ "frame", canvas_frame },
	{ "line", canvas_line },
	{ "lines", canvas_lines },
	{ "polygon", canvas_polygon },
	{ "circle", canvas_circle },
	{ "text", canvas_text },
	{ "icon", canvas_icon },
	{ "image", canvas_image },
	{ NULL, NULL }
};

/*
 * Images
 */

/** load_image(path): returns the image or nil and a message */
static int core_image(lua_State *L)
{
	const char *path = luaL_checkstring(L, 1);
	core_image_t *image = lua_newuserdatauv(L, sizeof(core_image_t), 0);

	memset(image, 0, sizeof(*image));
	luaL_setmetatable(L, CORE_IMAGE);
	if (!toaru_file_exists(path) || load_sprite(&image->sprite, path) != 0 ||
	    image->sprite.bitmap == NULL || image->sprite.width > max_image ||
	    image->sprite.height > max_image) {
		luaL_pushfail(L);
		lua_pushfstring(L, "cannot load %s", path);
		return 2;
	}
	return 1;
}

static int image_free(lua_State *L)
{
	core_image_t *image = luaL_checkudata(L, 1, CORE_IMAGE);

	free(image->sprite.bitmap);
	image->sprite.bitmap = NULL;
	return 0;
}

static int image_size(lua_State *L)
{
	core_image_t *image = luaL_checkudata(L, 1, CORE_IMAGE);

	lua_pushinteger(L, image->sprite.width);
	lua_pushinteger(L, image->sprite.height);
	return 2;
}

static const luaL_Reg image_methods[] = {
	{ "size", image_size },
	{ NULL, NULL }
};

/*
 * Events
 */

static void set_int(lua_State *L, const char *name, lua_Integer value)
{
	lua_pushinteger(L, value);
	lua_setfield(L, -2, name);
}

static void set_bool(lua_State *L, const char *name, bool value)
{
	lua_pushboolean(L, value);
	lua_setfield(L, -2, name);
}

static void set_text(lua_State *L, const char *name, const char *value)
{
	lua_pushstring(L, value);
	lua_setfield(L, -2, name);
}

static void set_modifiers(lua_State *L, unsigned mods)
{
	set_bool(L, "ctrl", mods & (KEY_MOD_LEFT_CTRL | KEY_MOD_RIGHT_CTRL));
	set_bool(L, "shift", mods & (KEY_MOD_LEFT_SHIFT | KEY_MOD_RIGHT_SHIFT));
	set_bool(L, "alt", mods & (KEY_MOD_LEFT_ALT | KEY_MOD_RIGHT_ALT));
}

/** Start an event.
 *
 * @return The window, NULL if it does not exist any more
 */
static window_t *start_event(lua_State *L, const char *type, yutani_wid_t wid)
{
	window_t *w;

	lua_rawgetp(L, LUA_REGISTRYINDEX, &windows_key);
	lua_rawgeti(L, -1, wid);
	lua_remove(L, -2);
	w = luaL_testudata(L, -1, WINDOW);
	if (w == NULL || w->window == NULL) {
		lua_pop(L, 1);
		return NULL;
	}
	lua_createtable(L, 0, 10);
	lua_insert(L, -2);
	lua_setfield(L, -2, "window");
	set_text(L, "type", type);
	return w;
}

static void set_key(lua_State *L, const key_event_t *event)
{
	static const struct {
		unsigned code;
		const char *name;
	} names[] = {
		{ '\n', "enter" }, { KEY_NUM_ENTER, "enter" },
		{ '\t', "tab" }, { ' ', "space" }, { KEY_ESCAPE, "escape" },
		{ KEY_BACKSPACE, "backspace" }, { KEY_DEL, "delete" },
		{ KEY_ARROW_UP, "up" }, { KEY_ARROW_DOWN, "down" },
		{ KEY_ARROW_LEFT, "left" }, { KEY_ARROW_RIGHT, "right" },
		{ KEY_HOME, "home" }, { KEY_END, "end" },
		{ KEY_PAGE_UP, "pageup" }, { KEY_PAGE_DOWN, "pagedown" },
		{ KEY_INSERT, "insert" }
	};
	unsigned code = event->keycode;
	unsigned c = event->key;
	char text[8];

	set_modifiers(L, event->modifiers);
	for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
		if (names[i].code == code)
			set_text(L, "key", names[i].name);
	}
	if (code >= KEY_F1 && code <= KEY_F12) {
		snprintf(text, sizeof(text), "f%d", code - KEY_F1 + 1);
		set_text(L, "key", text);
	} else if (code >= 1 && code <= 26 && code != '\n' && code != '\t' &&
	    code != KEY_BACKSPACE) {
		/* Letters with Ctrl may come as control characters */
		text[0] = 'a' + code - 1;
		text[1] = '\0';
		set_text(L, "key", text);
	} else if (code > ' ' && code < 0x7f) {
		text[0] = code >= 'A' && code <= 'Z' ? code - 'A' + 'a' : code;
		text[1] = '\0';
		set_text(L, "key", text);
	}

	/* The character is in Latin 1 */
	if (c >= ' ' && c != 0x7f && (event->modifiers & (KEY_MOD_LEFT_CTRL |
	    KEY_MOD_RIGHT_CTRL | KEY_MOD_LEFT_ALT)) == 0) {
		text[0] = c < 0x80 ? c : 0xc0 | (c >> 6);
		text[1] = c < 0x80 ? '\0' : 0x80 | (c & 0x3f);
		text[2] = '\0';
		set_text(L, "text", text);
	}
}

static bool push_mouse(lua_State *L, yutani_msg_t *m)
{
	static const char *const kinds[] = {
		[YUTANI_MOUSE_EVENT_CLICK] = "click",
		[YUTANI_MOUSE_EVENT_DRAG] = "drag",
		[YUTANI_MOUSE_EVENT_RAISE] = "up",
		[YUTANI_MOUSE_EVENT_DOWN] = "down",
		[YUTANI_MOUSE_EVENT_MOVE] = "move",
		[YUTANI_MOUSE_EVENT_LEAVE] = "leave",
		[YUTANI_MOUSE_EVENT_ENTER] = "move"
	};
	struct yutani_msg_window_mouse_event *me = (void *) m->data;
	struct decor_bounds bounds;
	int result = decor_handle_event(yctx, m);
	window_t *w;

	if (me->command >= sizeof(kinds) / sizeof(kinds[0]))
		return false;
	w = start_event(L, result == DECOR_CLOSE ? "close" :
	    result != 0 ? "redraw" : "mouse", me->wid);
	if (w == NULL)
		return false;
	if (result != 0)
		return true;

	get_bounds(w, &bounds);
	set_text(L, "kind", kinds[me->command]);
	set_int(L, "x", me->new_x - bounds.left_width);
	set_int(L, "y", me->new_y - bounds.top_height);
	set_bool(L, "left", me->buttons & YUTANI_MOUSE_BUTTON_LEFT);
	set_bool(L, "right", me->buttons & YUTANI_MOUSE_BUTTON_RIGHT);
	set_bool(L, "middle", me->buttons & YUTANI_MOUSE_BUTTON_MIDDLE);
	if (me->buttons & (YUTANI_MOUSE_SCROLL_UP | YUTANI_MOUSE_SCROLL_DOWN)) {
		set_int(L, "scroll", me->buttons & YUTANI_MOUSE_SCROLL_UP ?
		    -1 : 1);
	}
	set_modifiers(L, me->modifiers);
	return true;
}

static bool push_resize(lua_State *L, struct yutani_msg_window_resize *wr)
{
	window_t *w = start_event(L, "resize", wr->wid);
	int width;
	int height;

	if (w == NULL)
		return false;
	width = w->resizable && (int) wr->width > w->min_w ? (int) wr->width :
	    w->min_w;
	height = w->resizable && (int) wr->height > w->min_h ?
	    (int) wr->height : w->min_h;

	w->version++;
	yutani_window_resize_accept(yctx, w->window, width, height);
	reinit_graphics_yutani(w->ctx, w->window);
	w->resized = true;
	return true;
}

/** Convert a message to an event.
 *
 * @return @c false if it is not interesting, nothing is pushed
 */
static bool push_event(lua_State *L, yutani_msg_t *m)
{
	window_t *w;

	switch (m->type) {
	case YUTANI_MSG_KEY_EVENT: {
		struct yutani_msg_key_event *ke = (void *) m->data;

		if (ke->event.action != KEY_ACTION_DOWN ||
		    start_event(L, "key", ke->wid) == NULL)
			return false;
		set_key(L, &ke->event);
		return true;
	}
	case YUTANI_MSG_WINDOW_FOCUS_CHANGE: {
		struct yutani_msg_window_focus_change *wf = (void *) m->data;

		w = start_event(L, "focus", wf->wid);
		if (w == NULL)
			return false;
		w->window->focused = wf->focused;
		set_bool(L, "focused", wf->focused);
		return true;
	}
	case YUTANI_MSG_WINDOW_MOUSE_EVENT:
		return push_mouse(L, m);
	case YUTANI_MSG_RESIZE_OFFER:
		return push_resize(L, (void *) m->data);
	case YUTANI_MSG_WINDOW_CLOSE: {
		struct yutani_msg_window_close *wc = (void *) m->data;

		return start_event(L, "close", wc->wid) != NULL;
	}
	case YUTANI_MSG_WINDOW_MENU: {
		struct yutani_msg_window_menu *wm = (void *) m->data;

		if (start_event(L, "panel", wm->wid) == NULL)
			return false;
		set_int(L, "item", wm->item);
		return true;
	}
	default:
		return false;
	}
}

/** wait(seconds): wait for an event, returns a table or nil after that time */
static int core_wait(lua_State *L)
{
	double left = luaL_checknumber(L, 1) * 1000;
	int ms = left > 0 ? (left < 1000000 ? (int) ceil(left) : 1000000) : 0;
	yutani_msg_t *m;
	bool found = false;

	if (yctx == NULL) {
		fibril_usleep((usec_t) ms * 1000);
		return 0;
	}
	if (ms > 0)
		(void) toaru_wait(ms);
	while (!found && (m = yutani_poll_async(yctx)) != NULL) {
		if (menu_window != 0)
			(void) menu_process_event(yctx, m);
		if (menu_result != 0) {
			if (start_event(L, "menu", menu_window) != NULL) {
				set_int(L, "item", menu_result);
				found = true;
			}
			menu_result = 0;
			menu_window = 0;
		}
		/* Both events are needed */
		if (!found)
			found = push_event(L, m);
		free(m);
	}
	return found ? 1 : 0;
}

/*
 * Other functions
 */

/** text_width(text, size, font) */
static int core_text_width(lua_State *L)
{
	size_t len;
	const char *text = luaL_checklstring(L, 1, &len);
	float size = get_size(L, 2);

	lua_pushinteger(L, toaru_text_width(get_font(L, 3), size, text, len));
	return 1;
}

/** clipboard(text): put a text there, or get it if there is no argument */
static int core_clipboard(lua_State *L)
{
	char *text = NULL;

	if (!lua_isnoneornil(L, 1)) {
		(void) clipboard_put_str(luaL_checkstring(L, 1));
		return 0;
	}
	if (clipboard_get_str(&text) != EOK || text == NULL)
		return 0;
	lua_pushstring(L, text);
	free(text);
	return 1;
}

/** run(command): start a program and do not wait for it */
static int core_run(lua_State *L)
{
	lua_pushboolean(L, toaru_run(luaL_checkstring(L, 1)) == 0);
	return 1;
}

/** time(): seconds since the system was started */
static int core_time(lua_State *L)
{
	struct timespec now;

	getuptime(&now);
	lua_pushnumber(L, now.tv_sec + now.tv_nsec / 1e9);
	return 1;
}

/** theme(colors): put colors of the current theme to the table.
 *
 * It returns a number that changes with the theme and whether it is light.
 * Without the table it returns only the number.
 */
static int core_theme(lua_State *L)
{
	/* The theme is known after the program connects to the desktop */
	(void) connect_desktop();

	if (!lua_isnoneornil(L, 1)) {
		luaL_checktype(L, 1, LUA_TTABLE);
		lua_settop(L, 1);
		style_remember();
		for (size_t i = 0; style_name(i) != NULL; i++) {
			set_int(L, style_name(i),
			    style_value(&theme_current, i));
		}
	}
	lua_pushinteger(L, theme_version);
	lua_pushboolean(L, theme_is_light());
	return 2;
}

/** style(system, check): replace colors which are not from the theme, and print
 * which they were
 */
static int core_style(lua_State *L)
{
	system_style = lua_toboolean(L, 1);
	check_style = lua_toboolean(L, 2);
	return 0;
}

/** screen(): returns its width and height */
static int core_screen(lua_State *L)
{
	if (!connect_desktop())
		return 0;
	lua_pushinteger(L, yctx->display_width);
	lua_pushinteger(L, yctx->display_height);
	return 2;
}

static const luaL_Reg core_functions[] = {
	{ "screen", core_screen },
	{ "style", core_style },
	{ "theme", core_theme },
	{ "open", core_window },
	{ "wait", core_wait },
	{ "load_image", core_image },
	{ "text_width", core_text_width },
	{ "clipboard", core_clipboard },
	{ "run", core_run },
	{ "time", core_time },
	{ NULL, NULL }
};

static void add_class(lua_State *L, const char *name, const luaL_Reg *methods,
    lua_CFunction free_object)
{
	luaL_newmetatable(L, name);
	lua_newtable(L);
	luaL_setfuncs(L, methods, 0);
	lua_setfield(L, -2, "__index");
	lua_pushcfunction(L, free_object);
	lua_setfield(L, -2, "__gc");
	lua_pop(L, 1);
}

/** Create the module. */
int core_open(lua_State *L)
{
	add_class(L, WINDOW, window_methods, window_close);
	add_class(L, CANVAS, canvas_methods, canvas_free);
	add_class(L, CORE_IMAGE, image_methods, image_free);

	/* The table does not keep windows alive */
	lua_newtable(L);
	lua_createtable(L, 0, 1);
	set_text(L, "__mode", "v");
	lua_setmetatable(L, -2);
	lua_rawsetp(L, LUA_REGISTRYINDEX, &windows_key);

	luaL_newlib(L, core_functions);
	system_add(L);
	return 1;
}

/** @}
 */
