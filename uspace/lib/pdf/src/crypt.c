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

/** @addtogroup libpdf
 * @{
 */
/**
 * @file Encryption of PDF documents
 *
 * Documents which can be read without a password are often encrypted too. The
 * password of the user is supported in all revisions of the standard handler.
 */

#include <mbedtls/aes.h>
#include <mbedtls/md5.h>
#include <mbedtls/sha256.h>
#include <mbedtls/sha512.h>
#include <mem.h>
#include <stdlib.h>
#include <str.h>
#include "../private/object.h"

static const uint8_t padding[32] = {
	0x28, 0xbf, 0x4e, 0x5e, 0x4e, 0x75, 0x8a, 0x41,
	0x64, 0x00, 0x4e, 0x56, 0xff, 0xfa, 0x01, 0x08,
	0x2e, 0x2e, 0x00, 0xb6, 0xd0, 0x68, 0x3e, 0x80,
	0x2f, 0x0c, 0xa9, 0xfe, 0x64, 0x53, 0x69, 0x7a
};

/** Encrypt or decrypt data by RC4. */
static void rc4(const uint8_t *key, size_t key_len, uint8_t *data, size_t size)
{
	uint8_t s[256];
	uint8_t i = 0;
	uint8_t j = 0;

	for (int k = 0; k < 256; k++)
		s[k] = k;
	for (int k = 0; k < 256; k++) {
		uint8_t t = s[k];

		j += t + key[k % key_len];
		s[k] = s[j];
		s[j] = t;
	}
	j = 0;
	for (size_t k = 0; k < size; k++) {
		uint8_t t;

		t = s[++i];
		j += t;
		s[i] = s[j];
		s[j] = t;
		data[k] ^= s[(uint8_t) (s[i] + t)];
	}
}

/** Transform blocks by AES in CBC mode, destination can overlap the source. */
static bool aes_blocks(mbedtls_aes_context *aes, bool encrypt, uint8_t *iv,
    const uint8_t *src, uint8_t *dest, size_t size)
{
	uint8_t block[16];

	for (size_t i = 0; i < size; i += 16) {
		memcpy(block, src + i, 16);
		if (encrypt) {
			for (int j = 0; j < 16; j++)
				block[j] ^= iv[j];
			if (mbedtls_aes_crypt_ecb(aes, MBEDTLS_AES_ENCRYPT,
			    block, dest + i) != 0)
				return false;
			memcpy(iv, dest + i, 16);
		} else {
			if (mbedtls_aes_crypt_ecb(aes, MBEDTLS_AES_DECRYPT,
			    block, dest + i) != 0)
				return false;
			for (int j = 0; j < 16; j++)
				dest[i + j] ^= iv[j];
			memcpy(iv, block, 16);
		}
	}
	return true;
}

/** Decrypt data by AES in CBC mode.
 *
 * @param iv Initialization vector or @c NULL if data start with it
 * @return Size without padding
 */
static size_t aes_cbc(const uint8_t *key, size_t key_len, const uint8_t *iv,
    uint8_t *data, size_t size, bool pad)
{
	mbedtls_aes_context aes;
	uint8_t vector[16];
	const uint8_t *src = data;

	if (iv != NULL) {
		memcpy(vector, iv, 16);
	} else {
		if (size < 16)
			return 0;
		memcpy(vector, data, 16);
		src += 16;
		size -= 16;
	}
	size -= size % 16;
	mbedtls_aes_init(&aes);
	if (mbedtls_aes_setkey_dec(&aes, key, key_len * 8) != 0 ||
	    !aes_blocks(&aes, false, vector, src, data, size))
		size = 0;
	mbedtls_aes_free(&aes);
	if (pad && size > 0 && data[size - 1] <= 16)
		size -= data[size - 1];
	return size;
}

/** Decrypt data of an object.
 *
 * @return New size
 */
size_t crypt_decode(pdf_doc_t *doc, crypt_method_t method, uint32_t id,
    uint32_t gen, uint8_t *data, size_t size)
{
	const crypt_t *crypt = &doc->crypt;
	uint8_t input[32 + 9];
	uint8_t key[16];
	size_t len = crypt->key_len;

	if (method == crypt_none)
		return size;
	if (method == crypt_aes256)
		return aes_cbc(crypt->key, 32, NULL, data, size, true);

	if (len > 16)
		len = 16;
	memcpy(input, crypt->key, len);
	input[len] = id;
	input[len + 1] = id >> 8;
	input[len + 2] = id >> 16;
	input[len + 3] = gen;
	input[len + 4] = gen >> 8;
	memcpy(input + len + 5, "sAlT", 4);
	if (mbedtls_md5(input, len + (method == crypt_aes128 ? 9 : 5), key) !=
	    0)
		return 0;
	len = len + 5 < 16 ? len + 5 : 16;
	if (method == crypt_aes128)
		return aes_cbc(key, 16, NULL, data, size, true);
	rc4(key, len, data, size);
	return size;
}

/** Compute key from a password in revisions 2 to 4. */
static bool old_key(pdf_doc_t *doc, const obj_t *dict, const char *password,
    int rev, size_t len, uint8_t *key)
{
	const obj_t *o = dict_get(doc, dict, "O");
	const obj_t *id = array_get(doc, dict_get(doc, doc->trailer, "ID"), 0);
	const obj_t *meta = dict_get(doc, dict, "EncryptMetadata");
	uint32_t p = (int64_t) dict_get(doc, dict, "P")->num;
	uint8_t perms[4] = { p, p >> 8, p >> 16, p >> 24 };
	size_t size = str_size(password);
	mbedtls_md5_context md5;
	uint8_t pass[32];
	uint8_t hash[16];

	if (o->type != obj_string || o->len < 32)
		return false;
	size = size < 32 ? size : 32;
	memcpy(pass, password, size);
	memcpy(pass + size, padding, 32 - size);

	mbedtls_md5_init(&md5);
	mbedtls_md5_starts(&md5);
	mbedtls_md5_update(&md5, pass, 32);
	mbedtls_md5_update(&md5, (const uint8_t *) o->str, 32);
	mbedtls_md5_update(&md5, perms, 4);
	if (id->type == obj_string)
		mbedtls_md5_update(&md5, (const uint8_t *) id->str, id->len);
	if (rev >= 4 && meta->type == obj_bool && meta->num == 0)
		mbedtls_md5_update(&md5, (const uint8_t *) "\xff\xff\xff\xff",
		    4);
	mbedtls_md5_finish(&md5, hash);
	mbedtls_md5_free(&md5);
	if (rev >= 3) {
		for (int i = 0; i < 50; i++)
			mbedtls_md5(hash, len, hash);
	}
	memcpy(key, hash, len);
	return true;
}

/** Check key by the entry U in revisions 2 to 4. */
static bool old_check(pdf_doc_t *doc, const obj_t *dict, int rev,
    const uint8_t *key, size_t len)
{
	const obj_t *u = dict_get(doc, dict, "U");
	const obj_t *id = array_get(doc, dict_get(doc, doc->trailer, "ID"), 0);
	mbedtls_md5_context md5;
	uint8_t value[32];

	if (u->type != obj_string || u->len < 16)
		return false;
	if (rev < 3) {
		memcpy(value, padding, 32);
		rc4(key, len, value, 32);
		return u->len >= 32 && memcmp(value, u->str, 32) == 0;
	}
	mbedtls_md5_init(&md5);
	mbedtls_md5_starts(&md5);
	mbedtls_md5_update(&md5, padding, 32);
	if (id->type == obj_string)
		mbedtls_md5_update(&md5, (const uint8_t *) id->str, id->len);
	mbedtls_md5_finish(&md5, value);
	mbedtls_md5_free(&md5);
	for (int i = 0; i < 20; i++) {
		uint8_t k[16];

		for (size_t j = 0; j < len; j++)
			k[j] = key[j] ^ i;
		rc4(k, len, value, 16);
	}
	return memcmp(value, u->str, 16) == 0;
}

/** Hash of a password in revisions 5 and 6.
 *
 * @param salt Eight bytes
 * @param u Entry U if it is the password of the owner, otherwise @c NULL
 */
static bool new_hash(const char *password, const uint8_t *salt,
    const uint8_t *u, int rev, uint8_t *hash)
{
	size_t size = str_size(password);
	size_t ulen = u != NULL ? 48 : 0;
	size_t len = 32;
	uint8_t k[64];
	uint8_t *buf;
	bool ok = true;

	size = size < 127 ? size : 127;
	buf = malloc(64 * (127 + 64 + 48));
	if (buf == NULL)
		return false;
	memcpy(buf, password, size);
	memcpy(buf + size, salt, 8);
	if (u != NULL)
		memcpy(buf + size + 8, u, 48);
	if (mbedtls_sha256(buf, size + 8 + ulen, k, 0) != 0)
		ok = false;

	for (int i = 0; ok && rev >= 6; i++) {
		size_t one = size + len + ulen;
		mbedtls_aes_context aes;
		uint8_t iv[16];
		unsigned mod = 0;

		memcpy(buf, password, size);
		memcpy(buf + size, k, len);
		if (u != NULL)
			memcpy(buf + size + len, u, 48);
		for (int j = 1; j < 64; j++)
			memcpy(buf + j * one, buf, one);
		memcpy(iv, k + 16, 16);
		mbedtls_aes_init(&aes);
		ok = mbedtls_aes_setkey_enc(&aes, k, 128) == 0 &&
		    aes_blocks(&aes, true, iv, buf, buf, one * 64);
		mbedtls_aes_free(&aes);
		for (int j = 0; j < 16; j++)
			mod += buf[j];
		mod %= 3;
		len = mod == 0 ? 32 : mod == 1 ? 48 : 64;
		if (ok) {
			ok = (mod == 0 ? mbedtls_sha256(buf, one * 64, k, 0) :
			    mbedtls_sha512(buf, one * 64, k, mod == 1 ? 1 :
			    0)) == 0;
		}
		if (i >= 63 && buf[one * 64 - 1] <= i - 31)
			break;
	}
	free(buf);
	memcpy(hash, k, 32);
	return ok;
}

static bool new_key(pdf_doc_t *doc, const obj_t *dict, const char *password,
    int rev, uint8_t *key)
{
	const obj_t *u = dict_get(doc, dict, "U");
	const obj_t *o = dict_get(doc, dict, "O");
	static const uint8_t zero[16] = { 0 };

	if (u->type != obj_string || u->len < 48)
		return false;
	for (int owner = 0; owner < 2; owner++) {
		const obj_t *v = owner ? o : u;
		const obj_t *e = dict_get(doc, dict, owner ? "OE" : "UE");
		const uint8_t *s = (const uint8_t *) v->str;
		const uint8_t *extra = owner ? (const uint8_t *) u->str : NULL;
		uint8_t hash[32];

		if (v->type != obj_string || v->len < 48 ||
		    e->type != obj_string || e->len < 32)
			continue;
		if (!new_hash(password, s + 32, extra, rev, hash) ||
		    memcmp(hash, s, 32) != 0)
			continue;
		if (!new_hash(password, s + 40, extra, rev, hash))
			continue;
		memcpy(key, e->str, 32);
		return aes_cbc(hash, 32, zero, key, 32, false) == 32;
	}
	return false;
}

/** Get method for strings or streams in version 4 and 5. */
static crypt_method_t find_method(pdf_doc_t *doc, const obj_t *dict,
    const char *key)
{
	const obj_t *name = dict_get(doc, dict, key);
	const obj_t *cfm;

	if (name->type != obj_name || str_cmp(name->str, "Identity") == 0)
		return crypt_none;
	cfm = dict_get(doc, dict_get(doc, dict_get(doc, dict, "CF"),
	    name->str), "CFM");
	if (is_name(cfm, "V2"))
		return crypt_rc4;
	if (is_name(cfm, "AESV2"))
		return crypt_aes128;
	if (is_name(cfm, "AESV3"))
		return crypt_aes256;
	return crypt_none;
}

/** Prepare decryption if the document needs it.
 *
 * @return EOK on success, EPERM if the password is not right, ENOTSUP if the
 *         encryption is not supported
 */
errno_t crypt_init(pdf_doc_t *doc, const char *password)
{
	obj_t *raw = dict_raw(doc->trailer, "Encrypt");
	obj_t *dict;
	crypt_t *crypt = &doc->crypt;
	int version, rev;
	size_t len;
	bool ok;

	if (raw->type == obj_ref)
		doc->crypt_id = raw->num;
	dict = obj_resolve(doc, raw);
	if (!is_dict(dict))
		return EOK;
	if (password == NULL)
		password = "";
	if (!is_name(dict_get(doc, dict, "Filter"), "Standard"))
		return ENOTSUP;
	version = dict_int(doc, dict, "V", 0);
	rev = dict_int(doc, dict, "R", 0);
	len = dict_int(doc, dict, "Length", 40) / 8;
	if (version == 1)
		len = 5;
	if (version == 4)
		len = 16;
	if (len < 5 || len > 32)
		len = 5;

	if (version == 1 || version == 2 || version == 3) {
		crypt->streams = crypt_rc4;
		crypt->strings = crypt_rc4;
	} else if (version == 4 || version == 5) {
		crypt->streams = find_method(doc, dict, "StmF");
		crypt->strings = find_method(doc, dict, "StrF");
	} else {
		return ENOTSUP;
	}

	if (rev >= 5) {
		ok = new_key(doc, dict, password, rev, crypt->key);
		len = 32;
	} else {
		len = len < 16 ? len : 16;
		ok = old_key(doc, dict, password, rev, len, crypt->key) &&
		    old_check(doc, dict, rev, crypt->key, len);
	}
	if (!ok)
		return EPERM;
	crypt->key_len = len;
	crypt->used = true;

	/* Objects read so far have encrypted strings */
	for (size_t i = 0; i < doc->nxref; i++) {
		if (i != doc->crypt_id)
			doc->xref[i].obj = NULL;
	}
	free(doc->objstm_data);
	doc->objstm_data = NULL;
	return EOK;
}

/** @}
 */
