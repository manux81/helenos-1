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
 * @file Reader of pictures in the PNG format
 *
 * All kinds of colors and interlacing are supported. Files come also from the
 * Internet, so nothing in them is trusted. What is missing at the end of a file
 * is transparent or black.
 */

#include <errno.h>
#include <flate.h>
#include <mem.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include "../private/formats.h"

/** Picture being read */
typedef struct {
	uint32_t width;
	uint32_t height;
	int depth;
	int color;
	bool interlace;
	/** Samples in a pixel */
	int channels;
	uint32_t palette[256];
	/** Color which is transparent or -1 */
	int key[3];
	/** Pixels per meter or zero */
	uint32_t ppm_x;
	uint32_t ppm_y;
	bool alpha;
} png_t;

static uint32_t get_32(const uint8_t *p)
{
	return (uint32_t) p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3];
}

/** Undo filter of a row.
 *
 * @param type Type of the filter
 * @param row Row
 * @param up Previous row or @c NULL
 * @param size Size of the row
 * @param step Distance to the same byte of the pixel on the left
 */
static void unfilter(int type, uint8_t *row, const uint8_t *up, size_t size,
    size_t step)
{
	for (size_t i = 0; i < size; i++) {
		int a = i >= step ? row[i - step] : 0;
		int b = up != NULL ? up[i] : 0;
		int c = up != NULL && i >= step ? up[i - step] : 0;
		int pa, pb, pc;

		switch (type) {
		case 1:
			row[i] += a;
			break;
		case 2:
			row[i] += b;
			break;
		case 3:
			row[i] += (a + b) / 2;
			break;
		case 4:
			pa = abs(b - c);
			pb = abs(a - c);
			pc = abs(a + b - 2 * c);
			row[i] += pa <= pb && pa <= pc ? a : pb <= pc ? b : c;
			break;
		default:
			return;
		}
	}
}

/** Get a sample, the result has as many bits as the file. */
static int get_sample(const png_t *png, const uint8_t *row, size_t i)
{
	if (png->depth == 16)
		return row[2 * i] << 8 | row[2 * i + 1];
	if (png->depth == 8)
		return row[i];
	return row[i * png->depth / 8] >> (8 - png->depth -
	    i * png->depth % 8) & ((1 << png->depth) - 1);
}

/** Get a pixel with premultiplied alpha. */
static uint32_t get_pixel(const png_t *png, const uint8_t *row, size_t x)
{
	const int max = (1 << png->depth) - 1;
	int v[4] = { 0 };
	int a = 255;

	for (int i = 0; i < png->channels; i++)
		v[i] = get_sample(png, row, x * png->channels + i);
	if (png->color == 3)
		return png->palette[v[0]];

	bool gray = png->channels < 3;
	if (png->channels == 2 || png->channels == 4)
		a = v[png->channels - 1] * 255 / max;
	else if (v[0] == png->key[0] && (gray || (v[1] == png->key[1] &&
	    v[2] == png->key[2])))
		a = 0;
	int r = v[0] * 255 / max;
	int g = gray ? r : v[1] * 255 / max;
	int b = gray ? r : v[2] * 255 / max;

	return make_pixel(r, g, b, a);
}

/** Bytes in a row without the byte with a filter. */
static size_t row_size(const png_t *png, uint32_t width)
{
	return ((size_t) width * png->channels * png->depth + 7) / 8;
}

/** Position and distance of pixels in parts of an interlaced picture */
static const uint8_t passes[7][4] = {
	{ 0, 0, 8, 8 }, { 4, 0, 8, 8 }, { 0, 4, 4, 8 }, { 2, 0, 4, 4 },
	{ 0, 2, 2, 4 }, { 1, 0, 2, 2 }, { 0, 1, 1, 2 }
};

/** Go through all parts of the picture.
 *
 * @param png Picture
 * @param data Decompressed data or @c NULL to get only their size
 * @param size Size of the data
 * @param pixels Place to store the picture
 * @return Size of the data of the whole picture
 */
static size_t read_parts(const png_t *png, uint8_t *data, size_t size,
    uint32_t *pixels)
{
	const size_t step = png->channels * png->depth < 8 ? 1 :
	    png->channels * png->depth / 8;
	size_t pos = 0;

	for (int i = 0; i < (png->interlace ? 7 : 1); i++) {
		static const uint8_t whole[4] = { 0, 0, 1, 1 };
		const uint8_t *pass = png->interlace ? passes[i] : whole;

		if (png->width <= pass[0] || png->height <= pass[1])
			continue;
		uint32_t w = (png->width - pass[0] + pass[2] - 1) / pass[2];
		uint32_t h = (png->height - pass[1] + pass[3] - 1) / pass[3];
		size_t bytes = row_size(png, w);
		uint8_t *up = NULL;

		if (data == NULL) {
			pos += (bytes + 1) * h;
			continue;
		}
		for (uint32_t y = 0; y < h; y++) {
			if (size - pos < bytes + 1)
				return pos;
			uint8_t *row = data + pos + 1;
			uint32_t *out = pixels + (size_t) (pass[1] + y *
			    pass[3]) * png->width + pass[0];

			unfilter(row[-1], row, up, bytes, step);
			for (uint32_t x = 0; x < w; x++)
				out[(size_t) x * pass[2]] = get_pixel(png, row,
				    x);
			up = row;
			pos += bytes + 1;
		}
	}
	return pos;
}

static bool read_header(png_t *png, const uint8_t *p, uint32_t len)
{
	static const uint8_t channels[7] = { 1, 0, 3, 1, 2, 0, 4 };

	if (len < 13)
		return false;
	png->width = get_32(p);
	png->height = get_32(p + 4);
	png->depth = p[8];
	png->color = p[9];
	png->interlace = p[12] == 1;
	if (png->width == 0 || png->height == 0 || png->width > 65535 ||
	    png->height > 65535 || png->width * png->height > GFXIMAGE_MAX_PIXELS ||
	    p[10] != 0 || p[11] != 0 || p[12] > 1 || png->color > 6 ||
	    channels[png->color] == 0)
		return false;
	png->channels = channels[png->color];

	switch (png->depth) {
	case 1:
	case 2:
	case 4:
		return png->color == 0 || png->color == 3;
	case 8:
		return true;
	case 16:
		return png->color != 3;
	default:
		return false;
	}
}

/** Read information about transparent colors. */
static void read_transparency(png_t *png, const uint8_t *p, uint32_t len)
{
	if (png->color == 3) {
		for (uint32_t i = 0; i < len && i < 256; i++) {
			uint32_t c = png->palette[i];

			png->palette[i] = make_pixel(c >> 16 & 255,
			    c >> 8 & 255, c & 255, p[i]);
		}
	} else if ((png->color == 0 && len >= 2) ||
	    (png->color == 2 && len >= 6)) {
		for (int i = 0; i < png->channels; i++)
			png->key[i] = p[2 * i] << 8 | p[2 * i + 1];
	}
}

/** Read a picture.
 *
 * @param png Place to store information about the picture
 * @param data The whole file
 * @param size Size of the file
 * @param rpixels Place to store pointer to new pixels
 * @return EOK on success or an error code
 */
static errno_t read_png(png_t *png, const uint8_t *data, size_t size,
    uint32_t **rpixels)
{
	/* Compressed data are in more parts, they have to be joined */
	uint8_t *packed;
	size_t npacked = 0;
	uint32_t *pixels;
	void *raw;
	size_t nraw;
	size_t pos = 8;
	bool header = false;
	errno_t rc;

	packed = malloc(size);
	if (packed == NULL)
		return ENOMEM;

	while (size - pos >= 8) {
		uint32_t len = get_32(data + pos);
		uint32_t type = get_32(data + pos + 4);
		const uint8_t *p = data + pos + 8;
		bool last = false;

		pos += 8;
		if (len > size - pos) {
			/* The file is not complete */
			len = size - pos;
			last = true;
		}

		if (!header) {
			if (type != 0x49484452 || !read_header(png, p, len))
				break;
			header = true;
		} else if (type == 0x504c5445) {	/* PLTE */
			for (uint32_t i = 0; i < 256 && 3 * i + 2 < len; i++) {
				png->palette[i] = make_pixel(p[3 * i],
				    p[3 * i + 1], p[3 * i + 2], 255);
			}
		} else if (type == 0x74524e53) {	/* tRNS */
			read_transparency(png, p, len);
			png->alpha = true;
		} else if (type == 0x70485973 && len >= 9 && p[8] == 1) {
			png->ppm_x = get_32(p);		/* pHYs */
			png->ppm_y = get_32(p + 4);
		} else if (type == 0x49444154) {	/* IDAT */
			memcpy(packed + npacked, p, len);
			npacked += len;
		} else if (type == 0x49454e44) {	/* IEND */
			break;
		}
		pos += len;
		if (last || size - pos < 4)
			break;
		pos += 4;
	}
	if (!header) {
		free(packed);
		return EINVAL;
	}

	/* What was not decoded stays transparent */
	rc = flate_decode(packed, npacked, true, read_parts(png, NULL, 0,
	    NULL) + 1024, &raw, &nraw);
	free(packed);
	if (rc != EOK && raw == NULL)
		return rc == ENOMEM ? ENOMEM : EINVAL;
	pixels = calloc((size_t) png->width * png->height, sizeof(uint32_t));
	if (pixels == NULL) {
		free(raw);
		return ENOMEM;
	}
	(void) read_parts(png, raw, nraw, pixels);
	free(raw);
	*rpixels = pixels;
	return EOK;
}

/** Read a picture in the PNG format. */
errno_t png_decode(const uint8_t *data, size_t size, unsigned frame,
    gfximage_t *image, gfximage_info_t *info)
{
	uint32_t *pixels;
	png_t *png;
	errno_t rc;

	(void) frame;
	png = calloc(1, sizeof(png_t));
	if (png == NULL)
		return ENOMEM;
	for (int i = 0; i < 256; i++)
		png->palette[i] = 0xff000000;
	png->key[0] = -1;
	rc = read_png(png, data, size, &pixels);
	if (rc == EOK) {
		image->width = png->width;
		image->height = png->height;
		image->pixels = pixels;
		info->depth = png->depth * png->channels;
		info->alpha = png->alpha || png->color >= 4;
		/* 1 inch is 0.0254 m */
		info->dpi_x = ((uint64_t) png->ppm_x * 254 + 5000) / 10000;
		info->dpi_y = ((uint64_t) png->ppm_y * 254 + 5000) / 10000;
	}
	free(png);
	return rc;
}

static void put_32(uint8_t *p, uint32_t v)
{
	p[0] = v >> 24;
	p[1] = v >> 16;
	p[2] = v >> 8;
	p[3] = v;
}

/** Add a part of the file, its data are already in place. */
static size_t finish_chunk(uint8_t *p, const char *type, uint32_t len)
{
	uint32_t crc = 0xffffffff;

	put_32(p, len);
	memcpy(p + 4, type, 4);
	for (uint32_t i = 0; i < len + 4; i++) {
		crc ^= p[4 + i];
		for (int j = 0; j < 8; j++)
			crc = crc >> 1 ^ ((crc & 1) != 0 ? 0xedb88320 : 0);
	}
	put_32(p + 8 + len, ~crc);
	return len + 12;
}

/** Write a picture in the PNG format.
 *
 * Every row is stored as differences from the row above.
 */
errno_t png_encode(const gfximage_t *image, void **rdata, size_t *rsize)
{
	static const uint8_t signature[8] = {
		137, 'P', 'N', 'G', 13, 10, 26, 10
	};
	const size_t count = (size_t) image->width * image->height;
	unsigned channels = 3;
	uint8_t *raw, *file, *p;
	void *packed;
	size_t npacked;
	size_t row;
	errno_t rc;

	for (size_t i = 0; i < count && channels == 3; i++) {
		if (image->pixels[i] >> 24 != 255)
			channels = 4;
	}
	row = (size_t) image->width * channels + 1;
	raw = malloc(row * image->height);
	if (raw == NULL)
		return ENOMEM;
	for (int y = 0; y < image->height; y++) {
		const uint32_t *src = image->pixels + (size_t) y * image->width;

		p = raw + y * row;
		*p++ = y > 0 ? 2 : 0;
		for (int x = 0; x < image->width; x++) {
			uint32_t c = src[x];
			uint32_t a = c >> 24;

			for (int shift = 16; shift >= 0; shift -= 8) {
				uint32_t v = c >> shift & 255;

				if (a != 0 && a != 255)
					v = (v * 255 + a / 2) / a;
				*p++ = v > 255 ? 255 : v;
			}
			if (channels == 4)
				*p++ = a;
		}
	}
	for (int y = image->height - 1; y > 0; y--) {
		for (size_t i = 1; i < row; i++)
			raw[y * row + i] -= raw[(y - 1) * row + i];
	}
	rc = flate_encode(raw, row * image->height, true, &packed, &npacked);
	free(raw);
	if (rc != EOK)
		return rc;

	file = malloc(npacked + 8 + 25 + 12 + 12);
	if (file == NULL) {
		free(packed);
		return ENOMEM;
	}
	memcpy(file, signature, 8);
	p = file + 8;
	put_32(p + 8, image->width);
	put_32(p + 12, image->height);
	p[16] = 8;
	p[17] = channels == 4 ? 6 : 2;
	p[18] = 0;
	p[19] = 0;
	p[20] = 0;
	p += finish_chunk(p, "IHDR", 13);
	memcpy(p + 8, packed, npacked);
	free(packed);
	p += finish_chunk(p, "IDAT", npacked);
	p += finish_chunk(p, "IEND", 0);
	*rdata = file;
	*rsize = p - file;
	return EOK;
}

/** @}
 */
