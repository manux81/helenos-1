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
 *
 * Files come also from the Internet, nothing in them is trusted.
 */

#include <errno.h>
#include <gfximage/image.h>
#include <mem.h>
#include <stdio.h>
#include <stdlib.h>
#include "../private/formats.h"

/** Find out format of a file from its content.
 *
 * TGA has no signature, therefore its header is only checked for values that
 * make sense.
 */
gfximage_format_t gfximage_identify(const void *data, size_t size)
{
	const uint8_t *p = data;

	if (size < 18)
		return gfximage_unknown;
	if (memcmp(p, "\x89PNG\r\n\x1a\n", 8) == 0)
		return gfximage_png;
	if (p[0] == 0xff && p[1] == 0xd8 && p[2] == 0xff)
		return gfximage_jpeg;
	if (p[0] == 'B' && p[1] == 'M' && le32(p + 10) < size)
		return gfximage_bmp;
	if (memcmp(p, "GIF87a", 6) == 0 || memcmp(p, "GIF89a", 6) == 0)
		return gfximage_gif;
	if (memcmp(p, "II*\0", 4) == 0 || memcmp(p, "MM\0*", 4) == 0)
		return gfximage_tiff;
	if (p[1] <= 1 && (p[2] & ~8) >= 1 && (p[2] & ~8) <= 3 && le16(p + 12) > 0 &&
	    le16(p + 14) > 0 && (p[16] == 8 || p[16] == 16 ||
	    p[16] == 24 || p[16] == 32) &&
	    (p[17] & 0xc0) == 0)
		return gfximage_tga;
	return gfximage_unknown;
}

const char *gfximage_format_name(gfximage_format_t format)
{
	switch (format) {
	case gfximage_png:
		return "PNG";
	case gfximage_jpeg:
		return "JPEG";
	case gfximage_bmp:
		return "BMP";
	case gfximage_gif:
		return "GIF";
	case gfximage_tiff:
		return "TIFF";
	case gfximage_tga:
		return "TGA";
	default:
		return "unknown";
	}
}

/** Create transparent picture. */
errno_t gfximage_create(int width, int height, gfximage_t *image)
{
	if (width <= 0 || height <= 0 || width > UINT16_MAX ||
	    height > UINT16_MAX ||
	    (unsigned) width * (unsigned) height > GFXIMAGE_MAX_PIXELS)
		return ELIMIT;
	image->pixels = calloc((size_t) width * height, sizeof(uint32_t));
	if (image->pixels == NULL)
		return ENOMEM;
	image->width = width;
	image->height = height;
	return EOK;
}

/** Free pixels of a picture. */
void gfximage_fini(gfximage_t *image)
{
	free(image->pixels);
	image->pixels = NULL;
	image->width = 0;
	image->height = 0;
}

/** Get color of a pixel in TGA. */
static uint32_t tga_pixel(const uint8_t *p, unsigned bytes)
{
	switch (bytes) {
	case 1:
		return make_pixel(p[0], p[0], p[0], 255);
	case 2:
		return make_pixel((le16(p) >> 10 & 31) * 255 / 31,
		    (le16(p) >> 5 & 31) * 255 / 31, (le16(p) & 31) * 255 / 31,
		    255);
	case 3:
		return make_pixel(p[2], p[1], p[0], 255);
	default:
		return make_pixel(p[2], p[1], p[0], p[3]);
	}
}

/** Read a picture in the TGA format.
 *
 * It does not need a graphic context, unlike decode_tga(), and it knows also
 * compressed pictures and palettes.
 */
static errno_t tga_decode(const uint8_t *data, size_t size, unsigned frame,
    gfximage_t *image, gfximage_info_t *info)
{
	const int width = le16(data + 12);
	const int height = le16(data + 14);
	const unsigned bytes = (data[16] + 7) / 8;
	const unsigned cbytes = (data[7] + 7) / 8;
	const size_t count = (size_t) width * height;
	const uint8_t *cmap = data + 18 + data[0];
	const size_t ncmap = data[1] != 0 ? le16(data + 5) : 0;
	const uint8_t *p = cmap + ncmap * cbytes;
	const uint8_t *end = data + size;
	const bool packed = (data[2] & 8) != 0;
	unsigned run = 0;
	bool repeat = false;
	uint32_t color = 0;
	errno_t rc;

	(void) frame;
	if ((data[2] & 7) == 1 && (ncmap == 0 || bytes != 1 || cbytes < 2))
		return EINVAL;
	if (18 + (size_t) data[0] + ncmap * cbytes > size)
		return EINVAL;
	rc = gfximage_create(width, height, image);
	if (rc != EOK)
		return rc;

	for (size_t i = 0; i < count; i++) {
		int x = i % width;
		int y = i / width;

		if (packed && run == 0) {
			if (p >= end)
				break;
			repeat = (*p & 128) != 0;
			run = (*p++ & 127) + 1;
			if ((size_t) (end - p) < bytes)
				break;
		}
		if ((size_t) (end - p) < bytes)
			break;
		if ((data[2] & 7) == 1) {
			size_t j = *p - le16(data + 3);

			color = j < ncmap ? tga_pixel(cmap + j * cbytes,
			    cbytes) : 0xff000000;
		} else {
			color = tga_pixel(p, bytes);
		}
		if (packed)
			--run;
		if (!repeat || run == 0)
			p += bytes;
		if ((data[17] & 32) == 0)
			y = height - 1 - y;
		if ((data[17] & 16) != 0)
			x = width - 1 - x;
		image->pixels[(size_t) y * width + x] = color;
	}
	info->depth = data[16];
	info->alpha = bytes == 4;
	return EOK;
}

/** Decode picture in any supported format.
 *
 * @param data File
 * @param size Size of the file
 * @param frame Number of the picture if there are more of them
 * @param image Place to store the picture, gfximage_fini() frees it
 * @param info Place to store information about the file or @c NULL
 * @return EOK on success, ENOTSUP if the format is not supported, ENOENT if
 *         the frame does not exist, EINVAL if data are not valid, ENOMEM if
 *         out of memory
 */
errno_t gfximage_decode(const void *data, size_t size, unsigned frame,
    gfximage_t *image, gfximage_info_t *info)
{
	static const decode_t readers[] = {
		[gfximage_png] = png_decode,
		[gfximage_jpeg] = jpeg_decode,
		[gfximage_bmp] = bmp_decode,
		[gfximage_gif] = gif_decode,
		[gfximage_tiff] = tiff_decode,
		[gfximage_tga] = tga_decode
	};
	gfximage_info_t found = { .frames = 1 };
	errno_t rc;

	memset(image, 0, sizeof(*image));
	found.format = gfximage_identify(data, size);
	if (found.format == gfximage_unknown)
		return ENOTSUP;
	rc = readers[found.format](data, size, frame, image, &found);
	if (rc == EOK && info != NULL)
		*info = found;
	return rc;
}

/** Read a picture that will be displayed smaller.
 *
 * The result has the same proportions, but it can have fewer pixels if the
 * format allows it. It is never smaller than the given size, unless the
 * original is.
 */
errno_t gfximage_decode_small(const void *data, size_t size, int width,
    int height, gfximage_t *image, gfximage_info_t *info)
{
	gfximage_info_t found = { .frames = 1, .format = gfximage_jpeg };
	errno_t rc;

	if (gfximage_identify(data, size) != gfximage_jpeg)
		return gfximage_decode(data, size, 0, image, info);
	memset(image, 0, sizeof(*image));
	rc = jpeg_decode_small(data, size, width, height, image, &found);
	if (rc == EOK && info != NULL)
		*info = found;
	return rc;
}

/** Get size of a picture from its header.
 *
 * @return EOK on success, ENOTSUP if the picture has to be decoded to know it
 */
errno_t gfximage_size(const void *data, size_t size, int *width, int *height)
{
	const uint8_t *p = data;

	switch (gfximage_identify(data, size)) {
	case gfximage_png:
		if (size < 24)
			return EINVAL;
		*width = p[16] << 24 | p[17] << 16 | p[18] << 8 | p[19];
		*height = p[20] << 24 | p[21] << 16 | p[22] << 8 | p[23];
		break;
	case gfximage_gif:
		if (size < 10)
			return EINVAL;
		*width = le16(p + 6);
		*height = le16(p + 8);
		break;
	case gfximage_jpeg:
		if (jpeg_size(data, size, width, height) != EOK)
			return EINVAL;
		break;
	default:
		return ENOTSUP;
	}
	if (*width <= 0 || *height <= 0 || *width > UINT16_MAX ||
	    *height > UINT16_MAX ||
	    (unsigned) *width * (unsigned) *height > GFXIMAGE_MAX_PIXELS)
		return ELIMIT;
	return EOK;
}

/** Read picture from a file, see gfximage_decode(). */
errno_t gfximage_load(const char *path, unsigned frame, gfximage_t *image,
    gfximage_info_t *info)
{
	void *data = NULL;
	errno_t rc = EIO;
	long size;
	FILE *f;

	f = fopen(path, "rb");
	if (f == NULL)
		return errno;
	/*
	 * A task started without standard streams gets descriptors 0 to 2
	 * for regular files and libc does not buffer those by default.
	 */
	setvbuf(f, NULL, _IOFBF, BUFSIZ);
	if (fseek(f, 0, SEEK_END) == 0 && (size = ftell(f)) >= 0 &&
	    fseek(f, 0, SEEK_SET) == 0) {
		if (size > GFXIMAGE_MAX_FILE) {
			rc = ELIMIT;
		} else {
			data = malloc(size + 1);
			if (data == NULL)
				rc = ENOMEM;
			else if (fread(data, 1, size, f) == (size_t) size)
				rc = gfximage_decode(data, size, frame, image,
				    info);
		}
	}
	free(data);
	fclose(f);
	return rc;
}

/** Make a file with a picture.
 *
 * @param image Picture
 * @param format Format, PNG, JPEG, BMP and TIFF can be written
 * @param quality Quality of JPEG from 1 to 100
 * @param rdata Place to store pointer to the file, the caller frees it
 * @param rsize Place to store size of the file
 * @return EOK on success, ENOTSUP if the format cannot be written, ENOMEM if
 *         out of memory
 */
errno_t gfximage_encode(const gfximage_t *image, gfximage_format_t format,
    unsigned quality, void **rdata, size_t *rsize)
{
	switch (format) {
	case gfximage_png:
		return png_encode(image, rdata, rsize);
	case gfximage_jpeg:
		return jpeg_encode(image, quality, rdata, rsize);
	case gfximage_bmp:
		return bmp_encode(image, rdata, rsize);
	case gfximage_tiff:
		return tiff_encode(image, rdata, rsize);
	default:
		return ENOTSUP;
	}
}

/** @}
 */
