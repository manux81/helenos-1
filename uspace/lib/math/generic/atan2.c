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

/** pi */
static const __math_pair_t pi = { 0x1.921fb54442d18p+1, 0x1.1a62633145c07p-53 };

/** Arctangent (32-bit floating point)
 *
 * @param y Y
 * @param x X
 * @return Arctangent of y / x
 */
float atan2f(float y, float x)
{
	return atan2(y, x);
}

/** Arctangent (64-bit floating point)
 *
 * @param y Y
 * @param x X
 * @return Arctangent of y / x in the quadrant of the point [x, y]
 */
double atan2(double y, double x)
{
	double ay = fabs(y);
	double ax = fabs(x);
	__math_pair_t angle;

	if (isnan(x) || isnan(y))
		return NAN;

	/* Not defined by the quotient */
	if (ay == 0.0)
		angle = (__math_pair_t) { 0.0, 0.0 };
	else if (ay == HUGE_VAL && ax == HUGE_VAL)
		angle = __math_atan_pair(1.0);
	else
		angle = __math_atan_pair(ay / ax);

	if (signbit(x)) {
		angle = __math_pair_add(pi, (__math_pair_t) {
		    -angle.hi, -angle.lo });
	}
	return copysign(angle.hi, y);
}

/** @}
 */
