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

/** @addtogroup nsport
 * @{
 */
/**
 * @file Reading of text files, they are not compressed
 */

#ifndef _NETSURF_PORT_ZLIB_H
#define _NETSURF_PORT_ZLIB_H

#include <stddef.h>
#include <stdio.h>

typedef FILE *gzFile;

#define gzopen(path, mode) fopen(path, mode)
#define gzgets(file, buf, size) fgets(buf, size, file)
#define gzclose(file) fclose(file)

/* Compressed data in memory are refused, there are none in this port */

#define Z_NULL 0
#define Z_OK 0
#define Z_STREAM_END 1
#define Z_STREAM_ERROR (-2)
#define Z_NO_FLUSH 0
#define MAX_WBITS 15

typedef struct {
	void *zalloc;
	void *zfree;
	void *opaque;
	unsigned char *next_in;
	unsigned char *next_out;
	size_t avail_in;
	size_t avail_out;
} z_stream;

#define inflateInit2(stream, bits) Z_STREAM_ERROR
#define inflate(stream, flush) Z_STREAM_ERROR
#define inflateEnd(stream)

#endif

/** @}
 */
