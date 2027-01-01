/*
 * Copyright 2027 Manuele Conti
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
 * Newer parts of CSS written with older ones.
 *
 * LibCSS does not know nested rules, layers, conditions about features and
 * lists of selectors in :is(), :where() and :not(). Here a style sheet is
 * written again without them before it is parsed.
 */

#ifndef NETSURF_CSS_LOWER_H_
#define NETSURF_CSS_LOWER_H_

#include <stddef.h>

/**
 * Write a style sheet without newer parts.
 *
 * Rules of layers come before all others, in the order of their layers. The
 * specificity of selectors is not always the same as it was: :where() has the
 * one of its contents.
 *
 * \param text  Style sheet in an encoding which has ASCII in it
 * \param size  Its size in bytes
 * \param out   Set to the size of the result
 * \return a new text or NULL if there is not enough memory
 */
char *css_lower(const char *text, size_t size, size_t *out);

#endif
