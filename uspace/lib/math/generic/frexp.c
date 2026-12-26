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
#include <stdint.h>

/** Split number to a fraction and an exponent (32-bit floating point)
 *
 * @param arg Argument
 * @param exp Place to store the exponent
 * @return Number from [0.5, 1) with the sign of the argument, or the argument
 *         itself if it is zero, infinity or NaN
 */
float frexpf(float arg, int *exp)
{
	return frexp(arg, exp);
}

/** Split number to a fraction and an exponent (64-bit floating point)
 *
 * @param arg Argument
 * @param exp Place to store the exponent
 * @return Number from [0.5, 1) with the sign of the argument, or the argument
 *         itself if it is zero, infinity or NaN
 */
double frexp(double arg, int *exp)
{
	const int mant_bits = DBL_MANT_DIG - 1;
	const uint64_t exp_mask = (uint64_t) (2 * DBL_MAX_EXP - 1) << mant_bits;
	int adjust = 0;

	union {
		double f;
		uint64_t i;
	} u = { .f = arg };

	*exp = 0;
	if (arg == 0.0 || (u.i & exp_mask) == exp_mask)
		return arg;

	/* Normalize denormals */
	if ((u.i & exp_mask) == 0) {
		adjust = DBL_MANT_DIG;
		u.f *= (double) (UINT64_C(1) << adjust);
	}

	*exp = (int) ((u.i & exp_mask) >> mant_bits) - (DBL_MAX_EXP - 2) -
	    adjust;
	u.i = (u.i & ~exp_mask) | ((uint64_t) (DBL_MAX_EXP - 2) << mant_bits);
	return u.f;
}

/** @}
 */
