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
 */

#ifndef DRAWLIST_H
#define DRAWLIST_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <toaru/graphics.h>

/** Rectangle, the right and bottom side do not belong to it */
typedef struct {
	int left;
	int top;
	int right;
	int bottom;
} area_t;

typedef enum {
	/** Replace all pixels, also by transparent ones */
	draw_clear,
	draw_rect,
	draw_box,
	draw_frame,
	draw_lines,
	draw_polygon,
	draw_circle,
	draw_ring,
	draw_text,
	draw_text_fit,
	draw_icon,
	draw_image
} draw_kind_t;

/** Something to draw */
typedef struct {
	draw_kind_t kind;
	/** Visible part of the canvas, in pixels of the window */
	area_t clip;
	/** What can be changed, inside of the visible part */
	area_t bounds;
	/** Position of the canvas */
	int x;
	int y;
	/** Position, size and similar, in the canvas */
	double v[6];
	uint32_t color;
	/** Bottom of a gradient */
	uint32_t bottom;
	/** Smallest contrast with the background or zero */
	int contrast;
	int font;
	/** Text or points in the memory of the list */
	size_t data;
	size_t size;
	/** Number of the picture */
	uint64_t image;

	/* The rest is not compared */
	const sprite_t *sprite;
	/** Color which can be read on the background */
	uint32_t readable;
	uint64_t hash;
} draw_command_t;

typedef struct {
	draw_command_t *commands;
	size_t count;
	size_t max;
	/** Texts and points */
	char *data;
	size_t used;
	size_t size;
} draw_list_t;

enum {
	max_damage = 8
};

/** Changed parts of a window */
typedef struct {
	area_t areas[max_damage];
	size_t count;
} damage_t;

extern void draw_list_clear(draw_list_t *);
extern void draw_list_free(draw_list_t *);
extern bool draw_list_add(draw_list_t *, draw_command_t *, const void *,
    size_t);
extern void draw_list_compare(const draw_list_t *, draw_list_t *, damage_t *);
extern bool draw_list_paint(draw_list_t *, gfx_context_t *, const area_t *);
extern void damage_add(damage_t *, const area_t *);
extern area_t area_common(const area_t *, const area_t *);
extern bool area_empty(const area_t *);

#endif

/** @}
 */
