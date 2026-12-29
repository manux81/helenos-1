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

/** @addtogroup sshd
 * @{
 */
/**
 * @file Terminal of a client
 */

/*
 * Programs see it as a service like any other console. Two services are
 * registered for each client, the second one is for standard error output.
 */

#include <adt/list.h>
#include <as.h>
#include <fibril_synch.h>
#include <io/charfield.h>
#include <io/keycode.h>
#include <macros.h>
#include <ssh/buf.h>
#include <stdio.h>
#include <stdlib.h>
#include <str.h>
#include <task.h>
#include <vfs/vfs.h>
#include <vt/vt100.h>
#include "console.h"

#define NAMESPACE "term"

enum {
	abort_check = 500000,
	/** An escape alone is the key if nothing follows so fast, us */
	escape_time = 100000,
	/** Time for programs to end after the client is gone, us */
	disconnect_time = 5000000,
	max_size = 1000,
	tab_width = 8
};

typedef struct {
	link_t link;
	cons_event_t event;
} event_t;

/** Program waiting for input */
typedef struct {
	link_t link;
} waiter_t;

/** One of the services */
typedef struct {
	console_t *console;
	con_srvs_t srvs;
	service_id_t id;
	char name[40];
	bool errors;
} service_t;

struct console {
	link_t link;
	console_params_t params;
	service_t services[2];
	/** Number of connected programs */
	unsigned connections;
	bool aborted;

	/** Input */
	fibril_mutex_t lock;
	fibril_condvar_t cv;
	uint8_t *input;
	size_t input_size;
	size_t input_capacity;
	bool input_ended;
	list_t events;
	/** Programs waiting for input, the last one is the first */
	list_t waiters;
	/** Character of more bytes */
	char32_t partial;
	int missing;

	/** Output */
	fibril_mutex_t out_lock;
	vt100_t *vt;
	buf_t output;
	sysarg_t col;
	sysarg_t row;
	char_attrs_t attrs;
	/** Those which the client uses now */
	char_attrs_t sent;
	bool visible;
	charfield_t *shared;
	sysarg_t shared_cols;
	sysarg_t shared_rows;
};

static FIBRIL_MUTEX_INITIALIZE(consoles_lock);
static FIBRIL_CONDVAR_INITIALIZE(consoles_cv);
static LIST_INITIALIZE(consoles);
static loc_srv_t *server;

static service_t *get_service(con_srv_t *srv)
{
	return srv->srvs->sarg;
}

static console_t *get_console(con_srv_t *srv)
{
	return get_service(srv)->console;
}

static bool is_terminal(console_t *console)
{
	return console->vt != NULL;
}

/*
 * Input
 */

/** Add an event, the lock is held. */
static void add_event(console_t *console, const cons_event_t *event)
{
	event_t *item = malloc(sizeof(event_t));

	if (item == NULL)
		return;
	link_initialize(&item->link);
	item->event = *event;
	list_append(&item->link, &console->events);
}

static void add_key(console_t *console, keymod_t mods, keycode_t key,
    char32_t c)
{
	cons_event_t event = {
		.type = CEV_KEY,
		.ev.key = {
			.type = KEY_PRESS,
			.mods = mods,
			.key = key,
			.c = c
		}
	};

	add_event(console, &event);
	event.ev.key.type = KEY_RELEASE;
	add_event(console, &event);
}

static void vt_key(void *arg, keymod_t mods, keycode_t key, char c)
{
	add_key(arg, mods, key, (unsigned char) c);
}

static void vt_pos(void *arg, pos_event_t *pos)
{
	cons_event_t event = { .type = CEV_POS, .ev.pos = *pos };

	add_event(arg, &event);
}

/** Translate a byte from the client to keys. */
static void process_byte(console_t *console, uint8_t byte)
{
	if (byte < 0x80 || console->vt->state != vts_base) {
		console->missing = 0;
		vt100_rcvd_char(console->vt, byte);
		return;
	}
	/* The decoder of keys does not know UTF-8 */
	if (byte >= 0xf0) {
		console->partial = byte & 0x07;
		console->missing = 3;
	} else if (byte >= 0xe0) {
		console->partial = byte & 0x0f;
		console->missing = 2;
	} else if (byte >= 0xc0) {
		console->partial = byte & 0x1f;
		console->missing = 1;
	} else if (console->missing > 0) {
		console->partial = console->partial << 6 | (byte & 0x3f);
		if (--console->missing == 0)
			add_key(console, 0, 0, console->partial);
	}
}

static void remove_input(console_t *console, size_t count)
{
	console->input_size -= count;
	memmove(console->input, console->input + count, console->input_size);
}

/** Wait until there is something for the program.
 *
 * The program which has asked as the last one gets it. The one which has
 * ended while it was waiting would take a key from the shell otherwise. The
 * lock is held.
 *
 * @param events Translated events are enough
 * @return @c false if nothing will come any more
 */
static bool wait_input(console_t *console, bool events)
{
	waiter_t waiter;
	bool some;

	link_initialize(&waiter.link);
	list_prepend(&waiter.link, &console->waiters);
	while (true) {
		bool first = list_first(&console->waiters) == &waiter.link;

		some = console->input_size > 0 ||
		    (events && !list_empty(&console->events));
		if ((some && first) || console->input_ended || console->aborted)
			break;
		if (events && first && console->vt->state == vts_1b) {
			if (fibril_condvar_wait_timeout(&console->cv,
			    &console->lock, escape_time) == ETIMEOUT &&
			    console->vt->state == vts_1b) {
				console->vt->state = vts_base;
				add_key(console, 0, KC_ESCAPE, 0x1b);
			}
		} else {
			fibril_condvar_wait(&console->cv, &console->lock);
		}
	}
	list_remove(&waiter.link);
	fibril_condvar_broadcast(&console->cv);
	return some && !console->aborted;
}

static errno_t op_read(con_srv_t *srv, void *data, size_t size, size_t *nread)
{
	console_t *console = get_console(srv);

	*nread = 0;
	if (get_service(srv)->errors)
		return ENOTSUP;
	fibril_mutex_lock(&console->lock);
	if (size > 0 && wait_input(console, false)) {
		*nread = min(size, console->input_size);
		memcpy(data, console->input, *nread);
		remove_input(console, *nread);
	}
	fibril_mutex_unlock(&console->lock);
	if (*nread > 0)
		console->params.taken(console->params.arg, *nread);
	return EOK;
}

static errno_t op_get_event(con_srv_t *srv, cons_event_t *event)
{
	console_t *console = get_console(srv);
	size_t taken = 0;
	event_t *item;
	errno_t rc = EOK;

	if (!is_terminal(console))
		return ENOTSUP;
	fibril_mutex_lock(&console->lock);
	while (list_empty(&console->events)) {
		if (!wait_input(console, true)) {
			rc = EIO;
			break;
		}
		while (list_empty(&console->events) && console->input_size > 0) {
			uint8_t byte = console->input[0];

			remove_input(console, 1);
			process_byte(console, byte);
			taken++;
		}
	}
	if (rc == EOK) {
		item = list_get_instance(list_first(&console->events), event_t,
		    link);
		list_remove(&item->link);
		*event = item->event;
		free(item);
	}
	fibril_mutex_unlock(&console->lock);
	if (taken > 0)
		console->params.taken(console->params.arg, taken);
	return rc;
}

/** Add data from the client. */
void console_put_input(console_t *console, const uint8_t *data, size_t size)
{
	fibril_mutex_lock(&console->lock);
	if (size > console->input_capacity - console->input_size) {
		size_t capacity = 2 * (console->input_size + size);
		uint8_t *bigger = realloc(console->input, capacity);

		if (bigger == NULL) {
			fibril_mutex_unlock(&console->lock);
			return;
		}
		console->input = bigger;
		console->input_capacity = capacity;
	}
	memcpy(console->input + console->input_size, data, size);
	console->input_size += size;
	fibril_condvar_broadcast(&console->cv);
	fibril_mutex_unlock(&console->lock);
}

/** The client will not send anything more. */
void console_end_input(console_t *console)
{
	fibril_mutex_lock(&console->lock);
	console->input_ended = true;
	fibril_condvar_broadcast(&console->cv);
	fibril_mutex_unlock(&console->lock);
}

/** The client is not there any more. */
void console_abort(console_t *console)
{
	fibril_mutex_lock(&console->lock);
	console->aborted = true;
	for (int i = 0; i < 2; i++)
		console->services[i].srvs.aborted = true;
	fibril_condvar_broadcast(&console->cv);
	fibril_mutex_unlock(&console->lock);
}

/*
 * Output
 */

static void vt_putuchar(void *arg, char32_t ch)
{
	console_t *console = arg;
	char text[STR_BOUNDS(1)];
	size_t size = 0;

	if (chr_encode(ch, text, &size, sizeof(text)) == EOK)
		buf_raw(&console->output, text, size);
}

static void vt_puts(void *arg, const char *text)
{
	console_t *console = arg;

	buf_raw(&console->output, text, str_size(text));
}

static void vt_flush(void *arg)
{
	(void) arg;
}

static vt100_cb_t vt_cb = {
	.putuchar = vt_putuchar,
	.control_puts = vt_puts,
	.flush = vt_flush,
	.key = vt_key,
	.pos_event = vt_pos
};

static void begin_output(console_t *console)
{
	fibril_mutex_lock(&console->out_lock);
}

/** Send what was written. */
static errno_t end_output(console_t *console)
{
	errno_t rc = EOK;

	if (console->output.failed)
		rc = ENOMEM;
	else if (console->output.size > 0) {
		rc = console->params.send(console->params.arg, false,
		    console->output.data, console->output.size);
	}
	console->output.size = 0;
	console->output.failed = false;
	fibril_mutex_unlock(&console->out_lock);
	return rc;
}

/** Get the nearest color from the cube of 6 x 6 x 6 colors. */
static unsigned cube_color(pixel_t color)
{
	return 16 + (RED(color) * 5 + 127) / 255 * 36 +
	    (GREEN(color) * 5 + 127) / 255 * 6 +
	    (BLUE(color) * 5 + 127) / 255;
}

/** Get parameters of the sequence for a pair of colors. */
static void index_colors(const char_attr_index_t *index, char *text,
    size_t size)
{
	bool bright = (index->attr & CATTR_BRIGHT) != 0;
	unsigned bg = color_map[index->bgcolor & 7];
	unsigned fg = color_map[index->fgcolor & 7];

	/* Bars of applications, a letter which opens a menu is red there */
	if (bg == CI_WHITE && (fg == CI_BLACK || fg == CI_RED)) {
		str_cpy(text, size, fg == CI_RED ? "0;7;4" : "0;7");
		return;
	}
	str_cpy(text, size, "0");
	if (bg != CI_BLACK)
		(void) snprintf(text, size, "0;%u", 40 + bg);
	/*
	 * Bright colors cannot be read on a light background, those which
	 * are too dark on a black one are exceptions.
	 */
	if (fg == CI_WHITE && bg == CI_BLACK) {
		str_append(text, size, bright ? ";1" : "");
	} else {
		size_t length = str_size(text);

		(void) snprintf(text + length, size - length, ";%u",
		    (bright && (fg == CI_BLUE || fg == CI_BLACK || bg !=
		    CI_BLACK) ? 90 : 30) + fg);
	}
}

/** Set colors.
 *
 * Usual text and background are those which the user has in his terminal, not
 * black and white.
 */
static void set_attr(console_t *console, char_attrs_t attrs)
{
	char text[64] = "0";

	if (attrs_same(console->sent, attrs))
		return;
	console->sent = attrs;
	switch (attrs.type) {
	case CHAR_ATTR_STYLE:
		if (attrs.val.style == STYLE_EMPHASIS)
			str_cpy(text, sizeof(text), "0;1");
		else if (attrs.val.style == STYLE_INVERTED)
			str_cpy(text, sizeof(text), "0;7");
		else if (attrs.val.style == STYLE_SELECTED)
			str_cpy(text, sizeof(text), "0;44;97");
		break;
	case CHAR_ATTR_INDEX:
		index_colors(&attrs.val.index, text, sizeof(text));
		break;
	case CHAR_ATTR_RGB:
		/* Many terminals do not know more than 256 colors */
		(void) snprintf(text, sizeof(text), "0;48;5;%u;38;5;%u",
		    cube_color(attrs.val.rgb.bgcolor),
		    cube_color(attrs.val.rgb.fgcolor));
		break;
	}
	/* Functions for strings do not allow the escape */
	vt_puts(console, "\033[");
	vt_puts(console, text);
	vt_puts(console, "m");
}

static void new_line(console_t *console)
{
	const char_attrs_t normal = {
		.type = CHAR_ATTR_STYLE,
		.val.style = STYLE_NORMAL
	};
	char_attrs_t attrs = console->sent;

	console->col = 0;
	if (console->row + 1 < console->vt->rows) {
		buf_raw(&console->output, "\r\n", 2);
		console->row++;
		return;
	}
	/* Terminals fill the new row by the current background */
	set_attr(console, normal);
	buf_raw(&console->output, "\r\n", 2);
	set_attr(console, attrs);
}

static void put_char(console_t *console, char32_t ch)
{
	switch (ch) {
	case '\n':
		new_line(console);
		break;
	case '\r':
		buf_raw(&console->output, "\r", 1);
		console->col = 0;
		break;
	case '\b':
		if (console->col > 0) {
			buf_raw(&console->output, "\b", 1);
			console->col--;
		}
		break;
	case '\t':
		do {
			put_char(console, ' ');
		} while (console->col % tab_width != 0);
		break;
	default:
		/* Programs must not send sequences by themselves */
		if (ch < ' ' || (ch >= 0x7f && ch < 0xa0))
			break;
		vt_putuchar(console, ch);
		console->col++;
		if (console->col >= console->vt->cols)
			new_line(console);
		break;
	}
}

static errno_t op_write(con_srv_t *srv, void *data, size_t size,
    size_t *nwritten)
{
	service_t *service = get_service(srv);
	console_t *console = service->console;
	size_t offset = 0;
	errno_t rc;

	if (console->aborted)
		return EIO;
	if (!is_terminal(console)) {
		rc = console->params.send(console->params.arg, service->errors,
		    data, size);
	} else {
		begin_output(console);
		while (offset < size)
			put_char(console, str_decode(data, &offset, size));
		rc = end_output(console);
	}
	if (rc == EOK)
		*nwritten = size;
	return rc;
}

static void op_sync(con_srv_t *srv)
{
	(void) srv;
}

static void op_clear(con_srv_t *srv)
{
	console_t *console = get_console(srv);

	if (!is_terminal(console))
		return;
	begin_output(console);
	vt100_cls(console->vt);
	vt100_set_pos(console->vt, 0, 0);
	console->col = 0;
	console->row = 0;
	(void) end_output(console);
}

static void op_set_pos(con_srv_t *srv, sysarg_t col, sysarg_t row)
{
	console_t *console = get_console(srv);

	if (!is_terminal(console))
		return;
	begin_output(console);
	console->col = min(col, console->vt->cols - 1);
	console->row = min(row, console->vt->rows - 1);
	vt100_set_pos(console->vt, console->col, console->row);
	(void) end_output(console);
}

static errno_t op_get_pos(con_srv_t *srv, sysarg_t *col, sysarg_t *row)
{
	console_t *console = get_console(srv);

	if (!is_terminal(console))
		return ENOTSUP;
	*col = console->col;
	*row = console->row;
	return EOK;
}

static errno_t op_get_size(con_srv_t *srv, sysarg_t *cols, sysarg_t *rows)
{
	console_t *console = get_console(srv);

	if (!is_terminal(console))
		return ENOTSUP;
	*cols = console->vt->cols;
	*rows = console->vt->rows;
	return EOK;
}

static errno_t op_get_color_cap(con_srv_t *srv, console_caps_t *caps)
{
	if (!is_terminal(get_console(srv)))
		return ENOTSUP;
	*caps = CONSOLE_CAP_CURSORCTL | CONSOLE_CAP_STYLE |
	    CONSOLE_CAP_INDEXED | CONSOLE_CAP_RGB;
	return EOK;
}

static void set_attrs(con_srv_t *srv, char_attrs_t attrs)
{
	console_t *console = get_console(srv);

	if (!is_terminal(console))
		return;
	begin_output(console);
	set_attr(console, attrs);
	console->attrs = attrs;
	(void) end_output(console);
}

static void op_set_style(con_srv_t *srv, console_style_t style)
{
	char_attrs_t attrs = { .type = CHAR_ATTR_STYLE, .val.style = style };

	set_attrs(srv, attrs);
}

static void op_set_color(con_srv_t *srv, console_color_t bg, console_color_t fg,
    console_color_attr_t attr)
{
	char_attrs_t attrs = {
		.type = CHAR_ATTR_INDEX,
		.val.index = { .bgcolor = bg, .fgcolor = fg, .attr = attr }
	};

	set_attrs(srv, attrs);
}

static void op_set_rgb_color(con_srv_t *srv, pixel_t bg, pixel_t fg)
{
	char_attrs_t attrs = {
		.type = CHAR_ATTR_RGB,
		.val.rgb = { .bgcolor = bg, .fgcolor = fg }
	};

	set_attrs(srv, attrs);
}

static void op_set_visible(con_srv_t *srv, bool visible)
{
	console_t *console = get_console(srv);

	if (!is_terminal(console))
		return;
	begin_output(console);
	vt100_cursor_visibility(console->vt, visible);
	console->visible = visible;
	(void) end_output(console);
}

static errno_t op_set_caption(con_srv_t *srv, const char *caption)
{
	console_t *console = get_console(srv);

	if (!is_terminal(console))
		return ENOTSUP;
	begin_output(console);
	vt100_set_title(console->vt, *caption != '\0' ? caption : "HelenOS");
	return end_output(console);
}

static errno_t op_map(con_srv_t *srv, sysarg_t cols, sysarg_t rows,
    charfield_t **rbuf)
{
	console_t *console = get_console(srv);
	void *data;

	if (!is_terminal(console))
		return ENOTSUP;
	if (cols == 0 || rows == 0 || cols > max_size || rows > max_size)
		return EINVAL;
	if (console->shared != NULL)
		return EBUSY;
	data = as_area_create(AS_AREA_ANY, cols * rows * sizeof(charfield_t),
	    AS_AREA_READ | AS_AREA_WRITE | AS_AREA_CACHEABLE, AS_AREA_UNPAGED);
	if (data == AS_MAP_FAILED)
		return ENOMEM;
	console->shared = data;
	console->shared_cols = cols;
	console->shared_rows = rows;
	*rbuf = data;
	return EOK;
}

static void op_unmap(con_srv_t *srv)
{
	console_t *console = get_console(srv);
	void *data;

	fibril_mutex_lock(&console->out_lock);
	data = console->shared;
	console->shared = NULL;
	fibril_mutex_unlock(&console->out_lock);
	if (data != NULL)
		(void) as_area_destroy(data);
}

/** Send a rectangle from the shared memory. */
static void op_update(con_srv_t *srv, sysarg_t c0, sysarg_t r0, sysarg_t c1,
    sysarg_t r1)
{
	console_t *console = get_console(srv);

	if (!is_terminal(console))
		return;
	begin_output(console);
	c1 = min(c1, min(console->shared_cols, console->vt->cols));
	r1 = min(r1, min(console->shared_rows, console->vt->rows));
	if (console->shared == NULL || c0 >= c1 || r0 >= r1) {
		(void) end_output(console);
		return;
	}
	if (console->visible)
		vt100_cursor_visibility(console->vt, false);
	for (sysarg_t row = r0; row < r1; row++) {
		vt100_set_pos(console->vt, c0, row);
		for (sysarg_t col = c0; col < c1; col++) {
			charfield_t field = console->shared[row *
			    console->shared_cols + col];

			set_attr(console, field.attrs);
			vt_putuchar(console, field.ch < ' ' ? ' ' : field.ch);
		}
	}
	set_attr(console, console->attrs);
	vt100_set_pos(console->vt, console->col, console->row);
	if (console->visible)
		vt100_cursor_visibility(console->vt, true);
	(void) end_output(console);
}

/*
 * Services
 */

static errno_t op_open(con_srvs_t *srvs, con_srv_t *srv)
{
	(void) srvs;
	(void) srv;
	return EOK;
}

static errno_t op_close(con_srv_t *srv)
{
	(void) srv;
	return EOK;
}

static con_ops_t con_ops = {
	.open = op_open,
	.close = op_close,
	.read = op_read,
	.write = op_write,
	.sync = op_sync,
	.clear = op_clear,
	.set_pos = op_set_pos,
	.get_pos = op_get_pos,
	.get_size = op_get_size,
	.get_color_cap = op_get_color_cap,
	.set_style = op_set_style,
	.set_color = op_set_color,
	.set_rgb_color = op_set_rgb_color,
	.set_cursor_visibility = op_set_visible,
	.set_caption = op_set_caption,
	.get_event = op_get_event,
	.map = op_map,
	.unmap = op_unmap,
	.update = op_update
};

/** Find a service and count its new connection. */
static service_t *find_service(service_id_t id)
{
	service_t *found = NULL;

	fibril_mutex_lock(&consoles_lock);
	list_foreach(consoles, link, console_t, console) {
		for (int i = 0; i < 2; i++) {
			if (console->services[i].id == id && !console->aborted)
				found = &console->services[i];
		}
	}
	if (found != NULL)
		found->console->connections++;
	fibril_mutex_unlock(&consoles_lock);
	return found;
}

static void client_connection(ipc_call_t *icall, void *arg)
{
	service_t *service = find_service(ipc_get_arg2(icall));

	(void) arg;
	if (service == NULL) {
		async_answer_0(icall, ENOENT);
		return;
	}
	(void) con_conn(icall, &service->srvs);

	fibril_mutex_lock(&consoles_lock);
	service->console->connections--;
	fibril_condvar_broadcast(&consoles_cv);
	fibril_mutex_unlock(&consoles_lock);
}

/** Register this task as a server of consoles. */
errno_t console_server_init(void)
{
	async_set_fallback_port_handler(client_connection, NULL);
	return loc_server_register("sshd", &server);
}

/** Start on an empty screen.
 *
 * Nobody knows where the cursor of the client is, but positions are absolute.
 * What is on the screen is scrolled away, so that it can be found again.
 */
static void empty_screen(console_t *console)
{
	for (sysarg_t i = 0; i < console->vt->rows; i++)
		buf_raw(&console->output, "\r\n", 2);
	vt_puts(console, "\033[H");
	console->col = 0;
	console->row = 0;
}

/** Create a console.
 *
 * @param params Functions and size
 * @param rconsole Place to store the console
 */
errno_t console_create(const console_params_t *params, console_t **rconsole)
{
	static unsigned counter;
	console_t *console = calloc(1, sizeof(console_t));
	errno_t rc = EOK;

	if (console == NULL)
		return ENOMEM;
	link_initialize(&console->link);
	console->params = *params;
	fibril_mutex_initialize(&console->lock);
	fibril_condvar_initialize(&console->cv);
	fibril_mutex_initialize(&console->out_lock);
	list_initialize(&console->events);
	list_initialize(&console->waiters);
	console->visible = true;
	console->attrs.type = CHAR_ATTR_STYLE;
	console->attrs.val.style = STYLE_NORMAL;
	console->sent = console->attrs;
	if (params->cols > 0 && params->rows > 0) {
		console->vt = vt100_create(console, min(params->cols, max_size),
		    min(params->rows, max_size), &vt_cb);
		if (console->vt == NULL) {
			free(console);
			return ENOMEM;
		}
		console->vt->enable_rgb = true;
		/* It is sent with the first output of a program */
		empty_screen(console);
	}

	fibril_mutex_lock(&consoles_lock);
	counter++;
	for (int i = 0; i < 2 && rc == EOK; i++) {
		service_t *service = &console->services[i];

		service->console = console;
		service->errors = i == 1;
		con_srvs_init(&service->srvs);
		service->srvs.ops = &con_ops;
		service->srvs.sarg = service;
		service->srvs.abort_timeout = abort_check;
		(void) snprintf(service->name, sizeof(service->name),
		    NAMESPACE "/ssh%u.%d", counter, i);
		rc = loc_service_register(server, service->name,
		    fallback_port_id, &service->id);
	}
	if (rc == EOK)
		list_append(&console->link, &consoles);
	fibril_mutex_unlock(&consoles_lock);
	if (rc != EOK) {
		if (console->services[0].id != 0) {
			(void) loc_service_unregister(server,
			    console->services[0].id);
		}
		if (console->vt != NULL)
			vt100_destroy(console->vt);
		free(console);
		return rc;
	}
	*rconsole = console;
	return EOK;
}

/** Destroy a console after all programs disconnect from it. */
void console_destroy(console_t *console)
{
	errno_t rc = EOK;

	console_abort(console);
	for (int i = 0; i < 2; i++) {
		(void) loc_service_unregister(server,
		    console->services[i].id);
	}

	fibril_mutex_lock(&consoles_lock);
	while (console->connections > 0 && rc == EOK) {
		rc = fibril_condvar_wait_timeout(&consoles_cv, &consoles_lock,
		    disconnect_time);
	}
	list_remove(&console->link);
	fibril_mutex_unlock(&consoles_lock);
	/* A program started by the shell can still use it, so keep it */
	if (rc != EOK)
		return;

	while (!list_empty(&console->events)) {
		event_t *item = list_get_instance(list_first(&console->events),
		    event_t, link);

		list_remove(&item->link);
		free(item);
	}
	if (console->shared != NULL)
		(void) as_area_destroy(console->shared);
	if (console->vt != NULL)
		vt100_destroy(console->vt);
	buf_fini(&console->output);
	free(console->input);
	free(console);
}

/** Change size of the terminal. */
void console_resize(console_t *console, unsigned cols, unsigned rows)
{
	cons_event_t event = { .type = CEV_RESIZE };

	if (!is_terminal(console) || cols == 0 || rows == 0)
		return;
	fibril_mutex_lock(&console->out_lock);
	vt100_resize(console->vt, min(cols, max_size), min(rows, max_size));
	console->col = min(console->col, console->vt->cols - 1);
	console->row = min(console->row, console->vt->rows - 1);
	fibril_mutex_unlock(&console->out_lock);

	fibril_mutex_lock(&console->lock);
	add_event(console, &event);
	fibril_condvar_broadcast(&console->cv);
	fibril_mutex_unlock(&console->lock);
}

/** Return the terminal of the client to its usual state. */
void console_reset(console_t *console)
{
	if (!is_terminal(console))
		return;
	begin_output(console);
	vt_puts(console, "\033[0m\033[?25h");
	(void) end_output(console);
}

/** Open files for a program.
 *
 * @param fd Place to store the file for input and output
 * @param error_fd Place to store the file for errors
 */
errno_t console_open(console_t *console, int *fd, int *error_fd)
{
	char path[64];
	errno_t rc;

	(void) snprintf(path, sizeof(path), "/loc/%s",
	    console->services[0].name);
	rc = vfs_lookup_open(path, WALK_REGULAR, MODE_READ | MODE_WRITE, fd);
	if (rc != EOK)
		return rc;
	/* Errors are on the same terminal */
	if (!is_terminal(console)) {
		(void) snprintf(path, sizeof(path), "/loc/%s",
		    console->services[1].name);
	}
	rc = vfs_lookup_open(path, WALK_REGULAR, MODE_WRITE, error_fd);
	if (rc != EOK)
		(void) vfs_put(*fd);
	return rc;
}

/** @}
 */
