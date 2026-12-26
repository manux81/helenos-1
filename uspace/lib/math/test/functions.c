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

#include <float.h>
#include <math.h>
#include <pcut/pcut.h>
#include <stdbool.h>
#include <stddef.h>

PCUT_INIT;

PCUT_TEST_SUITE(functions);

/** Expected values are rounded results of a computation with 600 bits */
static const struct {
	double (*func)(double);
	double arg;
	double res;
} cases[] = {
	{ exp, -0x1.8000000000000p+0, 0x1.c8f87724b5c1dp-3 },
	{ exp, 0x1.999999999999ap-4, 0x1.1aec7b35a00d4p+0 },
	{ exp, 0x1.0000000000000p+0, 0x1.5bf0a8b145769p+1 },
	{ exp, 0x1.4400000000000p+4, 0x1.290d76d1966a9p+29 },
	{ exp, 0x1.5e00000000000p+9, 0x1.d945df4f8ec8ep+1009 },
	{ exp, -0x1.7200000000000p+9, 0x0.0000000000055p-1022 },
	{ log, 0x1.0000000000000p-1, -0x1.62e42fefa39efp-1 },
	{ log, 0x1.ff7ced916872bp-1, -0x1.064670d979b73p-10 },
	{ log, 0x1.8000000000000p+1, 0x1.193ea7aad030bp+0 },
	{ log, 0x1.7e43c8800759cp+996, 0x1.5963447f87fb5p+9 },
	{ log, 0x0.0000000000001p-1022, -0x1.74385446d71c3p+9 },
	{ log2, 0x1.999999999999ap-4, -0x1.a934f0979a371p+1 },
	{ log2, 0x1.c000000000000p+2, 0x1.675767f54042dp+1 },
	{ log2, 0x1.0000000000000p+3, 0x1.8000000000000p+1 },
	{ log10, 0x1.0624dd2f1a9fcp-10, -0x1.8000000000000p+1 },
	{ log10, 0x1.0000000000000p+1, 0x1.34413509f79ffp-2 },
	{ log10, 0x1.f400000000000p+9, 0x1.8000000000000p+1 },
	{ sin, 0x1.0000000000000p-1, 0x1.eaee8744b05f0p-2 },
	{ sin, 0x1.921fb54442d18p+0, 0x1.0000000000000p+0 },
	{ sin, 0x1.8000000000000p+1, 0x1.210386db6d55bp-3 },
	{ sin, -0x1.0000000000000p+2, 0x1.837b9dddc1eaep-1 },
	{ sin, 0x1.86a0000000000p+16, 0x1.24daa9c527e96p-5 },
	{ sin, 0x1.0f0cf064dd592p+73, -0x1.b453ab76bf397p-1 },
	{ sin, 0x1.e42d130773b76p+1023, -0x1.30c567d277075p-1 },
	{ cos, 0x1.0000000000000p-1, 0x1.c1528065b7d50p-1 },
	{ cos, 0x1.921fb54442d18p+0, 0x1.1a62633145c07p-54 },
	{ cos, 0x1.8000000000000p+1, -0x1.fae04be85e5d2p-1 },
	{ cos, -0x1.0000000000000p+2, -0x1.4eaa606db24c1p-1 },
	{ cos, 0x1.86a0000000000p+16, -0x1.ffac3841b3da7p-1 },
	{ cos, 0x1.0f0cf064dd592p+73, 0x1.0be2cef01c8f4p-1 },
	{ cos, 0x1.e42d130773b76p+1023, 0x1.9b6913f41bde3p-1 },
	{ tan, 0x1.0000000000000p-1, 0x1.17b4f5bf3474ap-1 },
	{ tan, 0x1.921fb54442d18p+0, 0x1.d02967c31cdb5p+53 },
	{ tan, 0x1.8000000000000p+1, -0x1.23ef71254b86fp-3 },
	{ tan, -0x1.0000000000000p+2, -0x1.2866f9be4de13p+0 },
	{ tan, 0x1.86a0000000000p+16, -0x1.250a9d503313dp-5 },
	{ tan, 0x1.0f0cf064dd592p+73, -0x1.a0f79c1b6b257p+0 },
	{ tan, 0x1.e42d130773b76p+1023, -0x1.7b49942eba88bp-1 },
	{ atan, 0x1.999999999999ap-4, 0x1.983e282e2cc4dp-4 },
	{ atan, -0x1.6666666666666p-1, -0x1.38b112d7bd4adp-1 },
	{ atan, 0x1.0000000000000p+0, 0x1.921fb54442d18p-1 },
	{ atan, 0x1.8000000000000p+1, 0x1.3fc176b7a8560p+0 },
	{ atan, 0x1.2a05f20000000p+33, 0x1.921fb543d4de0p+0 },
	{ asin, 0x1.999999999999ap-4, 0x1.9a49276037884p-4 },
	{ asin, -0x1.0000000000000p-1, -0x1.0c152382d7366p-1 },
	{ asin, 0x1.fae147ae147aep-1, 0x1.6de3c6f33d51dp+0 },
	{ asin, 0x1.0000000000000p+0, 0x1.921fb54442d18p+0 },
	{ acos, 0x1.999999999999ap-4, 0x1.787b22ce3f590p+0 },
	{ acos, -0x1.0000000000000p-1, 0x1.0c152382d7366p+1 },
	{ acos, 0x1.fae147ae147aep-1, 0x1.21df72882bfd8p-3 },
	{ acos, -0x1.0000000000000p+0, 0x1.921fb54442d18p+1 },
	{ sqrt, 0x1.0000000000000p+1, 0x1.6a09e667f3bcdp+0 },
	{ sqrt, 0x0.012688b70e62bp-1022, 0x1.1297872d9cbaep-515 },
	{ sqrt, 0x1.7e43c8800759cp+996, 0x1.38d352e5096afp+498 }
};

/** Compare with tolerance of two units in the last place. */
static bool is_near(double value, double expected)
{
	return fabs(value - expected) <= 2 * DBL_EPSILON * fabs(expected);
}

PCUT_TEST(known_values)
{
	for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
		PCUT_ASSERT_TRUE(is_near(cases[i].func(cases[i].arg),
		    cases[i].res));
	}
}

PCUT_TEST(pow_integers_are_exact)
{
	double res = 1.0;

	for (int i = 0; i <= 33; i++) {
		PCUT_ASSERT_TRUE(pow(3.0, i) == res);
		PCUT_ASSERT_TRUE(pow(-3.0, i) == (i % 2 == 0 ? res : -res));
		res *= 3.0;
	}
}

PCUT_TEST(pow_special)
{
	PCUT_ASSERT_TRUE(pow(0.0, 0.0) == 1.0);
	PCUT_ASSERT_TRUE(pow(-0.0, -3.0) == -HUGE_VAL);
	PCUT_ASSERT_TRUE(pow(2.0, 1e300) == HUGE_VAL);
	PCUT_ASSERT_TRUE(pow(0.5, HUGE_VAL) == 0.0);
	PCUT_ASSERT_TRUE(pow(-1.0, HUGE_VAL) == 1.0);
	PCUT_ASSERT_TRUE(isnan(pow(-8.0, 1.0 / 3.0)));
}

PCUT_TEST(logarithms_of_powers_are_exact)
{
	for (int i = -1074; i < 1024; i++)
		PCUT_ASSERT_TRUE(log2(ldexp(1.0, i)) == i);
	PCUT_ASSERT_TRUE(log10(1e15) == 15.0);
}

PCUT_TEST(fmod_is_exact)
{
	PCUT_ASSERT_TRUE(fmod(5.5, 2.0) == 1.5);
	PCUT_ASSERT_TRUE(fmod(-5.5, 2.0) == -1.5);
	PCUT_ASSERT_TRUE(fmod(0x1p1000, 3.0) == 1.0);
	PCUT_ASSERT_TRUE(isnan(fmod(1.0, 0.0)));
}

PCUT_TEST(rounding_down_and_up)
{
	PCUT_ASSERT_TRUE(floor(-1.5) == -2.0);
	PCUT_ASSERT_TRUE(floor(1.5) == 1.0);
	PCUT_ASSERT_TRUE(ceil(-1.5) == -1.0);
	PCUT_ASSERT_TRUE(ceil(1.5) == 2.0);
	PCUT_ASSERT_TRUE(signbit(ceil(-0.5)));
}

PCUT_TEST(parts)
{
	int exp;

	PCUT_ASSERT_TRUE(frexp(0x1p-1074, &exp) == 0.5);
	PCUT_ASSERT_INT_EQUALS(-1073, exp);
	PCUT_ASSERT_TRUE(ldexp(0.5, -1073) == 0x1p-1074);
	PCUT_ASSERT_TRUE(ldexp(0x1p-1074, 2097) == 0x1p1023);
}

PCUT_TEST(float_variants)
{
	PCUT_ASSERT_TRUE(sqrtf(2.0f) == (float) 1.41421356237309504880);
	PCUT_ASSERT_TRUE(floorf(-1.5f) == -2.0f);
	PCUT_ASSERT_TRUE(ceilf(1.5f) == 2.0f);
	PCUT_ASSERT_TRUE(powf(2.0f, 0.5f) == sqrtf(2.0f));
	PCUT_ASSERT_TRUE(expf(0.0f) == 1.0f);
	PCUT_ASSERT_TRUE(logf(1.0f) == 0.0f);
	PCUT_ASSERT_TRUE(fmodf(5.5f, 2.0f) == 1.5f);
	PCUT_ASSERT_TRUE(atan2f(0.0f, 1.0f) == 0.0f);
}

PCUT_TEST(quadrants)
{
	PCUT_ASSERT_TRUE(is_near(atan2(1.0, -1.0), 3 * M_PI_4));
	PCUT_ASSERT_TRUE(is_near(atan2(-1.0, -1.0), -3 * M_PI_4));
	PCUT_ASSERT_TRUE(is_near(atan2(0.0, -1.0), M_PI));
	PCUT_ASSERT_TRUE(atan2(-0.0, 1.0) == 0.0);
}

PCUT_EXPORT(functions);
