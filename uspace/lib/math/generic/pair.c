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
#include "internal.h"

/** Exact sum of two numbers.
 *
 * @param a First number
 * @param b Second number
 * @return Rounded sum and the rounding error
 */
__math_pair_t __math_sum(double a, double b)
{
	double sum = a + b;
	double part = sum - a;

	return (__math_pair_t) {
		sum, (a - (sum - part)) + (b - part)
	};
}

/** Exact product of two numbers.
 *
 * Numbers are divided to halves whose products are exact.
 *
 * @param a First number
 * @param b Second number
 * @return Rounded product and the rounding error
 */
__math_pair_t __math_product(double a, double b)
{
	const double split = (1 << (DBL_MANT_DIG / 2 + 1)) + 1;
	double prod = a * b;
	double t = split * a;
	double ah = t - (t - a);
	double al = a - ah;

	t = split * b;

	double bh = t - (t - b);
	double bl = b - bh;

	return (__math_pair_t) {
		prod, ((ah * bh - prod) + ah * bl + al * bh) + al * bl
	};
}

/** Sum of two pairs. */
__math_pair_t __math_pair_add(__math_pair_t a, __math_pair_t b)
{
	__math_pair_t hi = __math_sum(a.hi, b.hi);
	__math_pair_t lo = __math_sum(a.lo, b.lo);

	hi = __math_sum(hi.hi, hi.lo + lo.hi);
	return __math_sum(hi.hi, hi.lo + lo.lo);
}

/** Product of two pairs. */
__math_pair_t __math_pair_mul(__math_pair_t a, __math_pair_t b)
{
	__math_pair_t prod = __math_product(a.hi, b.hi);

	return __math_sum(prod.hi, prod.lo + (a.hi * b.lo + a.lo * b.hi));
}

/** @}
 */
