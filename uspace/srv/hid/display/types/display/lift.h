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

/** @addtogroup display
 * @{
 */
/**
 * @file Types of live pieces of windows
 */

#ifndef TYPES_DISPLAY_LIFT_H
#define TYPES_DISPLAY_LIFT_H

#include <adt/list.h>
#include <fibril_synch.h>
#include <gfx/bitmap.h>
#include <gfx/coord.h>
#include <stdbool.h>
#include <task.h>
#include <types/common.h>

/** Part of a window which can be taken */
typedef struct {
	/** Link to @c ds_lift_t.parts */
	link_t lparts;
	struct ds_window *wnd;
	/** Rectangle in the window */
	gfx_rect_t rect;
} ds_part_t;

/** Live copy of a part of a window */
typedef struct {
	/** Link to @c ds_lift_t.pieces */
	link_t lpieces;
	sysarg_t id;
	/** Window or @c NULL if it was closed */
	struct ds_window *wnd;
	task_id_t task_id;
	/** Rectangle in the window */
	gfx_rect_t rect;
	/** Its position on the display */
	gfx_coord2_t pos;
	/** Last picture of the window which was closed */
	gfx_bitmap_t *last;
	/** Something has happened, the user should look at it */
	bool alert;
} ds_piece_t;

/** Taking of parts of windows */
typedef struct {
	/** The key is pressed alone */
	bool pressed;
	/** Parts are shown and can be taken */
	bool active;
	/** It was started by a shortcut, the key does not have to be held */
	bool stay;
	/** It starts when the key is held for a while */
	fibril_timer_t *timer;
	/** Parts (of ds_part_t) */
	list_t parts;
	/** Makes everything except of parts darker */
	gfx_bitmap_t *shade;
	/** Part under the pointer or @c NULL */
	ds_part_t *hover;
	/** A rectangle is being chosen in a window */
	bool cutting;
	gfx_coord2_t cut_from;
	gfx_rect_t cut;
	/** Pieces (of ds_piece_t), the last one is on the top */
	list_t pieces;
	/** Piece moved by the pointer or @c NULL */
	ds_piece_t *drag;
	/** The dragged piece has just been taken */
	bool fresh;
	/** The pointer was moved since the button was pressed */
	bool moved;
	gfx_coord2_t from;
	/** Position of the pointer in the dragged piece */
	gfx_coord2_t grab;
	/** Piece under the pointer or @c NULL */
	ds_piece_t *over;
	/** Picture of the button which removes a piece */
	gfx_bitmap_t *cross;
	sysarg_t last_id;
} ds_lift_t;

#endif

/** @}
 */
