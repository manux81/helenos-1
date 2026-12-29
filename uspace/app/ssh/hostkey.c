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
 * @file Host keys of servers and the list of those which are known
 */

#include <mbedtls/base64.h>
#include <mbedtls/ecdsa.h>
#include <mbedtls/rsa.h>
#include <mbedtls/sha256.h>
#include <mbedtls/sha512.h>
#include <mem.h>
#include <stdio.h>
#include <stdlib.h>
#include <str.h>
#include "ed25519.h"
#include "files.h"
#include "hostkey.h"
#include "input.h"

#define KNOWN_HOSTS "known_hosts"

enum {
	max_key = 2048,
	max_line = 4096,
	min_rsa_bits = 2048
};

/** Signatures and types of keys which they belong to */
static const struct {
	const char *alg;
	const char *type;
} algorithms[] = {
	{ "ssh-ed25519", "ssh-ed25519" },
	{ "ecdsa-sha2-nistp256", "ecdsa-sha2-nistp256" },
	{ "rsa-sha2-512", "ssh-rsa" },
	{ "rsa-sha2-256", "ssh-rsa" }
};

#define ALG_COUNT (sizeof(algorithms) / sizeof(algorithms[0]))

/** Name of the server in the list. */
static void host_name(ssh_t *ssh, char *name, size_t size)
{
	if (ssh->port == 22)
		str_cpy(name, size, ssh->host);
	else
		(void) snprintf(name, size, "[%s]:%u", ssh->host, ssh->port);
}

/** Find the key of the server in the list.
 *
 * @param type Place to store type of the key
 * @param key Place to store the key in Base64
 * @param size Size of both places
 * @return @c false if the server is not known
 */
static bool find_known(ssh_t *ssh, char *type, char *key, size_t size)
{
	char path[files_max_path];
	char host[300];
	char name[300];
	char *line;
	bool found = false;
	FILE *f;

	host_name(ssh, host, sizeof(host));
	line = malloc(max_line);
	if (line == NULL || files_path(KNOWN_HOSTS, path, sizeof(path)) != EOK) {
		free(line);
		return false;
	}
	f = fopen(path, "r");
	while (f != NULL && !found && fgets(line, max_line, f) != NULL) {
		char *rest = line;
		char *parts[3];

		for (int i = 0; i < 3; i++) {
			parts[i] = rest;
			while (*rest != '\0' && *rest != ' ' && *rest != '\n')
				rest++;
			if (*rest != '\0')
				*rest++ = '\0';
		}
		str_cpy(name, sizeof(name), parts[0]);
		if (str_casecmp(name, host) == 0) {
			str_cpy(type, size, parts[1]);
			str_cpy(key, size, parts[2]);
			found = true;
		}
	}
	if (f != NULL)
		(void) fclose(f);
	free(line);
	return found;
}

/** Get algorithms which we ask for.
 *
 * The one of a key which is already known is the first.
 *
 * @param names Place for 8 names, NULL is after the last one
 */
void hostkey_algorithms(ssh_t *ssh, const char **names)
{
	char *type = malloc(2 * max_key);
	char *key = malloc(2 * max_key);
	bool known;
	size_t count = 0;

	known = type != NULL && key != NULL && find_known(ssh, type, key,
	    2 * max_key);
	for (int pass = known ? 0 : 1; pass < 2; pass++) {
		for (size_t i = 0; i < ALG_COUNT; i++) {
			bool same = known && str_cmp(algorithms[i].type,
			    type) == 0;

			if (same == (pass == 0))
				names[count++] = algorithms[i].alg;
		}
	}
	names[count] = NULL;
	free(type);
	free(key);
}

static bool verify_ecdsa(reader_t *key, reader_t *signature,
    const uint8_t *hash)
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
	    mbedtls_sha256(hash, hash_size, digest, 0) == 0 &&
	    mbedtls_ecdsa_verify(&group, digest, sizeof(digest), &point, &r,
	    &s) == 0;

	mbedtls_mpi_free(&s);
	mbedtls_mpi_free(&r);
	mbedtls_ecp_point_free(&point);
	mbedtls_ecp_group_free(&group);
	return ok;
}

static bool verify_rsa(reader_t *key, reader_t *signature,
    const uint8_t *hash, bool sha512)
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
		ok = (sha512 ? mbedtls_sha512(hash, hash_size, digest, 0) :
		    mbedtls_sha256(hash, hash_size, digest, 0)) == 0 &&
		    mbedtls_rsa_pkcs1_verify(&rsa, sha512 ? MBEDTLS_MD_SHA512 :
		    MBEDTLS_MD_SHA256, sha512 ? 64 : 32, digest, padded) == 0;
	}
	mbedtls_rsa_free(&rsa);
	return ok;
}

static bool verify_ed25519(reader_t *key, reader_t *signature,
    const uint8_t *hash)
{
	const uint8_t *key_data;
	const uint8_t *data;
	size_t key_size;
	size_t size;

	key_data = read_string(key, &key_size);
	data = read_string(signature, &size);
	return !key->failed && !signature->failed && key_size == 32 &&
	    size == 64 && ed25519_verify(key_data, data, hash, hash_size);
}

/** Verify a signature.
 *
 * @param alg Algorithm which was agreed on
 * @param key Host key
 * @param key_size Its size
 * @param signature Signature of the hash
 * @param signature_size Its size
 * @param hash Signed data, hash_size bytes
 */
bool hostkey_verify(const char *alg, const uint8_t *key, size_t key_size,
    const uint8_t *signature, size_t signature_size, const uint8_t *hash)
{
	reader_t key_reader;
	reader_t reader;
	const char *type = NULL;

	for (size_t i = 0; i < ALG_COUNT; i++) {
		if (str_cmp(algorithms[i].alg, alg) == 0)
			type = algorithms[i].type;
	}
	reader_init(&key_reader, key, key_size);
	reader_init(&reader, signature, signature_size);
	if (type == NULL || key_size > max_key || !read_is_text(&key_reader,
	    type) || !read_is_text(&reader, alg))
		return false;
	if (str_cmp(type, "ssh-ed25519") == 0)
		return verify_ed25519(&key_reader, &reader, hash);
	if (str_cmp(type, "ssh-rsa") == 0) {
		return verify_rsa(&key_reader, &reader, hash,
		    str_cmp(alg, "rsa-sha2-512") == 0);
	}
	return verify_ecdsa(&key_reader, &reader, hash);
}

/** Get fingerprint of a key like OpenSSH shows it. */
static void fingerprint(const uint8_t *key, size_t size, char *text,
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

/** Compare the host key with the known one, ask the user if it is new. */
errno_t hostkey_check(ssh_t *ssh, const uint8_t *key, size_t size)
{
	size_t text_size = 2 * max_key;
	char *known_type = malloc(text_size);
	char *known = malloc(text_size);
	char *text = malloc(text_size);
	char type[64];
	char name[300];
	char print[80];
	char question[600];
	const uint8_t *type_data;
	size_t type_size;
	size_t length;
	reader_t reader;
	errno_t rc = EOK;

	reader_init(&reader, key, size);
	type_data = read_string(&reader, &type_size);
	copy_text(type, sizeof(type), type_data, type_size);
	if (known_type == NULL || known == NULL || text == NULL ||
	    mbedtls_base64_encode((unsigned char *) text, text_size, &length,
	    key, size) != 0) {
		rc = ssh_error(ssh, ENOMEM, "There is not enough memory.");
		goto finish;
	}
	fingerprint(key, size, print, sizeof(print));
	host_name(ssh, name, sizeof(name));

	if (find_known(ssh, known_type, known, text_size)) {
		if (str_cmp(known_type, type) == 0 && str_cmp(known, text) == 0)
			goto finish;
		(void) files_path(KNOWN_HOSTS, question, sizeof(question));
		rc = ssh_error(ssh, EPERM, "THE KEY OF %s HAS CHANGED!\n"
		    "Somebody may be pretending to be this computer, or it was "
		    "installed again.\nThe new key is %s.\nIf you are sure, "
		    "remove its line from\n%s", name, print, question);
		goto finish;
	}

	(void) snprintf(question, sizeof(question),
	    "%s is not known yet. Its key (%s) is\n%s\n"
	    "Is it the right one (yes/no)? ", name, type, print);
	if (!input_confirm(question)) {
		rc = ssh_error(ssh, EPERM, "The key of %s was not confirmed.",
		    name);
		goto finish;
	}
	if (files_append_host(KNOWN_HOSTS, name, type, text) != EOK) {
		fprintf(stderr, "The key was not saved, you will be asked "
		    "again.\n");
	}
finish:
	free(known_type);
	free(known);
	free(text);
	return rc;
}

/** @}
 */
