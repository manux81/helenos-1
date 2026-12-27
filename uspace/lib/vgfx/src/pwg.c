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

/** @addtogroup libvgfx
 * @{
 */
/**
 * @file PWG Raster
 */

#include <errno.h>
#include <mem.h>
#include <stdlib.h>
#include <str.h>
#include <vgfx/bitmap.h>
#include <vgfx/context.h>
#include <vgfx/fix.h>
#include <vgfx/pwg.h>

enum {
	header_size = 1796,
	/** Height of a band in pixels */
	band_height = 64,
	/** Data are given to the caller in parts of about this size */
	buffer_size = 32768,
	/** Color spaces */
	space_black = 3,
	space_gray = 18,
	space_rgb = 19
};

/** Offsets of numbers in the header of a page */
enum {
	off_duplex = 272,
	off_resolution = 276,
	off_copies = 340,
	off_page_size = 352,
	off_tumble = 368,
	off_width = 372,
	off_height = 376,
	off_bits_color = 384,
	off_bits_pixel = 388,
	off_line = 392,
	off_order = 396,
	off_space = 400,
	off_colors = 420,
	off_total = 452,
	off_cross = 456,
	off_feed = 460,
	off_box = 464,
	off_size_name = 1732
};

/** Encoder of a page */
typedef struct {
	vgfx_pwg_write_t write;
	void *arg;
	uint8_t *buf;
	size_t used;
	size_t alloc;
	/** Line that has not been written yet and how many times it repeats */
	uint8_t *line;
	unsigned repeat;
	size_t line_size;
	/** Bytes per pixel, one for packed bits */
	size_t unit;
	errno_t rc;
} encoder_t;

/** Order of dots for black and white */
static const uint8_t bayer[8][8] = {
	{ 0, 32, 8, 40, 2, 34, 10, 42 },
	{ 48, 16, 56, 24, 50, 18, 58, 26 },
	{ 12, 44, 4, 36, 14, 46, 6, 38 },
	{ 60, 28, 52, 20, 62, 30, 54, 22 },
	{ 3, 35, 11, 43, 1, 33, 9, 41 },
	{ 51, 19, 59, 27, 49, 17, 57, 25 },
	{ 15, 47, 7, 39, 13, 45, 5, 37 },
	{ 63, 31, 55, 23, 61, 29, 53, 21 }
};

static void put32(uint8_t *p, uint32_t v)
{
	p[0] = v >> 24;
	p[1] = v >> 16;
	p[2] = v >> 8;
	p[3] = v;
}

/** Write start of the file. */
errno_t vgfx_pwg_begin(vgfx_pwg_write_t write, void *arg)
{
	return write(arg, "RaS2", 4);
}

static void flush(encoder_t *enc)
{
	if (enc->rc == EOK && enc->used > 0)
		enc->rc = enc->write(enc->arg, enc->buf, enc->used);
	enc->used = 0;
}

/** Compress the remembered line. */
static void write_line(encoder_t *enc)
{
	const uint8_t *line = enc->line;
	size_t unit = enc->unit;
	size_t count = enc->line_size / unit;
	size_t i = 0;

	if (enc->repeat == 0)
		return;
	/* The worst case is one more byte for every 128 pixels */
	if (enc->used + enc->line_size + count / 128 + 2 > enc->alloc)
		flush(enc);

	enc->buf[enc->used++] = enc->repeat - 1;
	while (i < count) {
		size_t n = 1;

		/* Pixels that are the same */
		while (i + n < count && n < 128 && memcmp(line + i * unit,
		    line + (i + n) * unit, unit) == 0)
			++n;
		if (n > 1 || i + 1 == count) {
			enc->buf[enc->used++] = n - 1;
			memcpy(enc->buf + enc->used, line + i * unit, unit);
			enc->used += unit;
			i += n;
			continue;
		}

		/* Pixels that differ from the next one */
		while (i + n < count && n < 128 && (i + n + 1 == count ||
		    memcmp(line + (i + n) * unit, line + (i + n + 1) * unit,
		    unit) != 0))
			++n;
		if (n == 1)
			enc->buf[enc->used++] = 0;
		else
			enc->buf[enc->used++] = 257 - n;
		memcpy(enc->buf + enc->used, line + i * unit, n * unit);
		enc->used += n * unit;
		i += n;
	}
	enc->repeat = 0;
}

static void add_line(encoder_t *enc, const uint8_t *line)
{
	if (enc->repeat > 0 && enc->repeat < 256 &&
	    memcmp(enc->line, line, enc->line_size) == 0) {
		++enc->repeat;
		return;
	}
	write_line(enc);
	memcpy(enc->line, line, enc->line_size);
	enc->repeat = 1;
}

static uint8_t gray(uint32_t p)
{
	return (((p >> 16) & 255) * 77 + ((p >> 8) & 255) * 150 +
	    (p & 255) * 29 + 128) >> 8;
}

/** Convert row of pixels to the format of the printer. */
static void convert(const uint32_t *pixels, int width, int y,
    vgfx_pwg_color_t color, uint8_t *line)
{
	switch (color) {
	case vgfx_pwg_black:
		memset(line, 0, (width + 7) / 8);
		for (int x = 0; x < width; x++) {
			/* One is black */
			if (gray(pixels[x]) < bayer[y & 7][x & 7] * 4 + 2)
				line[x / 8] |= 0x80 >> (x & 7);
		}
		break;
	case vgfx_pwg_gray:
		for (int x = 0; x < width; x++)
			line[x] = gray(pixels[x]);
		break;
	case vgfx_pwg_rgb:
		for (int x = 0; x < width; x++) {
			*line++ = pixels[x] >> 16;
			*line++ = pixels[x] >> 8;
			*line++ = pixels[x];
		}
		break;
	}
}

static void make_header(const vgfx_pwg_params_t *params, vgfx_fix_t width,
    vgfx_fix_t height, const char *name, int w, int h, size_t line_size,
    int cross, int feed, uint8_t *head)
{
	unsigned bits = params->color == vgfx_pwg_black ? 1 : 8;
	unsigned colors = params->color == vgfx_pwg_rgb ? 3 : 1;

	memset(head, 0, header_size);
	memcpy(head, "PwgRaster", 9);
	put32(head + off_duplex, params->duplex);
	put32(head + off_resolution, params->resolution);
	put32(head + off_resolution + 4, params->resolution);
	put32(head + off_copies, 1);
	put32(head + off_page_size, (width + vgfx_fix_half) >> vgfx_fix_shift);
	put32(head + off_page_size + 4,
	    (height + vgfx_fix_half) >> vgfx_fix_shift);
	put32(head + off_tumble, params->duplex && params->short_edge);
	put32(head + off_width, w);
	put32(head + off_height, h);
	put32(head + off_bits_color, bits);
	put32(head + off_bits_pixel, bits * colors);
	put32(head + off_line, line_size);
	put32(head + off_space, params->color == vgfx_pwg_rgb ? space_rgb :
	    params->color == vgfx_pwg_gray ? space_gray : space_black);
	put32(head + off_colors, colors);
	put32(head + off_total, params->pages);
	put32(head + off_cross, cross);
	put32(head + off_feed, feed);
	put32(head + off_box + 8, w);
	put32(head + off_box + 12, h);
	str_cpy((char *) head + off_size_name, 64, name);
}

/** Write one page.
 *
 * @param params Parameters
 * @param number Number of the page from zero, odd ones are back sides
 * @param width Width of the page in points
 * @param height Height of the page
 * @param name Name of the paper, for example iso_a4_210x297mm
 * @param draw Function that draws the page
 * @param draw_arg Its argument
 * @param write Function that receives the data
 * @param write_arg Its argument
 */
errno_t vgfx_pwg_page(const vgfx_pwg_params_t *params, uint32_t number,
    vgfx_fix_t width, vgfx_fix_t height, const char *name,
    vgfx_pwg_draw_t draw, void *draw_arg, vgfx_pwg_write_t write,
    void *write_arg)
{
	/* Printers expect sizes rounded down */
	int w = ((int64_t) width * params->resolution / 72 + 64) >>
	    vgfx_fix_shift;
	int h = ((int64_t) height * params->resolution / 72 + 64) >>
	    vgfx_fix_shift;
	vgfx_fix_t scale = (int64_t) params->resolution * vgfx_fix_one / 72;
	size_t line_size = params->color == vgfx_pwg_rgb ? (size_t) w * 3 :
	    params->color == vgfx_pwg_gray ? (size_t) w : (size_t) (w + 7) / 8;
	encoder_t enc = {
		.write = write,
		.arg = write_arg,
		.line_size = line_size,
		.unit = params->color == vgfx_pwg_rgb ? 3 : 1,
		.alloc = buffer_size > 2 * line_size ? buffer_size :
		    2 * line_size + 1024
	};
	uint8_t head[header_size];
	uint32_t *pixels = NULL;
	uint8_t *line = NULL;
	int cross = 1;
	int feed = 1;

	if (params->resolution < 50 || params->resolution > 2400 || w <= 0 ||
	    h <= 0 || w > INT16_MAX || h > INT16_MAX)
		return EINVAL;

	if (params->duplex && (number & 1) != 0) {
		switch (params->back) {
		case vgfx_pwg_back_normal:
			break;
		case vgfx_pwg_back_flipped:
			cross = params->short_edge ? -1 : 1;
			feed = -cross;
			break;
		case vgfx_pwg_back_rotated:
			cross = feed = params->short_edge ? 1 : -1;
			break;
		case vgfx_pwg_back_tumble:
			cross = feed = params->short_edge ? -1 : 1;
			break;
		}
	}

	enc.buf = malloc(enc.alloc);
	enc.line = malloc(line_size);
	line = malloc(line_size);
	pixels = malloc((size_t) w * band_height * sizeof(uint32_t));
	if (enc.buf == NULL || enc.line == NULL || line == NULL ||
	    pixels == NULL) {
		enc.rc = ENOMEM;
		goto exit;
	}

	make_header(params, width, height, name, w, h, line_size, cross, feed,
	    head);
	enc.rc = write(write_arg, head, sizeof(head));

	for (int top = 0; top < h && enc.rc == EOK; top += band_height) {
		int rows = h - top < band_height ? h - top : band_height;
		const vgfx_surface_t surface = {
			.pixels = pixels, .width = w, .height = rows, .stride = w
		};
		const vgfx_matrix_t base = {
			cross * scale, 0, 0, feed * scale,
			cross < 0 ? VGFX_FIX(w) : 0,
			VGFX_FIX((feed < 0 ? h : 0) - top)
		};
		/* One more pixel because of rounding */
		int y0 = feed < 0 ? h - top - rows : top;
		const vgfx_rect_t visible = {
			{ 0, vgfx_fix_div(VGFX_FIX(y0 - 1), scale) },
			{ width, vgfx_fix_div(VGFX_FIX(y0 + rows + 1), scale) }
		};
		vgfx_context_t *ctx;

		for (size_t i = 0; i < (size_t) w * rows; i++)
			pixels[i] = 0xffffffff;
		enc.rc = vgfx_bitmap_context_create(&surface, &base, &ctx);
		if (enc.rc != EOK)
			break;
		enc.rc = draw(draw_arg, ctx, &visible);
		vgfx_context_destroy(ctx);

		for (int y = 0; y < rows && enc.rc == EOK; y++) {
			convert(pixels + (size_t) y * w, w, top + y,
			    params->color, line);
			add_line(&enc, line);
		}
	}
	write_line(&enc);
	flush(&enc);
exit:
	free(pixels);
	free(line);
	free(enc.line);
	free(enc.buf);
	return enc.rc;
}

/** @}
 */
