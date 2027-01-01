/*
 * Copyright (c) 2027 Manuele Conti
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

/** @addtogroup libmp3
 * @{
 */
/** @file Files with sound compressed by MPEG audio layer 1 to 3
 */

#ifndef MP3_H
#define MP3_H

#include <errno.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct mp3 mp3_t;

/** What is in a file */
typedef struct {
	unsigned rate;
	unsigned channels;
	/** Bits per second of the first part */
	unsigned bitrate;
	/** Number of samples of each channel, it is exact after mp3_scan() */
	uint64_t length;
	/** In UTF-8, empty if they are not in the file */
	char title[128];
	char artist[128];
} mp3_info_t;

extern errno_t mp3_open(const char *, mp3_t **);
extern void mp3_close(mp3_t *);
extern void mp3_info(mp3_t *, mp3_info_t *);
extern errno_t mp3_scan(mp3_t *, const volatile bool *);
extern errno_t mp3_learn(mp3_t *, const mp3_t *);
extern errno_t mp3_seek(mp3_t *, uint64_t);
extern int mp3_peak(mp3_t *, uint64_t);
extern size_t mp3_read(mp3_t *, int16_t *, size_t);

#endif

/** @}
 */
