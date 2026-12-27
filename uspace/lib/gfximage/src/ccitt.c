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
 * @file Decoder of black and white pictures compressed for fax
 *
 * It follows ITU-T T.4 (Group 3) and T.6 (Group 4), which are used in TIFF and
 * PDF files with scanned pages.
 */

#include <errno.h>
#include <gfximage/image.h>
#include <mem.h>
#include <stdbool.h>
#include <stdlib.h>
#include "../private/formats.h"

enum {
	code_bits = 13,
	code_eol = -2,
	code_error = -1
};

/** Codes of runs of white pixels: 0 - 63 and then multiples of 64 */
static const char *white_codes[] = {
	"00110101", "000111", "0111", "1000", "1011", "1100", "1110", "1111",
	"10011", "10100", "00111", "01000", "001000", "000011", "110100",
	"110101", "101010", "101011", "0100111", "0001100", "0001000",
	"0010111", "0000011", "0000100", "0101000", "0101011", "0010011",
	"0100100", "0011000", "00000010", "00000011", "00011010", "00011011",
	"00010010", "00010011", "00010100", "00010101", "00010110",
	"00010111", "00101000", "00101001", "00101010", "00101011",
	"00101100", "00101101", "00000100", "00000101", "00001010",
	"00001011", "01010010", "01010011", "01010100", "01010101",
	"00100100", "00100101", "01011000", "01011001", "01011010",
	"01011011", "01001010", "01001011", "00110010", "00110011",
	"00110100",
	"11011", "10010", "010111", "0110111", "00110110", "00110111",
	"01100100", "01100101", "01101000", "01100111", "011001100",
	"011001101", "011010010", "011010011", "011010100", "011010101",
	"011010110", "011010111", "011011000", "011011001", "011011010",
	"011011011", "010011000", "010011001", "010011010", "011000",
	"010011011"
};

/** Codes of runs of black pixels: 0 - 63 and then multiples of 64 */
static const char *black_codes[] = {
	"0000110111", "010", "11", "10", "011", "0011", "0010", "00011",
	"000101", "000100", "0000100", "0000101", "0000111", "00000100",
	"00000111", "000011000", "0000010111", "0000011000", "0000001000",
	"00001100111", "00001101000", "00001101100", "00000110111",
	"00000101000", "00000010111", "00000011000", "000011001010",
	"000011001011", "000011001100", "000011001101", "000001101000",
	"000001101001", "000001101010", "000001101011", "000011010010",
	"000011010011", "000011010100", "000011010101", "000011010110",
	"000011010111", "000001101100", "000001101101", "000011011010",
	"000011011011", "000001010100", "000001010101", "000001010110",
	"000001010111", "000001100100", "000001100101", "000001010010",
	"000001010011", "000000100100", "000000110111", "000000111000",
	"000000100111", "000000101000", "000001011000", "000001011001",
	"000000101011", "000000101100", "000001011010", "000001100110",
	"000001100111",
	"0000001111", "000011001000", "000011001001", "000001011011",
	"000000110011", "000000110100", "000000110101", "0000001101100",
	"0000001101101", "0000001001010", "0000001001011", "0000001001100",
	"0000001001101", "0000001110010", "0000001110011", "0000001110100",
	"0000001110101", "0000001110110", "0000001110111", "0000001010010",
	"0000001010011", "0000001010100", "0000001010101", "0000001011010",
	"0000001011011", "0000001100100", "0000001100101"
};

/** Codes for both colors: multiples of 64 from 1792 */
static const char *long_codes[] = {
	"00000001000", "00000001100", "00000001101", "000000010010",
	"000000010011", "000000010100", "000000010101", "000000010110",
	"000000010111", "000000011100", "000000011101", "000000011110",
	"000000011111"
};

/** Entry for every value of the next bits: run << 4 | length of the code */
typedef uint16_t runs_t[1 << code_bits];

typedef struct {
	const uint8_t *data;
	size_t size;
	/** Position in bits */
	size_t pos;
	bool lsb;
	runs_t white;
	runs_t black;
	int width;
	/** Positions where the color changes, ended by the width */
	int *ref;
	int *cur;
	int ncur;
} fax_t;

static void add_codes(uint16_t *runs, const char **codes, size_t count,
    size_t first)
{
	for (size_t i = 0; i < count; i++) {
		unsigned run = i + first;
		unsigned value = 0;
		unsigned len = 0;

		run = run < 64 ? run : (run - 63) * 64;
		while (codes[i][len] != '\0')
			value = value << 1 | (codes[i][len++] - '0');
		value <<= code_bits - len;
		for (unsigned j = 0; j < 1u << (code_bits - len); j++)
			runs[value + j] = run << 4 | len;
	}
}

/** Look at the next bits, there are zeros after the end. */
static unsigned peek(fax_t *fax, unsigned count)
{
	unsigned value = 0;
	size_t byte = fax->pos / 8;

	for (int i = 0; i < 4; i++, byte++) {
		uint8_t b = byte < fax->size ? fax->data[byte] : 0;

		if (fax->lsb) {
			b = (b & 0xf0) >> 4 | (b & 0x0f) << 4;
			b = (b & 0xcc) >> 2 | (b & 0x33) << 2;
			b = (b & 0xaa) >> 1 | (b & 0x55) << 1;
		}
		value = value << 8 | b;
	}
	return value << (fax->pos % 8) >> (32 - count);
}

/** Read length of a run. */
static int get_run(fax_t *fax, bool black)
{
	int total = 0;

	while (true) {
		const uint16_t *runs = black ? fax->black : fax->white;
		unsigned entry = runs[peek(fax, code_bits)];
		int run = entry >> 4;

		if (entry == 0)
			return code_error;
		fax->pos += entry & 15;
		total += run;
		if (run < 64)
			return total;
		if (total > fax->width)
			return code_error;
	}
}

static void add_change(fax_t *fax, int pos)
{
	if (pos > fax->width)
		pos = fax->width;
	if (fax->ncur > 0 && pos < fax->cur[fax->ncur - 1])
		pos = fax->cur[fax->ncur - 1];
	/* Two more items are for the end */
	if (fax->ncur < fax->width)
		fax->cur[fax->ncur++] = pos;
}

/** Decode row that does not depend on the previous one. */
static bool get_row_1d(fax_t *fax)
{
	bool black = false;
	int pos = 0;

	while (pos < fax->width) {
		int run = get_run(fax, black);

		if (run < 0)
			return false;
		pos += run;
		add_change(fax, pos);
		black = !black;
	}
	return true;
}

/** Decode row stored as differences from the previous one. */
static bool get_row_2d(fax_t *fax)
{
	bool black = false;
	int a0 = -1;
	int b = 0;

	while (a0 < fax->width) {
		unsigned bits = peek(fax, 7);
		int b1, b2;
		int delta;

		/* First change right of a0 to the opposite color */
		while (b > 0 && fax->ref[b - 1] > a0)
			--b;
		while (fax->ref[b] < fax->width &&
		    (fax->ref[b] <= a0 || (b % 2 != 0) != black))
			++b;
		b1 = fax->ref[b];
		b2 = b1 < fax->width ? fax->ref[b + 1] : fax->width;

		if ((bits & 0x40) != 0) {
			fax->pos += 1;
			delta = 0;
		} else if (bits >> 4 == 3) {
			fax->pos += 3;
			delta = 1;
		} else if (bits >> 4 == 2) {
			fax->pos += 3;
			delta = -1;
		} else if (bits >> 4 == 1) {
			/* Horizontal mode */
			int r1, r2;

			fax->pos += 3;
			r1 = get_run(fax, black);
			if (r1 < 0)
				return false;
			r2 = get_run(fax, !black);
			if (r2 < 0)
				return false;
			a0 = (a0 < 0 ? 0 : a0) + r1;
			add_change(fax, a0);
			a0 += r2;
			add_change(fax, a0);
			continue;
		} else if (bits >> 3 == 1) {
			/* Pass mode */
			fax->pos += 4;
			a0 = b2;
			continue;
		} else if (bits >> 1 == 3) {
			fax->pos += 6;
			delta = 2;
		} else if (bits >> 1 == 2) {
			fax->pos += 6;
			delta = -2;
		} else if (bits == 3) {
			fax->pos += 7;
			delta = 3;
		} else if (bits == 2) {
			fax->pos += 7;
			delta = -3;
		} else {
			return false;
		}
		if (b1 + delta < 0 || b1 + delta < a0)
			return false;
		a0 = b1 + delta;
		add_change(fax, a0);
		black = !black;
	}
	return true;
}

/** Skip marks of the end of a row with any number of zeros before it.
 *
 * @return Number of the marks
 */
static int skip_eol(fax_t *fax, bool mixed)
{
	int count = 0;

	while (true) {
		size_t start = fax->pos;
		size_t end = fax->size * 8;

		while (fax->pos < end && peek(fax, 1) == 0)
			fax->pos++;
		if (fax->pos >= end || fax->pos - start < 11) {
			fax->pos = start;
			return count;
		}
		fax->pos++;
		++count;
		/* Skip the bit that selects coding if another mark follows */
		if (mixed && (peek(fax, 13) & 0xfff) == 1)
			fax->pos++;
	}
}

/** Decode black and white picture.
 *
 * @param data Compressed data
 * @param size Size of the data
 * @param k Negative number for Group 4, zero for Group 3, positive number for
 *          Group 3 with rows that depend on the previous ones
 * @param width Width in pixels
 * @param height Height in pixels or zero if it is not known
 * @param flags Combination of gfximage_ccitt_*
 * @param rbits Place to store pointer to the picture, rows have whole bytes,
 *              black pixels are ones and the first one is the highest bit
 * @param rrows Place to store number of rows
 * @return EOK on success or an error code, rows after an error are white
 */
errno_t gfximage_ccitt(const void *data, size_t size, int k, int width,
    int height, unsigned flags, uint8_t **rbits, int *rrows)
{
	const size_t stride = ((size_t) width + 7) / 8;
	uint8_t *out = NULL;
	size_t alloc = 0;
	int rows = 0;
	fax_t *fax;
	int errors = 0;

	if (width <= 0 || width > UINT16_MAX || height < 0 ||
	    height > UINT16_MAX)
		return ELIMIT;
	fax = calloc(1, sizeof(fax_t));
	if (fax == NULL)
		return ENOMEM;
	fax->ref = malloc((width + 3) * sizeof(int));
	fax->cur = malloc((width + 3) * sizeof(int));
	if (fax->ref == NULL || fax->cur == NULL)
		goto no_memory;
	fax->data = data;
	fax->size = size;
	fax->lsb = (flags & gfximage_ccitt_lsb) != 0;
	fax->width = width;
	add_codes(fax->white, white_codes, 64 + 27, 0);
	add_codes(fax->black, black_codes, 64 + 27, 0);
	add_codes(fax->white, long_codes, 13, 64 + 27);
	add_codes(fax->black, long_codes, 13, 64 + 27);
	fax->ref[0] = width;
	fax->ref[1] = width;
	fax->ref[2] = width;

	while ((height == 0 || rows < height) && rows < UINT16_MAX &&
	    fax->pos < size * 8) {
		bool two = k < 0;
		bool black = false;
		int x = 0;
		uint8_t *row;
		bool ok;

		if (k >= 0) {
			int eols = skip_eol(fax, k > 0);

			if (eols >= 2 && rows > 0)
				break;
			if (k > 0) {
				two = peek(fax, 1) == 0;
				fax->pos++;
			}
		}
		if ((flags & gfximage_ccitt_align) != 0)
			fax->pos = (fax->pos + 7) / 8 * 8;
		if (k < 0 && peek(fax, 24) == 0x001001)
			break;

		fax->ncur = 0;
		ok = two ? get_row_2d(fax) : get_row_1d(fax);
		if (!ok) {
			if (k < 0 || ++errors > 100)
				break;
			/* Find the next row */
			while (fax->pos < size * 8 && peek(fax, 12) != 1)
				fax->pos++;
		}
		for (int i = 0; i < 3; i++)
			fax->cur[fax->ncur + i] = width;

		if ((rows + 1) * stride > alloc) {
			size_t more = height > 0 ? height * stride :
			    alloc * 2 + 64 * stride;
			uint8_t *p = realloc(out, more);

			if (p == NULL)
				goto no_memory;
			memset(p + alloc, 0, more - alloc);
			out = p;
			alloc = more;
		}
		row = out + rows * stride;
		for (int i = 0; x < width; i++) {
			int end = fax->cur[i];

			for (; black && x < end; x++)
				row[x / 8] |= 128 >> x % 8;
			x = end;
			black = !black;
		}
		++rows;

		int *tmp = fax->ref;
		fax->ref = fax->cur;
		fax->cur = tmp;
	}
	if (rows == 0) {
		free(out);
		free(fax->ref);
		free(fax->cur);
		free(fax);
		return EINVAL;
	}
	free(fax->ref);
	free(fax->cur);
	free(fax);
	*rbits = out;
	*rrows = height > 0 ? height : rows;
	return EOK;
no_memory:
	free(out);
	free(fax->ref);
	free(fax->cur);
	free(fax);
	return ENOMEM;
}

/** @}
 */
