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
 * @file Reader and writer of pictures in the TIFF format
 *
 * Strips and tiles, up to 16 bits per sample in gray, RGB, CMYK or with a
 * palette. Compression can be none, PackBits, LZW, Deflate, JPEG or fax.
 */

#include <errno.h>
#include <flate.h>
#include <mem.h>
#include <stdbool.h>
#include <stdlib.h>
#include "../private/formats.h"

enum {
	tag_width = 256,
	tag_height = 257,
	tag_bits = 258,
	tag_compression = 259,
	tag_photometric = 262,
	tag_fill_order = 266,
	tag_offsets = 273,
	tag_samples = 277,
	tag_rows = 278,
	tag_counts = 279,
	tag_res_x = 282,
	tag_res_y = 283,
	tag_planar = 284,
	tag_t4 = 292,
	tag_res_unit = 296,
	tag_predictor = 317,
	tag_palette = 320,
	tag_tile_width = 322,
	tag_tile_height = 323,
	tag_tile_offsets = 324,
	tag_tile_counts = 325,
	tag_extra = 338,
	tag_jpeg_tables = 347,

	max_samples = 8
};

typedef struct {
	const uint8_t *data;
	size_t size;
	bool big;
	/** Entries of the directory */
	const uint8_t *entries;
	unsigned count;
} tiff_t;

static uint32_t get16(const tiff_t *t, const uint8_t *p)
{
	return t->big ? (uint32_t) p[0] << 8 | p[1] : le16(p);
}

static uint32_t get32(const tiff_t *t, const uint8_t *p)
{
	return t->big ? get16(t, p) << 16 | get16(t, p + 2) : le32(p);
}

/** Find values of a tag.
 *
 * @param count Place to store number of the values
 * @param type Place to store their type
 */
static const uint8_t *find_tag(const tiff_t *t, unsigned tag, uint32_t *count,
    unsigned *type)
{
	static const uint8_t sizes[] = {
		0, 1, 1, 2, 4, 8, 1, 1, 2, 4, 8, 4, 8
	};

	for (unsigned i = 0; i < t->count; i++) {
		const uint8_t *p = t->entries + i * 12;
		uint64_t bytes;
		uint32_t pos;

		if (get16(t, p) != tag)
			continue;
		*type = get16(t, p + 2);
		*count = get32(t, p + 4);
		if (*type == 0 || *type >= sizeof(sizes) || *count == 0)
			return NULL;
		bytes = (uint64_t) *count * sizes[*type];
		if (bytes <= 4)
			return p + 8;
		pos = get32(t, p + 8);
		if (pos > t->size || bytes > t->size - pos)
			return NULL;
		return t->data + pos;
	}
	return NULL;
}

/** Get number from a tag. */
static uint32_t get_tag(const tiff_t *t, unsigned tag, uint32_t index,
    uint32_t def)
{
	uint32_t count;
	unsigned type;
	const uint8_t *p = find_tag(t, tag, &count, &type);

	if (p == NULL || index >= count)
		return def;
	switch (type) {
	case 1:
	case 7:
		return p[index];
	case 3:
		return get16(t, p + index * 2);
	case 4:
		return get32(t, p + index * 4);
	default:
		return def;
	}
}

/** Get resolution in pixels per inch. */
static unsigned get_dpi(const tiff_t *t, unsigned tag)
{
	uint32_t count;
	unsigned type;
	const uint8_t *p = find_tag(t, tag, &count, &type);
	uint32_t unit = get_tag(t, tag_res_unit, 0, 2);
	uint64_t num, den;

	if (p == NULL || type != 5 || unit < 2)
		return 0;
	num = get32(t, p);
	den = get32(t, p + 4);
	if (den == 0)
		return 0;
	if (unit == 3) {
		num *= 254;
		den *= 100;
	}
	num = (num + den / 2) / den;
	return num < 100000 ? num : 0;
}

/** Decode data with codes from the highest bit. */
static size_t decode_lzw(const uint8_t *src, size_t size, uint8_t *out,
    size_t limit)
{
	uint16_t prefix[4096];
	uint16_t length[4096];
	uint8_t suffix[4096];
	uint32_t bits = 0;
	int nbits = 0;
	int width = 9;
	int next = 258;
	int last = -1;
	size_t pos = 0;
	size_t in = 0;

	for (int i = 0; i < 258; i++) {
		prefix[i] = 0;
		length[i] = 1;
		suffix[i] = i;
	}
	while (pos < limit) {
		int code;
		size_t end;
		int cur;

		while (nbits < width) {
			if (in >= size)
				return pos;
			bits = bits << 8 | src[in++];
			nbits += 8;
		}
		code = bits >> (nbits - width) & ((1 << width) - 1);
		nbits -= width;
		if (code == 257)
			break;
		if (code == 256) {
			width = 9;
			next = 258;
			last = -1;
			continue;
		}
		if (code > next || (code == next && last < 0) ||
		    (last < 0 && code > 255))
			break;
		if (last >= 0 && next < 4096) {
			/* The first byte of the string is found below */
			prefix[next] = last;
			length[next] = length[last] + 1;
			cur = code == next ? last : code;
			while (cur > 257)
				cur = prefix[cur];
			suffix[next++] = cur;
			if (next + 1 >= 1 << width && width < 12)
				++width;
		}
		end = pos + length[code];
		cur = code;
		for (size_t i = end; i > pos; i--) {
			if (i - 1 < limit)
				out[i - 1] = suffix[cur];
			cur = prefix[cur];
		}
		pos = end < limit ? end : limit;
		last = code;
	}
	return pos;
}

static size_t decode_packbits(const uint8_t *src, size_t size, uint8_t *out,
    size_t limit)
{
	size_t pos = 0;
	size_t in = 0;

	while (in < size && pos < limit) {
		int8_t n = src[in++];
		size_t count = n >= 0 ? n + 1 : 1 - n;

		if (n == -128)
			continue;
		if (count > limit - pos)
			count = limit - pos;
		if (n >= 0) {
			if (count > size - in)
				count = size - in;
			memcpy(out + pos, src + in, count);
			in += count;
		} else if (in < size) {
			memset(out + pos, src[in++], count);
		}
		pos += count;
	}
	return pos;
}

/** Decode JPEG, tables can be in a separate tag. */
static errno_t decode_jpeg(const tiff_t *t, const uint8_t *src, size_t size,
    uint8_t *out, size_t stride, uint32_t rows, unsigned samples, bool ycc)
{
	uint32_t ntables = 0;
	unsigned type;
	const uint8_t *tables = find_tag(t, tag_jpeg_tables, &ntables, &type);
	uint8_t *file = NULL;
	uint8_t *pixels;
	int w, h, n;
	errno_t rc;

	if (tables != NULL && ntables > 4 && size > 2) {
		file = malloc(ntables + size);
		if (file == NULL)
			return ENOMEM;
		/* Without the end of tables and the start of the picture */
		memcpy(file, tables, ntables - 2);
		memcpy(file + ntables - 2, src + 2, size - 2);
		size += ntables - 4;
		src = file;
	}
	rc = gfximage_jpeg_samples(src, size, ycc ? 1 : 0, &w, &h, &n,
	    &pixels);
	free(file);
	if (rc != EOK)
		return rc;
	if (n != (int) samples) {
		free(pixels);
		return ENOTSUP;
	}
	for (uint32_t y = 0; y < rows && y < (uint32_t) h; y++) {
		size_t count = (size_t) w * n < stride ? (size_t) w * n :
		    stride;

		memcpy(out + y * stride, pixels + (size_t) y * w * n, count);
	}
	free(pixels);
	return EOK;
}

/** Undo storing of differences between pixels. */
static void undo_predictor(const tiff_t *t, uint8_t *row, uint32_t width,
    unsigned samples, unsigned bits)
{
	if (bits == 8) {
		for (size_t i = samples; i < (size_t) width * samples; i++)
			row[i] += row[i - samples];
	} else if (bits == 16) {
		for (size_t i = samples; i < (size_t) width * samples; i++) {
			uint32_t v = get16(t, row + i * 2) +
			    get16(t, row + (i - samples) * 2);

			row[i * 2 + (t->big ? 0 : 1)] = v >> 8;
			row[i * 2 + (t->big ? 1 : 0)] = v;
		}
	}
}

/** Get sample as a number from 0 to 255 or an index to a palette. */
static uint32_t get_sample(const tiff_t *t, const uint8_t *row, size_t i,
    unsigned bits, bool index)
{
	uint32_t v;

	if (bits == 8)
		return row[i];
	if (bits == 16)
		return get16(t, row + i * 2) >> 8;
	v = row[i * bits / 8] >> (8 - bits - i * bits % 8) & ((1 << bits) - 1);
	return index ? v : v * 255 / ((1 << bits) - 1);
}

/** Read a picture in the TIFF format. */
errno_t tiff_decode(const uint8_t *data, size_t size, unsigned frame,
    gfximage_t *image, gfximage_info_t *info)
{
	tiff_t tiff = { .data = data, .size = size, .big = data[0] == 'M' };
	const tiff_t *t = &tiff;
	uint32_t pos = get32(t, data + 4);
	uint32_t width, height, part_w, part_h, compression, photometric;
	uint32_t across, down, planes, extra;
	unsigned bits, samples, in_part;
	size_t stride;
	unsigned frames = 0;
	bool tiles;
	uint8_t *buf[max_samples] = { NULL };
	unsigned colors;
	errno_t rc;

	/* The limit prevents an endless loop */
	while (pos != 0 && frames < 10000) {
		unsigned count;

		if (pos > size || size - pos < 6)
			break;
		count = get16(t, data + pos);
		if ((size - pos - 2) / 12 < count)
			break;
		if (frames == frame) {
			tiff.entries = data + pos + 2;
			tiff.count = count;
		}
		++frames;
		if (size - pos - 2 - count * 12 < 4)
			break;
		pos = get32(t, data + pos + 2 + count * 12);
	}
	if (tiff.entries == NULL)
		return frames > 0 ? ENOENT : EINVAL;

	width = get_tag(t, tag_width, 0, 0);
	height = get_tag(t, tag_height, 0, 0);
	bits = get_tag(t, tag_bits, 0, 1);
	samples = get_tag(t, tag_samples, 0, 1);
	compression = get_tag(t, tag_compression, 0, 1);
	photometric = get_tag(t, tag_photometric, 0, 0);
	planes = get_tag(t, tag_planar, 0, 1) == 2 ? samples : 1;
	extra = get_tag(t, tag_extra, 0, 0);
	if ((bits != 1 && bits != 2 && bits != 4 && bits != 8 && bits != 16) ||
	    samples == 0 || samples > max_samples)
		return ENOTSUP;
	if (photometric > 3 && photometric != 5 &&
	    !(photometric == 6 && compression == 7))
		return ENOTSUP;
	colors = photometric == 2 || photometric == 6 ? 3 :
	    photometric == 5 ? 4 : 1;
	if (samples < colors)
		return EINVAL;

	tiles = get_tag(t, tag_tile_width, 0, 0) != 0;
	part_w = tiles ? get_tag(t, tag_tile_width, 0, 0) : width;
	part_h = get_tag(t, tiles ? tag_tile_height : tag_rows, 0, height);
	if (!tiles && part_h > height)
		part_h = height;
	if (part_w == 0 || part_h == 0 || part_w > UINT16_MAX ||
	    part_h > UINT16_MAX || part_w * part_h > GFXIMAGE_MAX_PIXELS)
		return EINVAL;
	rc = gfximage_create(width, height, image);
	if (rc != EOK)
		return rc;
	across = (width + part_w - 1) / part_w;
	down = (height + part_h - 1) / part_h;
	in_part = samples / planes;
	stride = ((size_t) part_w * in_part * bits + 7) / 8;
	for (unsigned i = 0; i < planes; i++) {
		buf[i] = malloc(stride * part_h);
		if (buf[i] == NULL)
			rc = ENOMEM;
	}

	for (uint32_t part = 0; rc == EOK && part < across * down; part++) {
		const uint32_t x0 = part % across * part_w;
		const uint32_t y0 = part / across * part_h;
		const uint32_t rows = !tiles && height - y0 < part_h ?
		    height - y0 : part_h;

		for (unsigned i = 0; i < planes; i++) {
			uint32_t index = part + i * across * down;
			uint32_t off = get_tag(t, tiles ? tag_tile_offsets :
			    tag_offsets, index, 0);
			uint32_t len = get_tag(t, tiles ? tag_tile_counts :
			    tag_counts, index, size);
			const uint8_t *src = data + off;
			uint8_t *fax;
			void *raw;
			size_t nraw;
			unsigned flags = 0;
			int k = 0;
			int nrows;

			memset(buf[i], photometric == 0 ? 255 : 0,
			    stride * part_h);
			if (off == 0 || off > size)
				continue;
			if (len > size - off)
				len = size - off;
			switch (compression) {
			case 1:
				if (len > stride * rows)
					len = stride * rows;
				memcpy(buf[i], src, len);
				break;
			case 2:
				flags = gfximage_ccitt_align;
				goto fax;
			case 3:
				k = get_tag(t, tag_t4, 0, 0) & 1;
				goto fax;
			case 4:
				k = -1;
			fax:
				if (bits != 1 || in_part != 1) {
					rc = EINVAL;
					break;
				}
				if (get_tag(t, tag_fill_order, 0, 1) == 2)
					flags |= gfximage_ccitt_lsb;
				if (gfximage_ccitt(src, len, k, part_w, rows,
				    flags, &fax, &nrows) != EOK)
					break;
				for (size_t j = 0; j < stride * rows; j++) {
					/* Ones are black here */
					buf[i][j] = fax[j];
				}
				free(fax);
				break;
			case 5:
				(void) decode_lzw(src, len, buf[i],
				    stride * part_h);
				break;
			case 7:
				rc = decode_jpeg(t, src, len, buf[i], stride,
				    part_h, in_part, photometric == 6);
				break;
			case 8:
			case 32946:
				(void) flate_decode(src, len, true,
				    stride * part_h + 1024, &raw, &nraw);
				if (raw != NULL) {
					memcpy(buf[i], raw, nraw < stride *
					    part_h ? nraw : stride * part_h);
					free(raw);
				}
				break;
			case 32773:
				(void) decode_packbits(src, len, buf[i],
				    stride * part_h);
				break;
			default:
				rc = ENOTSUP;
			}
			if (rc == EOK && get_tag(t, tag_predictor, 0, 1) == 2 &&
			    (compression == 5 || compression == 8 ||
			    compression == 32946)) {
				for (uint32_t y = 0; y < part_h; y++) {
					undo_predictor(t, buf[i] + y * stride,
					    part_w, in_part, bits);
				}
			}
		}

		for (uint32_t y = 0; rc == EOK && y < part_h &&
		    y0 + y < height; y++) {
			uint32_t *out = image->pixels +
			    (size_t) (y0 + y) * width + x0;

			for (uint32_t x = 0; x < part_w && x0 + x < width;
			    x++) {
				uint32_t s[max_samples];
				uint32_t a = 255;
				uint32_t index, colors_max;

				for (unsigned i = 0; i < samples; i++) {
					s[i] = planes > 1 ? get_sample(t,
					    buf[i] + y * stride, x, bits,
					    photometric == 3) : get_sample(t,
					    buf[0] + y * stride,
					    (size_t) x * samples + i, bits,
					    photometric == 3);
				}
				if (samples > colors && (extra == 1 ||
				    extra == 2))
					a = s[colors];
				switch (photometric) {
				case 0:
					s[0] = 255 - s[0];
					/* Fallthrough */
				case 1:
					s[1] = s[0];
					s[2] = s[0];
					break;
				case 3:
					colors_max = 1u << (bits < 8 ? bits : 8);
					index = s[0];
					for (int i = 0; i < 3; i++) {
						s[i] = get_tag(t, tag_palette,
						    index + i * colors_max, 0)
						    >> 8;
					}
					break;
				case 5:
					for (int i = 0; i < 3; i++) {
						s[i] = (255 - s[i]) *
						    (255 - s[3]) / 255;
					}
					break;
				}
				if (extra == 1 && a != 255) {
					/* Colors are already multiplied */
					for (int i = 0; i < 3; i++)
						s[i] = s[i] < a ? s[i] : a;
					out[x] = a << 24 | s[0] << 16 |
					    s[1] << 8 | s[2];
				} else {
					out[x] = make_pixel(s[0], s[1], s[2],
					    a);
				}
			}
		}
	}
	for (unsigned i = 0; i < planes; i++)
		free(buf[i]);
	if (rc != EOK) {
		gfximage_fini(image);
		return rc;
	}
	info->frames = frames;
	info->depth = bits * samples;
	info->alpha = samples > colors && (extra == 1 || extra == 2);
	info->dpi_x = get_dpi(t, tag_res_x);
	info->dpi_y = get_dpi(t, tag_res_y);
	return EOK;
}

static uint8_t *put_entry(uint8_t *p, unsigned tag, unsigned type,
    uint32_t count, uint32_t value)
{
	const uint8_t entry[12] = {
		tag, tag >> 8, type, 0, count, count >> 8, count >> 16,
		count >> 24, value, value >> 8, value >> 16, value >> 24
	};

	memcpy(p, entry, 12);
	return p + 12;
}

/** Write a picture in the TIFF format with Deflate compression. */
errno_t tiff_encode(const gfximage_t *image, void **rdata, size_t *rsize)
{
	const size_t count = (size_t) image->width * image->height;
	const size_t tables = 8 + 2 + 12 * 12 + 4 + 8;
	uint8_t *raw = malloc(count * 4);
	uint8_t *file, *p;
	void *packed;
	size_t npacked;
	errno_t rc;

	if (raw == NULL)
		return ENOMEM;
	for (size_t i = 0; i < count; i++) {
		raw[i * 4] = image->pixels[i] >> 16;
		raw[i * 4 + 1] = image->pixels[i] >> 8;
		raw[i * 4 + 2] = image->pixels[i];
		raw[i * 4 + 3] = image->pixels[i] >> 24;
	}
	rc = flate_encode(raw, count * 4, true, &packed, &npacked);
	free(raw);
	if (rc != EOK)
		return rc;
	file = calloc(1, tables + npacked);
	if (file == NULL) {
		free(packed);
		return ENOMEM;
	}
	memcpy(file, "II*\0\x08\0\0\0\x0c\0", 10);
	p = file + 10;
	p = put_entry(p, tag_width, 4, 1, image->width);
	p = put_entry(p, tag_height, 4, 1, image->height);
	p = put_entry(p, tag_bits, 3, 4, tables - 8);
	p = put_entry(p, tag_compression, 3, 1, 8);
	p = put_entry(p, tag_photometric, 3, 1, 2);
	p = put_entry(p, tag_offsets, 4, 1, tables);
	p = put_entry(p, 274, 3, 1, 1);
	p = put_entry(p, tag_samples, 3, 1, 4);
	p = put_entry(p, tag_rows, 4, 1, image->height);
	p = put_entry(p, tag_counts, 4, 1, npacked);
	p = put_entry(p, tag_planar, 3, 1, 1);
	p = put_entry(p, tag_extra, 3, 1, 1);
	p += 4;
	for (int i = 0; i < 4; i++)
		p[i * 2] = 8;
	memcpy(file + tables, packed, npacked);
	free(packed);
	*rdata = file;
	*rsize = tables + npacked;
	return EOK;
}

/** @}
 */
