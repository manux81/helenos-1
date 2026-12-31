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

/** @addtogroup quickjs
 * @{
 */
/**
 * @file Mathematical functions which libmath does not have
 */

#include <math.h>
#include <stdint.h>
#include "dtoa.h"

double scalbn(double, int);
long lrint(double);
double expm1(double);
double log1p(double);
double sinh(double);
double cosh(double);
double tanh(double);
double asinh(double);
double acosh(double);
double atanh(double);
double cbrt(double);
double hypot(double, double);
double quickjs_strtod(const char *, char **);

/** A double and its bits */
typedef union {
	double value;
	uint64_t bits;
} bits_t;

/** 2 to the power of a number which is a normal exponent */
static double power2(int n)
{
	bits_t b = { .bits = (uint64_t) (n + 1023) << 52 };

	return b.value;
}

/** Multiply by a power of 2. */
double scalbn(double x, int n)
{
	/* The smallest subnormal and the greatest number are 2098 apart */
	for (int i = 0; n > 1023 && i < 3; i++) {
		x *= power2(1023);
		n -= 1023;
	}
	/* One step has to round, so do not get under normal numbers before */
	for (int i = 0; n < -969 && i < 3; i++) {
		x *= power2(-969);
		n += 969;
	}
	if (n > 1023)
		n = 1023;
	if (n < -1022)
		n = -1022;
	return x * power2(n);
}

/** Round to an integer, to the even one from the middle. */
long lrint(double x)
{
	double down = floor(x);
	double rest = x - down;
	long n = (long) down;

	if (rest > 0.5 || (rest == 0.5 && (n & 1) != 0))
		n++;
	return n;
}

/** e^x - 1, exact also near to 0 */
double expm1(double x)
{
	double u;

	if (fabs(x) < 1e-5)
		return x + x * x / 2 + x * x * x / 6;
	if (fabs(x) > 1)
		return exp(x) - 1;

	/* The error of exp() and the one of log() cancel each other */
	u = exp(x);
	if (u == 1)
		return x;
	return (u - 1) * x / log(u);
}

/** log(1 + x), exact also near to 0 */
double log1p(double x)
{
	double u = 1 + x;

	if (u == 1 || !isfinite(u))
		return u == 1 ? x : log(u);
	return log(u) * x / (u - 1);
}

double sinh(double x)
{
	double t;

	if (fabs(x) > 22) {
		t = exp(fabs(x) / 2);
		return copysign(t / 2 * t, x);
	}
	t = expm1(fabs(x));
	return copysign((t + t / (t + 1)) / 2, x);
}

double cosh(double x)
{
	double t = exp(fabs(x) / 2);

	if (fabs(x) > 22)
		return t / 2 * t;
	return (t * t + 1 / (t * t)) / 2;
}

double tanh(double x)
{
	double t;

	if (x != x || x == 0)
		return x;
	if (fabs(x) > 22)
		return copysign(1, x);
	t = expm1(2 * fabs(x));
	return copysign(t / (t + 2), x);
}

double asinh(double x)
{
	double a = fabs(x);

	if (x == 0 || !isfinite(x))
		return x;
	if (a > 1e8)
		return copysign(log(a) + M_LN2, x);
	return copysign(log1p(a + a * a / (1 + sqrt(a * a + 1))), x);
}

double acosh(double x)
{
	if (x > 1e8)
		return log(x) + M_LN2;
	return log1p(x - 1 + sqrt((x - 1) * (x - 1) + 2 * (x - 1)));
}

double atanh(double x)
{
	return x == 0 ? x : log1p(2 * x / (1 - x)) / 2;
}

double cbrt(double x)
{
	double y;

	if (x == 0 || !isfinite(x))
		return x;
	y = exp(log(fabs(x)) / 3);
	/* A step of Newton's method */
	y -= (y - fabs(x) / (y * y)) / 3;
	return copysign(y, x);
}

double hypot(double x, double y)
{
	double a = fabs(x), b = fabs(y), t;

	if (isinf(a) || isinf(b))
		return INFINITY;
	if (a < b) {
		t = a;
		a = b;
		b = t;
	}
	if (a == 0)
		return a;
	t = b / a;
	return a * sqrt(1 + t * t);
}

/** Convert a number of JSON. */
double quickjs_strtod(const char *text, char **end)
{
	JSATODTempMem mem;
	const char *next;
	double value = js_atod(text, &next, 10, 0, &mem);

	if (end != NULL)
		*end = (char *) next;
	return value;
}

/** @}
 */
