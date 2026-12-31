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

/** @addtogroup libdisplay
 * @{
 */
/**
 * @file Placing of windows to parts of the display
 */

#ifndef _LIBDISPLAY_TYPES_DISPLAY_SNAP_H_
#define _LIBDISPLAY_TYPES_DISPLAY_SNAP_H_

#include <stdbool.h>
#include <stdint.h>

/** Where a window goes */
typedef enum {
	display_snap_left,
	display_snap_right,
	display_snap_top,
	display_snap_bottom,
	display_snap_top_left,
	display_snap_top_right,
	display_snap_bottom_left,
	display_snap_bottom_right,
	display_snap_first_third,
	display_snap_center_third,
	display_snap_last_third,
	display_snap_first_two_thirds,
	display_snap_last_two_thirds,
	display_snap_maximize,
	display_snap_almost_maximize,
	display_snap_maximize_height,
	display_snap_larger,
	display_snap_smaller,
	display_snap_center,
	display_snap_restore,
	/** Number of them */
	display_snap_limit
} display_snap_t;

/** Modifiers of shortcuts, the left and the right key are the same */
typedef enum {
	display_snap_ctrl = 1,
	display_snap_alt = 2,
	display_snap_shift = 4
} display_snap_mods_t;

typedef struct {
	/** Key code or zero if there is no shortcut */
	uint16_t key;
	uint16_t mods;
} display_snap_key_t;

typedef struct {
	/** Windows dragged to edges are placed there */
	bool drag;
	/** Shortcuts are used */
	bool shortcuts;
	/** A repeated shortcut changes the size */
	bool cycle;
	/** Space between windows in pixels */
	uint16_t gap;
	display_snap_key_t keys[display_snap_limit];
} display_snap_config_t;

#endif

/** @}
 */
