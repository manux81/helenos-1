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

#include <math.h>
#include <stdbool.h>
#include "internal.h"

#define M_SQRT1_2 0.70710678118654752440

/** Natural logarithm of 2 */
static const __math_pair_t ln2 = { 0x1.62e42fefa39efp-1, 0x1.abc9e3b39803fp-56 };

/** 1/3, 1/5 and 1/7 */
static const __math_pair_t fractions[] = {
	{ 0x1.5555555555555p-2, 0x1.5555555555555p-56 },
	{ 0x1.999999999999ap-3, -0x1.999999999999ap-57 },
	{ 0x1.2492492492492p-3, 0x1.2492492492492p-57 }
};

/** Logarithm of the mantissa.
 *
 * The argument is divided to m * 2^e, where m is near 1. The logarithm of m
 * is computed from the series
 *
 *   ln m = 2 * (s + s^3 / 3 + s^5 / 5 + ...), where s = (m - 1) / (m + 1)
 *
 * The first terms are computed in higher precision.
 *
 * @param arg Positive finite number
 * @param exp Place to store e
 * @return ln m
 */
__math_pair_t __math_log_mant(double arg, int *exp)
{
	double m = frexp(arg, exp);

	if (m < M_SQRT1_2) {
		m *= 2.0;
		(*exp)--;
	}

	double num = m - 1.0;
	__math_pair_t den = __math_sum(m, 1.0);
	__math_pair_t s = { num / den.hi, 0.0 };
	__math_pair_t back = __math_product(s.hi, den.hi);

	s.lo = ((num - back.hi) - back.lo - s.hi * den.lo) / den.hi;

	__math_pair_t s2 = __math_pair_mul(s, s);
	double rest = 0.0;

	for (int i = 29; i >= 9; i -= 2)
		rest = rest * s2.hi + 1.0 / i;

	__math_pair_t sum = { rest, 0.0 };

	for (int i = 2; i >= 0; i--)
		sum = __math_pair_add(fractions[i], __math_pair_mul(s2, sum));
	sum = __math_pair_mul(__math_pair_mul(s2, sum), s);
	sum = __math_pair_add(s, sum);

	return (__math_pair_t) { 2.0 * sum.hi, 2.0 * sum.lo };
}

/** Logarithm in higher precision.
 *
 * @param arg Positive finite number
 * @return Natural logarithm
 */
__math_pair_t __math_log_pair(double arg)
{
	int exp;
	__math_pair_t mant = __math_log_mant(arg, &exp);

	return __math_pair_add(__math_pair_mul((__math_pair_t) { exp, 0.0 },
	    ln2), mant);
}

/** Check special arguments of logarithms.
 *
 * @param arg Argument
 * @param res Place to store the result
 * @return @c true if the result is already known
 */
bool __math_log_special(double arg, double *res)
{
	if (isnan(arg) || arg == HUGE_VAL)
		*res = arg;
	else if (arg == 0.0)
		*res = -HUGE_VAL;
	else if (arg < 0.0)
		*res = NAN;
	else
		return false;
	return true;
}

/** Logarithm (32-bit floating point)
 *
 * @param arg Argument
 * @return Logarithm value
 */
float logf(float arg)
{
	return log(arg);
}

/** Logarithm (64-bit floating point)
 *
 * @param arg Argument
 * @return Logarithm value
 */
double log(double arg)
{
	__math_pair_t log;
	double res;

	if (__math_log_special(arg, &res))
		return res;

	log = __math_log_pair(arg);
	return log.hi + log.lo;
}

/** @}
 */
