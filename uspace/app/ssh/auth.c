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
 * @file Proving who the user is, RFC 4252 and 4256
 */

#include <mem.h>
#include <ssh/prompt.h>
#include <stdio.h>
#include <stdlib.h>
#include <str.h>
#include "auth.h"

enum {
	max_attempts = 3,
	max_prompts = 16,
	/** Seconds until the server has to decide */
	answer_time = 60
};

/** Methods which the server accepts */
typedef struct {
	bool public_key;
	bool password;
	bool interactive;
} methods_t;

/** Print a text from the server. */
static void print_text(const uint8_t *data, size_t size)
{
	char *text = malloc(size + 1);

	if (text == NULL)
		return;
	copy_text(text, size + 1, data, size);
	if (text[0] != '\0') {
		fprintf(stderr, "%s%s", text, text[str_size(text) - 1] == '\n' ?
		    "" : "\n");
	}
	free(text);
}

static void begin_request(buf_t *buf, const char *user, const char *method)
{
	buf_u8(buf, msg_auth_request);
	buf_text(buf, user);
	buf_text(buf, "ssh-connection");
	buf_text(buf, method);
}

/** Receive an answer, notices for the user are printed. */
static errno_t receive_answer(ssh_t *ssh, reader_t *reader, uint8_t *number)
{
	while (true) {
		errno_t rc = ssh_receive(ssh, reader);
		const uint8_t *text;
		size_t size;

		if (rc != EOK)
			return rc;
		*number = read_u8(reader);
		if (*number != msg_auth_banner)
			return EOK;
		text = read_string(reader, &size);
		print_text(text, size);
	}
}

/** Read which methods can be used after a failure. */
static void read_methods(reader_t *reader, methods_t *methods)
{
	size_t size;
	const uint8_t *data = read_string(reader, &size);
	char list[300];
	char *name = list;

	memset(methods, 0, sizeof(*methods));
	copy_text(list, sizeof(list), data, size);
	while (name != NULL) {
		char *next = str_chr(name, ',');

		if (next != NULL)
			*next++ = '\0';
		if (str_cmp(name, "publickey") == 0)
			methods->public_key = true;
		else if (str_cmp(name, "password") == 0)
			methods->password = true;
		else if (str_cmp(name, "keyboard-interactive") == 0)
			methods->interactive = true;
		name = next;
	}
}

/** Process an answer which is the last one of a method.
 *
 * @return EOK if the user is accepted, EPERM if not or another error
 */
static errno_t finish_method(ssh_t *ssh, reader_t *reader, uint8_t number,
    methods_t *methods)
{
	if (number == msg_auth_success)
		return EOK;
	if (number == msg_auth_failure) {
		read_methods(reader, methods);
		return EPERM;
	}
	return ssh_error(ssh, EIO, "The server sent an unexpected message.");
}

static errno_t ask_methods(ssh_t *ssh, const char *user, methods_t *methods)
{
	reader_t reader;
	uint8_t number;
	buf_t message;
	errno_t rc;

	buf_init(&message);
	buf_u8(&message, msg_service_request);
	buf_text(&message, "ssh-userauth");
	rc = ssh_send(ssh, &message);
	if (rc == EOK)
		rc = receive_answer(ssh, &reader, &number);
	if (rc != EOK)
		return rc;
	if (number != msg_service_accept)
		return ssh_error(ssh, EIO, "The server does not accept users.");

	buf_init(&message);
	begin_request(&message, user, "none");
	rc = ssh_send(ssh, &message);
	if (rc == EOK)
		rc = receive_answer(ssh, &reader, &number);
	if (rc != EOK)
		return rc;
	return finish_method(ssh, &reader, number, methods);
}

static errno_t try_key(ssh_t *ssh, const char *user, user_key_t *key,
    methods_t *methods)
{
	reader_t reader;
	uint8_t number;
	buf_t message;
	buf_t text;
	buf_t signature;
	errno_t rc;

	buf_init(&message);
	begin_request(&message, user, "publickey");
	buf_u8(&message, 1);
	buf_text(&message, KEY_ALGORITHM);
	buf_string(&message, key->public.data, key->public.size);

	/* The signature is of the session and of the same message */
	buf_init(&text);
	buf_string(&text, ssh->session_id, hash_size);
	buf_raw(&text, message.data, message.size);
	buf_init(&signature);
	rc = key_sign(ssh, key, &text, &signature);
	if (rc != EOK)
		(void) ssh_error(ssh, rc, "The key cannot be used.");
	buf_string(&message, signature.data, signature.size);
	buf_fini(&signature);
	buf_fini(&text);
	if (rc != EOK) {
		buf_fini(&message);
		return rc;
	}
	rc = ssh_send(ssh, &message);
	if (rc == EOK)
		rc = receive_answer(ssh, &reader, &number);
	if (rc != EOK)
		return rc;
	return finish_method(ssh, &reader, number, methods);
}

static errno_t try_password(ssh_t *ssh, const char *user, methods_t *methods)
{
	char prompt[400];
	reader_t reader;
	uint8_t number;
	buf_t message;
	char *password;
	errno_t rc;

	(void) snprintf(prompt, sizeof(prompt), "Password of %s@%s: ", user,
	    ssh->host);
	/* The user can think as long as he wants */
	ssh_set_limit(ssh, 0);
	password = prompt_line(prompt, false);
	ssh_set_limit(ssh, answer_time);
	if (password == NULL)
		return ssh_error(ssh, EINTR, "No password was entered.");
	buf_init(&message);
	begin_request(&message, user, "password");
	buf_u8(&message, 0);
	buf_text(&message, password);
	prompt_free(password);
	rc = ssh_send(ssh, &message);
	if (rc == EOK)
		rc = receive_answer(ssh, &reader, &number);
	if (rc != EOK)
		return rc;
	if (number == msg_auth_pk_ok) {
		return ssh_error(ssh, ENOTSUP, "The password has expired, change "
		    "it on another computer.");
	}
	return finish_method(ssh, &reader, number, methods);
}

/** Answer questions of the server.
 *
 * @param reader Message with questions
 */
static errno_t answer_questions(ssh_t *ssh, reader_t *reader)
{
	const uint8_t *data;
	char prompt[300];
	uint32_t count;
	size_t size;
	buf_t message;

	data = read_string(reader, &size);
	print_text(data, size);
	data = read_string(reader, &size);
	print_text(data, size);
	(void) read_string(reader, &size);
	count = read_u32(reader);
	ssh_set_limit(ssh, 0);
	if (reader->failed || count > max_prompts)
		return ssh_error(ssh, EIO, "The server sent a bad message.");

	buf_init(&message);
	buf_u8(&message, msg_auth_info_response);
	buf_u32(&message, count);
	for (uint32_t i = 0; i < count; i++) {
		char *line;
		bool visible;

		data = read_string(reader, &size);
		copy_text(prompt, sizeof(prompt), data, size);
		visible = read_u8(reader) != 0;
		line = reader->failed ? NULL : prompt_line(prompt, visible);
		if (line == NULL) {
			buf_fini(&message);
			return ssh_error(ssh, EINTR, "No answer was entered.");
		}
		buf_text(&message, line);
		prompt_free(line);
	}
	ssh_set_limit(ssh, answer_time);
	return ssh_send(ssh, &message);
}

static errno_t try_interactive(ssh_t *ssh, const char *user,
    methods_t *methods)
{
	reader_t reader;
	uint8_t number;
	buf_t message;
	errno_t rc;

	buf_init(&message);
	begin_request(&message, user, "keyboard-interactive");
	buf_text(&message, "");
	buf_text(&message, "");
	rc = ssh_send(ssh, &message);
	while (rc == EOK) {
		rc = receive_answer(ssh, &reader, &number);
		if (rc != EOK)
			break;
		if (number != msg_auth_info_request)
			return finish_method(ssh, &reader, number, methods);
		rc = answer_questions(ssh, &reader);
	}
	return rc;
}

/** Prove who the user is.
 *
 * @param ssh Connection
 * @param user Name on the server
 * @param key Key or @c NULL
 */
errno_t auth_run(ssh_t *ssh, const char *user, user_key_t *key)
{
	methods_t methods;
	errno_t rc = ask_methods(ssh, user, &methods);

	if (rc == EPERM && key != NULL && methods.public_key)
		rc = try_key(ssh, user, key, &methods);
	for (int i = 0; rc == EPERM && i < max_attempts; i++) {
		if (i > 0)
			fprintf(stderr, "It was not accepted, try it again.\n");
		if (methods.password)
			rc = try_password(ssh, user, &methods);
		else if (methods.interactive)
			rc = try_interactive(ssh, user, &methods);
		else
			break;
	}
	if (rc == EPERM && !methods.password && !methods.interactive) {
		return ssh_error(ssh, rc, "%s accepts only keys which it knows. "
		    "Print yours by ssh -g and add it there to the file "
		    "~/.ssh/authorized_keys.", ssh->host);
	}
	return rc == EPERM ? ssh_error(ssh, rc, "%s did not accept %s.",
	    ssh->host, user) : rc;
}

/** @}
 */
