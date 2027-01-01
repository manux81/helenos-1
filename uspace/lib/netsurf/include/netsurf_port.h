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

/** @addtogroup netsurf
 * @{
 */
/**
 * @file What the application gives to NetSurf besides its tables
 */

#ifndef _NETSURF_PORT_H
#define _NETSURF_PORT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "utils/errors.h"

extern nserror (*port_file_fetcher)(void);
/** Schedule a timer of a page, NULL uses the same function as others */
extern nserror (*port_script_timer)(int, void (*)(void *), void *);
extern nserror port_schedule_script(int, void (*)(void *), void *);
struct content;
struct nsurl;
/** A page has a font. Its size is not known before it is loaded.
 *
 * Arguments are the page, name of the family, weight, whether it is italic
 * and the address of the font.
 */
extern void (*port_web_font)(struct content *, const char *, int, bool,
    struct nsurl *);
/** Fonts of a page were loaded, measure its text again. */
extern void port_web_fonts_loaded(struct content *);

struct redraw_context;
struct rect;
/** Start to draw something which is transparent as a whole.
 *
 * @return Pixels under it, or NULL if they are not known. Then everything is
 *         drawn with port_opacity.
 */
extern void *(*port_group_start)(const struct redraw_context *,
    const struct rect *);
/** Finish it.
 *
 * The last argument is the opacity from 0 to 256.
 */
extern void (*port_group_end)(const struct redraw_context *, void *, int);

/** Color of a gradient */
typedef struct {
	/** From 0 at the start to 1 at the end, it can be larger */
	float position;
	/** 0xAARRGGBB */
	uint32_t color;
} port_stop_t;

#define PORT_STOPS 16

typedef struct {
	bool radial;
	/** Start of a linear gradient or the center */
	float x0, y0;
	/** End of a linear gradient or radii */
	float x1, y1;
	int count;
	port_stop_t stops[PORT_STOPS];
} port_gradient_t;

typedef struct {
	bool inside;
	/** 0xAARRGGBB */
	uint32_t color;
	float x, y, blur, spread;
} port_shadow_t;

/** Drawing of boxes with round corners. Functions can be NULL.
 *
 * Radii are x and y for each corner, clockwise from the top left one.
 */
typedef struct {
	/** Fill a rectangle by a color of NetSurf, or by a gradient */
	void (*fill)(const struct redraw_context *, const struct rect *,
	    const float *, uint32_t, const port_gradient_t *);
	/** Widths and colors 0xAARRGGBB are for top, right, bottom and left */
	void (*border)(const struct redraw_context *, const struct rect *,
	    const float *, const int *, const uint32_t *);
	void (*shadow)(const struct redraw_context *, const struct rect *,
	    const float *, const port_shadow_t *);
	/** Remember corners, so that nothing is drawn outside of them */
	void *(*corners_start)(const struct redraw_context *,
	    const struct rect *, const float *);
	/** The argument can be NULL */
	void (*corners_end)(const struct redraw_context *, void *);
} port_paint_t;

extern port_paint_t port_paint;

/** Answer of a server for a script */
typedef struct {
	/** Status of HTTP */
	int status;
	/** Lines with headers */
	const char *headers;
	const uint8_t *data;
	size_t size;
	/** What went wrong, or NULL */
	const char *error;
} port_answer_t;

/** Start a request of a script, NULL if there is no network.
 *
 * Arguments are the address, method, lines with headers, body and its size,
 * whether cookies are sent, and the function which gets the answer. It does
 * not follow redirects.
 *
 * @return Request for port_request_cancel() or NULL
 */
extern void *(*port_request_start)(struct nsurl *, const char *, const char *,
    const uint8_t *, size_t, bool, void (*)(void *, const port_answer_t *),
    void *);
/** The function is not called any more. */
extern void (*port_request_cancel)(void *);

/** What happens to a connection of a WebSocket */
typedef enum {
	/** Connected, data are the chosen protocol */
	port_socket_open,
	port_socket_text,
	port_socket_binary,
	/** The end, the number is the code and data are the reason */
	port_socket_closed
} port_socket_event_t;

typedef void (*port_socket_cb_t)(void *, port_socket_event_t, int,
    const uint8_t *, size_t);

/** Connect to an address with http or https instead of ws and wss.
 *
 * Next arguments are protocols divided by commas and the origin of the page.
 * Nothing is valid after the function got port_socket_closed.
 */
extern void *(*port_socket_start)(struct nsurl *, const char *, const char *,
    port_socket_cb_t, void *);
/** Send a message, it is a text if the argument is true. */
extern bool (*port_socket_send)(void *, bool, const uint8_t *, size_t);
/** Close the connection, its function is still called. */
extern void (*port_socket_close)(void *, int, const char *);
/** Close it at once, the function is not called any more. */
extern void (*port_socket_drop)(void *);
/** Get random bytes which can not be guessed. */
extern bool (*port_random)(uint8_t *, size_t);
/** Find a script which was read by the engine before.
 *
 * Arguments are its name, the source and places for the code, which has to be
 * freed.
 */
extern bool (*port_code_find)(const char *, const char *, size_t, uint8_t **,
    size_t *);
/** Remember a script after it was read: name, source and code. */
extern void (*port_code_store)(const char *, const char *, size_t,
    const uint8_t *, size_t);
/** A window was scrolled. */
struct browser_window;
extern void port_scrolled(struct browser_window *);
/** Get area of the window which stays there while its page is scrolled, by
 * its number from 0. */
struct rect;
extern bool port_fixed_area(struct browser_window *, unsigned, struct rect *);

/** Work which takes time */
typedef enum {
	port_work_html,
	port_work_css,
	/** Reading of a module, before it runs */
	port_work_compile,
	port_work_script,
	/** Finding of styles and making of boxes */
	port_work_boxes,
	port_work_layout,
	port_work_picture,
	port_work_font,
	port_work_unpack,
	port_work_draw,
	port_work_count
} port_work_t;

/** Work starts, it can be inside another one.
 *
 * The second argument says what it is about, or it is NULL.
 */
extern void (*port_trace_begin)(port_work_t, const char *);
/** The last work that has started ends. */
extern void (*port_trace_end)(void);

/** Opacity of what is drawn now, 0 to 256. Plotters have to use it. */
extern int port_opacity;

#endif

/** @}
 */
