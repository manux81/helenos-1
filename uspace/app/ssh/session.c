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

/** @addtogroup ssh
 * @{
 */
/**
 * @file Running programs on the server, RFC 4254
 */

#include <clipboard.h>
#include <fibril.h>
#include <io/keycode.h>
#include <mem.h>
#include <ssh/prompt.h>
#include <stdio.h>
#include <stdlib.h>
#include <str.h>
#include "session.h"
#include "term.h"

enum {
	/** How much the server can send before we have to allow more */
	window_size = 1024 * 1024,
	packet_size = 32768,
	/** Size of parts of a file */
	part_size = 16384,
	/** We have only one channel and this is its number */
	channel_id = 0
};

typedef struct {
	ssh_t *ssh;
	const session_params_t *params;
	/** Number of the channel for the server */
	uint32_t peer;
	/** The largest data the server accepts at once */
	uint32_t peer_packet;
	/** What was received and not allowed again yet */
	uint32_t received;

	term_t *term;
	console_ctrl_t *console;
	int status;

	fibril_mutex_t lock;
	fibril_condvar_t cv;
	/** How much we can send */
	uint32_t window;
	bool closed;
} session_t;

static void begin_message(buf_t *buf, session_t *session, uint8_t number)
{
	buf_init(buf);
	buf_u8(buf, number);
	buf_u32(buf, session->peer);
}

/** Send data to the program, wait until the server can take them. */
static errno_t send_data(session_t *session, const uint8_t *data, size_t size)
{
	while (size > 0) {
		size_t part;
		buf_t message;
		errno_t rc;

		fibril_mutex_lock(&session->lock);
		while (session->window == 0 && !session->closed)
			fibril_condvar_wait(&session->cv, &session->lock);
		if (session->closed) {
			fibril_mutex_unlock(&session->lock);
			return EPIPE;
		}
		part = size;
		if (part > session->window)
			part = session->window;
		if (part > session->peer_packet)
			part = session->peer_packet;
		if (part > part_size)
			part = part_size;
		session->window -= part;
		fibril_mutex_unlock(&session->lock);

		begin_message(&message, session, msg_channel_data);
		buf_string(&message, data, part);
		rc = ssh_send(session->ssh, &message);
		if (rc != EOK)
			return rc;
		data += part;
		size -= part;
	}
	return EOK;
}

static void send_eof(session_t *session)
{
	buf_t message;

	begin_message(&message, session, msg_channel_eof);
	(void) ssh_send(session->ssh, &message);
}

/** Answer of the terminal.
 *
 * It must not wait for the window, this fibril is the one which would get it.
 */
static void term_answer(void *arg, const char *text, size_t size)
{
	session_t *session = arg;
	buf_t message;
	bool possible;

	fibril_mutex_lock(&session->lock);
	possible = session->window >= size;
	if (possible)
		session->window -= size;
	fibril_mutex_unlock(&session->lock);
	if (!possible)
		return;
	begin_message(&message, session, msg_channel_data);
	buf_string(&message, text, size);
	(void) ssh_send(session->ssh, &message);
}

static void send_size(session_t *session)
{
	unsigned cols;
	unsigned rows;
	buf_t message;

	term_size(session->term, &cols, &rows);
	begin_message(&message, session, msg_channel_request);
	buf_text(&message, "window-change");
	buf_u8(&message, 0);
	buf_u32(&message, cols);
	buf_u32(&message, rows);
	buf_u32(&message, 0);
	buf_u32(&message, 0);
	(void) ssh_send(session->ssh, &message);
}

static void stop(session_t *session)
{
	fibril_mutex_lock(&session->lock);
	session->closed = true;
	fibril_condvar_broadcast(&session->cv);
	fibril_mutex_unlock(&session->lock);
}

/** Send keys to the program.
 *
 * Enter, ~ and . ends the connection when the server does not answer.
 */
static errno_t keyboard_fibril(void *arg)
{
	session_t *session = arg;
	cons_event_t event;
	bool line_start = true;
	bool tilde = false;

	while (!session->closed &&
	    console_get_event(prompt_console(), &event) == EOK) {
		kbd_event_t *key = &event.ev.key;
		buf_t bytes;

		if (session->closed)
			break;
		if (event.type == CEV_RESIZE) {
			if (term_resize(session->term) == EOK)
				send_size(session);
			continue;
		}
		if (event.type != CEV_KEY || key->type != KEY_PRESS)
			continue;

		/* Letters with the key Command are for this system */
		if ((key->mods & KM_GUI) != 0) {
			char *text = NULL;

			if (key->key == KC_V && clipboard_get_str(&text) ==
			    EOK && text != NULL) {
				/* Enter is another character than new line */
				for (char *c = text; *c != '\0'; c++) {
					if (*c == '\n')
						*c = '\r';
				}
				(void) send_data(session, (const uint8_t *)
				    text, str_size(text));
			}
			free(text);
			continue;
		}

		buf_init(&bytes);
		term_key(session->term, key, &bytes);
		if (bytes.size == 0) {
			buf_fini(&bytes);
			continue;
		}
		if (tilde) {
			tilde = false;
			if (key->c == '.') {
				buf_fini(&bytes);
				(void) ssh_error(session->ssh, EINTR,
				    "The connection was ended.");
				session->ssh->broken = true;
				(void) tcp_conn_reset(session->ssh->conn);
				break;
			}
			if (key->c != '~')
				(void) send_data(session, (const uint8_t *) "~", 1);
		} else if (line_start && key->c == '~') {
			tilde = true;
			buf_fini(&bytes);
			continue;
		}
		line_start = key->key == KC_ENTER || key->key == KC_NENTER;
		if (send_data(session, bytes.data, bytes.size) != EOK) {
			buf_fini(&bytes);
			break;
		}
		buf_fini(&bytes);
	}
	return EOK;
}

/** Send standard input to the program. */
static errno_t file_fibril(void *arg)
{
	session_t *session = arg;
	const char *text = session->params->input;
	uint8_t *data;
	size_t size;

	if (text != NULL) {
		(void) send_data(session, (const uint8_t *) text, str_size(text));
	} else {
		data = malloc(part_size);
		while (data != NULL && (size = fread(data, 1, part_size,
		    stdin)) > 0) {
			if (send_data(session, data, size) != EOK)
				break;
		}
		free(data);
	}
	send_eof(session);
	return EOK;
}

static errno_t start_fibril(session_t *session, errno_t (*func)(void *))
{
	fid_t fibril = fibril_create(func, session);

	if (fibril == 0)
		return ENOMEM;
	fibril_add_ready(fibril);
	return EOK;
}

/** Show data from the program. */
static void show_data(session_t *session, const uint8_t *data, size_t size,
    bool errors)
{
	if (session->term != NULL) {
		term_write(session->term, data, size);
	} else {
		FILE *f = errors ? stderr : stdout;

		(void) fwrite(data, 1, size, f);
		(void) fflush(f);
	}
}

/** Allow the server to send more. */
static errno_t count_data(session_t *session, size_t size)
{
	buf_t message;

	session->received += size;
	if (session->received < window_size / 2)
		return EOK;
	begin_message(&message, session, msg_channel_window_adjust);
	buf_u32(&message, session->received);
	session->received = 0;
	return ssh_send(session->ssh, &message);
}

/** Process a request, it can be a status of the program which has ended. */
static errno_t process_request(session_t *session, reader_t *reader)
{
	reader_t copy = *reader;
	char name[40];
	const uint8_t *data;
	buf_t message;
	size_t size;
	bool answer;

	data = read_string(reader, &size);
	answer = read_u8(reader) != 0;
	if (read_is_text(&copy, "exit-status")) {
		session->status = read_u32(reader) & 0xff;
	} else if (size == str_size("exit-signal") && memcmp(data,
	    "exit-signal", size) == 0) {
		data = read_string(reader, &size);
		copy_text(name, sizeof(name), data, size);
		fprintf(stderr, "The program was ended by the signal %s.\n", name);
		session->status = 255;
	}
	if (!answer)
		return EOK;
	begin_message(&message, session, msg_channel_failure);
	return ssh_send(session->ssh, &message);
}

/** Refuse a request which is not about our channel. */
static errno_t refuse(session_t *session, reader_t *reader, uint8_t number)
{
	buf_t message;
	uint32_t id;
	size_t size;

	(void) read_string(reader, &size);
	buf_init(&message);
	if (number == msg_global_request) {
		/* Servers use it also to see if we are still here */
		if (read_u8(reader) == 0)
			return EOK;
		buf_u8(&message, msg_request_failure);
	} else {
		id = read_u32(reader);
		buf_u8(&message, msg_channel_open_failure);
		buf_u32(&message, id);
		buf_u32(&message, 1);
		buf_text(&message, "Not allowed");
		buf_text(&message, "");
	}
	return ssh_send(session->ssh, &message);
}

/** Receive the next message about the channel.
 *
 * Those which can come at any time are processed.
 *
 * @param number Place to store the number, zero if it was processed
 */
static errno_t receive(session_t *session, uint8_t *number)
{
	reader_t reader;
	const uint8_t *data;
	size_t size;
	buf_t message;
	errno_t rc;

	rc = ssh_receive(session->ssh, &reader);
	if (rc != EOK)
		return rc;
	*number = read_u8(&reader);
	if (*number == msg_global_request || *number == msg_channel_open) {
		rc = refuse(session, &reader, *number);
		*number = 0;
		return rc;
	}
	if (*number < msg_channel_open_ok || *number > msg_channel_failure) {
		uint32_t last = session->ssh->in.seq - 1;

		buf_init(&message);
		buf_u8(&message, msg_unimplemented);
		buf_u32(&message, last);
		*number = 0;
		return ssh_send(session->ssh, &message);
	}
	if (read_u32(&reader) != channel_id || reader.failed) {
		return ssh_error(session->ssh, EIO,
		    "The server sent a bad message.");
	}

	switch (*number) {
	case msg_channel_open_ok:
		session->peer = read_u32(&reader);
		session->window = read_u32(&reader);
		session->peer_packet = read_u32(&reader);
		if (reader.failed || session->peer_packet == 0) {
			return ssh_error(session->ssh, EIO,
			    "The server sent a bad message.");
		}
		return EOK;
	case msg_channel_window_adjust:
		fibril_mutex_lock(&session->lock);
		session->window += read_u32(&reader);
		fibril_condvar_broadcast(&session->cv);
		fibril_mutex_unlock(&session->lock);
		break;
	case msg_channel_data:
	case msg_channel_extended_data:
		if (*number == msg_channel_extended_data)
			(void) read_u32(&reader);
		data = read_string(&reader, &size);
		show_data(session, data, size,
		    *number == msg_channel_extended_data);
		rc = count_data(session, size);
		break;
	case msg_channel_request:
		rc = process_request(session, &reader);
		break;
	case msg_channel_eof:
		break;
	default:
		return EOK;
	}
	*number = 0;
	return rc;
}

/** Wait for an answer to a request. */
static errno_t wait_answer(session_t *session, bool *success)
{
	uint8_t number = 0;

	while (number == 0) {
		errno_t rc = receive(session, &number);

		if (rc != EOK)
			return rc;
	}
	*success = number == msg_channel_success ||
	    number == msg_channel_open_ok;
	return EOK;
}

static errno_t open_channel(session_t *session)
{
	buf_t message;
	bool success;
	errno_t rc;

	buf_init(&message);
	buf_u8(&message, msg_channel_open);
	buf_text(&message, "session");
	buf_u32(&message, channel_id);
	buf_u32(&message, window_size);
	buf_u32(&message, packet_size);
	rc = ssh_send(session->ssh, &message);
	if (rc == EOK)
		rc = wait_answer(session, &success);
	if (rc == EOK && !success)
		rc = ssh_error(session->ssh, EPERM, "The server refused it.");
	return rc;
}

/** Create a terminal on both sides. */
static errno_t open_terminal(session_t *session)
{
	unsigned cols;
	unsigned rows;
	buf_t message;
	bool success;
	errno_t rc;

	session->console = console_init(stdin, stdout);
	if (session->console == NULL) {
		return ssh_error(session->ssh, ENOTSUP,
		    "It has to run in a terminal.");
	}
	rc = term_create(session->console, term_answer, session,
	    &session->term);
	if (rc != EOK) {
		session->term = NULL;
		return ssh_error(session->ssh, rc,
		    "This terminal cannot be used.");
	}

	term_size(session->term, &cols, &rows);
	begin_message(&message, session, msg_channel_request);
	buf_text(&message, "pty-req");
	buf_u8(&message, 1);
	buf_text(&message, "xterm-256color");
	buf_u32(&message, cols);
	buf_u32(&message, rows);
	buf_u32(&message, 0);
	buf_u32(&message, 0);
	/* No special modes, only their end */
	buf_string(&message, "", 1);
	rc = ssh_send(session->ssh, &message);
	if (rc == EOK)
		rc = wait_answer(session, &success);
	if (rc != EOK)
		return rc;
	if (!success) {
		return ssh_error(session->ssh, EPERM,
		    "The server did not create a terminal.");
	}

	/* Servers which do not allow it ignore it */
	begin_message(&message, session, msg_channel_request);
	buf_text(&message, "env");
	buf_u8(&message, 0);
	buf_text(&message, "LANG");
	buf_text(&message, "en_US.UTF-8");
	return ssh_send(session->ssh, &message);
}

static errno_t start_program(session_t *session)
{
	const char *command = session->params->command;
	buf_t message;
	bool success;
	errno_t rc;

	begin_message(&message, session, msg_channel_request);
	buf_text(&message, command != NULL ? "exec" : "shell");
	buf_u8(&message, 1);
	if (command != NULL)
		buf_text(&message, command);
	rc = ssh_send(session->ssh, &message);
	if (rc == EOK)
		rc = wait_answer(session, &success);
	if (rc == EOK && !success) {
		rc = ssh_error(session->ssh, EPERM,
		    "The server did not start the program.");
	}
	return rc;
}

static errno_t run(session_t *session)
{
	uint8_t number = 0;
	buf_t message;
	errno_t rc;

	rc = open_channel(session);
	if (rc == EOK && session->params->terminal)
		rc = open_terminal(session);
	if (rc == EOK)
		rc = start_program(session);
	if (rc != EOK)
		return rc;

	if (session->term != NULL)
		rc = start_fibril(session, keyboard_fibril);
	else if (session->params->input != NULL || !prompt_open())
		rc = start_fibril(session, file_fibril);
	else
		send_eof(session);
	if (rc != EOK)
		return ssh_error(session->ssh, rc, "There is not enough memory.");

	while (number != msg_channel_close) {
		rc = receive(session, &number);
		if (rc != EOK)
			return rc;
	}
	stop(session);
	begin_message(&message, session, msg_channel_close);
	(void) ssh_send(session->ssh, &message);
	buf_init(&message);
	buf_u8(&message, msg_disconnect);
	buf_u32(&message, 11);
	buf_text(&message, "");
	buf_text(&message, "");
	(void) ssh_send(session->ssh, &message);
	return EOK;
}

/** Run a program on the server and wait until it ends.
 *
 * It can be called only once, a fibril can stay waiting for a key.
 *
 * @param ssh Connection of a user who was accepted
 * @param params What to run
 * @param status Place to store status of the program
 */
errno_t session_run(ssh_t *ssh, const session_params_t *params, int *status)
{
	static session_t session;
	errno_t rc;

	session.ssh = ssh;
	session.params = params;
	fibril_mutex_initialize(&session.lock);
	fibril_condvar_initialize(&session.cv);
	rc = run(&session);
	stop(&session);
	if (session.term != NULL)
		term_destroy(session.term);
	*status = session.status;
	return rc;
}

/** @}
 */
