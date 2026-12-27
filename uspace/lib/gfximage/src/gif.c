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
 * @file Reader of pictures in the GIF format including animations
 */

#include <errno.h>
#include <mem.h>
#include <stdbool.h>
#include <stdlib.h>
#include "../private/formats.h"

typedef struct {
	const uint8_t *data;
	size_t size;
	size_t pos;
	/** Rest of the current block */
	unsigned block;
	uint32_t bits;
	int nbits;
} reader_t;

/** Get a code, returns negative number at the end. */
static int get_code(reader_t *rd, int count)
{
	int code;

	while (rd->nbits < count) {
		if (rd->pos >= rd->size)
			return -1;
		if (rd->block == 0) {
			rd->block = rd->data[rd->pos++];
			if (rd->block == 0) {
				/* The end was read */
				--rd->pos;
				return -1;
			}
			continue;
		}
		rd->bits |= (uint32_t) rd->data[rd->pos++] << rd->nbits;
		rd->nbits += 8;
		--rd->block;
	}
	code = rd->bits & ((1 << count) - 1);
	rd->bits >>= count;
	rd->nbits -= count;
	return code;
}

/** Decode compressed indexes of colors. */
static void decode_lzw(reader_t *rd, int min_bits, uint8_t *out, size_t size)
{
	uint16_t prefix[4096];
	uint8_t suffix[4096];
	uint8_t stack[4097];
	const int clear = 1 << min_bits;
	int bits = min_bits + 1;
	int next = clear + 2;
	int last = -1;
	uint8_t first = 0;
	size_t pos = 0;

	for (int i = 0; i < clear; i++) {
		prefix[i] = 0;
		suffix[i] = i;
	}
	while (pos < size) {
		int code = get_code(rd, bits);
		int depth = 0;
		int cur;

		if (code < 0 || code == clear + 1)
			return;
		if (code == clear) {
			bits = min_bits + 1;
			next = clear + 2;
			last = -1;
			continue;
		}
		cur = code;
		if (code >= next) {
			if (code > next || last < 0)
				return;
			stack[depth++] = first;
			cur = last;
		}
		while (cur >= clear) {
			if (cur < clear + 2 || depth >= 4096)
				return;
			stack[depth++] = suffix[cur];
			cur = prefix[cur];
		}
		first = suffix[cur];
		stack[depth++] = first;
		if (last >= 0 && next < 4096) {
			prefix[next] = last;
			suffix[next++] = first;
			if (next == 1 << bits && bits < 12)
				++bits;
		}
		last = code;
		while (depth > 0 && pos < size)
			out[pos++] = stack[--depth];
	}
}

static void read_palette(const uint8_t *p, unsigned count, uint32_t *palette)
{
	for (unsigned i = 0; i < count; i++) {
		palette[i] = make_pixel(p[i * 3], p[i * 3 + 1], p[i * 3 + 2],
		    255);
	}
}

/** Read a picture in the GIF format.
 *
 * Frames can change only a part of the picture, therefore the previous ones
 * have to be decoded too.
 */
errno_t gif_decode(const uint8_t *data, size_t size, unsigned frame,
    gfximage_t *image, gfximage_info_t *info)
{
	const int width = le16(data + 6);
	const int height = le16(data + 8);
	uint32_t global[256] = { 0 };
	uint32_t local[256];
	uint32_t *saved = NULL;
	reader_t rd = { .data = data, .size = size, .pos = 13 };
	unsigned frames = 0;
	unsigned delay = 0;
	int transparent = -1;
	int dispose = 0;
	bool found = false;
	errno_t rc;

	rc = gfximage_create(width, height, image);
	if (rc != EOK)
		return rc;
	if ((data[10] & 128) != 0) {
		unsigned count = 2u << (data[10] & 7);

		if (size - rd.pos < count * 3)
			goto finish;
		read_palette(data + rd.pos, count, global);
		rd.pos += count * 3;
	}

	while (rd.pos < size) {
		uint8_t kind = data[rd.pos++];

		if (kind == 0x21) {
			if (size - rd.pos < 7)
				break;
			if (data[rd.pos] == 0xf9) {
				const uint8_t *p = data + rd.pos + 2;

				transparent = (p[0] & 1) != 0 ? p[3] : -1;
				dispose = p[0] >> 2 & 7;
				delay = le16(p + 1) * 10;
			}
			++rd.pos;
		} else if (kind == 0x2c) {
			const uint8_t *p = data + rd.pos;
			const uint32_t *palette = global;
			int x0, y0, w, h, min_bits;
			uint8_t *pixels;
			bool interlace;

			if (size - rd.pos < 10)
				break;
			x0 = le16(p);
			y0 = le16(p + 2);
			w = le16(p + 4);
			h = le16(p + 6);
			interlace = (p[8] & 64) != 0;
			rd.pos += 9;
			if ((p[8] & 128) != 0) {
				unsigned count = 2u << (p[8] & 7);

				if (size - rd.pos < count * 3 + 1)
					break;
				memset(local, 0, sizeof(local));
				read_palette(data + rd.pos, count, local);
				rd.pos += count * 3;
				palette = local;
			}
			min_bits = data[rd.pos++];
			if (min_bits < 1 || min_bits > 8 || w == 0 || h == 0 ||
			    (unsigned) w * h > GFXIMAGE_MAX_PIXELS)
				break;

			if (found) {
				/* Only the number of frames is needed */
				rd.block = 0;
			} else {
				pixels = malloc((size_t) w * h);
				if (pixels == NULL) {
					rc = ENOMEM;
					break;
				}
				memset(pixels, transparent >= 0 ? transparent :
				    data[11], (size_t) w * h);
				rd.block = 0;
				rd.bits = 0;
				rd.nbits = 0;
				decode_lzw(&rd, min_bits, pixels,
				    (size_t) w * h);
				if (dispose == 3 && frame > frames) {
					free(saved);
					saved = malloc((size_t) width * height *
					    sizeof(uint32_t));
					if (saved != NULL)
						memcpy(saved, image->pixels,
						    (size_t) width * height *
						    sizeof(uint32_t));
				}
				for (int i = 0, y = 0, step = 8, start = 0;
				    i < h; i++) {
					const uint8_t *src = pixels +
					    (size_t) i * w;
					uint32_t *dst = image->pixels +
					    (size_t) (y0 + (interlace ? y :
					    i)) * width + x0;
					int line = y0 + (interlace ? y : i);

					if (interlace) {
						y += step;
						while (y >= h && step > 1) {
							/* 8, 8, 4, 2 */
							if (start == 0) {
								start = 4;
							} else {
								step /= 2;
								start /= 2;
							}
							y = start;
						}
					}
					if (line >= height)
						continue;
					for (int x = 0; x < w && x0 + x <
					    width; x++) {
						if (src[x] != transparent)
							dst[x] =
							    palette[src[x]];
					}
				}
				free(pixels);
				if (frame == frames) {
					info->delay = delay;
					found = true;
				} else if (dispose == 2) {
					for (int y = y0; y < y0 + h &&
					    y < height; y++) {
						for (int x = x0; x < x0 + w &&
						    x < width; x++)
							image->pixels[(size_t)
							    y * width + x] = 0;
					}
				} else if (dispose == 3 && saved != NULL) {
					memcpy(image->pixels, saved,
					    (size_t) width * height *
					    sizeof(uint32_t));
				}
			}
			++frames;
			transparent = -1;
			dispose = 0;
			/* Rest of the last block that was read */
			rd.pos += rd.block;
		} else {
			break;
		}
		while (rd.pos < size && data[rd.pos] != 0)
			rd.pos += data[rd.pos] + 1;
		++rd.pos;
	}
finish:
	free(saved);
	if (rc == EOK && !found)
		rc = frames > 0 ? ENOENT : EINVAL;
	if (rc != EOK) {
		gfximage_fini(image);
		return rc;
	}
	info->frames = frames;
	info->depth = (data[10] & 7) + 1;
	info->alpha = true;
	return EOK;
}

/** @}
 */
