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

/** @addtogroup libmath
 * @{
 */
/** @file
 */

#include <float.h>
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include "internal.h"

/** Bits of 2 / pi, enough for the largest numbers */
static const uint32_t two_over_pi[] = {
	0xa2f9836e, 0x4e441529, 0xfc2757d1, 0xf534ddc0, 0xdb629599,
	0x3c439041, 0xfe5163ab, 0xdebbc561, 0xb7246e3a, 0x424dd2e0,
	0x06492eea, 0x09d1921c, 0xfe1deb1c, 0xb129a73e, 0xe88235f5,
	0x2ebb4484, 0xe99c7026, 0xb45f7e41, 0x3991d639, 0x835339f4,
	0x9c845f8b, 0xbdf9283b, 0x1ff897ff, 0xde05980f, 0xef2f118b,
	0x5a0a6d1f, 0x6d367ecf, 0x27cb09b7, 0x4f463f66, 0x9e5fea2d,
	0x7527bac7, 0xebe5f17b, 0x3d0739f7, 0x8a5292ea, 0x6bfb5fb1,
	0x1f8d5d08, 0x56033046, 0xfc7b6bab
};

/** pi / 2 */
static const __math_pair_t half_pi = { 0x1.921fb54442d18p+0, 0x1.1a62633145c07p-54 };

/** Precision of the computation */
#define WORDS 6

/** Get 32 bits of 2 / pi.
 *
 * @param pos Position of the first one after the binary point, may be negative
 */
static uint32_t get_bits(int pos)
{
	const int count = sizeof(two_over_pi) / sizeof(two_over_pi[0]);
	/* Round down even if it is negative */
	int word = (pos + 64 * 32) / 32 - 64;
	int shift = pos - word * 32;
	uint32_t hi = word >= 0 && word < count ? two_over_pi[word] : 0;
	uint32_t lo = word >= -1 && word + 1 < count ? two_over_pi[word + 1] : 0;

	return shift == 0 ? hi : (hi << shift) | (lo >> (32 - shift));
}

/** Find the nearest multiple of pi / 2.
 *
 * The argument is multiplied by 2 / pi in integers. Bits which would give
 * multiples of 4 (whole periods) are left out, so the difference is precise
 * even for huge arguments.
 *
 * @param arg Finite number, not negative
 * @param diff Place to store the difference, it is in [-pi / 4, pi / 4]
 * @return Number of quarters of the period (0 to 3)
 */
unsigned int __math_reduce(double arg, __math_pair_t *diff)
{
	uint32_t prod[WORDS];
	uint64_t carry = 0;
	int exp;

	if (arg <= M_PI_4) {
		*diff = (__math_pair_t) { arg, 0.0 };
		return 0;
	}

	/* arg = mant * 2^exp */
	uint64_t mant = ldexp(frexp(arg, &exp), DBL_MANT_DIG);
	uint32_t mant_lo = mant;
	uint32_t mant_hi = mant >> 32;

	exp -= DBL_MANT_DIG;

	/* The highest two bits of the product are units, prod[0] is the last */
	uint32_t prev = 0;
	for (int i = 0; i < WORDS; i++) {
		uint32_t bits = get_bits(exp - 2 + 32 * (WORDS - 1 - i));
		uint64_t lo = (uint64_t) bits * mant_lo;
		uint64_t hi = (uint64_t) prev * mant_hi;
		uint64_t sum = (uint64_t) (uint32_t) lo + (uint32_t) hi +
		    (uint32_t) carry;

		prod[i] = sum;
		carry = (carry >> 32) + (lo >> 32) + (hi >> 32) + (sum >> 32);
		prev = bits;
	}

	unsigned int quarter = prod[WORDS - 1] >> 30;
	bool negative = (prod[WORDS - 1] >> 29) & 1;

	/* Get distance to the nearest unit */
	prod[WORDS - 1] &= 0x3fffffff;
	if (negative) {
		uint64_t borrow = 1;

		quarter = (quarter + 1) % 4;
		for (int i = 0; i < WORDS; i++) {
			borrow += (uint32_t) ~prod[i];
			prod[i] = borrow;
			borrow >>= 32;
		}
		prod[WORDS - 1] &= 0x3fffffff;
	}

	__math_pair_t frac = { 0.0, 0.0 };
	double weight = 0x1p-30;

	for (int i = WORDS - 1; i >= 0; i--) {
		__math_pair_t part = { prod[i] * weight, 0.0 };

		frac = __math_pair_add(frac, part);
		weight *= 0x1p-32;
	}

	*diff = __math_pair_mul(frac, half_pi);
	if (negative) {
		diff->hi = -diff->hi;
		diff->lo = -diff->lo;
	}
	return quarter;
}

/** @}
 */
