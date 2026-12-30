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
 * @file Pictures in files of common formats
 */

#ifndef _GFXIMAGE_IMAGE_H
#define _GFXIMAGE_IMAGE_H

#include <errno.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/** Format of a file */
typedef enum {
	gfximage_unknown,
	gfximage_png,
	gfximage_jpeg,
	gfximage_bmp,
	gfximage_gif,
	gfximage_tiff,
	gfximage_tga
} gfximage_format_t;

/** Picture in memory */
typedef struct {
	int width;
	int height;
	/** Pixels 0xAARRGGBB multiplied by alpha, rows follow each other */
	uint32_t *pixels;
} gfximage_t;

/** What is known about a file with a picture */
typedef struct {
	gfximage_format_t format;
	/** Pictures in the file, more of them can be in GIF and TIFF */
	unsigned frames;
	/** Bits per pixel */
	unsigned depth;
	/** Some pixels can be transparent */
	bool alpha;
	/** Pixels per inch or zero */
	unsigned dpi_x;
	unsigned dpi_y;
	/** Time for which the frame is shown in ms or zero */
	unsigned delay;
} gfximage_info_t;

extern gfximage_format_t gfximage_identify(const void *, size_t);
extern const char *gfximage_format_name(gfximage_format_t);
extern errno_t gfximage_decode(const void *, size_t, unsigned, gfximage_t *,
    gfximage_info_t *);
extern errno_t gfximage_decode_small(const void *, size_t, int, int,
    gfximage_t *, gfximage_info_t *);
extern errno_t gfximage_size(const void *, size_t, int *, int *);
extern errno_t gfximage_load(const char *, unsigned, gfximage_t *,
    gfximage_info_t *);
extern errno_t gfximage_encode(const gfximage_t *, gfximage_format_t,
    unsigned, void **, size_t *);
extern errno_t gfximage_create(int, int, gfximage_t *);
extern void gfximage_fini(gfximage_t *);

extern errno_t gfximage_jpeg_samples(const void *, size_t, int, int *, int *,
    int *, uint8_t **);
extern errno_t gfximage_ccitt(const void *, size_t, int, int, int, unsigned,
    uint8_t **, int *);

/** Properties of data for gfximage_ccitt() */
enum {
	/** Every row starts at a new byte */
	gfximage_ccitt_align = 1,
	/** Bits in bytes start with the lowest one */
	gfximage_ccitt_lsb = 2
};

#endif

/** @}
 */
