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
 * @file Encrypted connection
 */

#ifndef SSH_TRANSPORT_H
#define SSH_TRANSPORT_H

#include <io/verify.h>
#include <errno.h>
#include <fibril_synch.h>
#include <inet/tcp.h>
#include <mbedtls/ctr_drbg.h>
#include <mbedtls/entropy.h>
#include <mbedtls/gcm.h>
#include <ssh/buf.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <time.h>

/** Numbers of messages */
enum {
	msg_disconnect = 1,
	msg_ignore = 2,
	msg_unimplemented = 3,
	msg_debug = 4,
	msg_service_request = 5,
	msg_service_accept = 6,
	msg_ext_info = 7,
	msg_kexinit = 20,
	msg_newkeys = 21,
	msg_kex_ecdh_init = 30,
	msg_kex_ecdh_reply = 31,
	msg_auth_request = 50,
	msg_auth_failure = 51,
	msg_auth_success = 52,
	msg_auth_banner = 53,
	msg_auth_pk_ok = 60,
	msg_auth_info_request = 60,
	msg_auth_info_response = 61,
	msg_global_request = 80,
	msg_request_success = 81,
	msg_request_failure = 82,
	msg_channel_open = 90,
	msg_channel_open_ok = 91,
	msg_channel_open_failure = 92,
	msg_channel_window_adjust = 93,
	msg_channel_data = 94,
	msg_channel_extended_data = 95,
	msg_channel_eof = 96,
	msg_channel_close = 97,
	msg_channel_request = 98,
	msg_channel_success = 99,
	msg_channel_failure = 100
};

enum {
	hash_size = 32,
	/** The largest message which is accepted */
	max_message = 65536
};

typedef enum {
	cipher_none,
	cipher_chacha_poly,
	cipher_aes_gcm
} cipher_type_t;

/** Encryption in one direction */
typedef struct {
	cipher_type_t type;
	/** Two keys for ChaCha20-Poly1305 */
	uint8_t key[64];
	/** Changed by every message with AES-GCM */
	uint8_t iv[12];
	mbedtls_gcm_context gcm;
	uint32_t seq;
} cipher_t;

typedef struct ssh ssh_t;

/** What the client and the server do in their own way */
typedef struct {
	/**
	 * Get algorithms for the host key, there is a place for 8 names and
	 * NULL is after the last one. Only for a client.
	 */
	void (*host_algorithms)(ssh_t *, const char **);
	/** Decide if the host key is the right one. Only for a client. */
	errno_t (*check_host)(ssh_t *, const uint8_t *, size_t);
	/** Sign data by the host key. Only for a server. */
	errno_t (*sign)(ssh_t *, const buf_t *, buf_t *);
	/** Find out if the user does not want to wait any more or NULL */
	bool (*canceled)(ssh_t *);
} ssh_ops_t;

/** Connection */
struct ssh {
	const ssh_ops_t *ops;
	/** For the owner of the connection */
	void *arg;
	/** We are the server */
	bool server;
	/** Name of the other side for messages */
	const char *host;
	uint16_t port;

	tcp_t *tcp;
	tcp_conn_t *conn;
	/** Received data which were not processed yet */
	uint8_t input[16384];
	size_t input_pos;
	size_t input_size;

	mbedtls_entropy_context entropy;
	mbedtls_ctr_drbg_context drbg;

	cipher_t in;
	cipher_t out;
	/** Last received message, valid until the next one */
	uint8_t *message;

	/** Text which the other side has introduced itself with */
	char peer_version[256];
	uint8_t session_id[hash_size];
	bool have_session_id;
	/** Numbers of messages start again with new keys */
	bool strict;
	/** The other side reads information about extensions */
	bool extensions;
	/** Only a limited time is left for beginning of the connection */
	bool limited;
	struct timespec limit;
	/** Host key in the form for messages, only for a server */
	const buf_t *host_key;

	/** Only one fibril can send at a time */
	fibril_mutex_t lock;
	fibril_condvar_t cv;
	/** Keys are being changed, other messages have to wait */
	bool changing_keys;
	/** The connection does not work any more */
	bool broken;

	char error[256];
};

extern errno_t ssh_error(ssh_t *, errno_t, const char *, ...)
    _HELENOS_PRINTF_ATTRIBUTE(3, 4);
extern errno_t ssh_connect(ssh_t *, const ssh_ops_t *, const char *, uint16_t);
extern errno_t ssh_accept(ssh_t *, const ssh_ops_t *, const buf_t *,
    tcp_conn_t *);
extern void ssh_set_limit(ssh_t *, unsigned);
extern void ssh_disconnect(ssh_t *);
extern errno_t ssh_send(ssh_t *, buf_t *);
extern errno_t ssh_send_kex(ssh_t *, buf_t *);
extern errno_t ssh_receive(ssh_t *, reader_t *);
extern errno_t ssh_receive_any(ssh_t *, reader_t *);
extern errno_t ssh_set_cipher(cipher_t *, cipher_type_t, const uint8_t *,
    const uint8_t *);

#endif

/** @}
 */
