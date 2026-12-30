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
 * @file List of what is drawn in a window
 *
 * Programs always draw the whole window, it is easy for them. Drawing only
 * makes a list. It is compared with the list from the last time and only
 * parts of the window where something is different are painted.
 */

#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <toaru/label.h>
#include <toaru/theme.h>
#include <toaru/vector.h>
#include <vgfx/bitmap.h>
#include <vgfx/context.h>
#include <vgfx/fix.h>
#include <vgfx/path.h>
#include <vgfx/stroke.h>
#include "drawlist.h"
#include "style.h"

/** How far the same command is searched in the old list */
#define MAX_SEARCH 400

bool area_empty(const area_t *area)
{
	return area->left >= area->right || area->top >= area->bottom;
}

area_t area_common(const area_t *a, const area_t *b)
{
	area_t common = {
		a->left > b->left ? a->left : b->left,
		a->top > b->top ? a->top : b->top,
		a->right < b->right ? a->right : b->right,
		a->bottom < b->bottom ? a->bottom : b->bottom
	};

	return common;
}

static area_t area_both(const area_t *a, const area_t *b)
{
	area_t both = {
		a->left < b->left ? a->left : b->left,
		a->top < b->top ? a->top : b->top,
		a->right > b->right ? a->right : b->right,
		a->bottom > b->bottom ? a->bottom : b->bottom
	};

	return both;
}

static int64_t area_size(const area_t *a)
{
	return area_empty(a) ? 0 : (int64_t) (a->right - a->left) *
	    (a->bottom - a->top);
}

/** Add a changed part. Those which are near are joined. */
void damage_add(damage_t *damage, const area_t *area)
{
	area_t added = *area;

	if (area_empty(&added))
		return;
	while (true) {
		size_t best = damage->count;
		int64_t least = INT64_MAX;

		for (size_t i = 0; i < damage->count; i++) {
			const area_t *old = &damage->areas[i];
			area_t both = area_both(old, &added);
			int64_t more = area_size(&both) - area_size(old) -
			    area_size(&added);

			if (more < least) {
				least = more;
				best = i;
			}
		}
		/* A few more pixels are cheaper than another part */
		if (best == damage->count || (least > area_size(&added) / 4 +
		    1000 && damage->count < max_damage))
			break;
		added = area_both(&damage->areas[best], &added);
		damage->areas[best] = damage->areas[--damage->count];
	}
	damage->areas[damage->count++] = added;
}

/** Forget commands, memory is kept for the next ones. */
void draw_list_clear(draw_list_t *list)
{
	list->count = 0;
	list->used = 0;
}

void draw_list_free(draw_list_t *list)
{
	free(list->commands);
	free(list->data);
	memset(list, 0, sizeof(*list));
}

static uint64_t hash_add(uint64_t hash, const void *data, size_t size)
{
	const char *bytes = data;

	while (size >= sizeof(uint64_t)) {
		uint64_t word;

		memcpy(&word, bytes, sizeof(word));
		hash = (hash ^ word) * 0x9e3779b97f4a7c15;
		hash ^= hash >> 32;
		bytes += sizeof(word);
		size -= sizeof(word);
	}
	while (size-- > 0)
		hash = (hash ^ (uint8_t) *bytes++) * 0x100000001b3;
	return hash;
}

/** Add a command.
 *
 * @param list List
 * @param command Command, bounds do not have to be inside of the visible part
 * @param data Text or points, they are copied
 * @param size Size of them
 * @return @c false if there is not enough memory
 */
bool draw_list_add(draw_list_t *list, draw_command_t *command,
    const void *data, size_t size)
{
	uint64_t hash = 0xcbf29ce484222325;

	command->bounds = area_common(&command->bounds, &command->clip);
	if (area_empty(&command->bounds))
		return true;
	if (list->count == list->max) {
		size_t max = list->max > 0 ? 2 * list->max : 64;
		draw_command_t *more = realloc(list->commands, max *
		    sizeof(draw_command_t));

		if (more == NULL)
			return false;
		list->commands = more;
		list->max = max;
	}
	/* Points need alignment */
	list->used = (list->used + 7) & ~(size_t) 7;
	if (list->used + size + 1 > list->size) {
		size_t bigger = 2 * (list->used + size) + 1024;
		char *more = realloc(list->data, bigger);

		if (more == NULL)
			return false;
		list->data = more;
		list->size = bigger;
	}

	hash = hash_add(hash, &command->kind, sizeof(command->kind));
	hash = hash_add(hash, &command->clip, sizeof(area_t));
	hash = hash_add(hash, &command->x, sizeof(int));
	hash = hash_add(hash, &command->y, sizeof(int));
	hash = hash_add(hash, command->v, sizeof(command->v));
	hash = hash_add(hash, &command->color, sizeof(uint32_t));
	hash = hash_add(hash, &command->bottom, sizeof(uint32_t));
	hash = hash_add(hash, &command->contrast, sizeof(int));
	hash = hash_add(hash, &command->font, sizeof(int));
	hash = hash_add(hash, &command->image, sizeof(uint64_t));
	hash = hash_add(hash, data, size);
	command->hash = hash;
	command->readable = command->color;
	command->data = list->used;
	command->size = size;
	if (size > 0)
		memcpy(list->data + list->used, data, size);
	list->data[list->used + size] = '\0';
	list->used += size + 1;
	list->commands[list->count++] = *command;
	return true;
}

/** Find parts where two lists are different.
 *
 * @param old What is painted
 * @param list What should be painted
 * @param damage Place where different parts are added
 */
void draw_list_compare(const draw_list_t *old, draw_list_t *list,
    damage_t *damage)
{
	size_t next = 0;

	for (size_t i = 0; i < list->count; i++) {
		draw_command_t *command = &list->commands[i];
		size_t found = next;

		while (found < old->count && found - next < MAX_SEARCH &&
		    old->commands[found].hash != command->hash)
			found++;
		if (found == old->count || found - next == MAX_SEARCH) {
			damage_add(damage, &command->bounds);
			continue;
		}
		command->readable = old->commands[found].readable;
		for (; next < found; next++)
			damage_add(damage, &old->commands[next].bounds);
		next++;
	}
	for (; next < old->count; next++)
		damage_add(damage, &old->commands[next].bounds);
}

/*
 * Painting
 */

static vgfx_fix_t fix(double value)
{
	return value * VGFX_FIX(1);
}

/** Make a pixel more transparent. */
static uint32_t fade(uint32_t pixel, unsigned part)
{
	uint32_t res = 0;

	for (int shift = 0; shift < 32; shift += 8)
		res |= ((pixel >> shift & 0xff) * part / 255) << shift;
	return res;
}

/** Blend a color with a pixel. */
static uint32_t blend(uint32_t to, uint32_t color)
{
	uint32_t a = color >> 24;
	uint32_t res = 0;

	if (to >> 24 != 0xff) {
		/* Widgets can be transparent, alpha is already in colors */
		return alpha_blend_rgba(to, fade(THEME_OPAQUE(color), a));
	}
	for (int shift = 0; shift < 24; shift += 8) {
		uint32_t from = (to >> shift) & 0xff;
		uint32_t part = (color >> shift) & 0xff;

		res |= ((from * (255 - a) + part * a + 127) / 255) << shift;
	}
	return 0xff000000 | res;
}

/** Paint lines, polygons and circles. */
static void paint_path(const draw_command_t *command, const double *points,
    gfx_context_t *ctx, int x, int y)
{
	vgfx_surface_t surface = {
		(uint32_t *) ctx->backbuffer, ctx->width, ctx->height,
		ctx->stride / 4
	};
	vgfx_stroke_style_t style;
	vgfx_context_t *vector;
	vgfx_path_t *path;
	size_t count = command->size / sizeof(double) / 2;
	const double *v = command->v;

	if (vgfx_bitmap_context_create(&surface, NULL, &vector) != EOK)
		return;
	if (vgfx_path_create(&path) != EOK) {
		vgfx_context_destroy(vector);
		return;
	}
	vgfx_translate(vector, VGFX_FIX(x), VGFX_FIX(y));
	if (command->kind == draw_circle || command->kind == draw_ring) {
		(void) vgfx_path_ellipse(path, fix(v[0]), fix(v[1]), fix(v[2]),
		    fix(v[2]));
	}
	for (size_t i = 0; i < count; i++) {
		vgfx_fix_t px = fix(points[2 * i]);
		vgfx_fix_t py = fix(points[2 * i + 1]);

		if (i == 0)
			(void) vgfx_path_move_to(path, px, py);
		else
			(void) vgfx_path_line_to(path, px, py);
	}
	if (command->kind == draw_circle || command->kind == draw_polygon) {
		(void) vgfx_path_close(path);
		vgfx_set_fill_color(vector, command->color);
		(void) vgfx_fill(vector, path, vgfx_fill_nonzero);
	} else {
		vgfx_stroke_style_init(&style);
		style.width = fix(v[3]);
		style.cap = vgfx_cap_round;
		style.join = vgfx_join_round;
		(void) vgfx_set_stroke_style(vector, &style);
		vgfx_set_stroke_color(vector, command->color);
		(void) vgfx_stroke(vector, path);
	}
	vgfx_path_destroy(path);
	vgfx_context_destroy(vector);
}

/** Paint a picture of another size without smoothing. */
static void paint_squares(const sprite_t *sprite, gfx_context_t *ctx, int x,
    int y, int w, int h)
{
	area_t part = { x, y, x + w, y + h };
	area_t whole = { 0, 0, ctx->width, ctx->height };

	part = area_common(&part, &whole);
	for (int j = part.top; j < part.bottom; j++) {
		const uint32_t *src = sprite->bitmap + (size_t) sprite->width *
		    ((int64_t) (j - y) * sprite->height / h);
		uint32_t *row = &GFX(ctx, 0, j);

		for (int i = part.left; i < part.right; i++) {
			uint32_t pixel = src[(int64_t) (i - x) * sprite->width /
			    w];

			row[i] = sprite->alpha == ALPHA_OPAQUE ?
			    THEME_OPAQUE(pixel) : alpha_blend_rgba(row[i],
			    pixel);
		}
	}
}

/** Paint one command.
 *
 * @param command Command
 * @param data Memory of its list
 * @param ctx Part of the window which should be painted
 * @param x Position of the canvas in it
 * @param y Position of the canvas in it
 */
static void paint(const draw_command_t *command, const char *data,
    gfx_context_t *ctx, int x, int y)
{
	const char *text = data + command->data;
	const double *v = command->v;
	uint32_t color = command->color;
	area_t whole = { 0, 0, ctx->width, ctx->height };
	area_t part;

	switch (command->kind) {
	case draw_clear:
	case draw_rect:
		part.left = x + v[0];
		part.top = y + v[1];
		part.right = part.left + v[2];
		part.bottom = part.top + v[3];
		part = area_common(&part, &whole);
		for (int j = part.top; j < part.bottom; j++) {
			uint32_t *row = &GFX(ctx, 0, j);

			for (int i = part.left; i < part.right; i++) {
				row[i] = command->kind == draw_clear ||
				    color >> 24 == 0xff ? color :
				    blend(row[i], color);
			}
		}
		break;
	case draw_box:
		toaru_vec_box(ctx, x + v[0], y + v[1], v[2], v[3], v[4], color,
		    command->bottom);
		break;
	case draw_frame:
		toaru_vec_outline(ctx, x + v[0], y + v[1], v[2], v[3], v[4],
		    v[5], color);
		break;
	case draw_lines:
	case draw_polygon:
	case draw_circle:
	case draw_ring:
		paint_path(command, (const double *) text, ctx, x, y);
		break;
	case draw_text:
		(void) toaru_text_draw(ctx, command->font, v[2], x + v[0], y +
		    v[1], text, command->size, command->readable);
		break;
	case draw_text_fit:
		toaru_text_draw_fit(ctx, command->font, v[2], x + v[0], y +
		    v[1], v[3], text, command->readable);
		break;
	case draw_icon:
		(void) toaru_vec_icon(ctx, text, x + v[0], y + v[1], v[2],
		    command->readable);
		break;
	case draw_image:
		if (v[2] == command->sprite->width &&
		    v[3] == command->sprite->height) {
			draw_sprite(ctx, command->sprite, x + v[0], y + v[1]);
		} else if (v[4] != 0) {
			paint_squares(command->sprite, ctx, x + v[0], y + v[1],
			    v[2], v[3]);
		} else {
			draw_sprite_scaled(ctx, command->sprite, x + v[0],
			    y + v[1], v[2], v[3]);
		}
		break;
	}
}

/** Find out which color of a text or an icon can be read there.
 *
 * @return @c false if a part which is not painted now needs another color too
 */
static bool make_readable(draw_command_t *command, gfx_context_t *ctx,
    const area_t *area)
{
	area_t pixel;
	uint32_t color;
	bool icon = command->kind == draw_icon;

	if (command->contrast == 0 || command->color == 0)
		return true;
	pixel.left = command->x + command->v[0] + (icon ? 1 : 0);
	pixel.top = command->y + (icon ? command->v[1] + 1 :
	    command->v[1] - command->v[2] * 0.45);
	pixel.right = pixel.left + 1;
	pixel.bottom = pixel.top + 1;
	pixel = area_common(&pixel, &command->clip);
	pixel = area_common(&pixel, area);
	/* What was found the last time is still true */
	if (area_empty(&pixel))
		return true;
	color = style_readable(command->color, GFX(ctx, pixel.left,
	    pixel.top), command->contrast);
	if (color == command->readable)
		return true;
	command->readable = color;
	return command->bounds.left >= area->left &&
	    command->bounds.right <= area->right &&
	    command->bounds.top >= area->top &&
	    command->bounds.bottom <= area->bottom;
}

/** Paint a part of a window.
 *
 * @param list List
 * @param ctx Window
 * @param area Part
 * @return @c false if everything has to be painted
 */
bool draw_list_paint(draw_list_t *list, gfx_context_t *ctx, const area_t *area)
{
	bool ok = true;

	for (size_t i = 0; i < list->count; i++) {
		draw_command_t *command = &list->commands[i];
		area_t part = area_common(&command->bounds, area);
		gfx_context_t sub;

		if (area_empty(&part))
			continue;
		ok &= make_readable(command, ctx, area);
		memset(&sub, 0, sizeof(sub));
		sub.depth = 32;
		sub.width = part.right - part.left;
		sub.height = part.bottom - part.top;
		sub.stride = ctx->stride;
		sub.backbuffer = ctx->backbuffer + (size_t) ctx->stride *
		    part.top + 4 * part.left;
		sub.buffer = ctx->buffer + (size_t) ctx->stride * part.top +
		    4 * part.left;
		paint(command, list->data, &sub, command->x - part.left,
		    command->y - part.top);
	}
	return ok;
}

/** @}
 */
