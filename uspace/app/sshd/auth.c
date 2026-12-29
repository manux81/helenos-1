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
 * @file Who can use this computer, RFC 4252
 */

#include <fibril.h>
#include <mbedtls/platform_util.h>
#include <mem.h>
#include <ssh/access.h>
#include <ssh/pubkey.h>
#include <str.h>
#include "auth.h"

enum {
	max_failures = 10,
	/** Seconds until the user has to prove who he is */
	login_time = 120,
	/** Pause after a wrong password, us */
	failure_pause = 2000000
};

/** Passwords are checked one by one, more connections do not help */
static FIBRIL_MUTEX_INITIALIZE(password_lock);

static errno_t send_failure(ssh_t *ssh)
{
	buf_t message;

	buf_init(&message);
	buf_u8(&message, msg_auth_failure);
	buf_text(&message, access_has_password() ? "publickey,password" :
	    "publickey");
	buf_u8(&message, 0);
	return ssh_send(ssh, &message);
}

static bool check_password(reader_t *reader)
{
	char password[access_max_password + 1];
	const uint8_t *data;
	size_t size;
	bool ok;

	/* Changing of the password is not supported */
	if (read_u8(reader) != 0)
		return false;
	data = read_string(reader, &size);
	if (reader->failed || size == 0 || size > access_max_password ||
	    memchr(data, 0, size) != NULL)
		return false;
	memcpy(password, data, size);
	password[size] = '\0';

	fibril_mutex_lock(&password_lock);
	ok = access_check_password(password);
	if (!ok)
		fibril_usleep(failure_pause);
	fibril_mutex_unlock(&password_lock);
	mbedtls_platform_zeroize(password, sizeof(password));
	return ok;
}

/** Process a request with a key.
 *
 * @param request The whole message
 * @param reader Rest of the message after name of the method
 * @param answered Place to store if the client was only asking about the key
 * @param rc Place to store result of sending the answer
 */
static bool check_key(ssh_t *ssh, const reader_t *request, reader_t *reader,
    bool *answered, errno_t *rc)
{
	bool with_signature = read_u8(reader) != 0;
	const uint8_t *alg_data;
	const uint8_t *key;
	const uint8_t *signature;
	size_t alg_size;
	size_t key_size;
	size_t size;
	size_t signed_size;
	char alg[64];
	buf_t text;
	bool ok;

	alg_data = read_string(reader, &alg_size);
	copy_text(alg, sizeof(alg), alg_data, alg_size);
	key = read_string(reader, &key_size);
	if (reader->failed || pubkey_type(alg) == NULL ||
	    !access_check_key(key, key_size))
		return false;

	if (!with_signature) {
		buf_init(&text);
		buf_u8(&text, msg_auth_pk_ok);
		buf_string(&text, alg_data, alg_size);
		buf_string(&text, key, key_size);
		*rc = ssh_send(ssh, &text);
		*answered = true;
		return false;
	}

	/* Everything before the signature is signed */
	signed_size = request->left - reader->left;
	signature = read_string(reader, &size);
	if (reader->failed)
		return false;
	buf_init(&text);
	buf_string(&text, ssh->session_id, hash_size);
	buf_raw(&text, request->data, signed_size);
	ok = !text.failed && pubkey_verify(alg, key, key_size, signature, size,
	    text.data, text.size);
	buf_fini(&text);
	return ok;
}

static errno_t accept_service(ssh_t *ssh)
{
	reader_t reader;
	buf_t message;
	errno_t rc = ssh_receive(ssh, &reader);

	if (rc != EOK)
		return rc;
	if (read_u8(&reader) != msg_service_request ||
	    !read_is_text(&reader, "ssh-userauth"))
		return ssh_error(ssh, EIO, "The client asked for another service.");
	buf_init(&message);
	buf_u8(&message, msg_service_accept);
	buf_text(&message, "ssh-userauth");
	return ssh_send(ssh, &message);
}

/** Wait until the user proves that he can use this computer.
 *
 * There are no users in HelenOS, so any name is accepted.
 */
errno_t auth_run(ssh_t *ssh)
{
	int failures = 0;
	reader_t request;
	reader_t reader;
	reader_t copy;
	buf_t message;
	size_t size;
	errno_t rc;

	ssh_set_limit(ssh, login_time);
	rc = accept_service(ssh);
	while (rc == EOK && failures < max_failures) {
		bool answered = false;
		bool ok = false;

		rc = ssh_receive(ssh, &request);
		if (rc != EOK)
			break;
		reader = request;
		if (read_u8(&reader) != msg_auth_request) {
			return ssh_error(ssh, EIO,
			    "The client sent an unexpected message.");
		}
		(void) read_string(&reader, &size);
		if (!read_is_text(&reader, "ssh-connection")) {
			return ssh_error(ssh, EIO,
			    "The client asked for another service.");
		}
		copy = reader;
		if (read_is_text(&copy, "password")) {
			ok = check_password(&copy);
			failures++;
		} else {
			copy = reader;
			if (read_is_text(&copy, "publickey")) {
				ok = check_key(ssh, &request, &copy, &answered,
				    &rc);
			}
			/* Clients try all their keys */
			if (!ok && !answered)
				failures++;
		}
		if (ok) {
			ssh_set_limit(ssh, 0);
			buf_init(&message);
			buf_u8(&message, msg_auth_success);
			return ssh_send(ssh, &message);
		}
		if (!answered && rc == EOK)
			rc = send_failure(ssh);
	}
	return rc != EOK ? rc : ssh_error(ssh, EPERM,
	    "The client did not prove who it is.");
}

/** @}
 */
