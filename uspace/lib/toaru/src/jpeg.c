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
 * @file Reader of pictures in the JPEG format
 *
 * Baseline and progressive pictures with Huffman coding and 8 bits per sample,
 * with any subsampling, in gray, YCbCr, RGB, CMYK and YCCK. Files come also from
 * the Internet, so nothing in them is trusted. What is missing at the end of a
 * file is gray.
 */

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <toaru/graphics.h>

enum {
	max_components = 4,
	/** Bits decoded by one look to a table */
	look_bits = 9,
	max_scans = 500
};

/** Limits of a picture, a big one needs several times more memory */
#define MAX_PIXELS	(40u * 1000 * 1000)
#define MAX_FILE	(64l * 1024 * 1024)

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
	    (uint32_t) jpeg->width * jpeg->height > MAX_PIXELS)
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

/** Transform 8 coefficients to samples.
 *
 * Numbers are cos(k * pi / 16) / 2 with 13 bits after the point.
 */
static inline void transform(const int *in, int step, int *out, int out_step,
    int shift)
{
	enum { c1 = 4017, c2 = 3784, c3 = 3406, c4 = 2896, c5 = 2276, c6 = 1567,
	    c7 = 799 };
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

/** Compute samples of a component from its coefficients. */
static bool make_samples(jpeg_t *jpeg, component_t *comp)
{
	const uint16_t *quant = jpeg->quant[comp->quant];
	size_t stride = (size_t) comp->width * 8;

	comp->samples = malloc(stride * comp->height * 8);
	if (comp->samples == NULL)
		return false;

	for (int by = 0; by < comp->height; by++) {
		for (int bx = 0; bx < comp->width; bx++) {
			const int16_t *block = comp->coefs +
			    ((size_t) by * comp->width + bx) * 64;
			uint8_t *dest = comp->samples + by * 8 * stride +
			    bx * 8;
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
	const size_t stride = (size_t) comp->width * 8;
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
				/* Programs of Adobe store inverted colors */
				int k = s[3][x];

				if (jpeg->adobe < 0) {
					r = 255 - r;
					g = 255 - g;
					b = 255 - b;
					k = 255 - k;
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

int check_sprite_jpeg(FILE *f)
{
	return fgetc(f) == 0xff && fgetc(f) == 0xd8 && fgetc(f) == 0xff;
}

/** Load a picture.
 *
 * @param sprite Place to store the picture
 * @param f File
 * @return Zero on success
 */
int load_sprite_jpeg(sprite_t *sprite, FILE *f)
{
	jpeg_t *jpeg = calloc(1, sizeof(jpeg_t));
	uint32_t *pixels = NULL;
	uint8_t *data = NULL;
	bool ok = false;
	long size;

	if (jpeg == NULL)
		return 1;
	if (fseek(f, 0, SEEK_END) != 0 || (size = ftell(f)) <= 0 ||
	    size > MAX_FILE || fseek(f, 0, SEEK_SET) != 0)
		goto finish;
	data = malloc(size);
	if (data == NULL || fread(data, 1, size, f) != (size_t) size)
		goto finish;

	jpeg->data = data;
	jpeg->size = size;
	jpeg->adobe = -1;
	ok = read_all(jpeg);
	for (int i = 0; ok && i < jpeg->ncomps; i++)
		ok = make_samples(jpeg, &jpeg->comps[i]);
	if (ok) {
		pixels = malloc((size_t) jpeg->width * jpeg->height *
		    sizeof(uint32_t));
		ok = pixels != NULL && make_pixels(jpeg, pixels);
	}
	if (ok) {
		memset(sprite, 0, sizeof(*sprite));
		sprite->width = jpeg->width;
		sprite->height = jpeg->height;
		sprite->bitmap = pixels;
		pixels = NULL;
	}
finish:
	for (int i = 0; i < max_components; i++) {
		free(jpeg->comps[i].coefs);
		free(jpeg->comps[i].samples);
	}
	free(pixels);
	free(data);
	free(jpeg);
	return ok ? 0 : 1;
}

/** @}
 */
