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

#include <math.h>
#include "internal.h"

#define M_LN2 0.69314718055994530942

/** ln 2 divided to two parts, the first one has only 42 bits */
static const double ln2_hi = 0x1.62e42fefa3800p-1;
static const double ln2_lo = 0x1.ef35793c76730p-45;

/** Exponential function of a number in higher precision.
 *
 * The argument is divided to r + k * ln 2, so that the result is 2^k * e^r.
 * Then |r| <= ln 2 / 2 and Taylor series converges quickly.
 *
 * @param arg Argument
 * @return e to the power arg
 */
double __math_exp_pair(__math_pair_t arg)
{
	/* The result is infinity or zero, this also protects the conversion */
	if (arg.hi > 710.0)
		return HUGE_VAL;
	if (arg.hi < -746.0)
		return 0.0;

	int k = round(arg.hi / M_LN2);
	__math_pair_t r = __math_sum(arg.hi - k * ln2_hi, -k * ln2_lo);

	r = __math_sum(r.hi, r.lo + arg.lo);

	/* e^r - 1 - r = r^2 / 2 * (1 + r / 3 * (1 + r / 4 * ...)) */
	double rest = 1.0;

	for (int i = 15; i > 2; i--)
		rest = 1.0 + r.hi / i * rest;
	rest = r.hi * r.hi / 2.0 * rest;

	__math_pair_t sum = __math_sum(1.0, r.hi);

	return ldexp(sum.hi + (sum.lo + (rest + r.lo * sum.hi)), k);
}

/** Exponential (32-bit floating point)
 *
 * @param arg Argument
 * @return Exponential value
 */
float expf(float arg)
{
	return exp(arg);
}

/** Exponential (64-bit floating point)
 *
 * @param arg Argument
 * @return Exponential value
 */
double exp(double arg)
{
	if (isnan(arg))
		return arg;
	return __math_exp_pair((__math_pair_t) { arg, 0.0 });
}

/** @}
 */
