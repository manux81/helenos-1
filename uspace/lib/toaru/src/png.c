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


/** @addtogroup libtoaru
 * @{
 */
/**
 * @file Reader of pictures in the PNG format
 *
 * All kinds of colors and interlacing are supported. Files come also from the
 * Internet, so nothing in them is trusted. What is missing at the end of a file
 * is transparent or black.
 */

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <toaru/graphics.h>

/** Limits of a picture */
#define MAX_PIXELS	(40u * 1000 * 1000)
#define MAX_FILE	(64l * 1024 * 1024)

/** Compressed data in the format DEFLATE */
typedef struct {
	const uint8_t *in;
	size_t in_size;
	size_t in_pos;
	uint8_t *out;
	size_t out_size;
	size_t out_pos;
	uint32_t bits;
	int nbits;
	/** Invalid data or the end of them */
	bool stop;
} inflate_t;

/** Codes sorted by their length */
typedef struct {
	uint16_t counts[16];
	uint16_t symbols[288];
} codes_t;

static uint32_t get_bits(inflate_t *z, int count)
{
	uint32_t value;

	while (z->nbits < count) {
		if (z->in_pos >= z->in_size) {
			z->stop = true;
			return 0;
		}
		z->bits |= (uint32_t) z->in[z->in_pos++] << z->nbits;
		z->nbits += 8;
	}
	value = z->bits & ((1u << count) - 1);
	z->bits >>= count;
	z->nbits -= count;
	return value;
}

/** Prepare codes from their lengths.
 *
 * @return @c false if there are too many of them
 */
static bool codes_init(codes_t *codes, const uint8_t *lengths, int count)
{
	uint16_t next[16];
	int left = 1;

	memset(codes->counts, 0, sizeof(codes->counts));
	for (int i = 0; i < count; i++)
		codes->counts[lengths[i]]++;
	codes->counts[0] = 0;
	next[1] = 0;
	for (int i = 1; i < 16; i++) {
		left = 2 * left - codes->counts[i];
		if (left < 0)
			return false;
		if (i < 15)
			next[i + 1] = next[i] + codes->counts[i];
	}
	for (int i = 0; i < count; i++) {
		if (lengths[i] != 0)
			codes->symbols[next[lengths[i]]++] = i;
	}
	return true;
}

static int get_symbol(inflate_t *z, const codes_t *codes)
{
	int code = 0;
	int first = 0;
	int index = 0;

	for (int len = 1; len < 16; len++) {
		int count = codes->counts[len];

		code |= get_bits(z, 1);
		if (z->stop)
			return -1;
		if (code - first < count)
			return codes->symbols[index + code - first];
		index += count;
		first = (first + count) << 1;
		code <<= 1;
	}
	z->stop = true;
	return -1;
}

/** Decompress a block which uses given codes. */
static void inflate_codes(inflate_t *z, const codes_t *lit, const codes_t *dist)
{
	static const uint16_t len_base[] = { 3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15,
		17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163,
		195, 227, 258 };
	static const uint8_t len_bits[] = { 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1,
		2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0 };
	static const uint16_t dist_base[] = { 1, 2, 3, 4, 5, 7, 9, 13, 17, 25,
		33, 49, 65, 97, 129, 193, 257, 385, 513, 769, 1025, 1537, 2049,
		3073, 4097, 6145, 8193, 12289, 16385, 24577 };

	while (!z->stop) {
		int symbol = get_symbol(z, lit);

		if (symbol < 0 || symbol == 256)
			return;
		if (symbol < 256) {
			if (z->out_pos >= z->out_size) {
				z->stop = true;
				return;
			}
			z->out[z->out_pos++] = symbol;
			continue;
		}

		symbol -= 257;
		if (symbol >= 29)
			break;
		size_t len = len_base[symbol] + get_bits(z, len_bits[symbol]);
		symbol = get_symbol(z, dist);
		if (symbol < 0 || symbol >= 30)
			break;
		size_t back = dist_base[symbol] + get_bits(z, symbol < 4 ? 0 :
		    symbol / 2 - 1);
		if (z->stop || back > z->out_pos)
			break;
		if (len > z->out_size - z->out_pos)
			len = z->out_size - z->out_pos;
		/* Both parts may overlap */
		for (; len > 0; len--, z->out_pos++)
			z->out[z->out_pos] = z->out[z->out_pos - back];
	}
	z->stop = true;
}

/** Read codes from the start of a block. */
static bool read_codes(inflate_t *z, codes_t *lit, codes_t *dist)
{
	static const uint8_t order[] = { 16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4,
		12, 3, 13, 2, 14, 1, 15 };
	uint8_t lengths[320] = { 0 };
	int nlit = get_bits(z, 5) + 257;
	int ndist = get_bits(z, 5) + 1;
	int ncode = get_bits(z, 4) + 4;
	int i;

	if (nlit > 286 || ndist > 30)
		return false;
	for (i = 0; i < ncode; i++)
		lengths[order[i]] = get_bits(z, 3);
	if (z->stop || !codes_init(lit, lengths, 19))
		return false;

	memset(lengths, 0, 19);
	for (i = 0; i < nlit + ndist;) {
		int symbol = get_symbol(z, lit);
		uint8_t value = 0;
		int repeat = 1;

		if (symbol < 0)
			return false;
		if (symbol < 16) {
			value = symbol;
		} else if (symbol == 16) {
			if (i == 0)
				return false;
			value = lengths[i - 1];
			repeat = 3 + get_bits(z, 2);
		} else if (symbol == 17) {
			repeat = 3 + get_bits(z, 3);
		} else {
			repeat = 11 + get_bits(z, 7);
		}
		if (z->stop || i + repeat > nlit + ndist)
			return false;
		while (repeat-- > 0)
			lengths[i++] = value;
	}
	return codes_init(lit, lengths, nlit) &&
	    codes_init(dist, lengths + nlit, ndist);
}

/** Decompress everything that is possible. */
static void inflate(inflate_t *z)
{
	codes_t lit;
	codes_t dist;
	bool last = false;

	while (!last && !z->stop) {
		uint8_t lengths[288];
		size_t len;

		last = get_bits(z, 1);
		switch (get_bits(z, 2)) {
		case 0:
			z->bits = 0;
			z->nbits = 0;
			if (z->in_size - z->in_pos < 4)
				return;
			len = z->in[z->in_pos] | z->in[z->in_pos + 1] << 8;
			z->in_pos += 4;
			if (len > z->in_size - z->in_pos)
				len = z->in_size - z->in_pos;
			if (len > z->out_size - z->out_pos)
				len = z->out_size - z->out_pos;
			memcpy(z->out + z->out_pos, z->in + z->in_pos, len);
			z->in_pos += len;
			z->out_pos += len;
			break;
		case 1:
			for (int i = 0; i < 288; i++)
				lengths[i] = i < 144 ? 8 : i < 256 ? 9 : i < 280 ?
				    7 : 8;
			(void) codes_init(&lit, lengths, 288);
			memset(lengths, 5, 30);
			(void) codes_init(&dist, lengths, 30);
			inflate_codes(z, &lit, &dist);
			break;
		case 2:
			if (!read_codes(z, &lit, &dist))
				return;
			inflate_codes(z, &lit, &dist);
			break;
		default:
			return;
		}
	}
}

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
	int v[4];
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

	return premultiply(rgba(r, g, b, a));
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
	    png->height > 65535 || png->width * png->height > MAX_PIXELS ||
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

			png->palette[i] = premultiply(rgba(_RED(c), _GRE(c),
			    _BLU(c), p[i]));
		}
	} else if ((png->color == 0 && len >= 2) ||
	    (png->color == 2 && len >= 6)) {
		for (int i = 0; i < png->channels; i++)
			png->key[i] = p[2 * i] << 8 | p[2 * i + 1];
	}
}

/** Read a picture.
 *
 * Compressed data are in more parts, they are joined in the place of the file.
 *
 * @param png Place to store information about the picture
 * @param data The whole file, it is changed
 * @param size Size of the file
 * @return New pixels or @c NULL
 */
static uint32_t *read_png(png_t *png, uint8_t *data, size_t size)
{
	inflate_t z = { .in = data };
	uint32_t *pixels;
	size_t pos = 8;
	bool header = false;

	while (size - pos >= 8) {
		uint32_t len = get_32(data + pos);
		uint32_t type = get_32(data + pos + 4);
		uint8_t *p = data + pos + 8;
		bool last = false;

		pos += 8;
		if (len > size - pos) {
			/* The file is not complete */
			len = size - pos;
			last = true;
		}

		if (!header) {
			if (type != 0x49484452 || !read_header(png, p, len))
				return NULL;
			header = true;
		} else if (type == 0x504c5445) {	/* PLTE */
			for (uint32_t i = 0; i < 256 && 3 * i + 2 < len; i++) {
				png->palette[i] = rgb(p[3 * i], p[3 * i + 1],
				    p[3 * i + 2]);
			}
		} else if (type == 0x74524e53) {	/* tRNS */
			read_transparency(png, p, len);
		} else if (type == 0x49444154) {	/* IDAT */
			memmove(data + z.in_size, p, len);
			z.in_size += len;
		} else if (type == 0x49454e44) {	/* IEND */
			break;
		}
		pos += len;
		if (last || size - pos < 4)
			break;
		pos += 4;
	}

	/* Two bytes of the header of zlib */
	if (z.in_size < 3 || (data[0] & 15) != 8 || (data[1] & 32) != 0)
		return NULL;
	z.in_pos = 2;
	z.out_size = read_parts(png, NULL, 0, NULL);
	z.out = malloc(z.out_size);
	pixels = calloc((size_t) png->width * png->height, sizeof(uint32_t));
	if (z.out == NULL || pixels == NULL) {
		free(z.out);
		free(pixels);
		return NULL;
	}
	inflate(&z);
	(void) read_parts(png, z.out, z.out_pos, pixels);
	free(z.out);
	return pixels;
}

int check_sprite_png(FILE *f)
{
	static const uint8_t signature[8] = { 137, 'P', 'N', 'G', 13, 10, 26,
		10 };

	for (int i = 0; i < 8; i++) {
		if (fgetc(f) != signature[i])
			return 0;
	}
	return 1;
}

/** Load a picture.
 *
 * @param sprite Place to store the picture
 * @param f File
 * @return Zero on success
 */
int load_sprite_png(sprite_t *sprite, FILE *f)
{
	uint32_t *pixels = NULL;
	uint8_t *data;
	png_t *png;
	long size;

	if (fseek(f, 0, SEEK_END) != 0 || (size = ftell(f)) < 8 ||
	    size > MAX_FILE || fseek(f, 0, SEEK_SET) != 0)
		return 1;
	data = malloc(size);
	png = calloc(1, sizeof(png_t));
	if (data != NULL && png != NULL &&
	    fread(data, 1, size, f) == (size_t) size) {
		for (int i = 0; i < 256; i++)
			png->palette[i] = 0xff000000;
		png->key[0] = -1;
		pixels = read_png(png, data, size);
	}
	if (pixels != NULL) {
		memset(sprite, 0, sizeof(*sprite));
		sprite->width = png->width;
		sprite->height = png->height;
		sprite->bitmap = pixels;
		sprite->alpha = ALPHA_EMBEDDED;
	}
	free(png);
	free(data);
	return pixels != NULL ? 0 : 1;
}

/** @}
 */
