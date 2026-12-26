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
 * @file Drawing to a graphics context of libgfx
 */

#ifndef _VGFX_CANVAS_H
#define _VGFX_CANVAS_H

#include <errno.h>
#include <gfx/context.h>
#include <gfx/coord.h>
#include <stdint.h>
#include <types/vgfx/canvas.h>
#include <types/vgfx/context.h>
#include <types/vgfx/fix.h>

extern errno_t vgfx_canvas_create(gfx_context_t *, gfx_rect_t *, vgfx_fix_t,
    vgfx_canvas_t **);
extern errno_t vgfx_canvas_create_mem(gfx_context_t *, gfx_rect_t *, vgfx_fix_t,
    uint32_t *, vgfx_canvas_t **);
extern void vgfx_canvas_destroy(vgfx_canvas_t *);
extern vgfx_context_t *vgfx_canvas_context(vgfx_canvas_t *);
extern errno_t vgfx_canvas_render(vgfx_canvas_t *, gfx_rect_t *);
extern errno_t vgfx_canvas_present(vgfx_canvas_t *, gfx_rect_t *);

#endif

/** @}
 */
