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
 * @file Reader and writer of pictures in the BMP format
 */

#include <errno.h>
#include <mem.h>
#include <stdbool.h>
#include <stdlib.h>
#include "../private/formats.h"

/** Get value of bits selected by a mask as a number from 0 to 255. */
static uint32_t masked(uint32_t value, uint32_t mask)
{
	unsigned shift = 0;
	uint32_t max;

	if (mask == 0)
		return 0;
	while ((mask >> shift & 1) == 0)
		++shift;
	max = mask >> shift;
	return (uint64_t) ((value & mask) >> shift) * 255 / max;
}

/** Decode run length encoding with 4 or 8 bits per pixel. */
static void decode_rle(const uint8_t *p, const uint8_t *end, int bits,
    int width, int height, uint8_t *out)
{
	int x = 0;
	int y = 0;

	while (end - p >= 2 && y < height) {
		int count = *p++;
		int value = *p++;

		if (count > 0) {
			for (int i = 0; i < count && x < width; i++, x++) {
				out[(size_t) y * width + x] = bits == 8 ?
				    value : i % 2 == 0 ? value >> 4 :
				    value & 15;
			}
		} else if (value == 0) {
			x = 0;
			++y;
		} else if (value == 1) {
			return;
		} else if (value == 2) {
			if (end - p < 2)
				return;
			x += *p++;
			y += *p++;
		} else {
			int bytes = bits == 8 ? value : (value + 1) / 2;

			if (end - p < bytes)
				return;
			for (int i = 0; i < value && x < width; i++, x++) {
				out[(size_t) y * width + x] = bits == 8 ?
				    p[i] : i % 2 == 0 ? p[i / 2] >> 4 :
				    p[i / 2] & 15;
			}
			p += bytes;
			if (bytes % 2 != 0 && p < end)
				++p;
		}
	}
}

/** Read a picture in the BMP format. */
errno_t bmp_decode(const uint8_t *data, size_t size, unsigned frame,
    gfximage_t *image, gfximage_info_t *info)
{
	const size_t offset = le32(data + 10);
	uint32_t masks[4] = { 0xff0000, 0xff00, 0xff, 0 };
	uint32_t palette[256] = { 0 };
	const uint8_t *cmap;
	uint8_t *indexes = NULL;
	size_t header, ncolors, stride;
	unsigned bits, packing, entry;
	bool any_alpha = false;
	int width, height;
	bool down;
	errno_t rc;

	(void) frame;
	if (size < 26)
		return EINVAL;
	header = le32(data + 14);
	if (header == 12) {
		width = le16(data + 18);
		height = le16(data + 20);
		bits = le16(data + 24);
		packing = 0;
		ncolors = 0;
		entry = 3;
		down = false;
	} else {
		if (header < 40 || size < 54)
			return EINVAL;
		width = (int32_t) le32(data + 18);
		height = (int32_t) le32(data + 22);
		down = height < 0;
		if (height == INT32_MIN)
			return EINVAL;
		height = down ? -height : height;
		bits = le16(data + 28);
		packing = le32(data + 30);
		ncolors = le32(data + 46);
		entry = 4;
		info->dpi_x = ((uint64_t) le32(data + 38) * 254 + 5000) /
		    10000;
		info->dpi_y = ((uint64_t) le32(data + 42) * 254 + 5000) /
		    10000;
	}
	if (header > size - 14 || offset > size)
		return EINVAL;

	if (bits == 16) {
		masks[0] = 0x7c00;
		masks[1] = 0x3e0;
		masks[2] = 0x1f;
	}
	if ((packing == 3 || packing == 6) && size >= 70) {
		for (int i = 0; i < (header >= 56 || packing == 6 ? 4 : 3); i++)
			masks[i] = le32(data + 54 + i * 4);
	}
	if (packing != 0 && packing != 3 && packing != 6 &&
	    !(packing == 1 && bits == 8) && !(packing == 2 && bits == 4))
		return ENOTSUP;

	if (bits <= 8) {
		if (bits != 1 && bits != 2 && bits != 4 && bits != 8)
			return EINVAL;
		if (ncolors == 0 || ncolors > 1u << bits)
			ncolors = 1u << bits;
		cmap = data + 14 + header;
		for (size_t i = 0; i < ncolors; i++) {
			if ((size_t) (cmap - data) + (i + 1) * entry > size)
				break;
			palette[i] = make_pixel(cmap[i * entry + 2],
			    cmap[i * entry + 1], cmap[i * entry], 255);
		}
	} else if (bits != 16 && bits != 24 && bits != 32) {
		return EINVAL;
	}

	rc = gfximage_create(width, height, image);
	if (rc != EOK)
		return rc;
	if (packing == 1 || packing == 2) {
		indexes = calloc(width, height);
		if (indexes == NULL) {
			gfximage_fini(image);
			return ENOMEM;
		}
		decode_rle(data + offset, data + size, bits, width, height,
		    indexes);
	}

	stride = ((size_t) width * bits + 31) / 32 * 4;
	for (int y = 0; y < height; y++) {
		const uint8_t *row = data + offset + y * stride;
		uint32_t *out = image->pixels +
		    (size_t) (down ? y : height - 1 - y) * width;

		if (indexes != NULL) {
			for (int x = 0; x < width; x++)
				out[x] = palette[indexes[(size_t) y * width +
				    x]];
			continue;
		}
		if ((y + 1) * stride > size - offset)
			break;
		for (int x = 0; x < width; x++) {
			uint32_t v;

			if (bits <= 8) {
				v = row[x * bits / 8] >>
				    (8 - bits - x * bits % 8);
				out[x] = palette[v & ((1u << bits) - 1)];
			} else if (bits == 24) {
				out[x] = make_pixel(row[x * 3 + 2],
				    row[x * 3 + 1], row[x * 3], 255);
			} else {
				uint32_t a = 255;

				v = bits == 16 ? le16(row + x * 2) :
				    le32(row + x * 4);
				if (masks[3] != 0)
					a = masked(v, masks[3]);
				any_alpha |= a != 0;
				out[x] = make_pixel(masked(v, masks[0]),
				    masked(v, masks[1]), masked(v, masks[2]),
				    a);
			}
		}
	}
	free(indexes);
	info->depth = bits;
	info->alpha = masks[3] != 0 && any_alpha;
	return EOK;
}

static void put_le16(uint8_t *p, uint32_t v)
{
	p[0] = v;
	p[1] = v >> 8;
}

static void put_le32(uint8_t *p, uint32_t v)
{
	put_le16(p, v);
	put_le16(p + 2, v >> 16);
}

/** Write a picture in the BMP format. Transparent pixels become white. */
errno_t bmp_encode(const gfximage_t *image, void **rdata, size_t *rsize)
{
	const size_t stride = ((size_t) image->width * 3 + 3) / 4 * 4;
	const size_t size = 54 + stride * image->height;
	uint8_t *file = calloc(1, size);

	if (file == NULL)
		return ENOMEM;
	file[0] = 'B';
	file[1] = 'M';
	put_le32(file + 2, size);
	put_le32(file + 10, 54);
	put_le32(file + 14, 40);
	put_le32(file + 18, image->width);
	put_le32(file + 22, image->height);
	put_le16(file + 26, 1);
	put_le16(file + 28, 24);
	put_le32(file + 34, size - 54);
	for (int y = 0; y < image->height; y++) {
		const uint32_t *src = image->pixels + (size_t) y * image->width;
		uint8_t *row = file + 54 + (image->height - 1 - y) * stride;

		for (int x = 0; x < image->width; x++) {
			uint32_t white = 255 - (src[x] >> 24);

			*row++ = (src[x] & 255) + white;
			*row++ = (src[x] >> 8 & 255) + white;
			*row++ = (src[x] >> 16 & 255) + white;
		}
	}
	*rdata = file;
	*rsize = size;
	return EOK;
}

/** @}
 */
