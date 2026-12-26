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

/** Get power of two.
 *
 * @param exp Exponent of a normal number
 * @return 2 to the power exp
 */
static double power_of_two(int exp)
{
	union {
		double f;
		uint64_t i;
	} u = {
		.i = (uint64_t) (exp + DBL_MAX_EXP - 1) << (DBL_MANT_DIG - 1)
	};

	return u.f;
}

/** Multiply by a power of two (32-bit floating point)
 *
 * @param arg Argument
 * @param exp Exponent
 * @return arg * 2^exp
 */
float ldexpf(float arg, int exp)
{
	return ldexp(arg, exp);
}

/** Multiply by a power of two (64-bit floating point)
 *
 * The power itself may be out of range even if the result is not, so it is
 * divided to steps. Only the last step may round. That is why steps down
 * leave place for the whole mantissa.
 *
 * @param arg Argument
 * @param exp Exponent
 * @return arg * 2^exp
 */
double ldexp(double arg, int exp)
{
	const int up = DBL_MAX_EXP - 1;
	const int down = DBL_MIN_EXP - 1 + DBL_MANT_DIG;

	for (int i = 0; i < 2 && exp > up; i++) {
		arg *= power_of_two(up);
		exp -= up;
	}
	for (int i = 0; i < 2 && exp < DBL_MIN_EXP - 1; i++) {
		arg *= power_of_two(down);
		exp -= down;
	}

	if (exp > up)
		exp = up;
	if (exp < DBL_MIN_EXP - 1)
		exp = DBL_MIN_EXP - 1;
	return arg * power_of_two(exp);
}

/** @}
 */
