/*
 * Copyright (c) 2026 Manuele Conti
 * Copyright (c) 2014 Martin Decky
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

/** Remainder function (64-bit floating point)
 *
 * Calculate the modulo of dividend by divisor. The result is exact, because
 * mantissas are divided as integers.
 *
 * @param dividend Dividend.
 * @param divisor  Divisor.
 *
 * @return Modulo, it has the sign of the dividend.
 *
 */
double fmod(double dividend, double divisor)
{
	double a = fabs(dividend);
	double b = fabs(divisor);
	uint64_t ma;
	uint64_t mb;
	int ea;
	int eb;

	if (isnan(a) || isnan(b) || a == HUGE_VAL || b == 0.0)
		return NAN;
	if (a < b)
		return dividend;

	ma = ldexp(frexp(a, &ea), DBL_MANT_DIG);
	mb = ldexp(frexp(b, &eb), DBL_MANT_DIG);

	ma %= mb;
	for (; ea > eb && ma != 0; ea--)
		ma = (ma << 1) % mb;

	return copysign(ldexp((double) ma, eb - DBL_MANT_DIG), dividend);
}

/** @}
 */
