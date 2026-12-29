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
 * @file Programs of a client, RFC 4254
 */

#include <fibril.h>
#include <mem.h>
#include <stdio.h>
#include <stdlib.h>
#include <str.h>
#include <str_error.h>
#include <task.h>
#include <vfs/vfs.h>
#include "console.h"
#include "session.h"

#define SHELL "/app/bdsh"

enum {
	window_size = 256 * 1024,
	packet_size = 32768,
	/** The only channel of a connection */
	channel_id = 0
};

typedef struct {
	ssh_t *ssh;
	console_t *console;
	/** Size of the terminal, zeros if the client does not want any */
	unsigned cols;
	unsigned rows;

	fibril_mutex_t lock;
	fibril_condvar_t cv;
	/** The channel is open */
	bool open;
	/** The connection does not exist any more */
	bool lost;
	uint32_t peer;
	uint32_t peer_packet;
	/** How much we can send */
	uint32_t window;
	/** What programs have read and was not allowed again yet */
	uint32_t taken;

	task_id_t task;
	task_wait_t wait;
	/** A fibril waits for the program */
	bool running;
} session_t;

static void begin_message(buf_t *buf, session_t *session, uint8_t number)
{
	buf_init(buf);
	buf_u8(buf, number);
	buf_u32(buf, session->peer);
}

/** Send output of a program. */
static errno_t send_output(void *arg, bool errors, const void *data,
    size_t size)
{
	session_t *session = arg;
	const uint8_t *bytes = data;

	while (size > 0) {
		buf_t message;
		size_t part;
		errno_t rc;

		fibril_mutex_lock(&session->lock);
		while (session->window == 0 && session->open && !session->lost)
			fibril_condvar_wait(&session->cv, &session->lock);
		if (!session->open || session->lost) {
			fibril_mutex_unlock(&session->lock);
			return EIO;
		}
		part = size;
		if (part > session->window)
			part = session->window;
		if (part > session->peer_packet)
			part = session->peer_packet;
		if (part > packet_size)
			part = packet_size;
		session->window -= part;
		fibril_mutex_unlock(&session->lock);

		begin_message(&message, session, errors ?
		    msg_channel_extended_data : msg_channel_data);
		if (errors)
			buf_u32(&message, 1);
		buf_string(&message, bytes, part);
		rc = ssh_send(session->ssh, &message);
		if (rc != EOK)
			return rc;
		bytes += part;
		size -= part;
	}
	return EOK;
}

/** Allow the client to send more after a program has read something. */
static void input_taken(void *arg, size_t size)
{
	session_t *session = arg;
	uint32_t count = 0;
	buf_t message;

	fibril_mutex_lock(&session->lock);
	session->taken += size;
	if (session->taken >= window_size / 4 && session->open) {
		count = session->taken;
		session->taken = 0;
	}
	fibril_mutex_unlock(&session->lock);
	if (count == 0)
		return;
	begin_message(&message, session, msg_channel_window_adjust);
	buf_u32(&message, count);
	(void) ssh_send(session->ssh, &message);
}

/** Wait until the program ends and tell it to the client. */
static errno_t wait_fibril(void *arg)
{
	session_t *session = arg;
	task_exit_t how = TASK_EXIT_UNEXPECTED;
	int status = 0;
	buf_t message;
	bool open;

	(void) task_wait(&session->wait, &how, &status);

	fibril_mutex_lock(&session->lock);
	open = session->open && !session->lost;
	fibril_mutex_unlock(&session->lock);
	if (open) {
		console_reset(session->console);
		begin_message(&message, session, msg_channel_request);
		buf_text(&message, "exit-status");
		buf_u8(&message, 0);
		buf_u32(&message, how == TASK_EXIT_NORMAL ? status & 0xff : 255);
		(void) ssh_send(session->ssh, &message);
		begin_message(&message, session, msg_channel_eof);
		(void) ssh_send(session->ssh, &message);
		begin_message(&message, session, msg_channel_close);
		(void) ssh_send(session->ssh, &message);
	}

	fibril_mutex_lock(&session->lock);
	session->running = false;
	fibril_condvar_broadcast(&session->cv);
	fibril_mutex_unlock(&session->lock);
	return EOK;
}

/** Run a program.
 *
 * @param command Command for the shell or @c NULL for the shell itself
 */
static errno_t start(session_t *session, const char *command)
{
	const char *args[] = { SHELL, command != NULL ? "-c" : NULL, command,
		NULL };
	console_params_t params = {
		.send = send_output,
		.taken = input_taken,
		.arg = session,
		.cols = session->cols,
		.rows = session->rows
	};
	fid_t fibril;
	int fd;
	int error_fd;
	errno_t rc;

	/* The shell cannot work without a terminal */
	if (command == NULL && session->cols == 0) {
		params.cols = 80;
		params.rows = 25;
	}
	rc = console_create(&params, &session->console);
	if (rc != EOK)
		return rc;
	rc = console_open(session->console, &fd, &error_fd);
	if (rc == EOK) {
		rc = task_spawnvf(&session->task, &session->wait, SHELL, args, fd,
		    fd, error_fd);
		(void) vfs_put(fd);
		(void) vfs_put(error_fd);
	}
	if (rc != EOK) {
		console_destroy(session->console);
		session->console = NULL;
		return rc;
	}

	session->running = true;
	fibril = fibril_create(wait_fibril, session);
	if (fibril == 0) {
		session->running = false;
		(void) task_kill(session->task);
		return ENOMEM;
	}
	fibril_add_ready(fibril);
	return EOK;
}

/** End the program and forget the channel. */
static void stop(session_t *session)
{
	fibril_mutex_lock(&session->lock);
	session->open = false;
	fibril_condvar_broadcast(&session->cv);
	fibril_mutex_unlock(&session->lock);
	if (session->console == NULL)
		return;

	/* It gets errors instead of keys, those who do not care are killed */
	console_abort(session->console);
	fibril_mutex_lock(&session->lock);
	if (session->running) {
		(void) fibril_condvar_wait_timeout(&session->cv,
		    &session->lock, 1000000);
	}
	if (session->running)
		(void) task_kill(session->task);
	while (session->running)
		fibril_condvar_wait(&session->cv, &session->lock);
	fibril_mutex_unlock(&session->lock);
	console_destroy(session->console);
	session->console = NULL;
}

static errno_t open_channel(session_t *session, reader_t *reader)
{
	bool is_session = read_is_text(reader, "session");
	uint32_t peer = read_u32(reader);
	uint32_t window = read_u32(reader);
	uint32_t packet = read_u32(reader);
	buf_t message;

	buf_init(&message);
	if (reader->failed || packet == 0) {
		return ssh_error(session->ssh, EIO,
		    "The client sent a bad message.");
	}
	if (!is_session || session->open || session->console != NULL) {
		buf_u8(&message, msg_channel_open_failure);
		buf_u32(&message, peer);
		buf_u32(&message, is_session ? 4 : 3);
		buf_text(&message, is_session ?
		    "Only one program can run in a connection" :
		    "It is not supported");
		buf_text(&message, "");
		return ssh_send(session->ssh, &message);
	}
	session->peer = peer;
	session->peer_packet = packet;
	session->window = window;
	session->taken = 0;
	session->cols = 0;
	session->rows = 0;
	session->open = true;
	buf_u8(&message, msg_channel_open_ok);
	buf_u32(&message, peer);
	buf_u32(&message, channel_id);
	buf_u32(&message, window_size);
	buf_u32(&message, packet_size);
	return ssh_send(session->ssh, &message);
}

/** Read size of the terminal. */
static void read_size(session_t *session, reader_t *reader)
{
	uint32_t cols = read_u32(reader);
	uint32_t rows = read_u32(reader);

	if (reader->failed)
		return;
	session->cols = cols > 0 && cols <= 1000 ? cols : 80;
	session->rows = rows > 0 && rows <= 1000 ? rows : 25;
}

static errno_t channel_request(session_t *session, reader_t *reader)
{
	char name[40];
	const uint8_t *data;
	size_t size;
	bool answer;
	bool ok = false;
	buf_t message;

	data = read_string(reader, &size);
	copy_text(name, sizeof(name), data, size);
	answer = read_u8(reader) != 0;

	if (str_cmp(name, "pty-req") == 0 && session->console == NULL) {
		(void) read_string(reader, &size);
		read_size(session, reader);
		ok = !reader->failed;
	} else if (str_cmp(name, "window-change") == 0) {
		read_size(session, reader);
		if (session->console != NULL) {
			console_resize(session->console, session->cols,
			    session->rows);
		}
		ok = true;
	} else if (str_cmp(name, "shell") == 0 && session->console == NULL) {
		ok = start(session, NULL) == EOK;
	} else if (str_cmp(name, "exec") == 0 && session->console == NULL) {
		char *command;

		data = read_string(reader, &size);
		command = calloc(1, size + 1);
		if (command != NULL && !reader->failed) {
			memcpy(command, data, size);
			ok = start(session, command) == EOK;
		}
		free(command);
	}
	if (!answer)
		return EOK;
	begin_message(&message, session, ok ? msg_channel_success :
	    msg_channel_failure);
	return ssh_send(session->ssh, &message);
}

/** The client has closed the channel. */
static errno_t channel_close(session_t *session)
{
	bool ended;
	buf_t message;

	/* If the program has ended we have already closed it */
	fibril_mutex_lock(&session->lock);
	ended = session->console != NULL && !session->running;
	fibril_mutex_unlock(&session->lock);
	stop(session);
	if (ended)
		return EOK;
	begin_message(&message, session, msg_channel_close);
	return ssh_send(session->ssh, &message);
}

static errno_t channel_message(session_t *session, uint8_t number,
    reader_t *reader)
{
	const uint8_t *data;
	size_t size;

	if (read_u32(reader) != channel_id || reader->failed || !session->open) {
		return ssh_error(session->ssh, EIO,
		    "The client sent a bad message.");
	}
	switch (number) {
	case msg_channel_window_adjust:
		fibril_mutex_lock(&session->lock);
		session->window += read_u32(reader);
		fibril_condvar_broadcast(&session->cv);
		fibril_mutex_unlock(&session->lock);
		return EOK;
	case msg_channel_data:
		data = read_string(reader, &size);
		if (session->console != NULL)
			console_put_input(session->console, data, size);
		return EOK;
	case msg_channel_eof:
		if (session->console != NULL)
			console_end_input(session->console);
		return EOK;
	case msg_channel_close:
		return channel_close(session);
	case msg_channel_request:
		return channel_request(session, reader);
	}
	return EOK;
}

static errno_t process(session_t *session, reader_t *reader)
{
	uint8_t number = read_u8(reader);
	buf_t message;
	size_t size;

	if (number == msg_channel_open)
		return open_channel(session, reader);
	if (number >= msg_channel_window_adjust && number <= msg_channel_failure)
		return channel_message(session, number, reader);

	buf_init(&message);
	if (number == msg_global_request) {
		(void) read_string(reader, &size);
		if (read_u8(reader) == 0)
			return EOK;
		buf_u8(&message, msg_request_failure);
	} else if (number == msg_auth_request) {
		/* It was already accepted */
		return EOK;
	} else {
		buf_u8(&message, msg_unimplemented);
		buf_u32(&message, session->ssh->in.seq - 1);
	}
	return ssh_send(session->ssh, &message);
}

/** Run programs of a client until it disconnects. */
errno_t session_run(ssh_t *ssh)
{
	session_t *session = calloc(1, sizeof(session_t));
	reader_t reader;
	errno_t rc = EOK;

	if (session == NULL)
		return ENOMEM;
	session->ssh = ssh;
	fibril_mutex_initialize(&session->lock);
	fibril_condvar_initialize(&session->cv);
	while (rc == EOK) {
		rc = ssh_receive(ssh, &reader);
		if (rc == EOK)
			rc = process(session, &reader);
	}

	fibril_mutex_lock(&session->lock);
	session->lost = true;
	fibril_condvar_broadcast(&session->cv);
	fibril_mutex_unlock(&session->lock);
	stop(session);
	free(session);
	return rc;
}

/** @}
 */
