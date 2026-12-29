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

/** @addtogroup libssh
 * @{
 */
/**
 * @file Data in messages
 */

#ifndef SSH_BUF_H
#define SSH_BUF_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/** Message which is being written */
typedef struct {
	uint8_t *data;
	size_t size;
	size_t capacity;
	/** There was not enough memory, checked before sending */
	bool failed;
} buf_t;

/** Message which is being read */
typedef struct {
	const uint8_t *data;
	size_t left;
	/** It was shorter than expected, all values are then zero */
	bool failed;
} reader_t;

extern void buf_init(buf_t *);
extern void buf_fini(buf_t *);
extern void buf_raw(buf_t *, const void *, size_t);
extern void buf_u8(buf_t *, uint8_t);
extern void buf_u32(buf_t *, uint32_t);
extern void buf_string(buf_t *, const void *, size_t);
extern void buf_text(buf_t *, const char *);
extern void buf_mpint(buf_t *, const uint8_t *, size_t);

extern void reader_init(reader_t *, const void *, size_t);
extern uint8_t read_u8(reader_t *);
extern uint32_t read_u32(reader_t *);
extern const uint8_t *read_raw(reader_t *, size_t);
extern const uint8_t *read_string(reader_t *, size_t *);
extern bool read_is_text(reader_t *, const char *);
extern void copy_text(char *, size_t, const uint8_t *, size_t);

#endif

/** @}
 */
