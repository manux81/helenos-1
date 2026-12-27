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

/** @addtogroup libvgfx
 * @{
 */
/**
 * @file Recorded drawing
 *
 * Operations drawn to the context of a record are kept and can be repeated
 * with any other backend, for example on the screen, to PDF and to a printer.
 * All of them get the same coordinates.
 */

#ifndef _VGFX_RECORD_H
#define _VGFX_RECORD_H

#include <errno.h>
#include <stdio.h>
#include <types/vgfx/context.h>
#include <types/vgfx/record.h>

extern errno_t vgfx_record_create(vgfx_record_t **);
extern void vgfx_record_destroy(vgfx_record_t *);
extern vgfx_context_t *vgfx_record_context(vgfx_record_t *);
extern size_t vgfx_record_count(const vgfx_record_t *);
extern errno_t vgfx_record_replay(const vgfx_record_t *, vgfx_context_t *,
    const vgfx_rect_t *);
extern errno_t vgfx_record_save(const vgfx_record_t *, FILE *);
extern errno_t vgfx_record_load(FILE *, vgfx_font_find_t, void *,
    vgfx_record_t **);

#endif

/** @}
 */
