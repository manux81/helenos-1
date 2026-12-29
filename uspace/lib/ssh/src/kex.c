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
 * @file Agreement on keys, RFC 4253, 5656 and 8731
 */

#include <mbedtls/ecdh.h>
#include <mbedtls/platform_util.h>
#include <mbedtls/sha256.h>
#include <mem.h>
#include <ssh/key.h>
#include <ssh/pubkey.h>
#include <stdlib.h>
#include <str.h>
#include "../private/kex.h"

#define STRICT_CLIENT "kex-strict-c-v00@openssh.com"
#define STRICT_SERVER "kex-strict-s-v00@openssh.com"
#define EXTENSIONS "ext-info-c"

/** Names in the message, from those we like most */
static const char *const kex_names[] = {
	"curve25519-sha256", "curve25519-sha256@libssh.org",
	"ecdh-sha2-nistp256", NULL
};

static const char *const cipher_names[] = {
	"chacha20-poly1305@openssh.com", "aes256-gcm@openssh.com", NULL
};

static const char *const mac_names[] = {
	/* Both ciphers have their own */
	"hmac-sha2-256", NULL
};

static const char *const compression_names[] = { "none", NULL };

/** State of one agreement */
typedef struct {
	buf_t own_init;
	buf_t peer_init;
	int kex;
	const char *host_alg;
	int cipher_out;
	int cipher_in;
	mbedtls_ecp_group group;
	mbedtls_mpi secret;
	mbedtls_ecp_point public;
	uint8_t own_public[65];
	size_t own_public_size;
	/** Common secret in the form which is hashed */
	buf_t shared;
	uint8_t hash[hash_size];
} kex_t;

static void add_names(buf_t *buf, const char *const *names, const char *last)
{
	buf_t list;

	buf_init(&list);
	for (size_t i = 0; names[i] != NULL; i++) {
		if (i > 0)
			buf_u8(&list, ',');
		buf_raw(&list, names[i], str_size(names[i]));
	}
	if (last != NULL) {
		buf_u8(&list, ',');
		buf_raw(&list, last, str_size(last));
	}
	if (list.failed)
		buf->failed = true;
	buf_string(buf, list.data, list.size);
	buf_fini(&list);
}

/** Find out if a name is in a list separated by commas. */
static bool has_name(const uint8_t *list, size_t size, const char *name)
{
	size_t length = str_size(name);
	size_t start = 0;

	for (size_t i = 0; i <= size; i++) {
		if (i < size && list[i] != ',')
			continue;
		if (i - start == length && memcmp(list + start, name,
		    length) == 0)
			return true;
		start = i + 1;
	}
	return false;
}

/** Choose the first name of the server which we know too. */
static int choose_first(const uint8_t *list, size_t size,
    const char *const *names, bool *first)
{
	size_t start = 0;

	for (size_t i = 0; i <= size; i++) {
		if (i < size && list[i] != ',')
			continue;
		for (int n = 0; names[n] != NULL; n++) {
			if (str_size(names[n]) == i - start &&
			    memcmp(list + start, names[n], i - start) == 0) {
				if (first != NULL)
					*first = start == 0 && n == 0;
				return n;
			}
		}
		start = i + 1;
	}
	return -1;
}

/** Choose a name which both sides know, the order of the client matters.
 *
 * @param ssh Connection
 * @param reader Message from the other side
 * @param names Our names
 * @param first Place to store if it is the first one for both sides, or NULL
 * @return Index of the name or -1
 */
static int choose(ssh_t *ssh, reader_t *reader, const char *const *names,
    bool *first)
{
	size_t size;
	const uint8_t *list = read_string(reader, &size);

	if (ssh->server)
		return choose_first(list, size, names, first);
	for (int i = 0; names[i] != NULL; i++) {
		size_t length = str_size(names[i]);

		if (!has_name(list, size, names[i]))
			continue;
		if (first != NULL) {
			*first = i == 0 && size >= length &&
			    memcmp(list, names[i], length) == 0 &&
			    (size == length || list[length] == ',');
		}
		return i;
	}
	return -1;
}

static errno_t send_init(ssh_t *ssh, kex_t *kex, const char *const *host_algs)
{
	uint8_t cookie[16];
	buf_t copy;

	if (mbedtls_ctr_drbg_random(&ssh->drbg, cookie, sizeof(cookie)) != 0)
		return EIO;
	buf_u8(&kex->own_init, msg_kexinit);
	buf_raw(&kex->own_init, cookie, sizeof(cookie));
	add_names(&kex->own_init, kex_names, ssh->server ? STRICT_SERVER :
	    STRICT_CLIENT);
	add_names(&kex->own_init, host_algs, NULL);
	for (int i = 0; i < 2; i++)
		add_names(&kex->own_init, cipher_names, NULL);
	for (int i = 0; i < 2; i++)
		add_names(&kex->own_init, mac_names, NULL);
	for (int i = 0; i < 2; i++)
		add_names(&kex->own_init, compression_names, NULL);
	/* Languages, no guess, reserved */
	buf_u32(&kex->own_init, 0);
	buf_u32(&kex->own_init, 0);
	buf_u8(&kex->own_init, 0);
	buf_u32(&kex->own_init, 0);
	if (kex->own_init.failed)
		return ENOMEM;

	buf_init(&copy);
	buf_raw(&copy, kex->own_init.data, kex->own_init.size);
	return ssh_send_kex(ssh, &copy);
}

/** Read what the other side knows and choose from it.
 *
 * @param skip Place to store if the next message is a wrong guess
 */
static errno_t process_init(ssh_t *ssh, kex_t *kex,
    const char *const *host_algs, bool *skip)
{
	bool guessed_kex = false;
	bool guessed_alg = false;
	const uint8_t *names;
	reader_t reader;
	reader_t copy;
	size_t size;
	int to_server;
	int to_client;
	int alg;

	reader_init(&reader, kex->peer_init.data, kex->peer_init.size);
	(void) read_raw(&reader, 17);
	copy = reader;
	names = read_string(&copy, &size);
	if (!ssh->have_session_id) {
		ssh->strict = has_name(names, size, ssh->server ?
		    STRICT_CLIENT : STRICT_SERVER);
		ssh->extensions = ssh->server && has_name(names, size,
		    EXTENSIONS);
	}

	kex->kex = choose(ssh, &reader, kex_names, &guessed_kex);
	alg = choose(ssh, &reader, host_algs, &guessed_alg);
	/* The first one is for data from the client */
	to_server = choose(ssh, &reader, cipher_names, NULL);
	to_client = choose(ssh, &reader, cipher_names, NULL);
	kex->cipher_out = ssh->server ? to_client : to_server;
	kex->cipher_in = ssh->server ? to_server : to_client;
	for (int i = 0; i < 2; i++)
		(void) read_string(&reader, &size);
	if (kex->kex < 0 || alg < 0 || kex->cipher_out < 0 ||
	    kex->cipher_in < 0 || choose(ssh, &reader, compression_names, NULL) < 0 ||
	    choose(ssh, &reader, compression_names, NULL) < 0) {
		return ssh_error(ssh, ENOTSUP, "%s has no common %s with this "
		    "program.", ssh->host, kex->kex < 0 ? "way to agree on keys" :
		    alg < 0 ? "type of the host key" : "cipher");
	}
	kex->host_alg = host_algs[alg];
	for (int i = 0; i < 2; i++)
		(void) read_string(&reader, &size);
	*skip = read_u8(&reader) != 0 && !(guessed_kex && guessed_alg);
	if (reader.failed)
		return ssh_error(ssh, EIO, "The other side sent a bad message.");
	return EOK;
}

/** Create a pair of keys for this connection only. */
static errno_t create_keys(ssh_t *ssh, kex_t *kex)
{
	bool nist = str_cmp(kex_names[kex->kex], "ecdh-sha2-nistp256") == 0;

	if (mbedtls_ecp_group_load(&kex->group, nist ?
	    MBEDTLS_ECP_DP_SECP256R1 : MBEDTLS_ECP_DP_CURVE25519) != 0 ||
	    mbedtls_ecdh_gen_public(&kex->group, &kex->secret, &kex->public,
	    mbedtls_ctr_drbg_random, &ssh->drbg) != 0 ||
	    mbedtls_ecp_point_write_binary(&kex->group, &kex->public,
	    MBEDTLS_ECP_PF_UNCOMPRESSED, &kex->own_public_size,
	    kex->own_public, sizeof(kex->own_public)) != 0)
		return ssh_error(ssh, EIO, "Keys cannot be created.");
	return EOK;
}

static errno_t send_public(ssh_t *ssh, kex_t *kex)
{
	buf_t message;

	buf_init(&message);
	buf_u8(&message, msg_kex_ecdh_init);
	buf_string(&message, kex->own_public, kex->own_public_size);
	return ssh_send_kex(ssh, &message);
}

/** Compute the common secret from the public key of the other side. */
static errno_t compute_secret(ssh_t *ssh, kex_t *kex, const uint8_t *data,
    size_t size)
{
	bool nist = kex->group.id == MBEDTLS_ECP_DP_SECP256R1;
	mbedtls_ecp_point peer;
	mbedtls_mpi shared;
	uint8_t bytes[32];
	int ret = -1;

	mbedtls_ecp_point_init(&peer);
	mbedtls_mpi_init(&shared);
	if (size == kex->own_public_size)
		ret = mbedtls_ecp_point_read_binary(&kex->group, &peer, data, size);
	if (ret == 0)
		ret = mbedtls_ecp_check_pubkey(&kex->group, &peer);
	if (ret == 0) {
		ret = mbedtls_ecdh_compute_shared(&kex->group, &shared, &peer,
		    &kex->secret, mbedtls_ctr_drbg_random, &ssh->drbg);
	}
	/* Bytes of Curve25519 are taken as if they were in the other order */
	if (ret == 0 && nist)
		ret = mbedtls_mpi_write_binary(&shared, bytes, sizeof(bytes));
	else if (ret == 0)
		ret = mbedtls_mpi_write_binary_le(&shared, bytes, sizeof(bytes));
	if (ret == 0)
		buf_mpint(&kex->shared, bytes, sizeof(bytes));
	mbedtls_platform_zeroize(bytes, sizeof(bytes));
	mbedtls_mpi_free(&shared);
	mbedtls_ecp_point_free(&peer);
	if (ret != 0 || kex->shared.failed)
		return ssh_error(ssh, EIO, "The other side sent a bad key.");
	return EOK;
}

/** Compute the hash which the server signs.
 *
 * @param key Host key
 * @param key_size Its size
 * @param public Public key of the other side
 * @param public_size Its size
 */
static errno_t compute_hash(ssh_t *ssh, kex_t *kex, const uint8_t *key,
    size_t key_size, const uint8_t *public, size_t public_size)
{
	errno_t rc = EOK;
	buf_t text;

	buf_init(&text);
	/* The client is always the first */
	if (ssh->server) {
		buf_text(&text, ssh->peer_version);
		buf_text(&text, SSH_VERSION);
		buf_string(&text, kex->peer_init.data, kex->peer_init.size);
		buf_string(&text, kex->own_init.data, kex->own_init.size);
	} else {
		buf_text(&text, SSH_VERSION);
		buf_text(&text, ssh->peer_version);
		buf_string(&text, kex->own_init.data, kex->own_init.size);
		buf_string(&text, kex->peer_init.data, kex->peer_init.size);
	}
	buf_string(&text, key, key_size);
	if (ssh->server) {
		buf_string(&text, public, public_size);
		buf_string(&text, kex->own_public, kex->own_public_size);
	} else {
		buf_string(&text, kex->own_public, kex->own_public_size);
		buf_string(&text, public, public_size);
	}
	buf_raw(&text, kex->shared.data, kex->shared.size);
	if (text.failed || mbedtls_sha256(text.data, text.size, kex->hash,
	    0) != 0)
		rc = ENOMEM;
	buf_fini(&text);
	return rc == EOK ? EOK : ssh_error(ssh, rc,
	    "There is not enough memory.");
}

/** Verify that the server is the one with the host key. */
static errno_t process_reply(ssh_t *ssh, kex_t *kex, reader_t *reader)
{
	const uint8_t *key;
	const uint8_t *public;
	const uint8_t *signature;
	size_t key_size;
	size_t public_size;
	size_t signature_size;
	errno_t rc;

	key = read_string(reader, &key_size);
	public = read_string(reader, &public_size);
	signature = read_string(reader, &signature_size);
	if (reader->failed)
		return ssh_error(ssh, EIO, "The other side sent a bad message.");
	rc = compute_secret(ssh, kex, public, public_size);
	if (rc != EOK)
		return rc;

	rc = compute_hash(ssh, kex, key, key_size, public, public_size);
	if (rc != EOK)
		return rc;

	if (!pubkey_verify(kex->host_alg, key, key_size, signature,
	    signature_size, kex->hash, hash_size)) {
		return ssh_error(ssh, EPERM, "%s could not prove that its host "
		    "key belongs to it.", ssh->host);
	}
	return ssh->ops->check_host(ssh, key, key_size);
}

/** Process the public key of the client and prove who we are. */
static errno_t process_client(ssh_t *ssh, kex_t *kex, reader_t *reader)
{
	const uint8_t *public;
	size_t public_size;
	buf_t signature;
	buf_t message;
	buf_t hash;
	errno_t rc;

	public = read_string(reader, &public_size);
	if (reader->failed)
		return ssh_error(ssh, EIO, "The client sent a bad message.");
	rc = create_keys(ssh, kex);
	if (rc == EOK)
		rc = compute_secret(ssh, kex, public, public_size);
	if (rc == EOK) {
		rc = compute_hash(ssh, kex, ssh->host_key->data,
		    ssh->host_key->size, public, public_size);
	}
	if (rc != EOK)
		return rc;

	buf_init(&hash);
	buf_init(&signature);
	buf_raw(&hash, kex->hash, hash_size);
	rc = ssh->ops->sign(ssh, &hash, &signature);
	buf_fini(&hash);
	if (rc != EOK) {
		buf_fini(&signature);
		return ssh_error(ssh, rc, "The host key cannot be used.");
	}
	buf_init(&message);
	buf_u8(&message, msg_kex_ecdh_reply);
	buf_string(&message, ssh->host_key->data, ssh->host_key->size);
	buf_string(&message, kex->own_public, kex->own_public_size);
	buf_string(&message, signature.data, signature.size);
	buf_fini(&signature);
	return ssh_send_kex(ssh, &message);
}

/** Say which signatures of users are accepted. */
static errno_t send_extensions(ssh_t *ssh)
{
	buf_t names;
	buf_t message;

	buf_init(&names);
	for (size_t i = 0; pubkey_algs[i].alg != NULL; i++) {
		if (i > 0)
			buf_u8(&names, ',');
		buf_raw(&names, pubkey_algs[i].alg,
		    str_size(pubkey_algs[i].alg));
	}
	buf_init(&message);
	buf_u8(&message, msg_ext_info);
	buf_u32(&message, 1);
	buf_text(&message, "server-sig-algs");
	buf_string(&message, names.data, names.size);
	if (names.failed)
		message.failed = true;
	buf_fini(&names);
	return ssh_send_kex(ssh, &message);
}

/** Compute a key from the common secret.
 *
 * @param letter What the key is for
 * @param key Place for 64 bytes
 */
static errno_t derive(ssh_t *ssh, kex_t *kex, char letter, uint8_t *key)
{
	errno_t rc = EOK;
	buf_t text;

	for (int part = 0; part < 2 && rc == EOK; part++) {
		buf_init(&text);
		buf_raw(&text, kex->shared.data, kex->shared.size);
		buf_raw(&text, kex->hash, hash_size);
		if (part == 0) {
			buf_u8(&text, letter);
			buf_raw(&text, ssh->session_id, hash_size);
		} else {
			buf_raw(&text, key, hash_size);
		}
		if (text.failed || mbedtls_sha256(text.data, text.size,
		    key + part * hash_size, 0) != 0)
			rc = ENOMEM;
		buf_fini(&text);
	}
	return rc;
}

static errno_t use_cipher(ssh_t *ssh, kex_t *kex, cipher_t *cipher, int index,
    char iv_letter, char key_letter)
{
	uint8_t iv[64];
	uint8_t key[64];
	errno_t rc;

	rc = derive(ssh, kex, iv_letter, iv);
	if (rc == EOK)
		rc = derive(ssh, kex, key_letter, key);
	if (rc == EOK) {
		rc = ssh_set_cipher(cipher, index == 0 ? cipher_chacha_poly :
		    cipher_aes_gcm, key, iv);
	}
	if (ssh->strict)
		cipher->seq = 0;
	mbedtls_platform_zeroize(iv, sizeof(iv));
	mbedtls_platform_zeroize(key, sizeof(key));
	return rc == EOK ? EOK : ssh_error(ssh, rc, "Keys cannot be used.");
}

/** Receive a message which must be the next one. */
static errno_t expect(ssh_t *ssh, reader_t *reader, uint8_t number)
{
	while (true) {
		errno_t rc = ssh_receive_any(ssh, reader);
		uint8_t got;

		if (rc != EOK)
			return rc;
		got = read_u8(reader);
		if (got == number)
			return EOK;
		/*
		 * Nothing else is allowed in the first agreement, somebody on
		 * the way could have added it.
		 */
		if ((got != msg_ignore && got != msg_debug) || (ssh->strict &&
		    !ssh->have_session_id))
			break;
	}
	return ssh_error(ssh, EIO, "The other side sent an unexpected message.");
}

static errno_t kex_steps(ssh_t *ssh, kex_t *kex, reader_t *first)
{
	const char *host_algs[8];
	bool skip = false;
	reader_t reader;
	buf_t message;
	errno_t rc;

	if (ssh->server) {
		host_algs[0] = KEY_ALGORITHM;
		host_algs[1] = NULL;
	} else {
		ssh->ops->host_algorithms(ssh, host_algs);
	}
	rc = send_init(ssh, kex, host_algs);
	if (rc != EOK)
		return ssh_error(ssh, rc, "Data cannot be sent.");

	if (first != NULL) {
		reader = *first;
	} else {
		rc = ssh_receive_any(ssh, &reader);
		if (rc != EOK)
			return rc;
	}
	if (reader.data[0] != msg_kexinit) {
		return ssh_error(ssh, EIO,
		    "The other side sent an unexpected message.");
	}
	buf_raw(&kex->peer_init, reader.data, reader.left);
	if (kex->peer_init.failed)
		return ssh_error(ssh, ENOMEM, "There is not enough memory.");
	rc = process_init(ssh, kex, host_algs, &skip);
	if (rc == EOK && !ssh->server)
		rc = create_keys(ssh, kex);
	if (rc == EOK && !ssh->server)
		rc = send_public(ssh, kex);
	if (rc == EOK && skip)
		rc = ssh_receive_any(ssh, &reader);
	if (rc == EOK) {
		rc = expect(ssh, &reader, ssh->server ? msg_kex_ecdh_init :
		    msg_kex_ecdh_reply);
	}
	if (rc == EOK) {
		rc = ssh->server ? process_client(ssh, kex, &reader) :
		    process_reply(ssh, kex, &reader);
	}
	if (rc != EOK)
		return rc;

	/* The first hash is the name of the connection forever */
	if (!ssh->have_session_id)
		memcpy(ssh->session_id, kex->hash, hash_size);

	buf_init(&message);
	buf_u8(&message, msg_newkeys);
	rc = ssh_send_kex(ssh, &message);
	if (rc == EOK)
		rc = use_cipher(ssh, kex, &ssh->out, kex->cipher_out,
		    ssh->server ? 'B' : 'A', ssh->server ? 'D' : 'C');
	if (rc == EOK && ssh->extensions && !ssh->have_session_id)
		rc = send_extensions(ssh);
	if (rc == EOK)
		rc = expect(ssh, &reader, msg_newkeys);
	if (rc == EOK)
		rc = use_cipher(ssh, kex, &ssh->in, kex->cipher_in,
		    ssh->server ? 'A' : 'B', ssh->server ? 'C' : 'D');
	ssh->have_session_id = true;
	return rc;
}

/** Agree on new keys.
 *
 * @param ssh Connection
 * @param first Message which the server has started with, or @c NULL if it
 *              has not come yet
 */
errno_t kex_run(ssh_t *ssh, reader_t *first)
{
	kex_t kex;
	errno_t rc;

	memset(&kex, 0, sizeof(kex));
	mbedtls_ecp_group_init(&kex.group);
	mbedtls_mpi_init(&kex.secret);
	mbedtls_ecp_point_init(&kex.public);

	fibril_mutex_lock(&ssh->lock);
	ssh->changing_keys = true;
	fibril_mutex_unlock(&ssh->lock);

	rc = kex_steps(ssh, &kex, first);

	fibril_mutex_lock(&ssh->lock);
	ssh->changing_keys = false;
	if (rc != EOK)
		ssh->broken = true;
	fibril_condvar_broadcast(&ssh->cv);
	fibril_mutex_unlock(&ssh->lock);

	mbedtls_ecp_point_free(&kex.public);
	mbedtls_mpi_free(&kex.secret);
	mbedtls_ecp_group_free(&kex.group);
	buf_fini(&kex.own_init);
	buf_fini(&kex.peer_init);
	buf_fini(&kex.shared);
	mbedtls_platform_zeroize(&kex, sizeof(kex));
	return rc;
}

/** @}
 */
