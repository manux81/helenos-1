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
 * @file Key of the user, it is used instead of a password
 */

#include <https/https.h>
#include <mbedtls/base64.h>
#include <mbedtls/ecdsa.h>
#include <mbedtls/ecp.h>
#include <mbedtls/platform_util.h>
#include <mbedtls/sha256.h>
#include <mem.h>
#include <stdio.h>
#include <stdlib.h>
#include <str.h>
#include "files.h"
#include "key.h"

#define KEY_FILE "id_ecdsa"
#define COMMENT "helenos"

enum {
	max_file = 8192,
	/** Uncompressed point */
	point_size = 65,
	scalar_size = 32
};

static int random_bytes(void *arg, unsigned char *data, size_t size)
{
	(void) arg;
	return https_random(data, size) == EOK ? 0 : -1;
}

errno_t key_default_path(char *path, size_t size)
{
	return files_path(KEY_FILE, path, size);
}

/** Load a private key.
 *
 * @param key Place for the key
 * @param path File in the format PEM without a password
 * @param reason Place to store why it was not possible
 * @return EOK on success, ENOENT if there is no such file
 */
errno_t key_load(user_key_t *key, const char *path, const char **reason)
{
	unsigned char *text = calloc(1, max_file);
	uint8_t point[point_size];
	mbedtls_ecp_keypair *pair;
	size_t size;
	FILE *f;
	int ret;

	mbedtls_pk_init(&key->pk);
	buf_init(&key->public);
	if (text == NULL)
		return ENOMEM;
	f = fopen(path, "r");
	if (f == NULL) {
		free(text);
		*reason = "the file cannot be read";
		return ENOENT;
	}
	size = fread(text, 1, max_file - 1, f);
	(void) fclose(f);

	ret = mbedtls_pk_parse_key(&key->pk, text, size + 1, NULL, 0,
	    random_bytes, NULL);
	*reason = str_str((char *) text, "BEGIN OPENSSH") != NULL ?
	    "the format of OpenSSH is not supported, only PEM" :
	    str_str((char *) text, "ENCRYPTED") != NULL ?
	    "keys with a password are not supported" :
	    "it is not a private key ECDSA P-256 in the format PEM";
	mbedtls_platform_zeroize(text, max_file);
	free(text);
	if (ret != 0 || mbedtls_pk_get_type(&key->pk) != MBEDTLS_PK_ECKEY)
		goto error;
	pair = mbedtls_pk_ec(key->pk);
	if (mbedtls_ecp_keypair_get_group_id(pair) != MBEDTLS_ECP_DP_SECP256R1 ||
	    mbedtls_ecp_write_public_key(pair, MBEDTLS_ECP_PF_UNCOMPRESSED,
	    &size, point, sizeof(point)) != 0)
		goto error;

	buf_text(&key->public, KEY_ALGORITHM);
	buf_text(&key->public, "nistp256");
	buf_string(&key->public, point, size);
	if (key->public.failed)
		goto error;
	return EOK;
error:
	key_free(key);
	return EINVAL;
}

void key_free(user_key_t *key)
{
	mbedtls_pk_free(&key->pk);
	buf_fini(&key->public);
}

/** Write a private key like RFC 5915 says, OpenSSH can read it too. */
static errno_t write_key(const char *path, const uint8_t *scalar,
    const uint8_t *point)
{
	static const uint8_t head[] = { 0x30, 0x77, 0x02, 0x01, 0x01, 0x04, 0x20 };
	static const uint8_t middle[] = {
		0xa0, 0x0a, 0x06, 0x08, 0x2a, 0x86, 0x48, 0xce, 0x3d, 0x03, 0x01,
		0x07, 0xa1, 0x44, 0x03, 0x42, 0x00
	};
	unsigned char base64[200];
	size_t size = 0;
	errno_t rc = EOK;
	buf_t der;
	FILE *f;

	buf_init(&der);
	buf_raw(&der, head, sizeof(head));
	buf_raw(&der, scalar, scalar_size);
	buf_raw(&der, middle, sizeof(middle));
	buf_raw(&der, point, point_size);
	if (der.failed || mbedtls_base64_encode(base64, sizeof(base64), &size,
	    der.data, der.size) != 0)
		rc = ENOMEM;
	buf_fini(&der);
	if (rc != EOK)
		return rc;

	f = fopen(path, "w");
	if (f != NULL) {
		bool ok = fputs("-----BEGIN EC PRIVATE KEY-----\n", f) >= 0;

		for (size_t i = 0; i < size; i++) {
			ok = ok && fputc(base64[i], f) != EOF;
			if (i % 64 == 63 || i + 1 == size)
				ok = ok && fputc('\n', f) != EOF;
		}
		ok = ok && fputs("-----END EC PRIVATE KEY-----\n", f) >= 0;
		if (fclose(f) != 0 || !ok)
			rc = EIO;
	} else {
		rc = EIO;
	}
	mbedtls_platform_zeroize(base64, sizeof(base64));
	return rc;
}

/** Create a new key and save it.
 *
 * @param path File, it must not exist
 * @return EOK on success, ENOTSUP if there are no random numbers
 */
errno_t key_create(const char *path)
{
	uint8_t scalar[scalar_size];
	uint8_t point[point_size];
	mbedtls_ecp_group group;
	mbedtls_mpi d;
	mbedtls_ecp_point q;
	size_t size;
	errno_t rc = EOK;

	if (https_random(scalar, sizeof(scalar)) != EOK)
		return ENOTSUP;
	mbedtls_ecp_group_init(&group);
	mbedtls_mpi_init(&d);
	mbedtls_ecp_point_init(&q);
	if (mbedtls_ecp_group_load(&group, MBEDTLS_ECP_DP_SECP256R1) != 0 ||
	    mbedtls_ecp_gen_keypair(&group, &d, &q, random_bytes, NULL) != 0 ||
	    mbedtls_mpi_write_binary(&d, scalar, sizeof(scalar)) != 0 ||
	    mbedtls_ecp_point_write_binary(&group, &q,
	    MBEDTLS_ECP_PF_UNCOMPRESSED, &size, point, sizeof(point)) != 0)
		rc = EIO;
	if (rc == EOK)
		rc = write_key(path, scalar, point);
	mbedtls_platform_zeroize(scalar, sizeof(scalar));
	mbedtls_ecp_point_free(&q);
	mbedtls_mpi_free(&d);
	mbedtls_ecp_group_free(&group);
	return rc;
}

/** Get the public key as a line for the file authorized_keys. */
errno_t key_line(const user_key_t *key, char *text, size_t size)
{
	unsigned char base64[200];
	size_t length;

	if (mbedtls_base64_encode(base64, sizeof(base64), &length,
	    key->public.data, key->public.size) != 0)
		return ELIMIT;
	(void) snprintf(text, size, KEY_ALGORITHM " %s " COMMENT,
	    (const char *) base64);
	return EOK;
}

/** Sign data.
 *
 * @param ssh Connection, for random numbers
 * @param key Key
 * @param data What is signed
 * @param signature Place for the signature in the form for messages
 */
errno_t key_sign(ssh_t *ssh, user_key_t *key, const buf_t *data,
    buf_t *signature)
{
	mbedtls_ecp_keypair *pair = mbedtls_pk_ec(key->pk);
	uint8_t bytes[scalar_size];
	uint8_t digest[32];
	mbedtls_ecp_group group;
	mbedtls_mpi d;
	mbedtls_mpi r;
	mbedtls_mpi s;
	buf_t numbers;
	errno_t rc = EIO;

	mbedtls_ecp_group_init(&group);
	mbedtls_mpi_init(&d);
	mbedtls_mpi_init(&r);
	mbedtls_mpi_init(&s);
	buf_init(&numbers);
	if (data->failed || mbedtls_sha256(data->data, data->size, digest,
	    0) != 0 || mbedtls_ecp_export(pair, &group, &d, NULL) != 0 ||
	    mbedtls_ecdsa_sign(&group, &r, &s, &d, digest, sizeof(digest),
	    mbedtls_ctr_drbg_random, &ssh->drbg) != 0)
		goto finish;
	if (mbedtls_mpi_write_binary(&r, bytes, sizeof(bytes)) != 0)
		goto finish;
	buf_mpint(&numbers, bytes, sizeof(bytes));
	if (mbedtls_mpi_write_binary(&s, bytes, sizeof(bytes)) != 0)
		goto finish;
	buf_mpint(&numbers, bytes, sizeof(bytes));

	buf_text(signature, KEY_ALGORITHM);
	buf_string(signature, numbers.data, numbers.size);
	if (!numbers.failed && !signature->failed)
		rc = EOK;
finish:
	buf_fini(&numbers);
	mbedtls_mpi_free(&s);
	mbedtls_mpi_free(&r);
	mbedtls_mpi_free(&d);
	mbedtls_ecp_group_free(&group);
	return rc;
}

/** @}
 */
