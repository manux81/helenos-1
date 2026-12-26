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
 * @file Vector drawing for controls
 */

#ifndef _UI_VECTOR_H
#define _UI_VECTOR_H

#include <errno.h>
#include <gfx/context.h>
#include <gfx/coord.h>
#include <stdbool.h>
#include <stdint.h>

/** Box with round corners. Colors are 0xRRGGBB. */
typedef struct {
	/** Radius of corners in pixels */
	int radius;
	/** What is behind the corners */
	uint32_t background;
	/** Colors at the top and at the bottom */
	uint32_t top;
	uint32_t bottom;
	uint32_t border;
} ui_round_box_t;

extern errno_t ui_paint_round_box(gfx_context_t *, gfx_rect_t *,
    const ui_round_box_t *);
extern errno_t ui_paint_thin_sbar(gfx_context_t *, gfx_rect_t *, gfx_rect_t *,
    bool);

#endif

/** @}
 */
