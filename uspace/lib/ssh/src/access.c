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
 * @file Who can use this computer from outside
 *
 * HelenOS does not have users, so there is one password and one list of keys
 * for the whole computer.
 */

#include <https/https.h>
#include <mbedtls/base64.h>
#include <mbedtls/constant_time.h>
#include <mbedtls/md.h>
#include <mbedtls/platform_util.h>
#include <mem.h>
#include <ssh/access.h>
#include <ssh/files.h>
#include <ssh/pubkey.h>
#include <stdio.h>
#include <stdlib.h>
#include <str.h>
#include <vfs/vfs.h>

#define PASSWORD_FILE "access_password"
#define KEYS_FILE "authorized_keys"
#define METHOD "pbkdf2-sha256"

enum {
	salt_size = 16,
	hash_size = 32,
	/** How many times the password is hashed */
	iterations = 50000,
	max_iterations = 10000000,
	max_line = 8192
};

/** Compute a hash which is slow, so that passwords cannot be guessed. */
static errno_t hash_password(const char *password, const uint8_t *salt,
    unsigned count, uint8_t *hash)
{
	static const uint8_t block[4] = { 0, 0, 0, 1 };
	const mbedtls_md_info_t *info = mbedtls_md_info_from_type(
	    MBEDTLS_MD_SHA256);
	mbedtls_md_context_t md;
	uint8_t part[hash_size];
	int ret;

	mbedtls_md_init(&md);
	ret = mbedtls_md_setup(&md, info, 1);
	if (ret == 0) {
		ret = mbedtls_md_hmac_starts(&md, (const uint8_t *) password,
		    str_size(password));
	}
	if (ret == 0)
		ret = mbedtls_md_hmac_update(&md, salt, salt_size);
	if (ret == 0)
		ret = mbedtls_md_hmac_update(&md, block, sizeof(block));
	if (ret == 0)
		ret = mbedtls_md_hmac_finish(&md, part);
	memcpy(hash, part, hash_size);
	for (unsigned i = 1; i < count && ret == 0; i++) {
		ret = mbedtls_md_hmac_reset(&md);
		if (ret == 0)
			ret = mbedtls_md_hmac_update(&md, part, hash_size);
		if (ret == 0)
			ret = mbedtls_md_hmac_finish(&md, part);
		for (int j = 0; j < hash_size; j++)
			hash[j] ^= part[j];
	}
	mbedtls_md_free(&md);
	mbedtls_platform_zeroize(part, sizeof(part));
	return ret == 0 ? EOK : EIO;
}

/** Take a word from a line. */
static char *next_word(char **rest)
{
	char *word = *rest;
	char *end;

	while (*word == ' ' || *word == '\t')
		word++;
	end = word;
	while (*end != '\0' && *end != ' ' && *end != '\t' && *end != '\n' &&
	    *end != '\r')
		end++;
	if (*end != '\0')
		*end++ = '\0';
	*rest = end;
	return word;
}

static bool decode(const char *text, uint8_t *data, size_t size)
{
	size_t length;

	return mbedtls_base64_decode(data, size, &length,
	    (const unsigned char *) text, str_size(text)) == 0 && length == size;
}

/** Load the hash of the password.
 *
 * @return @c false if no password was chosen
 */
static bool load_password(unsigned *count, uint8_t *salt, uint8_t *hash)
{
	char path[files_max_path];
	char line[200];
	char *rest = line;
	uint32_t number;
	bool ok = false;
	FILE *f;

	if (files_path(PASSWORD_FILE, path, sizeof(path)) != EOK)
		return false;
	f = fopen(path, "r");
	if (f == NULL)
		return false;
	if (fgets(line, sizeof(line), f) != NULL &&
	    str_cmp(next_word(&rest), METHOD) == 0 &&
	    str_uint32_t(next_word(&rest), NULL, 10, true, &number) == EOK &&
	    number > 0 && number <= max_iterations &&
	    decode(next_word(&rest), salt, salt_size) &&
	    decode(next_word(&rest), hash, hash_size)) {
		*count = number;
		ok = true;
	}
	(void) fclose(f);
	return ok;
}

bool access_has_password(void)
{
	uint8_t salt[salt_size];
	uint8_t hash[hash_size];
	unsigned count;

	return load_password(&count, salt, hash);
}

/** Choose the password.
 *
 * @param password Password or @c NULL to accept only keys
 * @return EOK on success, ELIMIT if it is too short or too long
 */
errno_t access_set_password(const char *password)
{
	char path[files_max_path];
	uint8_t salt[salt_size];
	uint8_t hash[hash_size];
	unsigned char salt_text[32];
	unsigned char hash_text[64];
	size_t size;
	errno_t rc;
	bool ok;
	FILE *f;

	rc = files_path(PASSWORD_FILE, path, sizeof(path));
	if (rc != EOK)
		return rc;
	if (password == NULL) {
		rc = vfs_unlink_path(path);
		return rc == ENOENT ? EOK : rc;
	}
	if (str_size(password) < access_min_password ||
	    str_size(password) > access_max_password)
		return ELIMIT;

	rc = https_random(salt, sizeof(salt));
	if (rc == EOK)
		rc = hash_password(password, salt, iterations, hash);
	if (rc != EOK)
		return rc;
	if (mbedtls_base64_encode(salt_text, sizeof(salt_text), &size, salt,
	    sizeof(salt)) != 0 || mbedtls_base64_encode(hash_text,
	    sizeof(hash_text), &size, hash, sizeof(hash)) != 0)
		return EIO;
	f = fopen(path, "w");
	if (f == NULL)
		return EIO;
	ok = fprintf(f, METHOD " %u %s %s\n", (unsigned) iterations,
	    (const char *) salt_text, (const char *) hash_text) > 0;
	return fclose(f) == 0 && ok ? EOK : EIO;
}

bool access_check_password(const char *password)
{
	uint8_t salt[salt_size];
	uint8_t hash[hash_size];
	uint8_t computed[hash_size];
	unsigned count;

	return str_size(password) <= access_max_password &&
	    load_password(&count, salt, hash) &&
	    hash_password(password, salt, count, computed) == EOK &&
	    mbedtls_ct_memcmp(hash, computed, sizeof(hash)) == 0;
}

/*
 * Keys
 */

/** Function which gets each key, it returns @c false to stop */
typedef bool (*key_func_t)(void *, const char *type, const uint8_t *data,
    size_t size, const char *comment);

/** Read a line with a public key.
 *
 * Lines with options are refused, they usually limit what the key can do.
 *
 * @param line Line, it is changed
 * @param data Place for the key, pubkey_max_size bytes
 * @param type Place to store its type
 * @param size Place to store its size
 * @param comment Place to store the comment
 */
static bool parse_line(char *line, uint8_t *data, const char **type,
    size_t *size, char **comment)
{
	reader_t reader;
	char *rest = line;
	char *name = next_word(&rest);
	char *text = next_word(&rest);
	size_t end;

	*type = NULL;
	for (size_t i = 0; pubkey_algs[i].type != NULL; i++) {
		if (str_cmp(pubkey_algs[i].type, name) == 0)
			*type = pubkey_algs[i].type;
	}
	if (*type == NULL || mbedtls_base64_decode(data, pubkey_max_size, size,
	    (const unsigned char *) text, str_size(text)) != 0)
		return false;
	reader_init(&reader, data, *size);
	if (!read_is_text(&reader, *type))
		return false;
	while (*rest == ' ' || *rest == '\t')
		rest++;
	end = str_size(rest);
	while (end > 0 && (rest[end - 1] == '\n' || rest[end - 1] == '\r'))
		rest[--end] = '\0';
	*comment = rest;
	return true;
}

static errno_t for_keys(key_func_t func, void *arg)
{
	char path[files_max_path];
	uint8_t *data = malloc(pubkey_max_size);
	char *line = malloc(max_line);
	const char *type;
	char *comment;
	size_t size;
	errno_t rc = ENOMEM;
	FILE *f = NULL;

	if (data != NULL && line != NULL)
		rc = files_path(KEYS_FILE, path, sizeof(path));
	if (rc == EOK)
		f = fopen(path, "r");
	while (f != NULL && fgets(line, max_line, f) != NULL) {
		if (parse_line(line, data, &type, &size, &comment) &&
		    !func(arg, type, data, size, comment))
			break;
	}
	if (f != NULL)
		(void) fclose(f);
	free(line);
	free(data);
	return rc;
}

typedef struct {
	access_key_t *list;
	size_t count;
	errno_t rc;
} key_list_t;

static bool add_to_list(void *arg, const char *type, const uint8_t *data,
    size_t size, const char *comment)
{
	key_list_t *keys = arg;
	access_key_t *key;
	access_key_t *list = realloc(keys->list, (keys->count + 1) *
	    sizeof(access_key_t));

	if (list == NULL) {
		keys->rc = ENOMEM;
		return false;
	}
	keys->list = list;
	key = &list[keys->count++];
	str_cpy(key->type, sizeof(key->type), type);
	copy_text(key->comment, sizeof(key->comment),
	    (const uint8_t *) comment, str_size(comment));
	pubkey_fingerprint(data, size, key->fingerprint,
	    sizeof(key->fingerprint));
	return true;
}

/** Get accepted keys.
 *
 * @param rlist Place to store them, free() releases it
 * @param rcount Place to store their number
 */
errno_t access_keys(access_key_t **rlist, size_t *rcount)
{
	key_list_t keys = { 0 };
	errno_t rc = for_keys(add_to_list, &keys);

	if (rc == EOK)
		rc = keys.rc;
	if (rc != EOK) {
		free(keys.list);
		return rc;
	}
	*rlist = keys.list;
	*rcount = keys.count;
	return EOK;
}

typedef struct {
	const uint8_t *data;
	size_t size;
	bool found;
} key_search_t;

static bool compare_key(void *arg, const char *type, const uint8_t *data,
    size_t size, const char *comment)
{
	key_search_t *search = arg;

	(void) type;
	(void) comment;
	search->found = size == search->size && memcmp(data, search->data,
	    size) == 0;
	return !search->found;
}

/** Find out if a key is accepted. */
bool access_check_key(const uint8_t *data, size_t size)
{
	key_search_t search = { .data = data, .size = size };

	return for_keys(compare_key, &search) == EOK && search.found;
}

/** Accept a key.
 *
 * @param text Line from a file with a public key
 * @return EOK on success, EEXIST if it is already accepted or EINVAL if it is
 *         not a supported key
 */
errno_t access_add_key(const char *text)
{
	char path[files_max_path];
	uint8_t *data = malloc(pubkey_max_size);
	size_t length = str_size(text);
	char *line = calloc(1, length + 1);
	char *copy = calloc(1, length + 1);
	const char *type;
	char *comment;
	size_t size;
	errno_t rc = ENOMEM;

	if (data == NULL || line == NULL || copy == NULL)
		goto finish;
	/* Only the first line, others could be anything */
	for (size_t i = 0; i < length && text[i] != '\n' && text[i] != '\r'; i++)
		line[i] = text[i];
	memcpy(copy, line, length);
	rc = EINVAL;
	if (length >= max_line - 2 ||
	    !parse_line(copy, data, &type, &size, &comment))
		goto finish;
	rc = EEXIST;
	if (access_check_key(data, size))
		goto finish;
	rc = files_path(KEYS_FILE, path, sizeof(path));
	if (rc == EOK) {
		FILE *f = fopen(path, "a");
		bool ok = f != NULL && fprintf(f, "%s\n", line) > 0;

		if (f == NULL || fclose(f) != 0 || !ok)
			rc = EIO;
	}
finish:
	free(copy);
	free(line);
	free(data);
	return rc;
}

/** Do not accept a key any more.
 *
 * @param fingerprint Its fingerprint
 */
errno_t access_remove_key(const char *fingerprint)
{
	char path[files_max_path];
	char new_path[files_max_path];
	char print[64];
	uint8_t *data = malloc(pubkey_max_size);
	char *line = malloc(max_line);
	char *copy = malloc(max_line);
	const char *type;
	char *comment;
	size_t size;
	FILE *in = NULL;
	FILE *out = NULL;
	bool found = false;
	bool ok = true;
	errno_t rc = ENOMEM;

	if (data == NULL || line == NULL || copy == NULL)
		goto finish;
	rc = files_path(KEYS_FILE, path, sizeof(path));
	if (rc == EOK)
		rc = files_path(KEYS_FILE ".new", new_path, sizeof(new_path));
	if (rc != EOK)
		goto finish;
	in = fopen(path, "r");
	if (in == NULL) {
		rc = ENOENT;
		goto finish;
	}
	out = fopen(new_path, "w");
	while (out != NULL && fgets(line, max_line, in) != NULL) {
		memcpy(copy, line, max_line);
		if (parse_line(copy, data, &type, &size, &comment)) {
			pubkey_fingerprint(data, size, print, sizeof(print));
			if (str_cmp(print, fingerprint) == 0) {
				found = true;
				continue;
			}
		}
		ok = ok && fputs(line, out) >= 0;
	}
	(void) fclose(in);
	if (out == NULL || fclose(out) != 0 || !ok) {
		(void) vfs_unlink_path(new_path);
		rc = EIO;
		goto finish;
	}
	/* Files cannot be replaced while the old one exists */
	rc = vfs_unlink_path(path);
	if (rc == EOK)
		rc = vfs_rename_path(new_path, path);
	if (rc == EOK && !found)
		rc = ENOENT;
finish:
	free(copy);
	free(line);
	free(data);
	return rc;
}

/** @}
 */
