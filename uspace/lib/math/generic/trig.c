/*
 * Copyright (c) 2015 Jiri Svoboda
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

#include <math.h>
#include "internal.h"

#define TAYLOR_DEGREE_32 13

/** Precomputed values for factorial (starting from 1!) */
static double factorials[TAYLOR_DEGREE_32] = {
	1, 2, 6, 24, 120, 720, 5040, 40320, 362880, 3628800, 39916800,
	479001600, 6227020800.0L
};

/** Sine approximation by Taylor series (32-bit floating point)
 *
 * Compute the approximation of sine by a Taylor
 * series (using the first TAYLOR_DEGREE terms).
 * The approximation is reasonably accurate for
 * arguments within the interval [-pi/4, pi/4].
 *
 * @param arg Sine argument.
 *
 * @return Sine value approximation.
 *
 */
static float taylor_sin_32(float arg)
{
	float ret = 0;
	float nom = 1;

	for (unsigned int i = 0; i < TAYLOR_DEGREE_32; i++) {
		nom *= arg;

		if ((i % 4) == 0)
			ret += nom / factorials[i];
		else if ((i % 4) == 2)
			ret -= nom / factorials[i];
	}

	return ret;
}

/** Sine approximation by Taylor series (64-bit floating point)
 *
 * The approximation is accurate for arguments within
 * the interval [-pi/4, pi/4].
 *
 * @param arg Sine argument.
 *
 * @return Sine value approximation.
 *
 */
static double taylor_sin_64(__math_pair_t arg)
{
	double x2 = arg.hi * arg.hi;
	double rest = 1.0;

	/* sin x = x - x^3 / 6 * (1 - x^2 / 20 * (1 - x^2 / 42 * ...)) */
	for (int i = 18; i > 2; i -= 2)
		rest = 1.0 - x2 / (i * (i + 1)) * rest;
	rest = -arg.hi * x2 / 6.0 * rest;

	/* The derivative is cosine */
	return arg.hi + (rest + arg.lo * (1.0 - x2 / 2.0));
}

/** Cosine approximation by Taylor series (32-bit floating point)
 *
 * Compute the approximation of cosine by a Taylor
 * series (using the first TAYLOR_DEGREE terms).
 * The approximation is reasonably accurate for
 * arguments within the interval [-pi/4, pi/4].
 *
 * @param arg Cosine argument.
 *
 * @return Cosine value approximation.
 *
 */
static float taylor_cos_32(float arg)
{
	float ret = 1;
	float nom = 1;

	for (unsigned int i = 0; i < TAYLOR_DEGREE_32; i++) {
		nom *= arg;

		if ((i % 4) == 1)
			ret -= nom / factorials[i];
		else if ((i % 4) == 3)
			ret += nom / factorials[i];
	}

	return ret;
}

/** Cosine approximation by Taylor series (64-bit floating point)
 *
 * The approximation is accurate for arguments within
 * the interval [-pi/4, pi/4].
 *
 * @param arg Cosine argument.
 *
 * @return Cosine value approximation.
 *
 */
static double taylor_cos_64(__math_pair_t arg)
{
	double x2 = arg.hi * arg.hi;
	double rest = 1.0;

	/* cos x = 1 - x^2 / 2 + x^4 / 24 * (1 - x^2 / 30 * (...)) */
	for (int i = 19; i > 3; i -= 2)
		rest = 1.0 - x2 / (i * (i + 1)) * rest;
	rest = x2 * x2 / 24.0 * rest;

	/* The derivative is minus sine */
	__math_pair_t start = __math_sum(1.0, -x2 / 2.0);

	return start.hi + (start.lo + (rest - arg.lo * arg.hi));
}

/** Sine value for values within base period (32-bit floating point)
 *
 * Compute the value of sine for arguments within
 * the base period [0, 2pi]. For arguments outside
 * the base period the returned values can be
 * very inaccurate or even completely wrong.
 *
 * @param arg Sine argument.
 *
 * @return Sine value.
 *
 */
float __math_base_sin_32(float arg)
{
	unsigned int period = arg / (M_PI / 4);

	switch (period) {
	case 0:
		return taylor_sin_32(arg);
	case 1:
	case 2:
		return taylor_cos_32(arg - M_PI / 2);
	case 3:
	case 4:
		return -taylor_sin_32(arg - M_PI);
	case 5:
	case 6:
		return -taylor_cos_32(arg - 3 * M_PI / 2);
	default:
		return taylor_sin_32(arg - 2 * M_PI);
	}
}

/** Cosine value for values within base period (32-bit floating point)
 *
 * Compute the value of cosine for arguments within
 * the base period [0, 2pi]. For arguments outside
 * the base period the returned values can be
 * very inaccurate or even completely wrong.
 *
 * @param arg Cosine argument.
 *
 * @return Cosine value.
 *
 */
float __math_base_cos_32(float arg)
{
	unsigned int period = arg / (M_PI / 4);

	switch (period) {
	case 0:
		return taylor_cos_32(arg);
	case 1:
	case 2:
		return -taylor_sin_32(arg - M_PI / 2);
	case 3:
	case 4:
		return -taylor_cos_32(arg - M_PI);
	case 5:
	case 6:
		return taylor_sin_32(arg - 3 * M_PI / 2);
	default:
		return taylor_cos_32(arg - 2 * M_PI);
	}
}

/** Sine and cosine (64-bit floating point)
 *
 * @param arg Argument.
 * @param s   Place to store sine value.
 * @param c   Place to store cosine value.
 *
 */
void __math_sincos_64(double arg, double *s, double *c)
{
	__math_pair_t diff;

	if (isnan(arg) || fabs(arg) == HUGE_VAL) {
		*s = NAN;
		*c = NAN;
		return;
	}

	unsigned int quarter = __math_reduce(fabs(arg), &diff);
	double sine = taylor_sin_64(diff);
	double cosine = taylor_cos_64(diff);

	switch (quarter) {
	case 0:
		*s = sine;
		*c = cosine;
		break;
	case 1:
		*s = cosine;
		*c = -sine;
		break;
	case 2:
		*s = -sine;
		*c = -cosine;
		break;
	default:
		*s = -cosine;
		*c = sine;
		break;
	}

	if (signbit(arg))
		*s = -*s;
}

/** @}
 */
