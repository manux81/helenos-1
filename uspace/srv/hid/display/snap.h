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
 * @file Placing of windows to parts of the display
 */

#ifndef SNAP_H
#define SNAP_H

#include <errno.h>
#include <gfx/coord.h>
#include <io/kbd_event.h>
#include <stdbool.h>
#include <types/display/snap.h>
#include "types/display/display.h"
#include "types/display/window.h"

extern void ds_snap_init(ds_display_t *);
extern void ds_snap_fini(ds_display_t *);
extern void ds_snap_get_rect(const gfx_rect_t *, gfx_coord_t, display_snap_t,
    unsigned, gfx_rect_t *);
extern errno_t ds_snap_window(ds_window_t *, display_snap_t);
extern bool ds_snap_key(ds_display_t *, ds_window_t *, const kbd_event_t *);
extern void ds_snap_drag_start(ds_window_t *);
extern void ds_snap_drag(ds_window_t *, const gfx_coord2_t *);
extern bool ds_snap_drop(ds_window_t *);
extern void ds_snap_cancel(ds_window_t *);
extern errno_t ds_snap_paint(ds_display_t *, gfx_rect_t *);

#endif

/** @}
 */
