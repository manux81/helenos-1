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
 * @file Live pieces of windows
 */

#ifndef LIFT_H
#define LIFT_H

#include <errno.h>
#include <gfx/coord.h>
#include <io/kbd_event.h>
#include <io/pos_event.h>
#include <stdbool.h>
#include <types/wndmgt.h>
#include "types/display/display.h"
#include "types/display/window.h"

extern errno_t ds_lift_init(ds_display_t *);
extern void ds_lift_fini(ds_display_t *);
extern bool ds_lift_key(ds_display_t *, const kbd_event_t *);
extern bool ds_lift_has_pointer(ds_display_t *, gfx_coord2_t *);
extern void ds_lift_pos_event(ds_display_t *, const pos_event_t *);
extern void ds_lift_leave(ds_display_t *);
extern void ds_lift_window_changed(ds_window_t *, gfx_rect_t *);
extern void ds_lift_window_gone(ds_window_t *);
extern errno_t ds_lift_paint_pieces(ds_display_t *, gfx_rect_t *);
extern errno_t ds_lift_paint_shade(ds_display_t *, gfx_rect_t *);
extern errno_t ds_lift_set_parts(ds_display_t *, sysarg_t, const gfx_rect_t *,
    size_t);
extern errno_t ds_lift_get_piece(ds_display_t *, sysarg_t, wndmgt_piece_t *);
extern errno_t ds_lift_piece_action(ds_display_t *, sysarg_t,
    wndmgt_piece_action_t);

#endif

/** @}
 */
