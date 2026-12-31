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
 * Pictures SVG which are written in a page
 */

#ifndef NETSURF_HTML_SVG_H
#define NETSURF_HTML_SVG_H

#include <stdbool.h>
#include <stdint.h>

struct dom_node;
struct nsurl;

/** Is a node the element svg? */
bool html_is_svg(struct dom_node *node);

/**
 * Make an address which holds a picture written in a page.
 *
 * \param node    The element svg
 * \param colour  0xAARRGGBB, color of text around it
 * \return Address or NULL if there is no memory
 */
struct nsurl *html_svg_url(struct dom_node *node, uint32_t colour);

#endif
