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

/** @addtogroup libhttps
 * @{
 */
/**
 * @file Random numbers for keys
 */

#include <errno.h>
#include <https/https.h>
#include <mem.h>
#include <stdbool.h>
#include <stdint.h>

#if defined(__x86_64__) || defined(__i386__)

/** Determine if the processor has a generator of random numbers. */
static bool have_rdrand(void)
{
	uint32_t a = 1;
	uint32_t b;
	uint32_t c = 0;
	uint32_t d;

	asm volatile ("cpuid" : "+a" (a), "=b" (b), "+c" (c), "=d" (d));
	return (c & (1u << 30)) != 0;
}

static bool rdrand32(uint32_t *value)
{
	uint8_t ok;

	/* It may be temporarily out of entropy */
	for (int i = 0; i < 100; i++) {
		asm volatile ("rdrand %0; setc %1" : "=r" (*value), "=qm" (ok)
		    :: "cc");
		if (ok)
			return true;
	}

	return false;
}

/** Fill buffer with random bytes good enough for keys.
 *
 * There is no replacement if the processor cannot do it: keys which can be
 * guessed are worse than no connection.
 *
 * @param data Buffer
 * @param size Size of the buffer
 * @return EOK on success, ENOTSUP if there is no source of entropy
 */
errno_t https_random(void *data, size_t size)
{
	uint8_t *p = data;
	uint32_t value;
	uint32_t last = 0;
	size_t n;

	if (!have_rdrand())
		return ENOTSUP;

	while (size > 0) {
		if (!rdrand32(&value))
			return EIO;
		/* Broken generators return the same value all the time */
		if (value == last && (value == 0 || value == UINT32_MAX))
			return EIO;
		last = value;

		n = size < sizeof(value) ? size : sizeof(value);
		memcpy(p, &value, n);
		p += n;
		size -= n;
	}

	return EOK;
}

#else

errno_t https_random(void *data, size_t size)
{
	(void) data;
	(void) size;
	return ENOTSUP;
}

#endif

/** @}
 */
