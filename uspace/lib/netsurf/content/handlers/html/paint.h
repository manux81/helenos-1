/*
 * Copyright 2026 Manuele Conti <conti.manuele@gmail.com>
 *
 * This file is part of NetSurf, http://www.netsurf-browser.org/
 *
 * NetSurf is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; version 2 of the License.
 *
 * NetSurf is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <http://www.gnu.org/licenses/>.
 */

/**
 * \file
 * Round corners, shadows and gradients of boxes
 */

#ifndef NETSURF_HTML_PAINT_H
#define NETSURF_HTML_PAINT_H

#include <stdbool.h>

#include <libcss/libcss.h>
#include <libwapcaplet/libwapcaplet.h>

#include "netsurf/types.h"

struct box;
struct redraw_context;

/** Is the background image a gradient, which is not loaded? */
bool html_paint_is_gradient(lwc_string *uri);

/** Get gradients of the background or NULL */
const char *html_paint_gradient(const css_computed_style *style);

/**
 * Get radii of corners in pixels
 *
 * \param style   Style of the box
 * \param u       Units
 * \param width   Width with borders, already scaled
 * \param height  Height with borders, already scaled
 * \param scale   Scale
 * \param radii   Place for x and y of corners, clockwise from the top left one
 * \return false if all corners are square
 */
bool html_paint_radii(const css_computed_style *style, const css_unit_ctx *u,
		int width, int height, float scale, float radii[8]);

/** How far from the box shadows can be, 0 if there are none */
int html_paint_shadow_extent(const css_computed_style *style,
		const css_unit_ctx *u, float scale);

/** Draw shadows outside of a box or inside of it */
void html_paint_shadows(const css_computed_style *style, const css_unit_ctx *u,
		const struct rect *r, const float radii[8], float scale,
		bool inside, const struct redraw_context *ctx);

/** Draw a color and gradients of the background */
void html_paint_background(const css_computed_style *style,
		const css_unit_ctx *u, const struct rect *r,
		const float radii[8], float scale, colour color,
		const struct redraw_context *ctx);

/** Draw borders with round corners, false if it has to be done as usual */
bool html_paint_borders(const struct box *box, const css_unit_ctx *u,
		const struct rect *r, float scale,
		const struct redraw_context *ctx);

#endif
