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

/** @addtogroup libssh
 * @{
 */
/**
 * @file Encrypted connection, RFC 4253
 */

#include <https/https.h>
#include <inet/endpoint.h>
#include <inet/hostport.h>
#include <mbedtls/chacha20.h>
#include <mbedtls/constant_time.h>
#include <mbedtls/platform_util.h>
#include <mbedtls/poly1305.h>
#include <mem.h>
#include <ssh/transport.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <str.h>
#include <str_error.h>
#include "../private/kex.h"

enum {
	tag_size = 16,
	/** Seconds until a server has to answer */
	connect_time = 20,
	/** Seconds until keys are agreed */
	kex_time = 60,
	/** How often we look if the user has not canceled it, us */
	poll_time = 20000
};

/** Remember the first error, it is the reason of the others. */
errno_t ssh_error(ssh_t *ssh, errno_t rc, const char *fmt, ...)
{
	va_list ap;

	if (ssh->error[0] == '\0') {
		va_start(ap, fmt);
		(void) vsnprintf(ssh->error, sizeof(ssh->error), fmt, ap);
		va_end(ap);
	}
	return rc;
}

static int poll_entropy(void *arg, unsigned char *data, size_t size,
    size_t *rsize)
{
	(void) arg;
	*rsize = 0;
	if (https_random(data, size) != EOK)
		return MBEDTLS_ERR_ENTROPY_SOURCE_FAILED;
	*rsize = size;
	return 0;
}

/** Limit time for the beginning of the connection.
 *
 * @param seconds Seconds from now or zero for no limit
 */
void ssh_set_limit(ssh_t *ssh, unsigned seconds)
{
	ssh->limited = seconds != 0;
	getuptime(&ssh->limit);
	ssh->limit.tv_sec += seconds;
}

/** Find out if we should not wait any more. */
static errno_t check_wait(ssh_t *ssh)
{
	struct timespec now;

	if (ssh->ops->canceled != NULL && ssh->ops->canceled(ssh))
		return ssh_error(ssh, EINTR, "It was canceled.");
	getuptime(&now);
	if (ts_gteq(&now, &ssh->limit)) {
		return ssh_error(ssh, ETIMEOUT, "%s does not answer.",
		    ssh->host);
	}
	return EOK;
}

static errno_t receive_more(ssh_t *ssh)
{
	size_t size;
	errno_t rc;

	while (ssh->limited) {
		rc = tcp_conn_recv(ssh->conn, ssh->input, sizeof(ssh->input),
		    &size);
		if (rc != EAGAIN)
			goto received;
		rc = check_wait(ssh);
		if (rc != EOK)
			return rc;
		fibril_usleep(poll_time);
	}
	rc = tcp_conn_recv_wait(ssh->conn, ssh->input, sizeof(ssh->input),
	    &size);
received:
	if (rc != EOK || size == 0) {
		return ssh_error(ssh, EIO, "The connection was closed by %s.",
		    ssh->host);
	}
	ssh->input_pos = 0;
	ssh->input_size = size;
	return EOK;
}

static errno_t receive_bytes(ssh_t *ssh, uint8_t *data, size_t size)
{
	while (size > 0) {
		size_t part = ssh->input_size - ssh->input_pos;

		if (part == 0) {
			errno_t rc = receive_more(ssh);

			if (rc != EOK)
				return rc;
			continue;
		}
		if (part > size)
			part = size;
		memcpy(data, ssh->input + ssh->input_pos, part);
		ssh->input_pos += part;
		data += part;
		size -= part;
	}
	return EOK;
}

/** Read the line where the other side says its version. */
static errno_t receive_version(ssh_t *ssh)
{
	char *line = ssh->peer_version;
	size_t size = 0;
	errno_t rc;

	/* There can be other lines before it */
	for (int i = 0; i < 8192; i++) {
		uint8_t byte;

		rc = receive_bytes(ssh, &byte, 1);
		if (rc != EOK)
			return rc;
		if (byte != '\n') {
			if (size + 1 < sizeof(ssh->peer_version))
				line[size++] = byte;
			continue;
		}
		if (size > 0 && line[size - 1] == '\r')
			size--;
		line[size] = '\0';
		if (str_lcmp(line, "SSH-", 4) == 0) {
			if (str_lcmp(line, "SSH-2.0-", 8) == 0 ||
			    str_lcmp(line, "SSH-1.99-", 9) == 0)
				return EOK;
			return ssh_error(ssh, ENOTSUP,
			    "%s knows only the old protocol SSH 1.", ssh->host);
		}
		size = 0;
	}
	return ssh_error(ssh, EIO, "%s does not use the protocol SSH.",
	    ssh->host);
}

/** Prepare a connection. */
static errno_t prepare(ssh_t *ssh, const ssh_ops_t *ops)
{
	memset(ssh, 0, sizeof(*ssh));
	ssh->ops = ops;
	fibril_mutex_initialize(&ssh->lock);
	fibril_condvar_initialize(&ssh->cv);
	mbedtls_gcm_init(&ssh->in.gcm);
	mbedtls_gcm_init(&ssh->out.gcm);
	mbedtls_entropy_init(&ssh->entropy);
	mbedtls_ctr_drbg_init(&ssh->drbg);

	ssh->message = malloc(max_message + tag_size);
	if (ssh->message == NULL)
		return ssh_error(ssh, ENOMEM, "There is not enough memory.");
	if (mbedtls_entropy_add_source(&ssh->entropy, poll_entropy, NULL, 32,
	    MBEDTLS_ENTROPY_SOURCE_STRONG) != 0 ||
	    mbedtls_ctr_drbg_seed(&ssh->drbg, mbedtls_entropy_func,
	    &ssh->entropy, NULL, 0) != 0) {
		return ssh_error(ssh, ENOTSUP, "The processor has no generator "
		    "of random numbers (RDRAND).");
	}
	return EOK;
}

/** Exchange versions and agree on keys. */
static errno_t begin(ssh_t *ssh)
{
	errno_t rc;

	ssh_set_limit(ssh, kex_time);
	rc = tcp_conn_send(ssh->conn, SSH_VERSION "\r\n",
	    str_size(SSH_VERSION) + 2);
	if (rc != EOK)
		return ssh_error(ssh, rc, "Data cannot be sent.");
	rc = receive_version(ssh);
	if (rc != EOK)
		return rc;
	return kex_run(ssh, NULL);
}

/** Wait until the server answers. */
static errno_t wait_connected(ssh_t *ssh)
{
	errno_t rc;

	ssh_set_limit(ssh, connect_time);
	while (true) {
		rc = tcp_conn_wait_connected_timeout(ssh->conn, 5 * poll_time);
		if (rc != ETIMEOUT)
			return rc;
		rc = check_wait(ssh);
		if (rc != EOK)
			return rc;
	}
}

/** Connect to a server and agree on keys.
 *
 * Time is limited until ssh_set_limit() is called.
 *
 * @param ssh Connection
 * @param ops Functions of the client
 * @param host Name or address of the server
 * @param port Port
 * @return EOK on success or an error code, the reason is in ssh->error
 */
errno_t ssh_connect(ssh_t *ssh, const ssh_ops_t *ops, const char *host,
    uint16_t port)
{
	static tcp_cb_t callbacks;
	inet_hostport_t hp = {
		.hform = inet_host_name,
		.host.name = (char *) host,
		.port = port
	};
	inet_addr_t addr;
	inet_ep2_t epp;
	errno_t rc;

	rc = prepare(ssh, ops);
	if (rc != EOK)
		return rc;
	ssh->host = host;
	ssh->port = port;

	inet_ep2_init(&epp);
	if (inet_addr_parse(host, &addr, NULL) == EOK) {
		hp.hform = inet_host_addr;
		hp.host.addr = addr;
	}
	rc = inet_hostport_lookup_one(&hp, ip_any, &epp.remote);
	if (rc != EOK) {
		return ssh_error(ssh, rc, "The address of %s was not found.",
		    host);
	}

	rc = tcp_create(&ssh->tcp);
	if (rc == EOK) {
		rc = tcp_conn_create(ssh->tcp, &epp, &callbacks, NULL,
		    &ssh->conn);
	}
	if (rc == EOK)
		rc = wait_connected(ssh);
	if (rc != EOK) {
		return ssh_error(ssh, rc, "Nothing answers at %s port %u.",
		    host, port);
	}
	return begin(ssh);
}

/** Accept a client and agree on keys.
 *
 * Time is limited until ssh_set_limit() is called.
 *
 * @param ssh Connection
 * @param ops Functions of the server
 * @param host_key Host key in the form for messages
 * @param conn Connection of the client
 */
errno_t ssh_accept(ssh_t *ssh, const ssh_ops_t *ops, const buf_t *host_key,
    tcp_conn_t *conn)
{
	errno_t rc = prepare(ssh, ops);

	ssh->conn = conn;
	ssh->server = true;
	ssh->host = "The client";
	ssh->host_key = host_key;
	return rc == EOK ? begin(ssh) : rc;
}

void ssh_disconnect(ssh_t *ssh)
{
	if (ssh->conn != NULL)
		tcp_conn_destroy(ssh->conn);
	if (ssh->tcp != NULL)
		tcp_destroy(ssh->tcp);
	mbedtls_gcm_free(&ssh->in.gcm);
	mbedtls_gcm_free(&ssh->out.gcm);
	mbedtls_ctr_drbg_free(&ssh->drbg);
	mbedtls_entropy_free(&ssh->entropy);
	mbedtls_platform_zeroize(ssh->in.key, sizeof(ssh->in.key));
	mbedtls_platform_zeroize(ssh->out.key, sizeof(ssh->out.key));
	free(ssh->message);
	ssh->conn = NULL;
	ssh->tcp = NULL;
	ssh->message = NULL;
}

/** Use new keys in one direction.
 *
 * @param cipher Direction
 * @param type Cipher
 * @param key 64 bytes, not all of them have to be used
 * @param iv 12 bytes
 */
errno_t ssh_set_cipher(cipher_t *cipher, cipher_type_t type,
    const uint8_t *key, const uint8_t *iv)
{
	cipher->type = type;
	memcpy(cipher->key, key, sizeof(cipher->key));
	memcpy(cipher->iv, iv, sizeof(cipher->iv));
	if (type == cipher_aes_gcm && mbedtls_gcm_setkey(&cipher->gcm,
	    MBEDTLS_CIPHER_ID_AES, key, 256) != 0)
		return ENOMEM;
	return EOK;
}

/** The last eight bytes are a number of the message. */
static void next_iv(cipher_t *cipher)
{
	for (int i = 11; i >= 4; i--) {
		if (++cipher->iv[i] != 0)
			break;
	}
}

/*
 * chacha20-poly1305@openssh.com, see PROTOCOL.chacha20poly1305 of OpenSSH.
 * The length has an own key, so that it can be read before the rest.
 */

static void chacha_nonce(const cipher_t *cipher, uint8_t *nonce)
{
	memset(nonce, 0, 12);
	nonce[8] = cipher->seq >> 24;
	nonce[9] = cipher->seq >> 16;
	nonce[10] = cipher->seq >> 8;
	nonce[11] = cipher->seq;
}

static int chacha_length(const cipher_t *cipher, const uint8_t *in,
    uint8_t *out)
{
	uint8_t nonce[12];

	chacha_nonce(cipher, nonce);
	return mbedtls_chacha20_crypt(cipher->key + 32, nonce, 0, 4, in, out);
}

/** Compute the tag of encrypted data. */
static int chacha_tag(const cipher_t *cipher, const uint8_t *data, size_t size,
    uint8_t *tag)
{
	uint8_t nonce[12];
	uint8_t key[32] = { 0 };
	int ret;

	chacha_nonce(cipher, nonce);
	ret = mbedtls_chacha20_crypt(cipher->key, nonce, 0, sizeof(key), key,
	    key);
	if (ret == 0)
		ret = mbedtls_poly1305_mac(key, data, size, tag);
	mbedtls_platform_zeroize(key, sizeof(key));
	return ret;
}

static int chacha_body(const cipher_t *cipher, uint8_t *data, size_t size)
{
	uint8_t nonce[12];

	chacha_nonce(cipher, nonce);
	return mbedtls_chacha20_crypt(cipher->key, nonce, 1, size, data, data);
}

/** Encrypt a packet.
 *
 * @param cipher Direction
 * @param data Packet with its length, there is a place for a tag after it
 * @param size Size without the tag
 */
static errno_t encrypt(cipher_t *cipher, uint8_t *data, size_t size)
{
	uint8_t *tag = data + size;
	int ret = 0;

	switch (cipher->type) {
	case cipher_none:
		break;
	case cipher_chacha_poly:
		ret = chacha_length(cipher, data, data);
		if (ret == 0)
			ret = chacha_body(cipher, data + 4, size - 4);
		if (ret == 0)
			ret = chacha_tag(cipher, data, size, tag);
		break;
	case cipher_aes_gcm:
		ret = mbedtls_gcm_crypt_and_tag(&cipher->gcm,
		    MBEDTLS_GCM_ENCRYPT, size - 4, cipher->iv, 12, data, 4,
		    data + 4, data + 4, tag_size, tag);
		next_iv(cipher);
		break;
	}
	return ret == 0 ? EOK : EINVAL;
}

/** Send a packet, the lock is held. */
static errno_t send_packet(ssh_t *ssh, buf_t *message)
{
	cipher_t *cipher = &ssh->out;
	size_t block = cipher->type == cipher_aes_gcm ? 16 : 8;
	/* The length is not a part of blocks if it is encrypted alone */
	size_t head = cipher->type == cipher_none ? 5 : 1;
	size_t padding = block - (head + message->size) % block;
	uint8_t pad[32];
	buf_t packet;
	errno_t rc;

	if (message->failed)
		return ssh_error(ssh, ENOMEM, "There is not enough memory.");
	if (ssh->broken)
		return EIO;
	if (padding < 4)
		padding += block;

	buf_init(&packet);
	buf_u32(&packet, 1 + message->size + padding);
	buf_u8(&packet, padding);
	buf_raw(&packet, message->data, message->size);
	if (mbedtls_ctr_drbg_random(&ssh->drbg, pad, padding) != 0)
		packet.failed = true;
	buf_raw(&packet, pad, padding);
	if (cipher->type != cipher_none) {
		static const uint8_t place[tag_size];

		buf_raw(&packet, place, sizeof(place));
	}

	rc = packet.failed ? ENOMEM : encrypt(cipher, packet.data, packet.size -
	    (cipher->type != cipher_none ? tag_size : 0));
	/* The same number must never be used again with one key */
	if (++cipher->seq == 0)
		ssh->broken = true;
	if (rc == EOK)
		rc = tcp_conn_send(ssh->conn, packet.data, packet.size);
	buf_fini(&packet);
	if (rc != EOK) {
		ssh->broken = true;
		return ssh_error(ssh, rc, "Data cannot be sent to %s (%s).",
		    ssh->host, str_error(rc));
	}
	return EOK;
}

/** Send a message and free it. It waits until new keys are ready. */
errno_t ssh_send(ssh_t *ssh, buf_t *message)
{
	errno_t rc;

	fibril_mutex_lock(&ssh->lock);
	while (ssh->changing_keys && !ssh->broken)
		fibril_condvar_wait(&ssh->cv, &ssh->lock);
	rc = send_packet(ssh, message);
	fibril_mutex_unlock(&ssh->lock);
	buf_fini(message);
	return rc;
}

/** Send a message about keys and free it. */
errno_t ssh_send_kex(ssh_t *ssh, buf_t *message)
{
	errno_t rc;

	fibril_mutex_lock(&ssh->lock);
	rc = send_packet(ssh, message);
	fibril_mutex_unlock(&ssh->lock);
	buf_fini(message);
	return rc;
}

static errno_t receive_packet(ssh_t *ssh, reader_t *reader)
{
	cipher_t *cipher = &ssh->in;
	uint8_t *data = ssh->message;
	size_t block = cipher->type == cipher_aes_gcm ? 16 : 8;
	size_t head = cipher->type == cipher_none ? 4 : 0;
	size_t tag = cipher->type == cipher_none ? 0 : tag_size;
	uint8_t length[4];
	uint8_t expected[tag_size];
	reader_t start;
	size_t size;
	size_t padding;
	int ret = 0;
	errno_t rc;

	rc = receive_bytes(ssh, data, 4);
	if (rc != EOK)
		return rc;
	memcpy(length, data, 4);
	if (cipher->type == cipher_chacha_poly)
		ret = chacha_length(cipher, data, length);
	reader_init(&start, length, 4);
	size = read_u32(&start);
	if (ret != 0 || size < 5 || size > max_message - 4 ||
	    (size + head) % block != 0)
		goto damaged;

	rc = receive_bytes(ssh, data + 4, size + tag);
	if (rc != EOK)
		return rc;

	switch (cipher->type) {
	case cipher_none:
		break;
	case cipher_chacha_poly:
		/* Nothing is decrypted before the tag is verified */
		if (chacha_tag(cipher, data, size + 4, expected) != 0 ||
		    mbedtls_ct_memcmp(expected, data + 4 + size, tag) != 0 ||
		    chacha_body(cipher, data + 4, size) != 0)
			goto damaged;
		break;
	case cipher_aes_gcm:
		if (mbedtls_gcm_auth_decrypt(&cipher->gcm, size, cipher->iv, 12,
		    data, 4, data + 4 + size, tag, data + 4, data + 4) != 0)
			goto damaged;
		next_iv(cipher);
		break;
	}
	cipher->seq++;

	padding = data[4];
	if (padding < 4 || padding + 2 > size)
		goto damaged;
	reader_init(reader, data + 5, size - 1 - padding);
	return EOK;
damaged:
	return ssh_error(ssh, EIO, "Damaged data have arrived from %s.",
	    ssh->host);
}

/** Receive the next message, also those about keys.
 *
 * @param ssh Connection
 * @param reader Place to store the message, its first byte is the number
 */
errno_t ssh_receive_any(ssh_t *ssh, reader_t *reader)
{
	errno_t rc = receive_packet(ssh, reader);
	const uint8_t *data;
	char text[160];
	reader_t copy;
	size_t size;

	if (rc != EOK)
		return rc;
	copy = *reader;
	if (read_u8(&copy) == msg_disconnect) {
		(void) read_u32(&copy);
		data = read_string(&copy, &size);
		copy_text(text, sizeof(text), data, size);
		return ssh_error(ssh, EIO, "%s has ended the connection: %s",
		    ssh->host, text);
	}
	return EOK;
}

/** Receive the next message which is not only about the connection.
 *
 * Keys are changed when the server asks for it.
 */
errno_t ssh_receive(ssh_t *ssh, reader_t *reader)
{
	while (true) {
		errno_t rc = ssh_receive_any(ssh, reader);

		if (rc != EOK)
			return rc;
		switch (reader->data[0]) {
		case msg_ignore:
		case msg_debug:
		case msg_unimplemented:
		case msg_ext_info:
			break;
		case msg_kexinit:
			rc = kex_run(ssh, reader);
			if (rc != EOK)
				return rc;
			break;
		default:
			return EOK;
		}
	}
}

/** @}
 */
