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

/** @addtogroup libui
 * @{
 */
/**
 * @file Choice
 *
 * Button that shows the selected option and opens a menu with all of them.
 */

#ifndef _UI_CHOICE_H
#define _UI_CHOICE_H

#include <errno.h>
#include <gfx/coord.h>
#include <io/pos_event.h>
#include <stddef.h>
#include <types/ui/choice.h>
#include <types/ui/control.h>
#include <types/ui/event.h>
#include <types/ui/window.h>

extern errno_t ui_choice_create(ui_window_t *, ui_choice_t **);
extern void ui_choice_destroy(ui_choice_t *);
extern ui_control_t *ui_choice_ctl(ui_choice_t *);
extern void ui_choice_set_cb(ui_choice_t *, ui_choice_cb_t *, void *);
extern void ui_choice_set_rect(ui_choice_t *, gfx_rect_t *);
extern errno_t ui_choice_append(ui_choice_t *, const char *);
extern void ui_choice_clear(ui_choice_t *);
extern size_t ui_choice_count(ui_choice_t *);
extern size_t ui_choice_get_selected(ui_choice_t *);
extern void ui_choice_set_selected(ui_choice_t *, size_t);
extern errno_t ui_choice_paint(ui_choice_t *);
extern ui_evclaim_t ui_choice_pos_event(ui_choice_t *, pos_event_t *);

#endif

/** @}
 */
