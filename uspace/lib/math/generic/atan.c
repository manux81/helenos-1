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
#include <stdbool.h>
#include "internal.h"

/** Arctangent of 0, 1/4, 1/2, 3/4 and 1 */
static const __math_pair_t values[] = {
	{ 0x0.0p+0, 0x0.0p+0 },
	{ 0x1.f5b75f92c80ddp-3, 0x1.8ab6e3cf7afbdp-57 },
	{ 0x1.dac670561bb4fp-2, 0x1.a2b7f222f65e2p-56 },
	{ 0x1.4978fa3269ee1p-1, 0x1.2419a87f2a458p-56 },
	{ 0x1.921fb54442d18p-1, 0x1.1a62633145c07p-55 }
};

/** pi / 2 */
static const __math_pair_t half_pi = { 0x1.921fb54442d18p+0, 0x1.1a62633145c07p-54 };

/** Arctangent in higher precision.
 *
 * The nearest known value is used, the series is needed only for a small
 * difference: atan x = atan c + atan ((x - c) / (1 + x * c)).
 *
 * @param arg Argument, not negative
 * @return Arctangent, its error is less than precision of double
 */
__math_pair_t __math_atan_pair(double arg)
{
	bool invert = arg > 1.0;

	if (invert)
		arg = 1.0 / arg;

	int i = round(arg * 4.0);
	double c = i / 4.0;
	double x = (arg - c) / (1.0 + arg * c);
	double x2 = x * x;
	double rest = 0.0;

	/* atan x = x - x^3 / 3 + x^5 / 5 - ... */
	for (int j = 21; j >= 3; j -= 2)
		rest = 1.0 / j - x2 * rest;

	__math_pair_t res = __math_sum(x, -x * x2 * rest);

	res = __math_pair_add(values[i], res);
	if (invert) {
		res = __math_pair_add(half_pi, (__math_pair_t) {
		    -res.hi, -res.lo });
	}
	return res;
}

/** Arctangent (32-bit floating point)
 *
 * @param arg Argument
 * @return Arctangent value
 */
float atanf(float arg)
{
	return atan(arg);
}

/** Arctangent (64-bit floating point)
 *
 * @param arg Argument
 * @return Arctangent value
 */
double atan(double arg)
{
	if (isnan(arg) || arg == 0.0)
		return arg;
	return copysign(__math_atan_pair(fabs(arg)).hi, arg);
}

/** @}
 */
