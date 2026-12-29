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
 * @file Verification of signatures Ed25519, RFC 8032
 */

/*
 * Everything here is public, so the time of computation does not have to be
 * constant. This code must not be used to sign.
 */

#include <mbedtls/bignum.h>
#include <mbedtls/sha512.h>
#include <mem.h>
#include "../private/ed25519.h"

/** Point in extended coordinates: x = X/Z, y = Y/Z, x * y = T/Z */
typedef struct {
	mbedtls_mpi x;
	mbedtls_mpi y;
	mbedtls_mpi z;
	mbedtls_mpi t;
} point_t;

/** Constants and temporary numbers */
typedef struct {
	mbedtls_mpi p;
	/** Order of the base point */
	mbedtls_mpi order;
	mbedtls_mpi d;
	mbedtls_mpi d2;
	mbedtls_mpi v[8];
	/** Result of the last operation which has failed */
	int error;
} field_t;

static void check(field_t *f, int ret)
{
	if (ret != 0)
		f->error = ret;
}

static void mul(field_t *f, mbedtls_mpi *r, const mbedtls_mpi *a,
    const mbedtls_mpi *b)
{
	check(f, mbedtls_mpi_mul_mpi(r, a, b));
	check(f, mbedtls_mpi_mod_mpi(r, r, &f->p));
}

static void add(field_t *f, mbedtls_mpi *r, const mbedtls_mpi *a,
    const mbedtls_mpi *b)
{
	check(f, mbedtls_mpi_add_mpi(r, a, b));
	if (mbedtls_mpi_cmp_mpi(r, &f->p) >= 0)
		check(f, mbedtls_mpi_sub_mpi(r, r, &f->p));
}

static void sub(field_t *f, mbedtls_mpi *r, const mbedtls_mpi *a,
    const mbedtls_mpi *b)
{
	check(f, mbedtls_mpi_sub_mpi(r, a, b));
	if (mbedtls_mpi_cmp_int(r, 0) < 0)
		check(f, mbedtls_mpi_add_mpi(r, r, &f->p));
}

static void point_init(point_t *p)
{
	mbedtls_mpi_init(&p->x);
	mbedtls_mpi_init(&p->y);
	mbedtls_mpi_init(&p->z);
	mbedtls_mpi_init(&p->t);
}

static void point_free(point_t *p)
{
	mbedtls_mpi_free(&p->x);
	mbedtls_mpi_free(&p->y);
	mbedtls_mpi_free(&p->z);
	mbedtls_mpi_free(&p->t);
}

/** Add two points, they can be the same. */
static void point_add(field_t *f, point_t *r, const point_t *p,
    const point_t *q)
{
	mbedtls_mpi *v = f->v;

	sub(f, &v[0], &p->y, &p->x);
	sub(f, &v[1], &q->y, &q->x);
	mul(f, &v[0], &v[0], &v[1]);	/* A */
	add(f, &v[1], &p->y, &p->x);
	add(f, &v[2], &q->y, &q->x);
	mul(f, &v[1], &v[1], &v[2]);	/* B */
	mul(f, &v[2], &p->t, &q->t);
	mul(f, &v[2], &v[2], &f->d2);	/* C */
	mul(f, &v[3], &p->z, &q->z);
	add(f, &v[3], &v[3], &v[3]);	/* D */
	sub(f, &v[4], &v[1], &v[0]);	/* E */
	sub(f, &v[5], &v[3], &v[2]);	/* F */
	add(f, &v[6], &v[3], &v[2]);	/* G */
	add(f, &v[7], &v[1], &v[0]);	/* H */
	mul(f, &r->x, &v[4], &v[5]);
	mul(f, &r->y, &v[6], &v[7]);
	mul(f, &r->t, &v[4], &v[7]);
	mul(f, &r->z, &v[5], &v[6]);
}

/** Read a point from its y coordinate and the sign of x.
 *
 * @return @c false if there is no such point
 */
static bool point_read(field_t *f, point_t *p, const uint8_t *data)
{
	uint8_t bytes[32];
	int sign = data[31] >> 7;
	mbedtls_mpi u;
	mbedtls_mpi v;
	mbedtls_mpi e;
	bool ok = false;

	mbedtls_mpi_init(&u);
	mbedtls_mpi_init(&v);
	mbedtls_mpi_init(&e);
	memcpy(bytes, data, sizeof(bytes));
	bytes[31] &= 0x7f;
	check(f, mbedtls_mpi_read_binary_le(&p->y, bytes, sizeof(bytes)));
	if (f->error != 0 || mbedtls_mpi_cmp_mpi(&p->y, &f->p) >= 0)
		goto finish;
	check(f, mbedtls_mpi_lset(&p->z, 1));

	/* x^2 = (y^2 - 1) / (d * y^2 + 1) = u / v = w */
	mul(f, &u, &p->y, &p->y);
	mul(f, &v, &u, &f->d);
	sub(f, &u, &u, &p->z);
	add(f, &v, &v, &p->z);
	check(f, mbedtls_mpi_inv_mod(&v, &v, &f->p));
	mul(f, &u, &u, &v);

	/* A root is w^((p + 3) / 8), or this times sqrt(-1) = 2^((p - 1) / 4) */
	check(f, mbedtls_mpi_add_int(&e, &f->p, 3));
	check(f, mbedtls_mpi_shift_r(&e, 3));
	check(f, mbedtls_mpi_exp_mod(&p->x, &u, &e, &f->p, NULL));
	mul(f, &v, &p->x, &p->x);
	if (mbedtls_mpi_cmp_mpi(&v, &u) != 0) {
		check(f, mbedtls_mpi_sub_int(&e, &f->p, 1));
		check(f, mbedtls_mpi_shift_r(&e, 2));
		check(f, mbedtls_mpi_lset(&v, 2));
		check(f, mbedtls_mpi_exp_mod(&v, &v, &e, &f->p, NULL));
		mul(f, &p->x, &p->x, &v);
		mul(f, &v, &p->x, &p->x);
		if (mbedtls_mpi_cmp_mpi(&v, &u) != 0)
			goto finish;
	}
	if (mbedtls_mpi_cmp_int(&p->x, 0) == 0 && sign != 0)
		goto finish;
	if (mbedtls_mpi_get_bit(&p->x, 0) != sign)
		check(f, mbedtls_mpi_sub_mpi(&p->x, &f->p, &p->x));
	mul(f, &p->t, &p->x, &p->y);
	ok = f->error == 0;
finish:
	mbedtls_mpi_free(&u);
	mbedtls_mpi_free(&v);
	mbedtls_mpi_free(&e);
	return ok;
}

static void point_write(field_t *f, const point_t *p, uint8_t *data)
{
	mbedtls_mpi x;
	mbedtls_mpi y;
	mbedtls_mpi z;

	mbedtls_mpi_init(&x);
	mbedtls_mpi_init(&y);
	mbedtls_mpi_init(&z);
	check(f, mbedtls_mpi_inv_mod(&z, &p->z, &f->p));
	mul(f, &x, &p->x, &z);
	mul(f, &y, &p->y, &z);
	check(f, mbedtls_mpi_write_binary_le(&y, data, 32));
	data[31] |= mbedtls_mpi_get_bit(&x, 0) << 7;
	mbedtls_mpi_free(&x);
	mbedtls_mpi_free(&y);
	mbedtls_mpi_free(&z);
}

static void field_init(field_t *f)
{
	mbedtls_mpi_init(&f->p);
	mbedtls_mpi_init(&f->order);
	mbedtls_mpi_init(&f->d);
	mbedtls_mpi_init(&f->d2);
	for (int i = 0; i < 8; i++)
		mbedtls_mpi_init(&f->v[i]);
	f->error = 0;
	check(f, mbedtls_mpi_read_string(&f->p, 16, "7fffffffffffffffffffffff"
	    "ffffffffffffffffffffffffffffffffffffffed"));
	check(f, mbedtls_mpi_read_string(&f->order, 16, "1000000000000000000000"
	    "000000000014def9dea2f79cd65812631a5cf5d3ed"));
	check(f, mbedtls_mpi_read_string(&f->d, 16, "52036cee2b6ffe738cc740797"
	    "779e89800700a4d4141d8ab75eb4dca135978a3"));
	add(f, &f->d2, &f->d, &f->d);
}

static void field_free(field_t *f)
{
	mbedtls_mpi_free(&f->p);
	mbedtls_mpi_free(&f->order);
	mbedtls_mpi_free(&f->d);
	mbedtls_mpi_free(&f->d2);
	for (int i = 0; i < 8; i++)
		mbedtls_mpi_free(&f->v[i]);
}

/** Compute SHA-512 of the beginning of the signature, key and message. */
static int hash_all(const uint8_t *signature, const uint8_t *key,
    const uint8_t *data, size_t size, uint8_t *hash)
{
	mbedtls_sha512_context sha;
	int ret;

	mbedtls_sha512_init(&sha);
	ret = mbedtls_sha512_starts(&sha, 0);
	if (ret == 0)
		ret = mbedtls_sha512_update(&sha, signature, 32);
	if (ret == 0)
		ret = mbedtls_sha512_update(&sha, key, 32);
	if (ret == 0)
		ret = mbedtls_sha512_update(&sha, data, size);
	if (ret == 0)
		ret = mbedtls_sha512_finish(&sha, hash);
	mbedtls_sha512_free(&sha);
	return ret;
}

/** Verify a signature.
 *
 * @param key Public key, 32 bytes
 * @param signature Signature, 64 bytes
 * @param data Signed data
 * @param size Size of the data
 */
bool ed25519_verify(const uint8_t *key, const uint8_t *signature,
    const uint8_t *data, size_t size)
{
	/* Point with y = 4/5 */
	static const uint8_t base_bytes[32] = {
		0x58, 0x66, 0x66, 0x66, 0x66, 0x66, 0x66, 0x66,
		0x66, 0x66, 0x66, 0x66, 0x66, 0x66, 0x66, 0x66,
		0x66, 0x66, 0x66, 0x66, 0x66, 0x66, 0x66, 0x66,
		0x66, 0x66, 0x66, 0x66, 0x66, 0x66, 0x66, 0x66
	};
	uint8_t hash[64];
	uint8_t result[32];
	/* [1] is the base, [2] is the negative key, [3] is their sum */
	point_t table[4];
	point_t sum;
	mbedtls_mpi s;
	mbedtls_mpi k;
	field_t f;
	bool ok = false;

	field_init(&f);
	mbedtls_mpi_init(&s);
	mbedtls_mpi_init(&k);
	point_init(&sum);
	for (int i = 0; i < 4; i++)
		point_init(&table[i]);

	check(&f, mbedtls_mpi_read_binary_le(&s, signature + 32, 32));
	check(&f, hash_all(signature, key, data, size, hash));
	check(&f, mbedtls_mpi_read_binary_le(&k, hash, sizeof(hash)));
	check(&f, mbedtls_mpi_mod_mpi(&k, &k, &f.order));
	if (f.error != 0 || mbedtls_mpi_cmp_mpi(&s, &f.order) >= 0 ||
	    !point_read(&f, &table[1], base_bytes) ||
	    !point_read(&f, &table[2], key))
		goto finish;
	if (mbedtls_mpi_cmp_int(&table[2].x, 0) != 0) {
		check(&f, mbedtls_mpi_sub_mpi(&table[2].x, &f.p, &table[2].x));
		check(&f, mbedtls_mpi_sub_mpi(&table[2].t, &f.p, &table[2].t));
	}
	/* The key can be zero, but t must stay below p */
	check(&f, mbedtls_mpi_mod_mpi(&table[2].t, &table[2].t, &f.p));
	point_add(&f, &table[3], &table[1], &table[2]);

	/* s * base - k * key must be the point in the signature */
	check(&f, mbedtls_mpi_lset(&sum.y, 1));
	check(&f, mbedtls_mpi_lset(&sum.z, 1));
	check(&f, mbedtls_mpi_lset(&sum.x, 0));
	check(&f, mbedtls_mpi_lset(&sum.t, 0));
	for (int i = 255; i >= 0 && f.error == 0; i--) {
		int bits = mbedtls_mpi_get_bit(&s, i) +
		    2 * mbedtls_mpi_get_bit(&k, i);

		point_add(&f, &sum, &sum, &sum);
		if (bits != 0)
			point_add(&f, &sum, &sum, &table[bits]);
	}
	point_write(&f, &sum, result);
	ok = f.error == 0 && memcmp(result, signature, sizeof(result)) == 0;
finish:
	for (int i = 0; i < 4; i++)
		point_free(&table[i]);
	point_free(&sum);
	mbedtls_mpi_free(&k);
	mbedtls_mpi_free(&s);
	field_free(&f);
	return ok;
}

/** @}
 */
