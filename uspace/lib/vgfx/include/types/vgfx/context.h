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
 * @file Graphics context
 */

#ifndef _TYPES_VGFX_CONTEXT_H
#define _TYPES_VGFX_CONTEXT_H

#include <errno.h>
#include <stddef.h>
#include <stdint.h>
#include <types/vgfx/font.h>
#include <types/vgfx/matrix.h>
#include <types/vgfx/path.h>
#include <types/vgfx/stroke.h>

/** Color 0xAARRGGBB, components are not multiplied by alpha */
typedef uint32_t vgfx_color_t;

/** Rule that determines what is inside of a path */
typedef enum {
	/** Winding number is not zero */
	vgfx_fill_nonzero,
	/** Winding number is odd */
	vgfx_fill_even_odd
} vgfx_fill_rule_t;

/** Compositing operator */
typedef enum {
	/** Draw over what is already there */
	vgfx_op_over,
	/** Replace what is there including transparency */
	vgfx_op_source,
	/** Make transparent */
	vgfx_op_clear,
	/** Add colors */
	vgfx_op_add,
	/* The rest draws over, but the color depends also on the old one */
	/** Multiply colors, like two foils */
	vgfx_op_multiply,
	/** Multiply inverted colors, like two projectors */
	vgfx_op_screen,
	/** Multiply dark and screen light ones by the old color */
	vgfx_op_overlay,
	/** Darker component */
	vgfx_op_darken,
	/** Lighter component */
	vgfx_op_lighten,
	/** Make the old color lighter */
	vgfx_op_color_dodge,
	/** Make the old color darker */
	vgfx_op_color_burn,
	/** Multiply dark and screen light ones by the new color */
	vgfx_op_hard_light,
	/** Like hard light, but softer */
	vgfx_op_soft_light,
	/** Difference of colors */
	vgfx_op_difference,
	/** Difference with less contrast */
	vgfx_op_exclusion
} vgfx_op_t;

/** Kind of paint */
typedef enum {
	/** Single color */
	vgfx_paint_solid,
	/** Color changes along a line */
	vgfx_paint_linear,
	/** Color changes with distance from a point */
	vgfx_paint_radial
} vgfx_paint_kind_t;

/** Color at given position in a gradient */
typedef struct {
	/** Position from 0 to 1 */
	vgfx_fix_t offset;
	vgfx_color_t color;
} vgfx_stop_t;

enum {
	vgfx_stops_max = 16
};

/** Paint */
typedef struct {
	vgfx_paint_kind_t kind;
	/** Color of solid paint */
	vgfx_color_t color;
	/** Start of linear gradient or center of radial gradient */
	vgfx_point_t p0;
	/** End of linear gradient */
	vgfx_point_t p1;
	/** Radius of radial gradient */
	vgfx_fix_t radius;
	/** Colors of gradient ordered by offset */
	vgfx_stop_t stops[vgfx_stops_max];
	size_t nstops;
} vgfx_paint_t;

/** Picture with pixels 0xAARRGGBB multiplied by alpha */
typedef struct {
	const uint32_t *pixels;
	int width;
	int height;
	/** Number of pixels between starts of rows */
	int stride;
} vgfx_image_t;

/** Clipping path. It is limited further by its parent. */
typedef struct vgfx_clip {
	unsigned refcnt;
	struct vgfx_clip *parent;
	/** Path in the coordinates of the output device */
	vgfx_path_t *path;
	vgfx_fill_rule_t rule;
} vgfx_clip_t;

/** Everything that affects drawing */
typedef struct {
	/** Transformation from user space to the output device */
	vgfx_matrix_t ctm;
	vgfx_paint_t fill;
	vgfx_paint_t stroke;
	vgfx_stroke_style_t style;
	/** Opacity from 0 to 1 that applies to everything */
	vgfx_fix_t alpha;
	vgfx_op_t op;
	/** Clipping path or @c NULL */
	vgfx_clip_t *clip;
} vgfx_state_t;

/** Operations of an output backend.
 *
 * Paths and images are in user space, the backend applies the state. This
 * allows vector formats to keep curves, strokes and gradients.
 */
typedef struct {
	/** Fill path */
	errno_t (*fill)(void *, const vgfx_state_t *, const vgfx_path_t *,
	    vgfx_fill_rule_t);
	/** Stroke path */
	errno_t (*stroke)(void *, const vgfx_state_t *, const vgfx_path_t *);
	/** Draw image to a rectangle */
	errno_t (*image)(void *, const vgfx_state_t *, const vgfx_image_t *,
	    const vgfx_rect_t *);
	/** Draw glyphs with the paint for filling, can be @c NULL. ENOTSUP
	 * means that their outlines should be filled instead.
	 */
	errno_t (*glyphs)(void *, const vgfx_state_t *, const vgfx_run_t *);
	/** Destroy backend, can be @c NULL */
	void (*destroy)(void *);
} vgfx_backend_ops_t;

struct vgfx_context;
typedef struct vgfx_context vgfx_context_t;

#endif

/** @}
 */
