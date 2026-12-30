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
 * @file Reader of pictures in the JPEG format
 *
 * Baseline and progressive pictures with Huffman coding and 8 bits per sample,
 * with any subsampling, in gray, YCbCr, RGB, CMYK and YCCK. Files come also from
 * the Internet, so nothing in them is trusted. What is missing at the end of a
 * file is gray.
 */

#include <errno.h>
#include <mem.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include "../private/formats.h"

enum {
	max_components = 4,
	/** Bits decoded by one look to a table */
	look_bits = 9,
	max_scans = 500
};

/** Huffman table */
typedef struct {
	bool valid;
	/** Length and value of codes which start with these bits, or zero */
	uint16_t look[1 << look_bits];
	/** First code of each length which is too long, aligned to 16 bits */
	uint32_t limit[18];
	/** Index of the value of the first code minus the code */
	int offset[17];
	uint8_t values[256];
} huffman_t;

/** Component of the picture, like brightness */
typedef struct {
	uint8_t id;
	uint8_t h;
	uint8_t v;
	uint8_t quant;
	/** Tables of the current scan */
	const huffman_t *dc;
	const huffman_t *ac;
	/** Last DC coefficient */
	int pred;
	/** Allocated blocks */
	int width;
	int height;
	int16_t *coefs;
	/** Decoded samples, 8 * width in a row */
	uint8_t *samples;
} component_t;

typedef struct {
	const uint8_t *data;
	size_t size;
	size_t pos;

	int width;
	int height;
	/** Samples made from a block in each direction: 1, 2, 4 or 8 */
	int block;
	bool progressive;
	component_t comps[max_components];
	int ncomps;
	int hmax;
	int vmax;
	uint16_t quant[4][64];
	huffman_t dc[4];
	huffman_t ac[4];
	int restart;
	/** Transformation of colors from the Adobe header or -1 */
	int adobe;
	/** Pixels per inch or zero */
	unsigned dpi_x;
	unsigned dpi_y;
	/** Position of the first row and column from the Exif header */
	int orientation;

	/** Bits which were read, but not used yet */
	uint32_t bits;
	int nbits;
	/** Blocks without any other coefficients in a progressive scan */
	int eobrun;
	/** Parameters of the scan */
	int first;
	int last;
	int high;
	int low;
} jpeg_t;

/** Position in a block for the order of coefficients in the file */
static const uint8_t order[64] = {
	0, 1, 8, 16, 9, 2, 3, 10, 17, 24, 32, 25, 18, 11, 4, 5,
	12, 19, 26, 33, 40, 48, 41, 34, 27, 20, 13, 6, 7, 14, 21, 28,
	35, 42, 49, 56, 57, 50, 43, 36, 29, 22, 15, 23, 30, 37, 44, 51,
	58, 59, 52, 45, 38, 31, 39, 46, 53, 60, 61, 54, 47, 55, 62, 63
};

/** Get more bits.
 *
 * There are zeros after a marker or after the end of the file.
 */
static void fill_bits(jpeg_t *jpeg)
{
	while (jpeg->nbits <= 24) {
		uint32_t byte = 0;

		if (jpeg->pos < jpeg->size) {
			byte = jpeg->data[jpeg->pos];
			if (byte != 0xff) {
				jpeg->pos++;
			} else if (jpeg->pos + 1 < jpeg->size &&
			    jpeg->data[jpeg->pos + 1] == 0) {
				jpeg->pos += 2;
			} else {
				byte = 0;
			}
		}
		jpeg->bits |= byte << (24 - jpeg->nbits);
		jpeg->nbits += 8;
	}
}

static int get_bits(jpeg_t *jpeg, int count)
{
	uint32_t value;

	if (count == 0)
		return 0;
	if (jpeg->nbits < count)
		fill_bits(jpeg);
	value = jpeg->bits >> (32 - count);
	jpeg->bits <<= count;
	jpeg->nbits -= count;
	return value;
}

/** Get a signed number, small values of the bits mean negative ones. */
static int get_signed(jpeg_t *jpeg, int count)
{
	int value = get_bits(jpeg, count);

	if (count > 0 && value < 1 << (count - 1))
		value -= (1 << count) - 1;
	return value;
}

/** Decode a value using a Huffman table, zero if the code is not valid. */
static int get_code(jpeg_t *jpeg, const huffman_t *table)
{
	uint32_t top;
	uint16_t look;
	int len;

	if (jpeg->nbits < 16)
		fill_bits(jpeg);
	look = table->look[jpeg->bits >> (32 - look_bits)];
	if (look != 0) {
		len = look >> 8;
		jpeg->bits <<= len;
		jpeg->nbits -= len;
		return look & 0xff;
	}

	top = jpeg->bits >> 16;
	for (len = look_bits + 1; len <= 16 && top >= table->limit[len]; len++)
		;
	if (len > 16) {
		jpeg->bits <<= 16;
		jpeg->nbits -= 16;
		return 0;
	}
	top >>= 16 - len;
	jpeg->bits <<= len;
	jpeg->nbits -= len;
	return table->values[(top + table->offset[len]) & 0xff];
}

/** Prepare a Huffman table.
 *
 * @param table Table
 * @param counts Numbers of codes with lengths from 1 to 16
 * @param values Values of all codes
 * @param total Number of codes
 * @return @c false if there are too many codes
 */
static bool huffman_init(huffman_t *table, const uint8_t *counts,
    const uint8_t *values, int total)
{
	uint32_t code = 0;
	int index = 0;

	memset(table, 0, sizeof(*table));
	memcpy(table->values, values, total);
	for (int len = 1; len <= 16; len++) {
		int count = counts[len - 1];

		if (code + count > 1u << len)
			return false;
		table->offset[len] = index - (int) code;
		for (int i = 0; len <= look_bits && i < count; i++) {
			uint32_t first = (code + i) << (look_bits - len);

			for (uint32_t k = 0; k < 1u << (look_bits - len); k++) {
				table->look[first + k] = len << 8 |
				    values[index + i];
			}
		}
		index += count;
		code += count;
		table->limit[len] = code << (16 - len);
		code <<= 1;
	}
	table->valid = true;
	return true;
}

/** Decode a block of a picture which is not progressive. */
static void decode_block(jpeg_t *jpeg, component_t *comp, int16_t *block)
{
	int size = get_code(jpeg, comp->dc) & 15;

	comp->pred = (int16_t) (comp->pred + get_signed(jpeg, size));
	block[0] = comp->pred;
	for (int i = 1; i < 64; i++) {
		int code = get_code(jpeg, comp->ac);

		size = code & 15;
		if (size == 0) {
			if (code != 0xf0)
				break;
			i += 15;
			continue;
		}
		i += code >> 4;
		int value = get_signed(jpeg, size);
		if (i < 64)
			block[order[i]] = value;
	}
}

/** Decode DC coefficient of a progressive picture or make it more precise. */
static void decode_dc(jpeg_t *jpeg, component_t *comp, int16_t *block)
{
	if (jpeg->high == 0) {
		int size = get_code(jpeg, comp->dc) & 15;

		comp->pred = (int16_t) (comp->pred + get_signed(jpeg, size));
		block[0] = comp->pred * (1 << jpeg->low);
	} else if (get_bits(jpeg, 1)) {
		block[0] |= 1 << jpeg->low;
	}
}

/** Decode some AC coefficients of a progressive picture. */
static void decode_ac(jpeg_t *jpeg, component_t *comp, int16_t *block)
{
	if (jpeg->eobrun > 0) {
		jpeg->eobrun--;
		return;
	}
	for (int i = jpeg->first; i <= jpeg->last; i++) {
		int code = get_code(jpeg, comp->ac);
		int run = code >> 4;
		int size = code & 15;

		if (size == 0 && run < 15) {
			jpeg->eobrun = (1 << run) - 1 + get_bits(jpeg, run);
			break;
		}
		i += run;
		if (size > 0) {
			int value = get_signed(jpeg, size);

			if (i <= jpeg->last)
				block[order[i]] = value * (1 << jpeg->low);
		}
	}
}

/** Add one more bit to a coefficient which is not zero. */
static void refine(jpeg_t *jpeg, int16_t *coef)
{
	int bit = 1 << jpeg->low;

	if (get_bits(jpeg, 1) && (*coef & bit) == 0)
		*coef += *coef > 0 ? bit : -bit;
}

/** Make AC coefficients of a progressive picture more precise. */
static void refine_ac(jpeg_t *jpeg, component_t *comp, int16_t *block)
{
	int i = jpeg->first;

	while (jpeg->eobrun == 0 && i <= jpeg->last) {
		int code = get_code(jpeg, comp->ac);
		int run = code >> 4;
		int value = 0;

		if ((code & 15) != 0) {
			value = get_bits(jpeg, 1) ? 1 << jpeg->low :
			    -(1 << jpeg->low);
		} else if (run < 15) {
			jpeg->eobrun = (1 << run) + get_bits(jpeg, run);
			break;
		}

		/* The run counts only coefficients which are still zero */
		for (; i <= jpeg->last; i++) {
			int16_t *coef = &block[order[i]];

			if (*coef != 0) {
				refine(jpeg, coef);
			} else if (run-- == 0) {
				*coef = value;
				i++;
				break;
			}
		}
	}

	if (jpeg->eobrun > 0) {
		for (; i <= jpeg->last; i++) {
			if (block[order[i]] != 0)
				refine(jpeg, &block[order[i]]);
		}
		jpeg->eobrun--;
	}
}

static void decode_any(jpeg_t *jpeg, component_t *comp, int x, int y)
{
	int16_t *block;

	if (x >= comp->width || y >= comp->height)
		return;
	block = comp->coefs + ((size_t) y * comp->width + x) * 64;
	if (!jpeg->progressive)
		decode_block(jpeg, comp, block);
	else if (jpeg->first == 0)
		decode_dc(jpeg, comp, block);
	else if (jpeg->high == 0)
		decode_ac(jpeg, comp, block);
	else
		refine_ac(jpeg, comp, block);
}

/** Find the next marker, skip data before it.
 *
 * @return Marker or zero at the end of the file
 */
static int next_marker(jpeg_t *jpeg)
{
	while (jpeg->pos + 1 < jpeg->size) {
		int c = jpeg->data[jpeg->pos + 1];

		if (jpeg->data[jpeg->pos] == 0xff && c != 0 && c != 0xff) {
			jpeg->pos += 2;
			return c;
		}
		jpeg->pos++;
	}
	jpeg->pos = jpeg->size;
	return 0;
}

static int round_up(int a, int b)
{
	return (a + b - 1) / b;
}

/** Decode data of a scan.
 *
 * @param jpeg Picture
 * @param comps Components in the scan
 * @param count Number of them
 */
static void decode_scan(jpeg_t *jpeg, component_t **comps, int count)
{
	int across;
	int down;
	int left = jpeg->restart;

	if (count == 1) {
		/* Only blocks which are really in the picture */
		across = round_up(jpeg->width * comps[0]->h, jpeg->hmax * 8);
		down = round_up(jpeg->height * comps[0]->v, jpeg->vmax * 8);
	} else {
		across = round_up(jpeg->width, jpeg->hmax * 8);
		down = round_up(jpeg->height, jpeg->vmax * 8);
	}

	jpeg->bits = 0;
	jpeg->nbits = 0;
	jpeg->eobrun = 0;
	for (int i = 0; i < count; i++)
		comps[i]->pred = 0;

	for (int y = 0; y < down; y++) {
		for (int x = 0; x < across; x++) {
			if (jpeg->restart > 0 && left-- == 0) {
				size_t pos = jpeg->pos;
				int marker = next_marker(jpeg);

				if (marker < 0xd0 || marker > 0xd7) {
					jpeg->pos = pos;
					return;
				}
				left = jpeg->restart - 1;
				jpeg->bits = 0;
				jpeg->nbits = 0;
				jpeg->eobrun = 0;
				for (int i = 0; i < count; i++)
					comps[i]->pred = 0;
			}

			/* Nothing but zeros would follow */
			if (jpeg->pos >= jpeg->size && jpeg->nbits == 0)
				return;

			if (count == 1) {
				decode_any(jpeg, comps[0], x, y);
				continue;
			}
			for (int i = 0; i < count; i++) {
				component_t *c = comps[i];

				for (int v = 0; v < c->v; v++) {
					for (int h = 0; h < c->h; h++) {
						decode_any(jpeg, c, x * c->h +
						    h, y * c->v + v);
					}
				}
			}
		}
	}
}

/** Read header of a frame, it has size and components of the picture. */
static bool read_frame(jpeg_t *jpeg, const uint8_t *p, size_t len)
{
	int across;
	int down;

	if (jpeg->ncomps != 0 || len < 6 || p[0] != 8)
		return false;
	jpeg->height = p[1] << 8 | p[2];
	jpeg->width = p[3] << 8 | p[4];
	if (jpeg->width == 0 || jpeg->height == 0 ||
	    (uint32_t) jpeg->width * jpeg->height > GFXIMAGE_MAX_PIXELS)
		return false;
	int count = p[5];
	if ((count != 1 && count != 3 && count != 4) ||
	    len < 6 + 3 * (size_t) count)
		return false;

	for (int i = 0; i < count; i++) {
		component_t *c = &jpeg->comps[i];

		c->id = p[6 + 3 * i];
		c->h = p[7 + 3 * i] >> 4;
		c->v = p[7 + 3 * i] & 15;
		c->quant = p[8 + 3 * i];
		if (c->h < 1 || c->h > 4 || c->v < 1 || c->v > 4 ||
		    c->quant > 3)
			return false;
		/* It has no meaning for the only one */
		if (count == 1)
			c->h = c->v = 1;
		if (c->h > jpeg->hmax)
			jpeg->hmax = c->h;
		if (c->v > jpeg->vmax)
			jpeg->vmax = c->v;
	}

	across = round_up(jpeg->width, jpeg->hmax * 8);
	down = round_up(jpeg->height, jpeg->vmax * 8);
	jpeg->ncomps = count;
	for (int i = 0; i < count; i++) {
		component_t *c = &jpeg->comps[i];

		c->width = across * c->h;
		c->height = down * c->v;
		c->coefs = calloc((size_t) c->width * c->height,
		    64 * sizeof(int16_t));
		if (c->coefs == NULL)
			return false;
	}
	return true;
}

/** Read header of a scan and decode it. */
static bool read_scan(jpeg_t *jpeg, const uint8_t *p, size_t len)
{
	component_t *comps[max_components];
	int blocks = 0;
	int count;

	if (jpeg->ncomps == 0 || len < 1)
		return false;
	count = p[0];
	if (count < 1 || count > jpeg->ncomps || len < 4 + 2 * (size_t) count)
		return false;
	jpeg->first = p[1 + 2 * count];
	jpeg->last = p[2 + 2 * count];
	jpeg->high = p[3 + 2 * count] >> 4;
	jpeg->low = p[3 + 2 * count] & 15;
	if (jpeg->progressive && (jpeg->first > jpeg->last || jpeg->last > 63 ||
	    jpeg->low > 13 || (jpeg->first == 0 && jpeg->last != 0) ||
	    (jpeg->first > 0 && count != 1)))
		return false;

	for (int i = 0; i < count; i++) {
		int tables = p[2 + 2 * i];
		component_t *c = NULL;

		for (int k = 0; k < jpeg->ncomps; k++) {
			if (jpeg->comps[k].id == p[1 + 2 * i])
				c = &jpeg->comps[k];
		}
		if (c == NULL || (tables >> 4) > 3 || (tables & 15) > 3)
			return false;
		c->dc = &jpeg->dc[tables >> 4];
		c->ac = &jpeg->ac[tables & 15];
		if ((!jpeg->progressive || (jpeg->first == 0 &&
		    jpeg->high == 0)) && !c->dc->valid)
			return false;
		if ((!jpeg->progressive || jpeg->first > 0) && !c->ac->valid)
			return false;
		comps[i] = c;
		blocks += c->h * c->v;
	}
	if (count > 1 && blocks > 10)
		return false;

	decode_scan(jpeg, comps, count);
	return true;
}

static bool read_quant(jpeg_t *jpeg, const uint8_t *p, size_t len)
{
	while (len > 0) {
		int wide = p[0] >> 4;
		int id = p[0] & 15;
		size_t size = wide ? 129 : 65;

		if (wide > 1 || id > 3 || len < size)
			return false;
		for (int i = 0; i < 64; i++) {
			jpeg->quant[id][order[i]] = wide ?
			    p[1 + 2 * i] << 8 | p[2 + 2 * i] : p[1 + i];
		}
		p += size;
		len -= size;
	}
	return true;
}

static bool read_huffman(jpeg_t *jpeg, const uint8_t *p, size_t len)
{
	while (len > 0) {
		int total = 0;

		if (len < 17 || (p[0] >> 4) > 1 || (p[0] & 15) > 3)
			return false;
		for (int i = 1; i <= 16; i++)
			total += p[i];
		if (total > 256 || len < 17 + (size_t) total)
			return false;
		if (!huffman_init(p[0] >> 4 ? &jpeg->ac[p[0] & 15] :
		    &jpeg->dc[p[0] & 15], p + 1, p + 17, total))
			return false;
		p += 17 + total;
		len -= 17 + total;
	}
	return true;
}

/** Find out how the camera was turned. */
static void read_exif(jpeg_t *jpeg, const uint8_t *p, size_t size)
{
	const bool big = p[0] == 'M';
	size_t pos;
	unsigned count;

#define EXIF16(o)	(big ? p[o] << 8 | p[(o) + 1] : (int) le16(p + (o)))
	if ((p[0] != 'M' && p[0] != 'I') || p[0] != p[1])
		return;
	pos = big ? (size_t) p[4] << 24 | p[5] << 16 | p[6] << 8 | p[7] :
	    le32(p + 4);
	if (pos > size || size - pos < 2)
		return;
	count = EXIF16(pos);
	pos += 2;
	for (; count > 0 && size - pos >= 12; count--, pos += 12) {
		if (EXIF16(pos) == 0x112) {
			jpeg->orientation = EXIF16(pos + 8);
			return;
		}
	}
#undef EXIF16
}

/** Read the whole file up to its end or to an error.
 *
 * @return @c true if there is something to show
 */
static bool read_all(jpeg_t *jpeg)
{
	int scans = 0;
	int marker;

	while ((marker = next_marker(jpeg)) != 0 && marker != 0xd9) {
		const uint8_t *p;
		size_t len;
		bool ok = true;

		/* These have no data */
		if (marker == 0x01 || (marker >= 0xd0 && marker <= 0xd8))
			continue;
		if (jpeg->size - jpeg->pos < 2)
			break;
		p = jpeg->data + jpeg->pos;
		len = p[0] << 8 | p[1];
		if (len < 2 || len > jpeg->size - jpeg->pos)
			break;
		jpeg->pos += len;
		p += 2;
		len -= 2;

		switch (marker) {
		case 0xc0:
		case 0xc1:
		case 0xc2:
			jpeg->progressive = marker == 0xc2;
			if (!read_frame(jpeg, p, len))
				return false;
			break;
		case 0xc4:
			ok = read_huffman(jpeg, p, len);
			break;
		case 0xda:
			ok = ++scans <= max_scans && read_scan(jpeg, p, len);
			if (!ok)
				scans--;
			break;
		case 0xdb:
			ok = read_quant(jpeg, p, len);
			break;
		case 0xdd:
			ok = len >= 2;
			if (ok)
				jpeg->restart = p[0] << 8 | p[1];
			break;
		case 0xe0:
			if (len >= 12 && memcmp(p, "JFIF", 5) == 0 &&
			    p[7] != 0) {
				jpeg->dpi_x = p[8] << 8 | p[9];
				jpeg->dpi_y = p[10] << 8 | p[11];
				if (p[7] == 2) {
					/* Pixels per cm */
					jpeg->dpi_x = jpeg->dpi_x * 254 / 100;
					jpeg->dpi_y = jpeg->dpi_y * 254 / 100;
				}
			}
			break;
		case 0xe1:
			if (len >= 14 && memcmp(p, "Exif", 5) == 0)
				read_exif(jpeg, p + 6, len - 6);
			break;
		case 0xee:
			if (len >= 12 && memcmp(p, "Adobe", 5) == 0)
				jpeg->adobe = p[11];
			break;
		default:
			/* Lossless, arithmetic coding and so on */
			if (marker > 0xc2 && marker < 0xd0 && marker != 0xc8 &&
			    marker != 0xcc)
				return false;
			break;
		}
		if (!ok)
			break;
	}
	return scans > 0;
}

static inline uint8_t clamp(int value)
{
	return value < 0 ? 0 : value > 255 ? 255 : value;
}

/** Numbers cos(k * pi / 16) / 2 with 13 bits after the point */
enum {
	c1 = 4017,
	c2 = 3784,
	c3 = 3406,
	c4 = 2896,
	c5 = 2276,
	c6 = 1567,
	c7 = 799
};

/** Transform 8 coefficients to samples.
 */
static inline void transform(const int *in, int step, int *out, int out_step,
    int shift)
{
	const int round = 1 << (shift - 1);
	int s0 = in[0] * c4 + round;
	int s4 = in[4 * step] * c4;
	int a = in[2 * step] * c2 + in[6 * step] * c6;
	int b = in[2 * step] * c6 - in[6 * step] * c2;
	int even[4] = { s0 + s4 + a, s0 - s4 + b, s0 - s4 - b, s0 + s4 - a };
	int x1 = in[step], x3 = in[3 * step], x5 = in[5 * step],
	    x7 = in[7 * step];
	int odd[4] = {
		x1 * c1 + x3 * c3 + x5 * c5 + x7 * c7,
		x1 * c3 - x3 * c7 - x5 * c1 - x7 * c5,
		x1 * c5 - x3 * c1 + x5 * c7 + x7 * c3,
		x1 * c7 - x3 * c5 + x5 * c3 - x7 * c1
	};

	for (int i = 0; i < 4; i++) {
		out[i * out_step] = (even[i] + odd[i]) >> shift;
		out[(7 - i) * out_step] = (even[i] - odd[i]) >> shift;
	}
}

/** Transform a block to fewer samples, only slow changes are needed.
 *
 * @param in Coefficients, the first @a n in each direction are used
 * @param n Samples in each direction: 1, 2 or 4
 */
static void transform_small(const int *in, int n, uint8_t *dest, size_t stride)
{
	/* cos((2 * x + 1) * u * pi / (2 * n)) / 2 with 13 bits */
	static const int two[2][2] = { { c4, c4 }, { c4, -c4 } };
	static const int four[4][4] = {
		{ c4, c2, c4, c6 }, { c4, c6, -c4, -c2 },
		{ c4, -c6, -c4, c2 }, { c4, -c2, c4, -c6 }
	};
	int half[4][4];

	if (n == 1) {
		dest[0] = clamp(((in[0] + 4) >> 3) + 128);
		return;
	}
	for (int y = 0; y < n; y++) {
		for (int u = 0; u < n; u++) {
			int sum = 0;

			for (int v = 0; v < n; v++)
				sum += in[v * 8 + u] * (n == 2 ? two[y][v] :
				    four[y][v]);
			half[y][u] = sum >> 10;
		}
	}
	for (int y = 0; y < n; y++) {
		for (int x = 0; x < n; x++) {
			int sum = 1 << 15;

			for (int u = 0; u < n; u++)
				sum += half[y][u] * (n == 2 ? two[x][u] :
				    four[x][u]);
			dest[y * stride + x] = clamp((sum >> 16) + 128);
		}
	}
}

/** Compute samples of a component from its coefficients. */
static bool make_samples(jpeg_t *jpeg, component_t *comp)
{
	const uint16_t *quant = jpeg->quant[comp->quant];
	const int n = jpeg->block;
	size_t stride = (size_t) comp->width * n;

	comp->samples = malloc(stride * comp->height * n);
	if (comp->samples == NULL)
		return false;

	for (int by = 0; by < comp->height; by++) {
		for (int bx = 0; bx < comp->width; bx++) {
			const int16_t *block = comp->coefs +
			    ((size_t) by * comp->width + bx) * 64;
			uint8_t *dest = comp->samples + by * n * stride +
			    bx * n;
			int in[64];
			int half[64];
			int out[64];
			int any = 0;

			for (int i = 0; i < 64; i++) {
				/* More is not possible in a valid picture */
				int v = block[i] * quant[i];

				in[i] = v > 2047 ? 2047 : v < -2048 ?
				    -2048 : v;
				if (i > 0)
					any |= v;
			}
			if (n < 8) {
				transform_small(in, n, dest, stride);
				continue;
			}
			if (any == 0) {
				uint8_t v = clamp(((in[0] + 4) >> 3) + 128);

				for (int y = 0; y < 8; y++)
					memset(dest + y * stride, v, 8);
				continue;
			}
			/* Three more bits are kept between both steps */
			for (int x = 0; x < 8; x++)
				transform(in + x, 8, half + x, 8, 10);
			for (int y = 0; y < 8; y++) {
				transform(half + y * 8, 1, out + y * 8, 1, 16);
				for (int x = 0; x < 8; x++) {
					dest[y * stride + x] =
					    clamp(out[y * 8 + x] + 128);
				}
			}
		}
	}
	free(comp->coefs);
	comp->coefs = NULL;
	return true;
}

/** Get a row of a component in the size of the picture.
 *
 * @param jpeg Picture
 * @param comp Component
 * @param y Row of the picture
 * @param row Place for the samples
 */
static void get_row(jpeg_t *jpeg, const component_t *comp, int y, uint8_t *row)
{
	const size_t stride = (size_t) comp->width * jpeg->block;
	/* Size without the rest of blocks */
	const int w = round_up(jpeg->width * comp->h, jpeg->hmax);
	const int h = round_up(jpeg->height * comp->v, jpeg->vmax);

	if (comp->h == jpeg->hmax && comp->v == jpeg->vmax) {
		memcpy(row, comp->samples + y * stride, jpeg->width);
		return;
	}

	/* Position between centers of samples, with 8 bits after the point */
	int sy = ((2 * y + 1) * comp->v * 128) / jpeg->vmax - 128;
	if (sy < 0)
		sy = 0;
	int y0 = sy >> 8 < h ? sy >> 8 : h - 1;
	int y1 = y0 + 1 < h ? y0 + 1 : y0;
	int fy = sy & 255;
	const uint8_t *a = comp->samples + y0 * stride;
	const uint8_t *b = comp->samples + y1 * stride;

	for (int x = 0; x < jpeg->width; x++) {
		int sx = ((2 * x + 1) * comp->h * 128) / jpeg->hmax - 128;

		if (sx < 0)
			sx = 0;
		int x0 = sx >> 8 < w ? sx >> 8 : w - 1;
		int x1 = x0 + 1 < w ? x0 + 1 : x0;
		int fx = sx & 255;
		int top = a[x0] * (256 - fx) + a[x1] * fx;
		int bottom = b[x0] * (256 - fx) + b[x1] * fx;

		row[x] = (top * (256 - fy) + bottom * fy + 32768) >> 16;
	}
}

/** Convert samples to colors. */
static bool make_pixels(jpeg_t *jpeg, uint32_t *pixels)
{
	const int w = jpeg->width;
	uint8_t *rows = malloc((size_t) w * max_components);
	const uint8_t *s[max_components];
	bool rgb = jpeg->ncomps == 3 && (jpeg->adobe == 0 ||
	    (jpeg->adobe < 0 && jpeg->comps[0].id == 'R' &&
	    jpeg->comps[1].id == 'G' && jpeg->comps[2].id == 'B'));
	bool cmyk = jpeg->ncomps == 4 && jpeg->adobe != 2;

	if (rows == NULL)
		return false;
	for (int i = 0; i < max_components; i++)
		s[i] = rows + (size_t) i * w;

	for (int y = 0; y < jpeg->height; y++) {
		uint32_t *out = pixels + (size_t) y * w;

		for (int i = 0; i < jpeg->ncomps; i++)
			get_row(jpeg, &jpeg->comps[i], y, rows + (size_t) i * w);
		for (int x = 0; x < w; x++) {
			int r = s[0][x];
			int g = r;
			int b = r;

			if (rgb || cmyk) {
				g = s[1][x];
				b = s[2][x];
			} else if (jpeg->ncomps >= 3) {
				int cb = s[1][x] - 128;
				int cr = s[2][x] - 128;
				int l = r * 65536 + 32768;

				r = clamp((l + 91881 * cr) >> 16);
				g = clamp((l - 22554 * cb - 46802 * cr) >> 16);
				b = clamp((l + 116130 * cb) >> 16);
			}
			if (jpeg->ncomps == 4) {
				/* Programs store inverted colors */
				int k = s[3][x];

				if (!cmyk) {
					r = 255 - r;
					g = 255 - g;
					b = 255 - b;
				}
				r = (r * k + 127) / 255;
				g = (g * k + 127) / 255;
				b = (b * k + 127) / 255;
			}
			out[x] = 0xff000000 | r << 16 | g << 8 | b;
		}
	}
	free(rows);
	return true;
}

/** Convert samples to interleaved bytes, colors are RGB, CMYK or gray. */
static bool make_raw(jpeg_t *jpeg, bool ycc, uint8_t *out)
{
	const int w = jpeg->width;
	const int n = jpeg->ncomps;
	uint8_t *rows = malloc((size_t) w * max_components);

	if (rows == NULL)
		return false;
	for (int y = 0; y < jpeg->height; y++) {
		for (int i = 0; i < n; i++)
			get_row(jpeg, &jpeg->comps[i], y, rows + (size_t) i * w);
		for (int x = 0; x < w; x++, out += n) {
			for (int i = 0; i < n; i++)
				out[i] = rows[(size_t) i * w + x];
			if (ycc && n >= 3) {
				int l = out[0] * 65536 + 32768;
				int cb = out[1] - 128;
				int cr = out[2] - 128;

				out[0] = clamp((l + 91881 * cr) >> 16);
				out[1] = clamp((l - 22554 * cb - 46802 * cr) >>
				    16);
				out[2] = clamp((l + 116130 * cb) >> 16);
				if (n == 4) {
					for (int i = 0; i < 3; i++)
						out[i] = 255 - out[i];
				}
			}
		}
	}
	free(rows);
	return true;
}

static void jpeg_destroy(jpeg_t *jpeg)
{
	for (int i = 0; i < max_components; i++) {
		free(jpeg->comps[i].coefs);
		free(jpeg->comps[i].samples);
	}
	free(jpeg);
}

/** Decode everything except for colors.
 *
 * @param width Width that is enough or zero for the full size
 * @param height Height that is enough
 */
static errno_t jpeg_create(const uint8_t *data, size_t size, int width,
    int height, jpeg_t **rjpeg)
{
	jpeg_t *jpeg = calloc(1, sizeof(jpeg_t));
	bool ok;

	if (jpeg == NULL)
		return ENOMEM;
	jpeg->data = data;
	jpeg->size = size;
	jpeg->adobe = -1;
	jpeg->block = 8;
	ok = read_all(jpeg);
	if (ok && width > 0 && height > 0) {
		if (jpeg->orientation >= 5) {
			int swap = width;

			width = height;
			height = swap;
		}
		while (jpeg->block > 1 &&
		    jpeg->width * (jpeg->block / 2) / 8 >= width &&
		    jpeg->height * (jpeg->block / 2) / 8 >= height)
			jpeg->block /= 2;
	}
	for (int i = 0; ok && i < jpeg->ncomps; i++)
		ok = make_samples(jpeg, &jpeg->comps[i]);
	if (!ok) {
		jpeg_destroy(jpeg);
		return EINVAL;
	}
	jpeg->width = (jpeg->width * jpeg->block + 7) / 8;
	jpeg->height = (jpeg->height * jpeg->block + 7) / 8;
	*rjpeg = jpeg;
	return EOK;
}

/** Decode picture without converting colors for the screen.
 *
 * @param data File in the JPEG format
 * @param size Size of the file
 * @param transform 1 if colors are stored as YCbCr or YCCK, 0 if not, -1 to
 *                  find it out
 * @param width Place to store width
 * @param height Place to store height
 * @param ncomps Place to store number of components
 * @param rsamples Place to store pointer to new samples, bytes of components
 *                 follow each other
 * @return EOK on success or an error code
 */
errno_t gfximage_jpeg_samples(const void *data, size_t size, int transform,
    int *width, int *height, int *ncomps, uint8_t **rsamples)
{
	jpeg_t *jpeg;
	uint8_t *out;
	bool ycc;
	errno_t rc;

	rc = jpeg_create(data, size, 0, 0, &jpeg);
	if (rc != EOK)
		return rc;

	/* The header of Adobe is more reliable than parameters */
	if (jpeg->adobe >= 0)
		ycc = jpeg->adobe != 0;
	else if (transform >= 0)
		ycc = transform != 0;
	else
		ycc = jpeg->ncomps == 3 && !(jpeg->comps[0].id == 'R' &&
		    jpeg->comps[1].id == 'G' && jpeg->comps[2].id == 'B');

	out = malloc((size_t) jpeg->width * jpeg->height * jpeg->ncomps);
	if (out == NULL || !make_raw(jpeg, ycc, out)) {
		free(out);
		jpeg_destroy(jpeg);
		return ENOMEM;
	}
	*width = jpeg->width;
	*height = jpeg->height;
	*ncomps = jpeg->ncomps;
	*rsamples = out;
	jpeg_destroy(jpeg);
	return EOK;
}

/** Turn picture as it was seen by the camera. */
static errno_t orient(gfximage_t *image, int orientation)
{
	const int w = image->width;
	const int h = image->height;
	uint32_t *pixels;

	if (orientation < 2 || orientation > 8)
		return EOK;
	pixels = malloc((size_t) w * h * sizeof(uint32_t));
	if (pixels == NULL) {
		gfximage_fini(image);
		return ENOMEM;
	}
	for (int y = 0; y < h; y++) {
		for (int x = 0; x < w; x++) {
			/* Position in the result */
			int px = x;
			int py = y;
			int stride = w;

			if (orientation == 2 || orientation == 3)
				px = w - 1 - x;
			if (orientation == 3 || orientation == 4)
				py = h - 1 - y;
			if (orientation >= 5) {
				px = orientation == 5 || orientation == 8 ?
				    y : h - 1 - y;
				py = orientation == 5 || orientation == 6 ?
				    x : w - 1 - x;
				stride = h;
			}
			pixels[(size_t) py * stride + px] =
			    image->pixels[(size_t) y * w + x];
		}
	}
	free(image->pixels);
	image->pixels = pixels;
	if (orientation >= 5) {
		image->width = h;
		image->height = w;
	}
	return EOK;
}

/** Read a picture in the JPEG format.
 *
 * Reading of a smaller picture is several times faster and needs less memory.
 *
 * @param width Width that is enough or zero for the full size
 * @param height Height that is enough
 */
errno_t jpeg_decode_small(const uint8_t *data, size_t size, int width,
    int height, gfximage_t *image, gfximage_info_t *info)
{
	uint32_t *pixels;
	jpeg_t *jpeg;
	errno_t rc;

	rc = jpeg_create(data, size, width, height, &jpeg);
	if (rc != EOK)
		return rc;
	pixels = malloc((size_t) jpeg->width * jpeg->height *
	    sizeof(uint32_t));
	if (pixels == NULL || !make_pixels(jpeg, pixels)) {
		free(pixels);
		jpeg_destroy(jpeg);
		return ENOMEM;
	}
	image->width = jpeg->width;
	image->height = jpeg->height;
	image->pixels = pixels;
	info->depth = jpeg->ncomps * 8;
	info->dpi_x = jpeg->dpi_x;
	info->dpi_y = jpeg->dpi_y;
	rc = orient(image, jpeg->orientation);
	jpeg_destroy(jpeg);
	return rc;
}

/** Read a picture in the JPEG format. */
errno_t jpeg_decode(const uint8_t *data, size_t size, unsigned frame,
    gfximage_t *image, gfximage_info_t *info)
{
	(void) frame;
	return jpeg_decode_small(data, size, 0, 0, image, info);
}

/** Get size of a picture without decoding it. */
errno_t jpeg_size(const uint8_t *data, size_t size, int *width, int *height)
{
	jpeg_t *jpeg = calloc(1, sizeof(jpeg_t));
	errno_t rc = EINVAL;
	int marker;

	if (jpeg == NULL)
		return ENOMEM;
	jpeg->data = data;
	jpeg->size = size;
	while (rc != EOK && (marker = next_marker(jpeg)) != 0 &&
	    marker != 0xd9 && marker != 0xda) {
		const uint8_t *p = data + jpeg->pos;
		size_t len;

		if (marker == 0x01 || (marker >= 0xd0 && marker <= 0xd8))
			continue;
		if (size - jpeg->pos < 2)
			break;
		len = p[0] << 8 | p[1];
		if (len < 2 || len > size - jpeg->pos)
			break;
		jpeg->pos += len;
		if (marker == 0xe1 && len >= 16 &&
		    memcmp(p + 2, "Exif", 5) == 0) {
			read_exif(jpeg, p + 8, len - 8);
		} else if (marker >= 0xc0 && marker <= 0xc2 && len >= 8) {
			*height = p[3] << 8 | p[4];
			*width = p[5] << 8 | p[6];
			rc = EOK;
		}
	}
	if (rc == EOK && jpeg->orientation >= 5) {
		int swap = *width;

		*width = *height;
		*height = swap;
	}
	free(jpeg);
	return rc;
}

/** Writer of bits */
typedef struct {
	uint8_t *data;
	size_t size;
	size_t alloc;
	uint32_t bits;
	int nbits;
	bool failed;
} writer_t;

/** Huffman table for writing */
typedef struct {
	uint16_t code[256];
	uint8_t len[256];
} codes_t;

static void put_byte(writer_t *wr, uint8_t byte)
{
	if (wr->size == wr->alloc) {
		size_t alloc = wr->alloc * 2 + 4096;
		uint8_t *data = realloc(wr->data, alloc);

		if (data == NULL) {
			wr->failed = true;
			return;
		}
		wr->data = data;
		wr->alloc = alloc;
	}
	wr->data[wr->size++] = byte;
}

static void put_bytes(writer_t *wr, const void *data, size_t size)
{
	for (size_t i = 0; i < size; i++)
		put_byte(wr, ((const uint8_t *) data)[i]);
}

static void put_bits(writer_t *wr, uint32_t value, int count)
{
	wr->bits = wr->bits << count | value;
	wr->nbits += count;
	while (wr->nbits >= 8) {
		uint8_t byte = wr->bits >> (wr->nbits - 8);

		put_byte(wr, byte);
		if (byte == 0xff)
			put_byte(wr, 0);
		wr->nbits -= 8;
	}
}

/* Tables recommended by the standard: numbers of codes and values */
static const uint8_t dc_bits[2][16] = {
	{ 0, 1, 5, 1, 1, 1, 1, 1, 1 },
	{ 0, 3, 1, 1, 1, 1, 1, 1, 1, 1, 1 }
};

static const uint8_t ac_bits[2][16] = {
	{ 0, 2, 1, 3, 3, 2, 4, 3, 5, 5, 4, 4, 0, 0, 1, 125 },
	{ 0, 2, 1, 2, 4, 4, 3, 4, 7, 5, 4, 4, 0, 1, 2, 119 }
};

static const uint8_t dc_values[12] = {
	0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11
};

static const uint8_t ac_values[2][162] = {
	{
		0x01, 0x02, 0x03, 0x00, 0x04, 0x11, 0x05, 0x12, 0x21, 0x31,
		0x41, 0x06, 0x13, 0x51, 0x61, 0x07, 0x22, 0x71, 0x14, 0x32,
		0x81, 0x91, 0xa1, 0x08, 0x23, 0x42, 0xb1, 0xc1, 0x15, 0x52,
		0xd1, 0xf0, 0x24, 0x33, 0x62, 0x72, 0x82, 0x09, 0x0a, 0x16,
		0x17, 0x18, 0x19, 0x1a, 0x25, 0x26, 0x27, 0x28, 0x29, 0x2a,
		0x34, 0x35, 0x36, 0x37, 0x38, 0x39, 0x3a, 0x43, 0x44, 0x45,
		0x46, 0x47, 0x48, 0x49, 0x4a, 0x53, 0x54, 0x55, 0x56, 0x57,
		0x58, 0x59, 0x5a, 0x63, 0x64, 0x65, 0x66, 0x67, 0x68, 0x69,
		0x6a, 0x73, 0x74, 0x75, 0x76, 0x77, 0x78, 0x79, 0x7a, 0x83,
		0x84, 0x85, 0x86, 0x87, 0x88, 0x89, 0x8a, 0x92, 0x93, 0x94,
		0x95, 0x96, 0x97, 0x98, 0x99, 0x9a, 0xa2, 0xa3, 0xa4, 0xa5,
		0xa6, 0xa7, 0xa8, 0xa9, 0xaa, 0xb2, 0xb3, 0xb4, 0xb5, 0xb6,
		0xb7, 0xb8, 0xb9, 0xba, 0xc2, 0xc3, 0xc4, 0xc5, 0xc6, 0xc7,
		0xc8, 0xc9, 0xca, 0xd2, 0xd3, 0xd4, 0xd5, 0xd6, 0xd7, 0xd8,
		0xd9, 0xda, 0xe1, 0xe2, 0xe3, 0xe4, 0xe5, 0xe6, 0xe7, 0xe8,
		0xe9, 0xea, 0xf1, 0xf2, 0xf3, 0xf4, 0xf5, 0xf6, 0xf7, 0xf8,
		0xf9, 0xfa
	}, {
		0x00, 0x01, 0x02, 0x03, 0x11, 0x04, 0x05, 0x21, 0x31, 0x06,
		0x12, 0x41, 0x51, 0x07, 0x61, 0x71, 0x13, 0x22, 0x32, 0x81,
		0x08, 0x14, 0x42, 0x91, 0xa1, 0xb1, 0xc1, 0x09, 0x23, 0x33,
		0x52, 0xf0, 0x15, 0x62, 0x72, 0xd1, 0x0a, 0x16, 0x24, 0x34,
		0xe1, 0x25, 0xf1, 0x17, 0x18, 0x19, 0x1a, 0x26, 0x27, 0x28,
		0x29, 0x2a, 0x35, 0x36, 0x37, 0x38, 0x39, 0x3a, 0x43, 0x44,
		0x45, 0x46, 0x47, 0x48, 0x49, 0x4a, 0x53, 0x54, 0x55, 0x56,
		0x57, 0x58, 0x59, 0x5a, 0x63, 0x64, 0x65, 0x66, 0x67, 0x68,
		0x69, 0x6a, 0x73, 0x74, 0x75, 0x76, 0x77, 0x78, 0x79, 0x7a,
		0x82, 0x83, 0x84, 0x85, 0x86, 0x87, 0x88, 0x89, 0x8a, 0x92,
		0x93, 0x94, 0x95, 0x96, 0x97, 0x98, 0x99, 0x9a, 0xa2, 0xa3,
		0xa4, 0xa5, 0xa6, 0xa7, 0xa8, 0xa9, 0xaa, 0xb2, 0xb3, 0xb4,
		0xb5, 0xb6, 0xb7, 0xb8, 0xb9, 0xba, 0xc2, 0xc3, 0xc4, 0xc5,
		0xc6, 0xc7, 0xc8, 0xc9, 0xca, 0xd2, 0xd3, 0xd4, 0xd5, 0xd6,
		0xd7, 0xd8, 0xd9, 0xda, 0xe2, 0xe3, 0xe4, 0xe5, 0xe6, 0xe7,
		0xe8, 0xe9, 0xea, 0xf2, 0xf3, 0xf4, 0xf5, 0xf6, 0xf7, 0xf8,
		0xf9, 0xfa
	}
};

/** Quantization for quality 50 */
static const uint8_t std_quant[2][64] = {
	{
		16, 11, 10, 16, 24, 40, 51, 61, 12, 12, 14, 19, 26, 58, 60, 55,
		14, 13, 16, 24, 40, 57, 69, 56, 14, 17, 22, 29, 51, 87, 80, 62,
		18, 22, 37, 56, 68, 109, 103, 77, 24, 35, 55, 64, 81, 104, 113,
		92, 49, 64, 78, 87, 103, 121, 120, 101, 72, 92, 95, 98, 112,
		100, 103, 99
	}, {
		17, 18, 24, 47, 99, 99, 99, 99, 18, 21, 26, 66, 99, 99, 99, 99,
		24, 26, 56, 99, 99, 99, 99, 99, 47, 66, 99, 99, 99, 99, 99, 99,
		99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99,
		99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99
	}
};

static void make_codes(codes_t *codes, const uint8_t *bits,
    const uint8_t *values)
{
	unsigned code = 0;

	memset(codes, 0, sizeof(*codes));
	for (int len = 1; len <= 16; len++) {
		for (int i = 0; i < bits[len - 1]; i++, code++) {
			codes->code[*values] = code;
			codes->len[*values++] = len;
		}
		code <<= 1;
	}
}

/** Write Huffman table */
static void put_table(writer_t *wr, int id, const uint8_t *bits,
    const uint8_t *values)
{
	int count = 0;

	for (int i = 0; i < 16; i++)
		count += bits[i];
	put_byte(wr, 0xff);
	put_byte(wr, 0xc4);
	put_byte(wr, 0);
	put_byte(wr, 19 + count);
	put_byte(wr, id);
	put_bytes(wr, bits, 16);
	put_bytes(wr, values, count);
}

/** Write a coefficient after a number of zeros. */
static void put_coef(writer_t *wr, const codes_t *codes, int zeros, int value)
{
	int abs = value < 0 ? -value : value;
	int size = 0;

	while (abs >> size != 0)
		++size;
	put_bits(wr, codes->code[zeros << 4 | size],
	    codes->len[zeros << 4 | size]);
	if (size > 0)
		put_bits(wr, value < 0 ? value + (1 << size) - 1 : value, size);
}

/** Cosine transformation of 8 numbers, results are multiplied by 2896. */
static void forward(const int *in, int step, int *out, int shift)
{
	/* cos(i * pi / 16) * 2896 */
	static const int c[8] = {
		2896, 2841, 2676, 2408, 2048, 1609, 1108, 565
	};

	for (int k = 0; k < 8; k++) {
		int sum = 0;

		for (int i = 0; i < 8; i++) {
			int a = (2 * i + 1) * k & 31;
			int sign = 1;

			if (a > 16)
				a = 32 - a;
			if (a > 8) {
				a = 16 - a;
				sign = -1;
			}
			if (a < 8)
				sum += sign * (k == 0 ? c[4] : c[a]) *
				    in[i * step];
		}
		out[k * step] = (sum + (1 << (shift - 1))) >> shift;
	}
}

/** Write one component of 8 x 8 pixels.
 *
 * @return New DC coefficient
 */
static int put_block(writer_t *wr, const int *samples, const uint8_t *quant,
    const codes_t *dc, const codes_t *ac, int last_dc)
{
	int tmp[64];
	int coefs[64];
	int zeros = 0;
	int value;

	/* Division by 4 * 2896 * 2896, only two bits less */
	for (int i = 0; i < 8; i++)
		forward(samples + i, 8, tmp + i, 9);
	for (int i = 0; i < 8; i++)
		forward(tmp + i * 8, 1, coefs + i * 8, 14);

	for (int i = 0; i < 64; i++) {
		int c = coefs[order[i]];
		int q = quant[i] * 4;

		tmp[i] = c < 0 ? -((-c + q / 2) / q) : (c + q / 2) / q;
	}
	value = tmp[0];
	put_coef(wr, dc, 0, value - last_dc);
	for (int i = 1; i < 64; i++) {
		if (tmp[i] == 0) {
			++zeros;
			continue;
		}
		for (; zeros >= 16; zeros -= 16)
			put_bits(wr, ac->code[0xf0], ac->len[0xf0]);
		put_coef(wr, ac, zeros, tmp[i]);
		zeros = 0;
	}
	if (zeros > 0)
		put_bits(wr, ac->code[0], ac->len[0]);
	return value;
}

/** Write a picture in the JPEG format. Transparent pixels become white.
 *
 * @param image Picture
 * @param quality Quality from 1 to 100
 * @param rdata Place to store pointer to the file
 * @param rsize Place to store size of the file
 * @return EOK on success or an error code
 */
errno_t jpeg_encode(const gfximage_t *image, unsigned quality, void **rdata,
    size_t *rsize)
{
	static const uint8_t header[] = {
		0xff, 0xd8, 0xff, 0xe0, 0, 16, 'J', 'F', 'I', 'F', 0, 1, 1, 0,
		0, 1, 0, 1, 0, 0
	};
	static const uint8_t scan[] = {
		0xff, 0xda, 0, 12, 3, 1, 0, 2, 0x11, 3, 0x11, 0, 63, 0
	};
	const uint8_t frame[] = {
		0xff, 0xc0, 0, 17, 8, image->height >> 8, image->height,
		image->width >> 8, image->width, 3, 1, 0x11, 0, 2, 0x11, 1, 3,
		0x11, 1
	};
	writer_t wr = { .data = NULL };
	uint8_t quant[2][64];
	codes_t dc[2];
	codes_t ac[2];
	int last[3] = { 0, 0, 0 };
	unsigned scale;

	quality = quality < 1 ? 1 : quality > 100 ? 100 : quality;
	scale = quality < 50 ? 5000 / quality : 200 - 2 * quality;

	put_bytes(&wr, header, sizeof(header));
	for (int i = 0; i < 2; i++) {
		put_byte(&wr, 0xff);
		put_byte(&wr, 0xdb);
		put_byte(&wr, 0);
		put_byte(&wr, 67);
		put_byte(&wr, i);
		for (int j = 0; j < 64; j++) {
			unsigned q = (std_quant[i][order[j]] * scale + 50) /
			    100;

			quant[i][j] = q < 1 ? 1 : q > 255 ? 255 : q;
		}
		put_bytes(&wr, quant[i], 64);
	}
	put_bytes(&wr, frame, sizeof(frame));
	for (int i = 0; i < 2; i++) {
		put_table(&wr, i, dc_bits[i], dc_values);
		put_table(&wr, 0x10 | i, ac_bits[i], ac_values[i]);
		make_codes(&dc[i], dc_bits[i], dc_values);
		make_codes(&ac[i], ac_bits[i], ac_values[i]);
	}
	put_bytes(&wr, scan, sizeof(scan));

	for (int y = 0; y < image->height; y += 8) {
		for (int x = 0; x < image->width; x += 8) {
			int block[3][64];

			for (int i = 0; i < 64; i++) {
				int px = x + i % 8;
				int py = y + i / 8;
				uint32_t c;
				int white, r, g, b;

				px = px < image->width ? px : image->width - 1;
				py = py < image->height ? py :
				    image->height - 1;
				c = image->pixels[(size_t) py * image->width +
				    px];
				white = 255 - (c >> 24);
				r = (c >> 16 & 255) + white;
				g = (c >> 8 & 255) + white;
				b = (c & 255) + white;
				block[0][i] = ((19595 * r + 38470 * g +
				    7471 * b + 32768) >> 16) - 128;
				block[1][i] = (-11056 * r - 21712 * g +
				    32768 * b + 32768) >> 16;
				block[2][i] = (32768 * r - 27440 * g -
				    5328 * b + 32768) >> 16;
			}
			for (int i = 0; i < 3; i++) {
				int t = i > 0 ? 1 : 0;

				last[i] = put_block(&wr, block[i], quant[t],
				    &dc[t], &ac[t], last[i]);
			}
		}
	}
	if (wr.nbits > 0)
		put_bits(&wr, 127, 7);
	put_byte(&wr, 0xff);
	put_byte(&wr, 0xd9);
	if (wr.failed) {
		free(wr.data);
		return ENOMEM;
	}
	*rdata = wr.data;
	*rsize = wr.size;
	return EOK;
}

/** @}
 */
