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
 * Requests of scripts to servers.
 */

#ifndef NETSURF_JAVASCRIPT_QUICKJS_REQUEST_H
#define NETSURF_JAVASCRIPT_QUICKJS_REQUEST_H

#include "javascript/quickjs/binding.h"

struct nsurl;

/**
 * Start a request if the page can do it.
 *
 * Other sites have to agree with it, as in the Fetch standard.
 *
 * \param page         Address of the page
 * \param method       Method of HTTP
 * \param url          Where it goes
 * \param headers      Lines with headers of the script
 * \param data         Body or NULL
 * \param size         Size of the body
 * \param credentials  0 never sends cookies, 1 only to the site of the page
 * \param cb           Function which gets the answer
 * \param arg          Argument for it
 * \return Request for js_request_cancel(), or NULL if it was refused
 */
void *js_request_start(struct nsurl *page, const char *method,
		const char *url, const char *headers, const uint8_t *data,
		size_t size, int credentials, qjs_answer_cb_t cb, void *arg);

/**
 * Open a socket if the page can do it.
 *
 * \param page       Address of the page
 * \param url        Address with http or https
 * \param protocols  Protocols divided by commas
 * \param cb         Function which gets events
 * \param arg        Argument for it
 * \return Socket or NULL if it was refused
 */
void *js_socket_start(struct nsurl *page, const char *url,
		const char *protocols, qjs_socket_cb_t cb, void *arg);

/**
 * Stop a request, its function is not called any more.
 */
void js_request_cancel(void *request);

#endif
