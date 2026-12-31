/*
 * Copyright (c) 2023 Jiri Svoboda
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

/** @addtogroup libwndmgt
 * @{
 */
/** @file
 */

#ifndef _LIBWNDMGT_TYPES_WNDMGT_H_
#define _LIBWNDMGT_TYPES_WNDMGT_H_

#include <gfx/coord.h>
#include <task.h>
#include <ipc/services.h>
#include <types/common.h>

/** Use the default window management service (argument to wndmgt_open() */
#define WNDMGT_DEFAULT SERVICE_NAME_WNDMGT

struct wndmgt;

/** Window management session */
typedef struct wndmgt wndmgt_t;

/** Window management callbacks */
typedef struct {
	/** Window added */
	void (*window_added)(void *, sysarg_t);
	/** Window removed */
	void (*window_removed)(void *, sysarg_t);
	/** Window changed */
	void (*window_changed)(void *, sysarg_t);
	/** The user has pressed the key for the prompt of the desktop */
	void (*prompt)(void *);
	/** The user is going to take parts of windows, see wndmgt_set_parts() */
	void (*lift)(void *);
	/** The user has put a piece somewhere or has clicked it */
	void (*piece)(void *, sysarg_t);
} wndmgt_cb_t;

/** Window management event type */
typedef enum {
	/** Window added */
	wmev_window_added,
	/** Window removed */
	wmev_window_removed,
	/** Window changed */
	wmev_window_changed,
	/** Key for the prompt of the desktop */
	wmev_prompt,
	/** Parts of windows are needed */
	wmev_lift,
	/** A piece was put somewhere or clicked */
	wmev_piece
} wndmgt_ev_type_t;

/** Window management event */
typedef struct {
	/** Event type */
	wndmgt_ev_type_t etype;
	/** Window ID */
	sysarg_t wnd_id;
} wndmgt_ev_t;

/** Window list */
typedef struct {
	/** Number of windows */
	size_t nwindows;
	/** ID for each window */
	sysarg_t *windows;
} wndmgt_window_list_t;

/** Window information */
typedef struct {
	/** Window caption */
	char *caption;
	/** Window flags */
	unsigned flags;
	/** Number of foci on this window */
	unsigned nfocus;
	/** Task that has created the window */
	task_id_t task_id;
	/** Position of the window on the display */
	gfx_coord2_t pos;
} wndmgt_window_info_t;

/** Live copy of a part of a window which lies on the desktop */
typedef struct {
	/** Window or zero if it does not exist any more */
	sysarg_t wnd_id;
	/** Task that has created the window */
	task_id_t task_id;
	/** Which part of the window it is */
	gfx_rect_t rect;
	/** Where it is on the display */
	gfx_rect_t place;
} wndmgt_piece_t;

/** What to do with a piece */
typedef enum {
	/** Make it look usual */
	wndmgt_piece_calm,
	/** Make it visible that something has happened */
	wndmgt_piece_alert,
	/** Remove it */
	wndmgt_piece_remove
} wndmgt_piece_action_t;

/** Most parts of a window */
#define WNDMGT_MAX_PARTS 128

#endif

/** @}
 */
