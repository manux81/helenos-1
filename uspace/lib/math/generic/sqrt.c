/*
 * Copyright (c) 2026 Manuele Conti
 * Copyright (c) 2025 Jiri Svoboda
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
#include <stdint.h>

/** Square root (32-bit floating point)
 *
 * @param arg Argument
 * @return Square root
 */
float sqrtf(float arg)
{
	return sqrt(arg);
}

/** Square root (64-bit floating point)
 *
 * The root of the mantissa is computed bit by bit in integers, the same way
 * as on paper. One more bit than needed is used for rounding. The root cannot
 * be exactly in the middle of two numbers.
 *
 * @param arg Argument
 * @return Square root
 */
double sqrt(double arg)
{
	uint64_t mant;
	uint64_t root = 0;
	uint64_t rem = 0;
	int exp;

	if (arg == 0.0 || isnan(arg) || arg == HUGE_VAL)
		return arg;
	if (arg < 0.0)
		return NAN;

	/* arg = mant * 2^exp and exp is even */
	mant = ldexp(frexp(arg, &exp), DBL_MANT_DIG);
	exp -= DBL_MANT_DIG;
	if (exp % 2 != 0) {
		mant <<= 1;
		exp--;
	}

	/* Two bits of the mantissa, followed by zeros, give one of the root */
	for (int i = DBL_MANT_DIG / 2; i >= -DBL_MANT_DIG / 2 - 1; i--) {
		uint64_t bits = i >= 0 ? (mant >> (2 * i)) & 3 : 0;
		uint64_t sub = (root << 2) | 1;

		rem = (rem << 2) | bits;
		root <<= 1;
		if (rem >= sub) {
			rem -= sub;
			root |= 1;
		}
		exp -= i < 0 ? 2 : 0;
	}

	return ldexp((double) ((root >> 1) + (root & 1)), exp / 2 + 1);
}

/** @}
 */
