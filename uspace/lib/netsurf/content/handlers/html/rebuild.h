/*
 * Copyright 2026 Manuele Conti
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
 * Making of boxes after a change of the document.
 */

#ifndef NETSURF_HTML_REBUILD_H
#define NETSURF_HTML_REBUILD_H

#include <stdbool.h>

struct html_content;

/**
 * Make boxes again soon.
 *
 * More calls before it happens are one. Nothing is done before the page has
 * its first boxes.
 *
 * \param html    Page whose document was changed
 * \param styles  Style sheets were changed too
 */
void html_rebuild_later(struct html_content *html, bool styles);

/**
 * Make boxes again now if they are planned.
 *
 * All boxes of the page can be other ones after it.
 *
 * \param html  Page
 */
void html_rebuild_now(struct html_content *html);

/**
 * Make boxes for a script while the page is being loaded.
 *
 * Scripts can ask for sizes and styles before the page is shown. Such boxes
 * have no pictures and they are made again after changes, until all of this
 * has taken too much time.
 *
 * \param html  Page
 */
void html_layout_early(struct html_content *html);

/**
 * Forget boxes which html_layout_early() has made.
 *
 * \param html  Page
 */
void html_leave_early(struct html_content *html);

/**
 * Forget what html_rebuild_later() has planned.
 *
 * \param html  Page which is going to be destroyed
 */
void html_rebuild_cancel(struct html_content *html);

#endif
