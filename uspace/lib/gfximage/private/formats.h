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

/** @addtogroup libgfximage
 * @{
 */
/**
 * @file Readers and writers of formats
 */

#ifndef _GFXIMAGE_PRIVATE_FORMATS_H
#define _GFXIMAGE_PRIVATE_FORMATS_H

#include <errno.h>
#include <gfximage/image.h>
#include <stddef.h>
#include <stdint.h>

/** Limits of a picture, a big one needs several times more memory */
#define GFXIMAGE_MAX_PIXELS	(64u * 1000 * 1000)
#define GFXIMAGE_MAX_FILE	(64l * 1024 * 1024)

/** Read numbers with the lowest byte first */
static inline uint32_t le16(const uint8_t *p)
{
	return p[0] | p[1] << 8;
}

static inline uint32_t le32(const uint8_t *p)
{
	return le16(p) | le16(p + 2) << 16;
}

/** Make pixel from components that are not multiplied by alpha. */
static inline uint32_t make_pixel(uint32_t r, uint32_t g, uint32_t b,
    uint32_t a)
{
	if (a != 255) {
		r = (r * a + 127) / 255;
		g = (g * a + 127) / 255;
		b = (b * a + 127) / 255;
	}
	return a << 24 | r << 16 | g << 8 | b;
}

/** Reader of a format, frame zero always has to be available */
typedef errno_t (*decode_t)(const uint8_t *, size_t, unsigned, gfximage_t *,
    gfximage_info_t *);

extern errno_t png_decode(const uint8_t *, size_t, unsigned, gfximage_t *,
    gfximage_info_t *);
extern errno_t jpeg_decode(const uint8_t *, size_t, unsigned, gfximage_t *,
    gfximage_info_t *);
extern errno_t jpeg_decode_small(const uint8_t *, size_t, int, int,
    gfximage_t *, gfximage_info_t *);
extern errno_t jpeg_size(const uint8_t *, size_t, int *, int *);
extern errno_t bmp_decode(const uint8_t *, size_t, unsigned, gfximage_t *,
    gfximage_info_t *);
extern errno_t gif_decode(const uint8_t *, size_t, unsigned, gfximage_t *,
    gfximage_info_t *);
extern errno_t tiff_decode(const uint8_t *, size_t, unsigned, gfximage_t *,
    gfximage_info_t *);

extern errno_t png_encode(const gfximage_t *, void **, size_t *);
extern errno_t jpeg_encode(const gfximage_t *, unsigned, void **, size_t *);
extern errno_t bmp_encode(const gfximage_t *, void **, size_t *);
extern errno_t tiff_encode(const gfximage_t *, void **, size_t *);

#endif

/** @}
 */
