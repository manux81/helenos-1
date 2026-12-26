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
#include "internal.h"

/** Kinds of exponents */
typedef enum {
	power_fraction,
	power_even,
	power_odd
} power_t;

static power_t classify(double y)
{
	if (trunc(y) != y)
		return power_fraction;
	return fmod(y, 2.0) == 0.0 ? power_even : power_odd;
}

/** Power (32-bit floating point)
 *
 * @param x Base
 * @param y Exponent
 * @return x to the power y
 */
float powf(float x, float y)
{
	return pow(x, y);
}

/** Power (64-bit floating point)
 *
 * Computed as e^(y * ln |x|). The logarithm has to be more precise than
 * the result, because its error is multiplied by the exponent.
 *
 * @param x Base
 * @param y Exponent
 * @return x to the power y
 */
double pow(double x, double y)
{
	double base = fabs(x);
	double sign = 1.0;
	double res;

	/* These are 1 even for NaN */
	if (y == 0.0 || x == 1.0)
		return 1.0;
	if (isnan(x) || isnan(y))
		return NAN;

	if (fabs(y) == HUGE_VAL) {
		if (base == 1.0)
			return 1.0;
		return (base > 1.0) == (y > 0.0) ? HUGE_VAL : 0.0;
	}

	if (signbit(x)) {
		power_t kind = classify(y);

		if (kind == power_odd)
			sign = -1.0;
		else if (kind == power_fraction && base != 0.0 &&
		    base != HUGE_VAL)
			return NAN;
	}

	if (base == 0.0 || base == HUGE_VAL) {
		res = (base == 0.0) == (y < 0.0) ? HUGE_VAL : 0.0;
	} else if (base == 1.0) {
		res = 1.0;
	} else if (fabs(y) > 0x1p64) {
		/* |ln x| is at least 2^-53, so this cannot be anything else */
		res = (base > 1.0) == (y > 0.0) ? HUGE_VAL : 0.0;
	} else {
		res = __math_exp_pair(__math_pair_mul(__math_log_pair(base),
		    (__math_pair_t) { y, 0.0 }));
	}
	return copysign(res, sign);
}

/** @}
 */
