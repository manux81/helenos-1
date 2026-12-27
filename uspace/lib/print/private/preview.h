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

/** @addtogroup libprint
 * @{
 */
/**
 * @file Preview of a page
 */

#ifndef _PRINT_PRIVATE_PREVIEW_H
#define _PRINT_PRIVATE_PREVIEW_H

#include <errno.h>
#include <gfx/coord.h>
#include <stdbool.h>
#include <types/doc/doc.h>
#include <types/ui/control.h>
#include <types/ui/window.h>

struct preview;
typedef struct preview preview_t;

extern errno_t preview_create(ui_window_t *, preview_t **);
extern void preview_destroy(preview_t *);
extern ui_control_t *preview_ctl(preview_t *);
extern void preview_set_rect(preview_t *, gfx_rect_t *);
extern void preview_set_page(preview_t *, const doc_t *, size_t, bool);
extern void preview_set_mono(preview_t *, bool);
extern void preview_zoom(preview_t *, int);
extern int preview_get_zoom(preview_t *);
extern errno_t preview_paint(preview_t *);

#endif

/** @}
 */
