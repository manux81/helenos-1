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
 * @file PWG Raster
 *
 * Format for printers which do not understand PDF (PWG 5102.4). A page is
 * drawn in bands, therefore it never has to fit to memory as a whole.
 */

#ifndef _VGFX_PWG_H
#define _VGFX_PWG_H

#include <errno.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <types/vgfx/context.h>

typedef enum {
	/** Black and white, 1 bit per pixel */
	vgfx_pwg_black,
	/** Shades of gray, 8 bits per pixel */
	vgfx_pwg_gray,
	/** sRGB, 24 bits per pixel */
	vgfx_pwg_rgb
} vgfx_pwg_color_t;

/** How the back side has to be turned for the printer */
typedef enum {
	vgfx_pwg_back_normal,
	vgfx_pwg_back_flipped,
	vgfx_pwg_back_rotated,
	vgfx_pwg_back_tumble
} vgfx_pwg_back_t;

typedef struct {
	/** Dots per inch */
	unsigned resolution;
	vgfx_pwg_color_t color;
	/** Print on both sides */
	bool duplex;
	/** Pages are turned over the short edge */
	bool short_edge;
	vgfx_pwg_back_t back;
	/** Number of all pages or zero */
	uint32_t pages;
} vgfx_pwg_params_t;

/** Receives data as they are produced */
typedef errno_t (*vgfx_pwg_write_t)(void *, const void *, size_t);

/** Draws a page. It is called for every band, only the given part of the page
 * is needed.
 */
typedef errno_t (*vgfx_pwg_draw_t)(void *, vgfx_context_t *,
    const vgfx_rect_t *);

extern errno_t vgfx_pwg_begin(vgfx_pwg_write_t, void *);
extern errno_t vgfx_pwg_page(const vgfx_pwg_params_t *, uint32_t, vgfx_fix_t,
    vgfx_fix_t, const char *, vgfx_pwg_draw_t, void *, vgfx_pwg_write_t,
    void *);

#endif

/** @}
 */
