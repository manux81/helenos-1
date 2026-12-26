#
# Copyright (c) 2025 Jiri Svoboda
# Copyright (c) 2013 Vojtech Horky
# All rights reserved.
#
# Redistribution and use in source and binary forms, with or without
# modification, are permitted provided that the following conditions
# are met:
#
# - Redistributions of source code must retain the above copyright
#   notice, this list of conditions and the following disclaimer.
# - Redistributions in binary form must reproduce the above copyright
#   notice, this list of conditions and the following disclaimer in the
#   documentation and/or other materials provided with the distribution.
# - The name of the author may not be used to endorse or promote products
#   derived from this software without specific prior written permission.
#
# THIS SOFTWARE IS PROVIDED BY THE AUTHOR ``AS IS'' AND ANY EXPRESS OR
# IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED WARRANTIES
# OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE DISCLAIMED.
# IN NO EVENT SHALL THE AUTHOR BE LIABLE FOR ANY DIRECT, INDIRECT,
# INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT
# NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
# DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY
# THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
# (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF
# THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
#

allow_shared = true

# The compiler would replace the call in float variants, which are computed in
# double, by the function itself.
foreach f : [ 'acos', 'asin', 'atan', 'atan2', 'ceil', 'exp', 'floor', 'fmod', 'log', 'log10', 'log2', 'pow', 'sqrt', 'tan' ]
	c_args += '-fno-builtin-' + f
endforeach

src = files(
	'generic/__fcompare.c',
	'generic/__fpclassify.c',
	'generic/__signbit.c',
	'generic/acos.c',
	'generic/asin.c',
	'generic/atan.c',
	'generic/atan2.c',
	'generic/ceil.c',
	'generic/cos.c',
	'generic/exp.c',
	'generic/fabs.c',
	'generic/floor.c',
	'generic/fmax.c',
	'generic/fmin.c',
	'generic/fmod.c',
	'generic/fmodf.c',
	'generic/frexp.c',
	'generic/ldexp.c',
	'generic/log.c',
	'generic/log10.c',
	'generic/log2.c',
	'generic/nearbyint.c',
	'generic/pair.c',
	'generic/pow.c',
	'generic/reduce.c',
	'generic/round.c',
	'generic/sin.c',
	'generic/sincos.c',
	'generic/sqrt.c',
	'generic/tan.c',
	'generic/trig.c',
	'generic/trunc.c',
)

test_src = files(
	'test/functions.c',
	'test/rounding.c',
	'test/main.c',
)
