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
 * @file Public keys and their signatures
 */

#include <mbedtls/base64.h>
#include <mbedtls/ecdsa.h>
#include <mbedtls/rsa.h>
#include <mbedtls/sha256.h>
#include <mbedtls/sha512.h>
#include <mem.h>
#include <ssh/pubkey.h>
#include <stdio.h>
#include <str.h>
#include "../private/ed25519.h"

enum {
	min_rsa_bits = 2048
};

const pubkey_alg_t pubkey_algs[] = {
	{ "ssh-ed25519", "ssh-ed25519" },
	{ "ecdsa-sha2-nistp256", "ecdsa-sha2-nistp256" },
	{ "rsa-sha2-512", "ssh-rsa" },
	{ "rsa-sha2-256", "ssh-rsa" },
	{ NULL, NULL }
};

/** Get type of keys for an algorithm or @c NULL if it is not supported. */
const char *pubkey_type(const char *alg)
{
	for (size_t i = 0; pubkey_algs[i].alg != NULL; i++) {
		if (str_cmp(pubkey_algs[i].alg, alg) == 0)
			return pubkey_algs[i].type;
	}
	return NULL;
}

static bool verify_ecdsa(reader_t *key, reader_t *signature,
    const uint8_t *signed_data, size_t signed_size)
{
	mbedtls_ecp_group group;
	mbedtls_ecp_point point;
	mbedtls_mpi r;
	mbedtls_mpi s;
	uint8_t digest[32];
	const uint8_t *data;
	size_t size;
	size_t r_size;
	const uint8_t *r_data;
	reader_t numbers;
	bool ok;

	if (!read_is_text(key, "nistp256"))
		return false;
	mbedtls_ecp_group_init(&group);
	mbedtls_ecp_point_init(&point);
	mbedtls_mpi_init(&r);
	mbedtls_mpi_init(&s);

	data = read_string(signature, &size);
	reader_init(&numbers, data, size);
	r_data = read_string(&numbers, &r_size);
	data = read_string(&numbers, &size);
	ok = !signature->failed && !numbers.failed &&
	    mbedtls_mpi_read_binary(&r, r_data, r_size) == 0 &&
	    mbedtls_mpi_read_binary(&s, data, size) == 0;

	data = read_string(key, &size);
	ok = ok && !key->failed && mbedtls_ecp_group_load(&group,
	    MBEDTLS_ECP_DP_SECP256R1) == 0 &&
	    mbedtls_ecp_point_read_binary(&group, &point, data, size) == 0 &&
	    mbedtls_ecp_check_pubkey(&group, &point) == 0 &&
	    mbedtls_sha256(signed_data, signed_size, digest, 0) == 0 &&
	    mbedtls_ecdsa_verify(&group, digest, sizeof(digest), &point, &r,
	    &s) == 0;

	mbedtls_mpi_free(&s);
	mbedtls_mpi_free(&r);
	mbedtls_ecp_point_free(&point);
	mbedtls_ecp_group_free(&group);
	return ok;
}

static bool verify_rsa(reader_t *key, reader_t *signature,
    const uint8_t *signed_data, size_t signed_size, bool sha512)
{
	uint8_t padded[MBEDTLS_MPI_MAX_SIZE] = { 0 };
	uint8_t digest[64];
	mbedtls_rsa_context rsa;
	const uint8_t *e;
	const uint8_t *n;
	const uint8_t *data;
	size_t e_size;
	size_t n_size;
	size_t size;
	size_t length;
	bool ok;

	e = read_string(key, &e_size);
	n = read_string(key, &n_size);
	data = read_string(signature, &size);
	if (key->failed || signature->failed)
		return false;

	mbedtls_rsa_init(&rsa);
	ok = mbedtls_rsa_import_raw(&rsa, n, n_size, NULL, 0, NULL, 0, NULL, 0,
	    e, e_size) == 0 && mbedtls_rsa_complete(&rsa) == 0 &&
	    mbedtls_rsa_check_pubkey(&rsa) == 0;
	length = mbedtls_rsa_get_len(&rsa);
	ok = ok && length * 8 >= min_rsa_bits && length <= sizeof(padded) &&
	    size <= length;
	if (ok) {
		/* Zeros at the beginning do not have to be sent */
		memcpy(padded + length - size, data, size);
		ok = (sha512 ? mbedtls_sha512(signed_data, signed_size, digest,
		    0) :
		    mbedtls_sha256(signed_data, signed_size, digest, 0)) == 0 &&
		    mbedtls_rsa_pkcs1_verify(&rsa, sha512 ? MBEDTLS_MD_SHA512 :
		    MBEDTLS_MD_SHA256, sha512 ? 64 : 32, digest, padded) == 0;
	}
	mbedtls_rsa_free(&rsa);
	return ok;
}

static bool verify_ed25519(reader_t *key, reader_t *signature,
    const uint8_t *signed_data, size_t signed_size)
{
	const uint8_t *key_data;
	const uint8_t *data;
	size_t key_size;
	size_t size;

	key_data = read_string(key, &key_size);
	data = read_string(signature, &size);
	return !key->failed && !signature->failed && key_size == 32 &&
	    size == 64 && ed25519_verify(key_data, data, signed_data,
	    signed_size);
}

/** Verify a signature.
 *
 * @param alg Algorithm which was agreed on
 * @param key Public key
 * @param key_size Its size
 * @param signature Signature
 * @param signature_size Its size
 * @param data Signed data
 * @param size Its size
 */
bool pubkey_verify(const char *alg, const uint8_t *key, size_t key_size,
    const uint8_t *signature, size_t signature_size, const uint8_t *data,
    size_t size)
{
	reader_t key_reader;
	reader_t reader;
	const char *type = pubkey_type(alg);

	reader_init(&key_reader, key, key_size);
	reader_init(&reader, signature, signature_size);
	if (type == NULL || key_size > pubkey_max_size || !read_is_text(&key_reader,
	    type) || !read_is_text(&reader, alg))
		return false;
	if (str_cmp(type, "ssh-ed25519") == 0)
		return verify_ed25519(&key_reader, &reader, data, size);
	if (str_cmp(type, "ssh-rsa") == 0) {
		return verify_rsa(&key_reader, &reader, data, size,
		    str_cmp(alg, "rsa-sha2-512") == 0);
	}
	return verify_ecdsa(&key_reader, &reader, data, size);
}

/** Get fingerprint of a key like OpenSSH shows it. */
void pubkey_fingerprint(const uint8_t *key, size_t size, char *text,
    size_t text_size)
{
	uint8_t digest[32];
	uint8_t base64[48];
	size_t length = 0;

	(void) mbedtls_sha256(key, size, digest, 0);
	(void) mbedtls_base64_encode(base64, sizeof(base64), &length, digest,
	    sizeof(digest));
	while (length > 0 && base64[length - 1] == '=')
		length--;
	base64[length] = '\0';
	(void) snprintf(text, text_size, "SHA256:%s", (const char *) base64);
}

/** @}
 */
