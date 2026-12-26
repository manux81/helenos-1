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

#ifndef MATH_INTERNAL_H_
#define MATH_INTERNAL_H_

#include <stdbool.h>

float __math_base_sin_32(float);
float __math_base_cos_32(float);
void __math_sincos_64(double, double *, double *);

/** Number in higher precision, it is the exact sum of both parts */
typedef struct {
	double hi;
	/** At most half of the last bit of the first part */
	double lo;
} __math_pair_t;

__math_pair_t __math_sum(double, double);
__math_pair_t __math_product(double, double);
__math_pair_t __math_pair_add(__math_pair_t, __math_pair_t);
__math_pair_t __math_pair_mul(__math_pair_t, __math_pair_t);

unsigned int __math_reduce(double, __math_pair_t *);
__math_pair_t __math_atan_pair(double);
double __math_exp_pair(__math_pair_t);
__math_pair_t __math_log_mant(double, int *);
__math_pair_t __math_log_pair(double);
bool __math_log_special(double, double *);

#endif
