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
 * @file Documents and printing for Lua
 *
 * Module helenos.print in print.lua is made from this. A story is contents
 * which is divided to pages by itself, a document has pages drawn by the
 * program.
 */

#include <doc/doc.h>
#include <doc/story.h>
#include <errno.h>
#include <lauxlib.h>
#include <lua.h>
#include <print/dialog.h>
#include <print/file.h>
#include <print/print.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include <str_error.h>
#include <vgfx/context.h>
#include <vgfx/fix.h>
#include <vgfx/font.h>
#include <vgfx/path.h>
#include <vgfx/record.h>
#include <vgfx/stroke.h>
#include "core.h"

#define STORY "helenos.story"
#define DOC   "helenos.document"
#define PAGE  "helenos.page"

/** Color of text and lines if there is no other */
#define INK 0x202327

enum {
	/** Greater positions are never on paper */
	max_position = 20000
};

typedef struct {
	doc_story_t *story;
} story_t;

typedef struct {
	doc_t *doc;
} document_t;

/** Something to which it is possible to draw */
typedef struct {
	/** NULL when it is finished */
	vgfx_context_t *ctx;
	/** Drawing for a story or NULL for a page of a document */
	vgfx_record_t *record;
	double width;
	double height;
} page_t;

/** Return nil and description of an error. */
static int push_error(lua_State *L, errno_t rc)
{
	luaL_pushfail(L);
	switch (rc) {
	case ENOENT:
		lua_pushstring(L, "there is no such file or printer");
		break;
	case ENOTSUP:
		lua_pushstring(L, "this kind is not supported");
		break;
	case EBUSY:
		lua_pushstring(L, "it cannot be done in this state");
		break;
	case EINVAL:
		lua_pushstring(L, "some of the values are not valid");
		break;
	default:
		lua_pushstring(L, str_error(rc));
	}
	return 2;
}

/** Raise an error if something has failed. */
static void check(lua_State *L, errno_t rc)
{
	if (rc != EOK)
		luaL_error(L, rc == EINVAL ? "a value is not valid" : "%s",
		    str_error(rc));
}

static double get_num(lua_State *L, int arg, double def)
{
	double v = luaL_optnumber(L, arg, def);

	/* False for NaN too */
	luaL_argcheck(L, v > -max_position && v < max_position, arg,
	    "the number is too large");
	return v;
}

static vgfx_fix_t get_fix(lua_State *L, int arg, double def)
{
	return get_num(L, arg, def) * vgfx_fix_one;
}

static vgfx_fix_t field_fix(lua_State *L, int table, const char *name,
    double def)
{
	vgfx_fix_t v;

	lua_getfield(L, table, name);
	v = get_fix(L, lua_gettop(L), def);
	lua_pop(L, 1);
	return v;
}

static lua_Integer field_int(lua_State *L, int table, const char *name,
    lua_Integer def)
{
	lua_Integer v;

	lua_getfield(L, table, name);
	v = luaL_optinteger(L, -1, def);
	lua_pop(L, 1);
	return v;
}

static bool field_bool(lua_State *L, int table, const char *name)
{
	bool v;

	lua_getfield(L, table, name);
	v = lua_toboolean(L, -1);
	lua_pop(L, 1);
	return v;
}

/** Get text from a table, the table must keep it. */
static const char *field_str(lua_State *L, int table, const char *name)
{
	const char *v;

	lua_getfield(L, table, name);
	v = luaL_optstring(L, -1, NULL);
	lua_pop(L, 1);
	return v;
}

static uint32_t field_color(lua_State *L, int table, const char *name,
    uint32_t def)
{
	uint32_t v;

	lua_getfield(L, table, name);
	v = lua_isnoneornil(L, -1) && def == 0 ? 0 :
	    core_color(L, lua_gettop(L), def);
	lua_pop(L, 1);
	return v;
}

static int get_name(lua_State *L, int arg, const char *def,
    const char *const names[])
{
	return luaL_checkoption(L, arg, def, names);
}

static const char *const font_names[] = { "sans", "bold", "mono", NULL };
static const char *const align_names[] = {
	"left", "center", "right", "justify", NULL
};

static int field_name(lua_State *L, int table, const char *name,
    const char *def, const char *const names[])
{
	int v;

	lua_getfield(L, table, name);
	v = get_name(L, lua_gettop(L), def, names);
	lua_pop(L, 1);
	return v;
}

/** Allocate memory that is freed together with the call. */
static void *temp(lua_State *L, size_t count, size_t size)
{
	void *p;

	luaL_checkstack(L, 4, "too many values");
	p = lua_newuserdatauv(L, count * size + 1, 0);
	memset(p, 0, count * size + 1);
	return p;
}

/*
 * Drawing
 */

static page_t *get_page(lua_State *L)
{
	page_t *page = luaL_checkudata(L, 1, PAGE);

	if (page->ctx == NULL)
		luaL_error(L, "the page was already finished");
	return page;
}

static int page_free(lua_State *L)
{
	page_t *page = luaL_checkudata(L, 1, PAGE);

	page->ctx = NULL;
	vgfx_record_destroy(page->record);
	page->record = NULL;
	return 0;
}

static int page_size(lua_State *L)
{
	page_t *page = get_page(L);

	lua_pushnumber(L, page->width);
	lua_pushnumber(L, page->height);
	return 2;
}

/** Fill or draw a path and destroy it. */
static int paint(lua_State *L, page_t *page, vgfx_path_t *path, errno_t rc,
    uint32_t color, double width)
{
	vgfx_stroke_style_t style;

	if (rc == EOK && width <= 0) {
		vgfx_set_fill_color(page->ctx, color);
		rc = vgfx_fill(page->ctx, path, vgfx_fill_nonzero);
	} else if (rc == EOK) {
		vgfx_stroke_style_init(&style);
		style.width = width * vgfx_fix_one;
		style.join = vgfx_join_round;
		rc = vgfx_set_stroke_style(page->ctx, &style);
		vgfx_set_stroke_color(page->ctx, color);
		if (rc == EOK)
			rc = vgfx_stroke(page->ctx, path);
	}
	vgfx_path_destroy(path);
	check(L, rc);
	return 0;
}

static vgfx_path_t *new_path(lua_State *L)
{
	vgfx_path_t *path;

	check(L, vgfx_path_create(&path));
	return path;
}

/** text(x, y, text, size, color, font, align, width): y is the top of the line.
 * Returns width of the text.
 */
static int page_text(lua_State *L)
{
	page_t *page = get_page(L);
	vgfx_fix_t x = get_fix(L, 2, 0);
	vgfx_fix_t y = get_fix(L, 3, 0);
	const char *str = luaL_checkstring(L, 4);
	vgfx_fix_t size = get_fix(L, 5, 11);
	uint32_t color = core_color(L, 6, INK);
	int font = get_name(L, 7, "sans", font_names);
	int align = get_name(L, 8, "left", align_names);
	vgfx_fix_t width = get_fix(L, 9, 0);
	vgfx_run_t run = { .size = size };
	vgfx_glyph_t *glyphs;
	vgfx_fix_t w;
	errno_t rc;

	luaL_argcheck(L, size > 0, 5, "bad size of a text");
	check(L, doc_font_get((doc_font_t) font, &run.font));
	check(L, vgfx_font_map_str(run.font, str, strlen(str), &glyphs,
	    &run.count));
	w = vgfx_glyphs_width(glyphs, run.count, size);
	if (align == doc_center)
		x += (width - w) / 2;
	else if (align == doc_right)
		x += width - w;
	run.glyphs = glyphs;
	run.pos.x = x;
	run.pos.y = y + (int64_t) size * 93 / 100;
	vgfx_set_fill_color(page->ctx, color);
	rc = vgfx_draw_glyphs(page->ctx, &run);
	free(glyphs);
	check(L, rc);
	lua_pushnumber(L, (double) w / vgfx_fix_one);
	return 1;
}

/** line(x1, y1, x2, y2, color, width) */
static int page_line(lua_State *L)
{
	page_t *page = get_page(L);
	vgfx_fix_t p[4];
	uint32_t color = core_color(L, 6, INK);
	double width = get_num(L, 7, 1);
	vgfx_path_t *path;
	errno_t rc;

	for (int i = 0; i < 4; i++)
		p[i] = get_fix(L, 2 + i, 0);
	luaL_argcheck(L, width > 0, 7, "bad width of a line");
	path = new_path(L);
	rc = vgfx_path_move_to(path, p[0], p[1]);
	if (rc == EOK)
		rc = vgfx_path_line_to(path, p[2], p[3]);
	return paint(L, page, path, rc, color, width);
}

/** rect(x, y, w, h, color): fill */
static int page_rect(lua_State *L)
{
	page_t *page = get_page(L);
	vgfx_fix_t p[4];
	uint32_t color = core_color(L, 6, INK);
	vgfx_path_t *path;

	for (int i = 0; i < 4; i++)
		p[i] = get_fix(L, 2 + i, 0);
	path = new_path(L);
	return paint(L, page, path, vgfx_path_rect(path, p[0], p[1], p[2],
	    p[3]), color, 0);
}

/** box(x, y, w, h, radius, color): fill with round corners
 * frame(x, y, w, h, radius, color, width): its outline
 */
static int draw_box(lua_State *L, bool fill)
{
	page_t *page = get_page(L);
	vgfx_fix_t p[5];
	uint32_t color = core_color(L, 7, INK);
	double width = fill ? 0 : get_num(L, 8, 1);
	vgfx_path_t *path;

	for (int i = 0; i < 5; i++)
		p[i] = get_fix(L, 2 + i, 0);
	luaL_argcheck(L, fill || width > 0, 8, "bad width of a line");
	path = new_path(L);
	return paint(L, page, path, p[4] > 0 ? vgfx_path_round_rect(path, p[0],
	    p[1], p[2], p[3], p[4]) : vgfx_path_rect(path, p[0], p[1], p[2],
	    p[3]), color, width);
}

static int page_box(lua_State *L)
{
	return draw_box(L, true);
}

static int page_frame(lua_State *L)
{
	return draw_box(L, false);
}

/** circle(x, y, radius, color, width): fill it, or draw its outline */
static int page_circle(lua_State *L)
{
	page_t *page = get_page(L);
	vgfx_fix_t x = get_fix(L, 2, 0);
	vgfx_fix_t y = get_fix(L, 3, 0);
	vgfx_fix_t r = get_fix(L, 4, 0);
	uint32_t color = core_color(L, 5, INK);
	double width = get_num(L, 6, 0);
	vgfx_path_t *path;

	if (r <= 0)
		return 0;
	path = new_path(L);
	return paint(L, page, path, vgfx_path_ellipse(path, x, y, r, r), color,
	    width);
}

/** Draw points from a table { x1, y1, x2, y2, ... }. */
static int draw_points(lua_State *L, bool fill)
{
	page_t *page = get_page(L);
	uint32_t color = core_color(L, 3, INK);
	double width = fill ? 0 : get_num(L, 4, 1);
	lua_Integer count;
	vgfx_point_t *points;
	vgfx_path_t *path;
	errno_t rc = EOK;

	luaL_checktype(L, 2, LUA_TTABLE);
	luaL_argcheck(L, fill || width > 0, 4, "bad width of a line");
	count = luaL_len(L, 2) / 2;
	if (count < 2)
		return 0;
	points = temp(L, count, sizeof(vgfx_point_t));
	for (lua_Integer i = 0; i < count; i++) {
		lua_rawgeti(L, 2, 2 * i + 1);
		lua_rawgeti(L, 2, 2 * i + 2);
		points[i].x = get_fix(L, lua_gettop(L) - 1, 0);
		points[i].y = get_fix(L, lua_gettop(L), 0);
		lua_pop(L, 2);
	}
	path = new_path(L);
	for (lua_Integer i = 0; i < count && rc == EOK; i++) {
		rc = i == 0 ? vgfx_path_move_to(path, points[i].x, points[i].y) :
		    vgfx_path_line_to(path, points[i].x, points[i].y);
	}
	if (rc == EOK && fill)
		rc = vgfx_path_close(path);
	return paint(L, page, path, rc, color, width);
}

static int page_polygon(lua_State *L)
{
	return draw_points(L, true);
}

static int page_lines(lua_State *L)
{
	return draw_points(L, false);
}

static vgfx_image_t get_image(lua_State *L, int arg)
{
	core_image_t *image = luaL_checkudata(L, arg, CORE_IMAGE);

	luaL_argcheck(L, image->sprite.bitmap != NULL, arg,
	    "the image was not loaded");
	return (vgfx_image_t) {
		.pixels = image->sprite.bitmap,
		.width = image->sprite.width,
		.height = image->sprite.height,
		.stride = image->sprite.width
	};
}

/** image(image, x, y, w, h): size can be missing */
static int page_image(lua_State *L)
{
	page_t *page = get_page(L);
	vgfx_image_t image = get_image(L, 2);
	vgfx_fix_t x = get_fix(L, 3, 0);
	vgfx_fix_t y = get_fix(L, 4, 0);
	double w = get_num(L, 5, 0);
	double h = get_num(L, 6, 0);

	/* The ratio is kept if one of them is missing */
	if (w <= 0 && h <= 0)
		w = image.width * 72.0 / 96;
	if (w <= 0)
		w = h * image.width / image.height;
	if (h <= 0)
		h = w * image.height / image.width;
	check(L, vgfx_draw_image(page->ctx, &image, x, y, w * vgfx_fix_one,
	    h * vgfx_fix_one));
	return 0;
}

static const luaL_Reg page_methods[] = {
	{ "size", page_size },
	{ "text", page_text },
	{ "line", page_line },
	{ "rect", page_rect },
	{ "box", page_box },
	{ "frame", page_frame },
	{ "circle", page_circle },
	{ "polygon", page_polygon },
	{ "lines", page_lines },
	{ "image", page_image },
	{ NULL, NULL }
};

static page_t *new_page(lua_State *L)
{
	page_t *page = lua_newuserdatauv(L, sizeof(page_t), 1);

	memset(page, 0, sizeof(*page));
	luaL_setmetatable(L, PAGE);
	return page;
}

/** drawing(width, height): canvas for a story */
static int module_drawing(lua_State *L)
{
	double width = get_num(L, 1, 0);
	double height = get_num(L, 2, 0);
	page_t *page;

	luaL_argcheck(L, width > 0, 1, "bad width");
	luaL_argcheck(L, height > 0, 2, "bad height");
	page = new_page(L);
	check(L, vgfx_record_create(&page->record));
	page->ctx = vgfx_record_context(page->record);
	page->width = width;
	page->height = height;
	return 1;
}

/** finish(page): it is not possible to draw to it any more */
static int module_finish(lua_State *L)
{
	page_t *page = luaL_checkudata(L, 1, PAGE);

	page->ctx = NULL;
	return 0;
}

/*
 * Paper
 */

/** Read setup from a table { paper, landscape, left, top, right, bottom, scale }
 * where margins are in millimeters.
 */
static void get_setup(lua_State *L, int arg, doc_setup_t *setup)
{
	const char *paper;

	luaL_checktype(L, arg, LUA_TTABLE);
	doc_setup_init(setup);
	paper = field_str(L, arg, "paper");
	if (paper != NULL && doc_paper_by_name(paper, &setup->paper) != EOK)
		luaL_error(L, "unknown paper \"%s\", use A3, A4, A5, Letter or "
		    "Legal", paper);
	setup->landscape = field_bool(L, arg, "landscape");
	setup->left = (int64_t) field_fix(L, arg, "left", 20) * 720 / 254;
	setup->top = (int64_t) field_fix(L, arg, "top", 20) * 720 / 254;
	setup->right = (int64_t) field_fix(L, arg, "right", 20) * 720 / 254;
	setup->bottom = (int64_t) field_fix(L, arg, "bottom", 20) * 720 / 254;
	setup->scale = field_int(L, arg, "scale", 100);
	if (doc_setup_check(setup) != EOK)
		luaL_error(L, "nothing is left between the margins of the "
		    "paper");
}

/** paper_size(setup): width and height in points */
static int module_paper_size(lua_State *L)
{
	doc_setup_t setup;
	vgfx_fix_t w, h;

	get_setup(L, 1, &setup);
	check(L, doc_setup_size(&setup, &w, &h));
	lua_pushnumber(L, (double) w / vgfx_fix_one);
	lua_pushnumber(L, (double) h / vgfx_fix_one);
	return 2;
}

/*
 * Story
 */

static doc_story_t *get_story(lua_State *L, int arg)
{
	return ((story_t *) luaL_checkudata(L, arg, STORY))->story;
}

static int module_story(lua_State *L)
{
	const char *title = luaL_checkstring(L, 1);
	story_t *story = lua_newuserdatauv(L, sizeof(story_t), 0);

	story->story = NULL;
	luaL_setmetatable(L, STORY);
	check(L, doc_story_create(title, &story->story));
	return 1;
}

static int story_free(lua_State *L)
{
	story_t *story = luaL_checkudata(L, 1, STORY);

	doc_story_destroy(story->story);
	story->story = NULL;
	return 0;
}

static int story_header(lua_State *L)
{
	check(L, doc_story_set_header(get_story(L, 1), luaL_optstring(L, 2,
	    NULL), luaL_optstring(L, 3, NULL), luaL_optstring(L, 4, NULL)));
	return 0;
}

static int story_footer(lua_State *L)
{
	check(L, doc_story_set_footer(get_story(L, 1), luaL_optstring(L, 2,
	    NULL), luaL_optstring(L, 3, NULL), luaL_optstring(L, 4, NULL)));
	return 0;
}

/** text(spans, style): spans is a table of { text, font, bold, color } */
static int story_text(lua_State *L)
{
	doc_story_t *story = get_story(L, 1);
	doc_style_t style;
	doc_span_t *spans;
	lua_Integer count, heading;

	luaL_checktype(L, 2, LUA_TTABLE);
	luaL_checktype(L, 3, LUA_TTABLE);
	heading = field_int(L, 3, "heading", 0);
	if (heading > 0)
		doc_style_heading(&style, heading);
	else
		doc_style_init(&style);
	style.font = (doc_font_t) field_name(L, 3, "font",
	    font_names[style.font], font_names);
	style.size = field_fix(L, 3, "size", (double) style.size /
	    vgfx_fix_one);
	style.color = field_color(L, 3, "color", style.color);
	style.align = (doc_align_t) field_name(L, 3, "align", "left",
	    align_names);
	style.spacing = field_int(L, 3, "spacing", style.spacing);
	style.before = field_fix(L, 3, "before", (double) style.before /
	    vgfx_fix_one);
	style.after = field_fix(L, 3, "after", (double) style.after /
	    vgfx_fix_one);
	style.indent = field_fix(L, 3, "indent", 0);
	style.marker = field_str(L, 3, "marker");
	style.exact = field_bool(L, 3, "exact");

	count = luaL_len(L, 2);
	luaL_argcheck(L, count >= 0 && count < 10000, 2, "too many parts");
	spans = temp(L, count, sizeof(doc_span_t));
	for (lua_Integer i = 0; i < count; i++) {
		lua_rawgeti(L, 2, i + 1);
		luaL_checktype(L, -1, LUA_TTABLE);
		/* The table keeps the text */
		spans[i].text = field_str(L, lua_gettop(L), "text");
		luaL_argcheck(L, spans[i].text != NULL, 2, "text is missing");
		spans[i].font = (doc_font_t) field_name(L, lua_gettop(L),
		    "font", font_names[style.font], font_names);
		spans[i].color = field_color(L, lua_gettop(L), "color", 0);
		lua_pop(L, 1);
	}
	check(L, doc_story_add_text(story, &style, spans, count));
	return 0;
}

/** table{ columns, rows, cells, header, widths, align, size } where cells are
 * texts row by row
 */
static int story_table(lua_State *L)
{
	doc_table_t table = { 0 };
	lua_Integer columns, rows;
	const char **cells;
	doc_align_t *align;
	double *widths;

	(void) get_story(L, 1);
	luaL_checktype(L, 2, LUA_TTABLE);
	columns = field_int(L, 2, "columns", 0);
	rows = field_int(L, 2, "rows", 0);
	luaL_argcheck(L, columns > 0 && columns <= 64, 2,
	    "a table has 1 to 64 columns");
	luaL_argcheck(L, rows >= 0 && rows <= 100000, 2, "too many rows");
	table.columns = columns;
	table.rows = rows;
	table.header = field_bool(L, 2, "header");
	table.size = field_fix(L, 2, "size", 0);

	cells = temp(L, columns * rows, sizeof(char *));
	table.cells = cells;
	lua_getfield(L, 2, "cells");
	luaL_checktype(L, -1, LUA_TTABLE);
	for (lua_Integer i = 0; i < columns * rows; i++) {
		/* Numbers were converted, the texts stay in the table */
		if (lua_rawgeti(L, -1, i + 1) == LUA_TSTRING)
			cells[i] = lua_tostring(L, -1);
		lua_pop(L, 1);
	}

	if (lua_getfield(L, 2, "widths") == LUA_TTABLE) {
		widths = temp(L, columns, sizeof(double));
		for (lua_Integer i = 0; i < columns; i++) {
			lua_rawgeti(L, -2, i + 1);
			widths[i] = luaL_optnumber(L, -1, 1);
			lua_pop(L, 1);
		}
		table.widths = widths;
	}
	if (lua_getfield(L, 2, "align") == LUA_TTABLE) {
		align = temp(L, columns, sizeof(doc_align_t));
		for (lua_Integer i = 0; i < columns; i++) {
			lua_rawgeti(L, -2, i + 1);
			align[i] = (doc_align_t) get_name(L, lua_gettop(L),
			    "left", align_names);
			lua_pop(L, 1);
		}
		table.align = align;
	}
	check(L, doc_story_add_table(get_story(L, 1), &table));
	return 0;
}

/** chart{ kind, title, labels, series = { { name, color, values... } }, height }
 */
static int story_chart(lua_State *L)
{
	static const char *const kinds[] = { "bar", "line", "pie", NULL };
	doc_chart_t chart = { 0 };
	doc_series_t *series;
	lua_Integer count, nseries;
	int stories;

	(void) get_story(L, 1);
	luaL_checktype(L, 2, LUA_TTABLE);
	chart.kind = (doc_chart_kind_t) field_name(L, 2, "kind", "bar", kinds);
	chart.title = field_str(L, 2, "title");
	chart.height = field_fix(L, 2, "height", 0);

	lua_getfield(L, 2, "series");
	luaL_checktype(L, -1, LUA_TTABLE);
	stories = lua_gettop(L);
	nseries = luaL_len(L, stories);
	luaL_argcheck(L, nseries > 0 && nseries <= 64, 2,
	    "a chart needs 1 to 64 series of values");
	lua_rawgeti(L, stories, 1);
	luaL_checktype(L, -1, LUA_TTABLE);
	count = luaL_len(L, -1);
	luaL_argcheck(L, count > 0 && count <= 10000, 2,
	    "a chart needs 1 to 10000 values");
	lua_pop(L, 1);
	chart.count = count;
	chart.nseries = nseries;

	series = temp(L, nseries, sizeof(doc_series_t));
	chart.series = series;
	for (lua_Integer i = 0; i < nseries; i++) {
		double *values = temp(L, count, sizeof(double));
		int table;

		lua_rawgeti(L, stories, i + 1);
		luaL_checktype(L, -1, LUA_TTABLE);
		table = lua_gettop(L);
		series[i].name = field_str(L, table, "name");
		series[i].color = field_color(L, table, "color", 0);
		series[i].values = values;
		for (lua_Integer j = 0; j < count; j++) {
			lua_rawgeti(L, table, j + 1);
			values[j] = luaL_optnumber(L, -1, 0);
			lua_pop(L, 1);
		}
		lua_pop(L, 1);
	}

	if (lua_getfield(L, 2, "labels") == LUA_TTABLE) {
		const char **labels = temp(L, count, sizeof(char *));

		for (lua_Integer i = 0; i < count; i++) {
			if (lua_rawgeti(L, -2, i + 1) == LUA_TSTRING)
				labels[i] = lua_tostring(L, -1);
			lua_pop(L, 1);
		}
		chart.labels = labels;
	}
	check(L, doc_story_add_chart(get_story(L, 1), &chart));
	return 0;
}

/** image(image, width, align, caption) */
static int story_image(lua_State *L)
{
	vgfx_image_t image = get_image(L, 2);

	check(L, doc_story_add_image(get_story(L, 1), &image, get_fix(L, 3, 0),
	    (doc_align_t) get_name(L, 4, "center", align_names),
	    luaL_optstring(L, 5, NULL)));
	return 0;
}

/** drawing(page): it becomes a part of the story */
static int story_drawing(lua_State *L)
{
	doc_story_t *story = get_story(L, 1);
	page_t *page = luaL_checkudata(L, 2, PAGE);

	luaL_argcheck(L, page->record != NULL, 2, "it was already used");
	page->ctx = NULL;
	check(L, doc_story_add_drawing(story, page->record, page->width *
	    vgfx_fix_one, page->height * vgfx_fix_one));
	page->record = NULL;
	return 0;
}

static int story_space(lua_State *L)
{
	check(L, doc_story_add_space(get_story(L, 1), get_fix(L, 2, 10)));
	return 0;
}

static int story_line(lua_State *L)
{
	check(L, doc_story_add_line(get_story(L, 1)));
	return 0;
}

static int story_break(lua_State *L)
{
	check(L, doc_story_add_break(get_story(L, 1)));
	return 0;
}

static document_t *new_document(lua_State *L)
{
	document_t *document = lua_newuserdatauv(L, sizeof(document_t), 0);

	document->doc = NULL;
	luaL_setmetatable(L, DOC);
	return document;
}

/** layout(setup): divide it to pages, returns a document */
static int story_layout(lua_State *L)
{
	doc_story_t *story = get_story(L, 1);
	document_t *document;
	doc_setup_t setup;
	errno_t rc;

	get_setup(L, 2, &setup);
	document = new_document(L);
	rc = doc_story_layout(story, &setup, &document->doc);
	if (rc == ELIMIT)
		return luaL_error(L, "a table has too many columns for the "
		    "page or there are too many pages");
	check(L, rc);
	return 1;
}

static const luaL_Reg story_methods[] = {
	{ "header", story_header },
	{ "footer", story_footer },
	{ "text", story_text },
	{ "table", story_table },
	{ "chart", story_chart },
	{ "image", story_image },
	{ "drawing", story_drawing },
	{ "space", story_space },
	{ "line", story_line },
	{ "page_break", story_break },
	{ "layout", story_layout },
	{ NULL, NULL }
};

/*
 * Document
 */

static doc_t *get_doc(lua_State *L, int arg)
{
	return ((document_t *) luaL_checkudata(L, arg, DOC))->doc;
}

static int module_document(lua_State *L)
{
	const char *title = luaL_checkstring(L, 1);
	document_t *document = new_document(L);

	check(L, doc_create(title, &document->doc));
	return 1;
}

static int document_free(lua_State *L)
{
	document_t *document = luaL_checkudata(L, 1, DOC);

	doc_destroy(document->doc);
	document->doc = NULL;
	return 0;
}

/** begin_page(width, height): returns canvas for a new page */
static int document_page(lua_State *L)
{
	doc_t *doc = get_doc(L, 1);
	double width = get_num(L, 2, 0);
	double height = get_num(L, 3, 0);
	page_t *page = new_page(L);

	check(L, doc_begin_page(doc, width * vgfx_fix_one, height *
	    vgfx_fix_one, &page->ctx));
	page->width = width;
	page->height = height;
	/* The canvas needs the document */
	lua_pushvalue(L, 1);
	lua_setiuservalue(L, -2, 1);
	return 1;
}

static int document_pages(lua_State *L)
{
	lua_pushinteger(L, doc_page_count(get_doc(L, 1)));
	return 1;
}

/** sheets(setup): put pages on paper, returns another document */
static int document_sheets(lua_State *L)
{
	doc_t *doc = get_doc(L, 1);
	document_t *document;
	doc_setup_t setup;

	get_setup(L, 2, &setup);
	document = new_document(L);
	check(L, doc_make_sheets(doc, &setup, &document->doc));
	return 1;
}

/** Get range of pages from two arguments. */
static void get_range(lua_State *L, int arg, const doc_t *doc, size_t *first,
    size_t *count)
{
	lua_Integer total = doc_page_count(doc);
	lua_Integer from = luaL_optinteger(L, arg, 1);
	lua_Integer to = luaL_optinteger(L, arg + 1, total);

	if (from < 1 || to > total || from > to)
		luaL_error(L, "there are no such pages, the document has %d",
		    (int) total);
	*first = from - 1;
	*count = to - from + 1;
}

/** save_pdf(path, from, to): returns true or nil and a message */
static int document_save_pdf(lua_State *L)
{
	doc_t *doc = get_doc(L, 1);
	const char *path = luaL_checkstring(L, 2);
	size_t first, count;
	errno_t rc;

	get_range(L, 3, doc, &first, &count);
	rc = doc_export_pdf(doc, first, count, path);
	if (rc != EOK) {
		luaL_pushfail(L);
		lua_pushfstring(L, "cannot write %s: %s", path, str_error(rc));
		return 2;
	}
	lua_pushboolean(L, true);
	return 1;
}

static const char *const sides_names[] = { "one", "book", "calendar", NULL };

/** Read parameters of a job from a table { printer, copies, sides, mono }. */
static void get_params(lua_State *L, int arg, const char *title,
    print_params_t *params)
{
	print_params_init(params, title);
	if (lua_isnoneornil(L, arg))
		return;
	luaL_checktype(L, arg, LUA_TTABLE);
	params->printer = field_int(L, arg, "printer", 0);
	params->copies = field_int(L, arg, "copies", 1);
	params->sides = (print_sides_t) field_name(L, arg, "sides", "one",
	    sides_names);
	params->mono = field_bool(L, arg, "mono");
}

static int push_job(lua_State *L, errno_t rc, print_id_t id)
{
	if (rc != EOK)
		return push_error(L, rc);
	lua_pushinteger(L, id);
	return 1;
}

/** submit(params, from, to): give it to the print service, returns number of
 * the job or nil and a message
 */
static int document_submit(lua_State *L)
{
	doc_t *doc = get_doc(L, 1);
	print_params_t params;
	size_t first, count;
	print_id_t id = 0;
	print_t *print;
	errno_t rc;

	get_params(L, 2, doc_title(doc), &params);
	get_range(L, 3, doc, &first, &count);
	rc = print_open(&print);
	if (rc == EOK) {
		rc = print_submit_doc(print, &params, doc, first, count, &id);
		print_close(print);
	}
	return push_job(L, rc, id);
}

static const luaL_Reg document_methods[] = {
	{ "begin_page", document_page },
	{ "pages", document_pages },
	{ "sheets", document_sheets },
	{ "save_pdf", document_save_pdf },
	{ "submit", document_submit },
	{ NULL, NULL }
};

static errno_t doc_layout(void *arg, const doc_setup_t *setup, doc_t **rdoc)
{
	(void) setup;
	*rdoc = doc_ref((doc_t *) arg);
	return EOK;
}

/** dialog(object, title, setup): show the print dialog for a story or
 * a document. Returns true if it was printed or saved.
 */
static int module_dialog(lua_State *L)
{
	story_t *story = luaL_testudata(L, 1, STORY);
	const char *title = luaL_checkstring(L, 2);
	print_source_t source;
	doc_setup_t setup;
	bool printed;
	errno_t rc;

	get_setup(L, 3, &setup);
	if (story != NULL) {
		print_source_story(story->story, &source);
	} else {
		source.layout = doc_layout;
		source.arg = get_doc(L, 1);
	}
	source.title = title;
	rc = print_dialog_run(&source, &setup, &printed);
	if (rc != EOK)
		return push_error(L, rc);
	lua_pushboolean(L, printed);
	return 1;
}

/** load_file(path): returns a story, true for PDF, or nil and a message */
static int module_load_file(lua_State *L)
{
	const char *path = luaL_checkstring(L, 1);
	story_t *story;
	errno_t rc;

	if (print_file_kind(path) == print_file_pdf) {
		lua_pushboolean(L, true);
		return 1;
	}
	story = lua_newuserdatauv(L, sizeof(story_t), 0);
	story->story = NULL;
	luaL_setmetatable(L, STORY);
	rc = print_file_load(path, &story->story);
	return rc == EOK ? 1 : push_error(L, rc);
}

/** submit_file(path, title, params): print a PDF file */
static int module_submit_file(lua_State *L)
{
	const char *path = luaL_checkstring(L, 1);
	print_params_t params;
	print_id_t id = 0;
	print_t *print;
	errno_t rc;

	get_params(L, 3, luaL_checkstring(L, 2), &params);
	rc = print_open(&print);
	if (rc == EOK) {
		rc = print_submit_file(print, &params, path, &id);
		print_close(print);
	}
	return push_job(L, rc, id);
}

/*
 * Print service
 */

static void set_str(lua_State *L, const char *name, const char *value)
{
	if (value[0] == '\0')
		return;
	lua_pushstring(L, value);
	lua_setfield(L, -2, name);
}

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

/** printers(): table of printers or nil and a message */
static int module_printers(lua_State *L)
{
	static const char *const states[] = {
		"unknown", "ready", "busy", "stopped", "offline"
	};
	print_printer_info_t *list;
	size_t count, papers;
	print_t *print;
	errno_t rc;

	rc = print_open(&print);
	if (rc == EOK) {
		rc = print_get_printers(print, &list, &count);
		print_close(print);
	}
	if (rc != EOK)
		return push_error(L, rc);

	lua_newtable(L);
	for (size_t i = 0; i < count; i++) {
		const print_printer_info_t *p = &list[i];

		lua_newtable(L);
		set_int(L, "id", p->id);
		set_str(L, "name", p->name);
		set_str(L, "uri", p->uri);
		set_bool(L, "default", p->is_default);
		set_bool(L, "found", p->found);
		set_str(L, "state", states[p->state]);
		set_str(L, "state_text", print_printer_state_name(p->state));
		set_str(L, "message", p->message);
		set_bool(L, "known", p->known);
		set_str(L, "model", p->model);
		set_str(L, "location", p->location);
		set_bool(L, "pdf", p->pdf);
		set_bool(L, "raster", p->raster);
		set_bool(L, "color", p->color);
		set_bool(L, "duplex", p->duplex);
		set_int(L, "resolution", p->resolution);
		set_int(L, "copies", p->copies_max);
		lua_newtable(L);
		papers = 0;
		for (int j = 0; j < 32 && doc_paper_name((vgfx_paper_t) j) !=
		    NULL; j++) {
			if ((p->papers & (1U << j)) == 0)
				continue;
			lua_pushstring(L, doc_paper_name((vgfx_paper_t) j));
			lua_rawseti(L, -2, ++papers);
		}
		lua_setfield(L, -2, "papers");
		lua_rawseti(L, -2, i + 1);
	}
	free(list);
	return 1;
}

/** jobs(): table of jobs from the newest one or nil and a message */
static int module_jobs(lua_State *L)
{
	static const char *const states[] = {
		"receiving", "waiting", "sending", "printing", "completed",
		"canceled", "failed"
	};
	print_job_info_t *list;
	size_t count;
	print_t *print;
	errno_t rc;

	rc = print_open(&print);
	if (rc == EOK) {
		rc = print_get_jobs(print, &list, &count);
		print_close(print);
	}
	if (rc != EOK)
		return push_error(L, rc);

	lua_newtable(L);
	for (size_t i = 0; i < count; i++) {
		const print_job_info_t *j = &list[i];

		lua_newtable(L);
		set_int(L, "id", j->id);
		set_str(L, "title", j->params.title);
		set_int(L, "printer", j->params.printer);
		set_str(L, "printer_name", j->printer);
		set_str(L, "state", states[j->state]);
		set_str(L, "state_text", print_job_state_name(j->state));
		set_str(L, "message", j->message);
		set_bool(L, "active", print_job_active(j));
		set_int(L, "pages", j->params.pages);
		set_int(L, "pages_done", j->pages_done);
		set_int(L, "copies", j->params.copies);
		set_int(L, "created", j->created);
		if (j->finished != 0)
			set_int(L, "finished", j->finished);
		lua_rawseti(L, -2, i + 1);
	}
	free(list);
	return 1;
}

/** version(): number that is different after any change, or nil */
static int module_version(lua_State *L)
{
	sysarg_t version = 0;
	print_t *print;
	errno_t rc = print_open(&print);

	if (rc == EOK) {
		rc = print_get_version(print, &version);
		print_close(print);
	}
	if (rc != EOK)
		return push_error(L, rc);
	lua_pushinteger(L, version);
	return 1;
}

/** add_printer(uri, name): returns its number or nil and a message */
static int module_add_printer(lua_State *L)
{
	const char *uri = luaL_checkstring(L, 1);
	const char *name = luaL_optstring(L, 2, NULL);
	print_id_t id = 0;
	print_t *print;
	errno_t rc = print_open(&print);

	if (rc == EOK) {
		rc = print_add_printer(print, name, uri, &id);
		print_close(print);
	}
	if (rc == ENOTSUP || rc == EEXIST) {
		luaL_pushfail(L);
		lua_pushstring(L, rc == EEXIST ? "this printer is already in "
		    "the list" : "this is not an address of a printer");
		return 2;
	}
	return push_job(L, rc, id);
}

/** Call a function of the service for a printer or a job. */
static int with_id(lua_State *L, errno_t (*func)(print_t *, print_id_t))
{
	print_id_t id = luaL_checkinteger(L, 1);
	print_t *print;
	errno_t rc = print_open(&print);

	if (rc == EOK) {
		rc = func(print, id);
		print_close(print);
	}
	if (rc != EOK)
		return push_error(L, rc);
	lua_pushboolean(L, true);
	return 1;
}

static int module_remove_printer(lua_State *L)
{
	return with_id(L, print_remove_printer);
}

static int module_set_default(lua_State *L)
{
	return with_id(L, print_set_default);
}

static int module_check(lua_State *L)
{
	return with_id(L, print_check_printer);
}

static int module_cancel(lua_State *L)
{
	return with_id(L, print_cancel_job);
}

static int module_retry(lua_State *L)
{
	return with_id(L, print_retry_job);
}

static int module_forget(lua_State *L)
{
	return with_id(L, print_remove_job);
}

static errno_t discover(print_t *print, print_id_t id)
{
	(void) id;
	return print_discover(print);
}

static int module_discover(lua_State *L)
{
	lua_settop(L, 0);
	lua_pushinteger(L, 0);
	return with_id(L, discover);
}

static const luaL_Reg module_functions[] = {
	{ "story", module_story },
	{ "document", module_document },
	{ "drawing", module_drawing },
	{ "finish", module_finish },
	{ "paper_size", module_paper_size },
	{ "dialog", module_dialog },
	{ "load_file", module_load_file },
	{ "submit_file", module_submit_file },
	{ "printers", module_printers },
	{ "jobs", module_jobs },
	{ "version", module_version },
	{ "add_printer", module_add_printer },
	{ "remove_printer", module_remove_printer },
	{ "set_default", module_set_default },
	{ "check", module_check },
	{ "discover", module_discover },
	{ "cancel", module_cancel },
	{ "retry", module_retry },
	{ "forget", module_forget },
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

/** Create the module helenos.print.core. */
int print_module_open(lua_State *L)
{
	add_class(L, STORY, story_methods, story_free);
	add_class(L, DOC, document_methods, document_free);
	add_class(L, PAGE, page_methods, page_free);
	luaL_newlib(L, module_functions);
	return 1;
}

/** @}
 */
