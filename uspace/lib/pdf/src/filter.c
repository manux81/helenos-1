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

/** @addtogroup libpdf
 * @{
 */
/**
 * @file Decoding of streams
 */

#include <flate.h>
#include <mem.h>
#include <stdlib.h>
#include <str.h>
#include "../private/object.h"

/** Limit of a decoded stream, small files could need all memory */
#define MAX_DATA	((size_t) 512 * 1024 * 1024)

typedef struct {
	uint8_t *data;
	size_t size;
	size_t alloc;
} buffer_t;

static bool put(buffer_t *buf, const void *data, size_t size)
{
	if (size > buf->alloc - buf->size) {
		size_t alloc = buf->alloc * 2 + size + 256;
		uint8_t *p;

		if (alloc > MAX_DATA)
			return false;
		p = realloc(buf->data, alloc);
		if (p == NULL)
			return false;
		buf->data = p;
		buf->alloc = alloc;
	}
	memcpy(buf->data + buf->size, data, size);
	buf->size += size;
	return true;
}

static bool put_byte(buffer_t *buf, uint8_t byte)
{
	if (buf->size < buf->alloc) {
		buf->data[buf->size++] = byte;
		return true;
	}
	return put(buf, &byte, 1);
}

static void decode_hex(const uint8_t *src, size_t size, buffer_t *out)
{
	int digits = 0;
	int value = 0;

	for (size_t i = 0; i < size && src[i] != '>'; i++) {
		int c = src[i];
		int d = c >= '0' && c <= '9' ? c - '0' :
		    c >= 'a' && c <= 'f' ? c - 'a' + 10 :
		    c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;

		if (d < 0)
			continue;
		value = value << 4 | d;
		if (++digits % 2 == 0 && !put_byte(out, value))
			return;
	}
	if (digits % 2 != 0)
		(void) put_byte(out, value << 4);
}

static void decode_85(const uint8_t *src, size_t size, buffer_t *out)
{
	uint32_t value = 0;
	int count = 0;

	for (size_t i = 0; i < size && src[i] != '~'; i++) {
		int c = src[i];

		if (c == 'z' && count == 0) {
			if (!put(out, "\0\0\0\0", 4))
				return;
			continue;
		}
		if (c < '!' || c > 'u')
			continue;
		value = value * 85 + c - '!';
		if (++count == 5) {
			uint8_t b[4] = { value >> 24, value >> 16, value >> 8,
			    value };

			if (!put(out, b, 4))
				return;
			value = 0;
			count = 0;
		}
	}
	if (count > 1) {
		uint8_t b[4];

		for (int i = count; i < 5; i++)
			value = value * 85 + 84;
		b[0] = value >> 24;
		b[1] = value >> 16;
		b[2] = value >> 8;
		b[3] = value;
		(void) put(out, b, count - 1);
	}
}

static void decode_runs(const uint8_t *src, size_t size, buffer_t *out)
{
	size_t i = 0;

	while (i < size && src[i] != 128) {
		size_t n = src[i++];

		if (n < 128) {
			n = n + 1 < size - i ? n + 1 : size - i;
			if (!put(out, src + i, n))
				return;
			i += n;
		} else if (i < size) {
			for (n = 257 - n; n > 0; n--) {
				if (!put_byte(out, src[i]))
					return;
			}
			++i;
		}
	}
}

static void decode_lzw(const uint8_t *src, size_t size, int early,
    buffer_t *out)
{
	uint16_t prefix[4096];
	uint8_t suffix[4096];
	uint8_t stack[4097];
	uint32_t bits = 0;
	int nbits = 0;
	int width = 9;
	int next = 258;
	int last = -1;
	uint8_t first = 0;

	for (size_t i = 0; i < size;) {
		int code, cur;
		int depth = 0;

		while (nbits < width && i < size) {
			bits = bits << 8 | src[i++];
			nbits += 8;
		}
		if (nbits < width)
			return;
		/* More codes can be in the last bytes, they are read below */
		code = bits >> (nbits - width) & ((1 << width) - 1);
		nbits -= width;
		if (code == 257)
			return;
		if (code == 256) {
			width = 9;
			next = 258;
			last = -1;
			continue;
		}
		cur = code;
		if (code >= next) {
			if (last < 0)
				return;
			stack[depth++] = first;
			cur = last;
		}
		while (cur > 257 && depth < 4096) {
			stack[depth++] = suffix[cur];
			cur = prefix[cur];
		}
		if (cur > 255)
			return;
		first = cur;
		stack[depth++] = first;
		while (depth > 0) {
			if (!put_byte(out, stack[--depth]))
				return;
		}
		if (last >= 0 && next < 4096) {
			prefix[next] = last;
			suffix[next++] = first;
		}
		if (next + early >= 1 << width && width < 12)
			++width;
		last = code < next ? code : next - 1;
	}
}

/** Undo storing of differences. */
static void undo_predictor(pdf_doc_t *doc, const obj_t *parms, uint8_t *data,
    size_t *size)
{
	int predictor = dict_int(doc, parms, "Predictor", 1);
	int colors = dict_int(doc, parms, "Colors", 1);
	int bits = dict_int(doc, parms, "BitsPerComponent", 8);
	int columns = dict_int(doc, parms, "Columns", 1);
	size_t bpp, row, out = 0;

	if (predictor < 2 || colors < 1 || colors > 64 || bits < 1 ||
	    bits > 16 || columns < 1 || columns > 1000000)
		return;
	bpp = (colors * bits + 7) / 8;
	row = ((size_t) columns * colors * bits + 7) / 8;

	if (predictor == 2) {
		if (bits != 8)
			return;
		for (size_t y = 0; y + row <= *size; y += row) {
			for (size_t x = bpp; x < row; x++)
				data[y + x] += data[y + x - bpp];
		}
		return;
	}
	for (size_t in = 0; in < *size; in += row + 1) {
		uint8_t type = data[in];
		size_t n = *size - in - 1 < row ? *size - in - 1 : row;
		uint8_t *cur = data + out;
		const uint8_t *up = out > 0 ? cur - row : NULL;

		memmove(cur, data + in + 1, n);
		for (size_t x = 0; x < n; x++) {
			int a = x >= bpp ? cur[x - bpp] : 0;
			int b = up != NULL ? up[x] : 0;
			int c = x >= bpp && up != NULL ? up[x - bpp] : 0;
			int p, pa, pb, pc;

			switch (type) {
			case 1:
				cur[x] += a;
				break;
			case 2:
				cur[x] += b;
				break;
			case 3:
				cur[x] += (a + b) / 2;
				break;
			case 4:
				p = a + b - c;
				pa = p > a ? p - a : a - p;
				pb = p > b ? p - b : b - p;
				pc = p > c ? p - c : c - p;
				cur[x] += pa <= pb && pa <= pc ? a :
				    pb <= pc ? b : c;
				break;
			}
		}
		out += n;
		if (n < row)
			break;
	}
	*size = out;
}

/** Decode data by filters from a dictionary.
 *
 * Formats of pictures are not decoded.
 *
 * @param dict Dictionary of the stream or of an inline picture
 * @param data Data, it is freed or returned
 * @param rfilter Place to store what remains to be decoded, or @c NULL if it
 *                would be an error
 * @param rparms Place to store parameters of that format or @c NULL
 */
errno_t filter_data(pdf_doc_t *doc, const obj_t *dict, uint8_t *data,
    size_t size, uint8_t **rdata, size_t *rsize, filter_t *rfilter,
    obj_t **rparms)
{
	obj_t *filters = dict_get2(doc, dict, "Filter", "F");
	obj_t *parms = dict_get2(doc, dict, "DecodeParms", "DP");
	size_t count = filters->type == obj_array ? filters->count :
	    filters->type == obj_name ? 1 : 0;

	if (rfilter != NULL)
		*rfilter = filter_none;
	if (count > 16)
		goto invalid;
	for (size_t i = 0; i < count; i++) {
		obj_t *name = filters->type == obj_array ?
		    array_get(doc, filters, i) : filters;
		obj_t *parm = parms->type == obj_array ?
		    array_get(doc, parms, i) : parms;
		buffer_t out = { NULL, 0, 0 };
		filter_t format = filter_none;
		const char *s;
		void *flat = NULL;

		if (name->type != obj_name)
			goto invalid;
		s = name->str;
		if (str_cmp(s, "FlateDecode") == 0 || str_cmp(s, "Fl") == 0) {
			(void) flate_decode(data, size, true, MAX_DATA, &flat,
			    &out.size);
			if (flat == NULL && size > 2) {
				/* Without a header */
				(void) flate_decode(data, size, false,
				    MAX_DATA, &flat, &out.size);
			}
			out.data = flat;
			if (out.data != NULL)
				undo_predictor(doc, parm, out.data, &out.size);
		} else if (str_cmp(s, "LZWDecode") == 0 ||
		    str_cmp(s, "LZW") == 0) {
			decode_lzw(data, size, dict_int(doc, parm,
			    "EarlyChange", 1), &out);
			if (out.data != NULL)
				undo_predictor(doc, parm, out.data, &out.size);
		} else if (str_cmp(s, "ASCII85Decode") == 0 ||
		    str_cmp(s, "A85") == 0) {
			decode_85(data, size, &out);
		} else if (str_cmp(s, "ASCIIHexDecode") == 0 ||
		    str_cmp(s, "AHx") == 0) {
			decode_hex(data, size, &out);
		} else if (str_cmp(s, "RunLengthDecode") == 0 ||
		    str_cmp(s, "RL") == 0) {
			decode_runs(data, size, &out);
		} else if (str_cmp(s, "Crypt") == 0) {
			continue;
		} else if (str_cmp(s, "DCTDecode") == 0 ||
		    str_cmp(s, "DCT") == 0) {
			format = filter_jpeg;
		} else if (str_cmp(s, "CCITTFaxDecode") == 0 ||
		    str_cmp(s, "CCF") == 0) {
			format = filter_ccitt;
		} else if (str_cmp(s, "JPXDecode") == 0) {
			format = filter_jpx;
		} else if (str_cmp(s, "JBIG2Decode") == 0) {
			format = filter_jbig2;
		} else {
			goto invalid;
		}
		if (format != filter_none) {
			if (rfilter == NULL)
				goto invalid;
			*rfilter = format;
			if (rparms != NULL)
				*rparms = parm;
			break;
		}
		free(data);
		data = out.data;
		size = out.size;
		if (data == NULL) {
			data = malloc(1);
			size = 0;
			if (data == NULL)
				return ENOMEM;
		}
	}
	*rdata = data;
	*rsize = size;
	return EOK;
invalid:
	free(data);
	return EINVAL;
}

/** Get decoded data of a stream, except for formats of pictures. */
errno_t stream_image(pdf_doc_t *doc, const obj_t *stream, uint8_t **rdata,
    size_t *rsize, filter_t *rfilter, obj_t **rparms)
{
	uint8_t *data;
	size_t size;
	errno_t rc;

	rc = stream_raw(doc, stream, &data, &size);
	if (rc != EOK)
		return rc;
	return filter_data(doc, stream, data, size, rdata, rsize, rfilter,
	    rparms);
}

/** Get decoded data of a stream. */
errno_t stream_data(pdf_doc_t *doc, const obj_t *stream, uint8_t **rdata,
    size_t *rsize)
{
	return stream_image(doc, stream, rdata, rsize, NULL, NULL);
}

/** @}
 */
