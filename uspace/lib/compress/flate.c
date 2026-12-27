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

/** @addtogroup libcompress
 * @{
 */
/**
 * @file DEFLATE compression and decompression with output of any size
 *
 * Unlike inflate(), the decoder does not need to know the size of the output
 * and returns also what precedes an error. It uses tables, therefore it is
 * several times faster. The encoder uses hash chains and dynamic codes.
 */

#include <errno.h>
#include <mem.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include "flate.h"

enum {
	max_bits = 15,
	/** Bits decoded by one look to a table */
	look_bits = 9,
	max_litlen = 288,
	max_dist = 32,
	max_order = 19,
	/** Number of literal and length codes that can be used */
	used_litlen = 286,
	used_dist = 30,

	min_match = 3,
	max_match = 258,
	window = 32768,
	hash_size = 1 << 14,
	/** Number of older strings that are compared */
	max_chain = 48,
	/** Symbols in one block */
	block_size = 32768
};

static const uint16_t len_base[] = {
	3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31,
	35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258
};

static const uint8_t len_extra[] = {
	0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2,
	3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0
};

static const uint16_t dist_base[] = {
	1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193,
	257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145,
	8193, 12289, 16385, 24577
};

static const uint8_t dist_extra[] = {
	0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6,
	7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13
};

static const uint8_t code_order[max_order] = {
	16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15
};

/** Growing output */
typedef struct {
	uint8_t *data;
	size_t size;
	size_t alloc;
	size_t limit;
} buffer_t;

/** Codes for decoding */
typedef struct {
	/** Symbol and length of the code (4 bits) or zero */
	uint16_t look[1 << look_bits];
	uint16_t counts[max_bits + 1];
	uint16_t symbols[max_litlen];
} codes_t;

typedef struct {
	const uint8_t *src;
	size_t size;
	size_t pos;
	uint64_t bits;
	unsigned nbits;
	/** More bits were read than there are */
	bool over;
	buffer_t out;
	codes_t litlen;
	codes_t dist;
} decoder_t;

static bool buffer_reserve(buffer_t *buf, size_t more)
{
	uint8_t *data;
	size_t alloc;

	if (more <= buf->alloc - buf->size)
		return true;
	if (more > buf->limit || buf->size > buf->limit - more)
		return false;
	alloc = buf->alloc < 1024 ? 4096 : buf->alloc;
	while (alloc < buf->size + more)
		alloc *= 2;
	if (alloc > buf->limit)
		alloc = buf->limit;
	data = realloc(buf->data, alloc);
	if (data == NULL)
		return false;
	buf->data = data;
	buf->alloc = alloc;
	return true;
}

/** Have at least 32 bits, there are zeros after the end. */
static inline void fill(decoder_t *dec)
{
	while (dec->nbits <= 32) {
		if (dec->pos < dec->size)
			dec->bits |= (uint64_t) dec->src[dec->pos] <<
			    dec->nbits;
		dec->pos++;
		dec->nbits += 8;
	}
}

static inline unsigned get_bits(decoder_t *dec, unsigned count)
{
	unsigned value;

	fill(dec);
	value = dec->bits & ((1u << count) - 1);
	dec->bits >>= count;
	dec->nbits -= count;
	/* Bytes that are only in the bit buffer do not count */
	if (dec->pos - dec->nbits / 8 > dec->size)
		dec->over = true;
	return value;
}

static unsigned reverse(unsigned code, unsigned len)
{
	unsigned r = 0;

	while (len-- > 0) {
		r = r << 1 | (code & 1);
		code >>= 1;
	}
	return r;
}

static bool codes_init(codes_t *codes, const uint8_t *lens, size_t count)
{
	uint16_t offs[max_bits + 2];
	unsigned next[max_bits + 2];
	unsigned code = 0;
	int left = 1;

	memset(codes, 0, sizeof(*codes));
	for (size_t i = 0; i < count; i++)
		codes->counts[lens[i]]++;
	codes->counts[0] = 0;
	offs[1] = 0;
	for (unsigned len = 1; len <= max_bits; len++) {
		left = left * 2 - codes->counts[len];
		if (left < 0)
			return false;
		offs[len + 1] = offs[len] + codes->counts[len];
		next[len] = code;
		code = (code + codes->counts[len]) << 1;
	}
	for (size_t i = 0; i < count; i++) {
		unsigned len = lens[i];

		if (len == 0)
			continue;
		codes->symbols[offs[len]++] = i;
		code = next[len]++;
		if (len > look_bits)
			continue;
		for (unsigned j = reverse(code, len); j < 1 << look_bits;
		    j += 1 << len)
			codes->look[j] = i << 4 | len;
	}
	return true;
}

/** Decode a symbol, returns negative number if the code is not valid. */
static int get_symbol(decoder_t *dec, const codes_t *codes)
{
	unsigned entry;
	int code = 0;
	int first = 0;
	int index = 0;

	fill(dec);
	entry = codes->look[dec->bits & ((1 << look_bits) - 1)];
	if (entry != 0) {
		(void) get_bits(dec, entry & 15);
		return entry >> 4;
	}
	for (unsigned len = 1; len <= max_bits; len++) {
		int count = codes->counts[len];

		code |= dec->bits >> (len - 1) & 1;
		if (code - first < count) {
			(void) get_bits(dec, len);
			return codes->symbols[index + code - first];
		}
		index += count;
		first = (first + count) << 1;
		code <<= 1;
	}
	return -1;
}

static errno_t decode_stored(decoder_t *dec)
{
	size_t len;

	/* Return whole bytes from the bit buffer */
	(void) get_bits(dec, dec->nbits & 7);
	dec->pos -= dec->nbits / 8;
	dec->bits = 0;
	dec->nbits = 0;
	if (dec->pos + 4 > dec->size)
		return ELIMIT;
	len = dec->src[dec->pos] | dec->src[dec->pos + 1] << 8;
	if ((len ^ 0xffff) != (size_t) (dec->src[dec->pos + 2] |
	    dec->src[dec->pos + 3] << 8))
		return EINVAL;
	dec->pos += 4;
	if (len > dec->size - dec->pos)
		len = dec->size - dec->pos;
	if (!buffer_reserve(&dec->out, len))
		return ENOMEM;
	memcpy(dec->out.data + dec->out.size, dec->src + dec->pos, len);
	dec->out.size += len;
	dec->pos += len;
	return EOK;
}

static errno_t decode_codes(decoder_t *dec)
{
	buffer_t *out = &dec->out;

	while (true) {
		int sym = get_symbol(dec, &dec->litlen);
		size_t len, dist;

		if (sym < 0)
			return EINVAL;
		if (dec->over)
			return ELIMIT;
		if (!buffer_reserve(out, max_match))
			return ENOMEM;
		if (sym < 256) {
			out->data[out->size++] = sym;
			continue;
		}
		if (sym == 256)
			return EOK;
		sym -= 257;
		if (sym >= (int) sizeof(len_extra))
			return EINVAL;
		len = len_base[sym] + get_bits(dec, len_extra[sym]);
		sym = get_symbol(dec, &dec->dist);
		if (sym < 0 || sym >= used_dist)
			return EINVAL;
		dist = dist_base[sym] + get_bits(dec, dist_extra[sym]);
		if (dec->over)
			return ELIMIT;
		if (dist > out->size)
			return EINVAL;
		for (size_t i = 0; i < len; i++, out->size++)
			out->data[out->size] = out->data[out->size - dist];
	}
}

static errno_t decode_dynamic(decoder_t *dec)
{
	uint8_t lens[max_litlen + max_dist + max_match];
	unsigned nlit = get_bits(dec, 5) + 257;
	unsigned ndist = get_bits(dec, 5) + 1;
	unsigned norder = get_bits(dec, 4) + 4;
	unsigned count = 0;

	memset(lens, 0, sizeof(lens));
	for (unsigned i = 0; i < norder; i++)
		lens[code_order[i]] = get_bits(dec, 3);
	if (nlit > max_litlen || !codes_init(&dec->litlen, lens, max_order))
		return EINVAL;

	memset(lens, 0, sizeof(lens));
	while (count < nlit + ndist) {
		int sym = get_symbol(dec, &dec->litlen);
		unsigned value = 0;
		unsigned repeat;

		if (sym < 0)
			return EINVAL;
		if (dec->over)
			return ELIMIT;
		if (sym < 16) {
			lens[count++] = sym;
			continue;
		}
		if (sym == 16) {
			if (count == 0)
				return EINVAL;
			value = lens[count - 1];
			repeat = 3 + get_bits(dec, 2);
		} else if (sym == 17) {
			repeat = 3 + get_bits(dec, 3);
		} else {
			repeat = 11 + get_bits(dec, 7);
		}
		if (count + repeat > nlit + ndist)
			return EINVAL;
		memset(lens + count, value, repeat);
		count += repeat;
	}
	if (!codes_init(&dec->litlen, lens, nlit) ||
	    !codes_init(&dec->dist, lens + nlit, ndist))
		return EINVAL;
	return decode_codes(dec);
}

static errno_t decode_fixed(decoder_t *dec)
{
	uint8_t lens[max_litlen];

	memset(lens, 8, 144);
	memset(lens + 144, 9, 112);
	memset(lens + 256, 7, 24);
	memset(lens + 280, 8, 8);
	(void) codes_init(&dec->litlen, lens, max_litlen);
	memset(lens, 5, used_dist);
	(void) codes_init(&dec->dist, lens, used_dist);
	return decode_codes(dec);
}

/** Decompress data.
 *
 * @param src Compressed data
 * @param size Size of the compressed data
 * @param zlib Data have a header of the format zlib. A missing one is
 *             tolerated, the checksum is not verified.
 * @param limit Greatest size of the output
 * @param rdest Place to store the output, the caller frees it. It is stored
 *              also with errors other than ENOMEM if something was decoded.
 * @param rsize Place to store size of the output
 * @return EOK on success, EINVAL if data are not valid, ELIMIT if the end is
 *         missing, ENOMEM if the output is too big
 */
errno_t flate_decode(const void *src, size_t size, bool zlib, size_t limit,
    void **rdest, size_t *rsize)
{
	decoder_t *dec;
	errno_t rc = EOK;
	bool last = false;

	*rdest = NULL;
	*rsize = 0;
	dec = calloc(1, sizeof(decoder_t));
	if (dec == NULL)
		return ENOMEM;
	dec->src = src;
	dec->size = size;
	dec->out.limit = limit;
	if (zlib && size >= 2 && (dec->src[0] & 15) == 8 &&
	    (dec->src[0] << 8 | dec->src[1]) % 31 == 0)
		dec->pos = 2;

	while (rc == EOK && !last) {
		unsigned type;

		last = get_bits(dec, 1) != 0;
		type = get_bits(dec, 2);
		if (dec->over)
			rc = ELIMIT;
		else if (type == 0)
			rc = decode_stored(dec);
		else if (type == 1)
			rc = decode_fixed(dec);
		else if (type == 2)
			rc = decode_dynamic(dec);
		else
			rc = EINVAL;
	}

	if (rc == ENOMEM) {
		free(dec->out.data);
	} else {
		if (rc == EOK && dec->out.data == NULL) {
			dec->out.data = malloc(1);
			if (dec->out.data == NULL)
				rc = ENOMEM;
		}
		*rdest = dec->out.data;
		*rsize = dec->out.size;
	}
	free(dec);
	return rc;
}

/** Codes for encoding */
typedef struct {
	uint32_t freq[max_litlen];
	uint8_t lens[max_litlen];
	uint16_t codes[max_litlen];
} table_t;

typedef struct {
	buffer_t out;
	uint32_t bits;
	unsigned nbits;
	bool failed;
	table_t litlen;
	table_t dist;
	table_t order;
	/** Literals or lengths with distances in the higher half */
	uint32_t symbols[block_size];
	size_t nsymbols;
	int32_t head[hash_size];
	int32_t prev[window];
} encoder_t;

static void put_bits(encoder_t *enc, unsigned value, unsigned count)
{
	enc->bits |= value << enc->nbits;
	enc->nbits += count;
	while (enc->nbits >= 8) {
		if (!buffer_reserve(&enc->out, 1)) {
			enc->failed = true;
			enc->nbits = 0;
			return;
		}
		enc->out.data[enc->out.size++] = enc->bits;
		enc->bits >>= 8;
		enc->nbits -= 8;
	}
}

/** Find lengths of codes for the frequencies.
 *
 * If the longest one is over the limit, frequencies are made more similar.
 */
static void table_make(table_t *table, size_t count, unsigned limit)
{
	uint32_t weight[2 * max_litlen];
	uint16_t parent[2 * max_litlen];
	unsigned counts[max_bits + 2] = { 0 };
	unsigned next[max_bits + 2];
	unsigned used = 0;
	unsigned code = 0;

	/* There are always at least two codes */
	for (size_t i = 0; i < count; i++)
		used += table->freq[i] != 0;
	for (size_t i = 0; i < count && used < 2; i++) {
		if (table->freq[i] == 0) {
			table->freq[i] = 1;
			++used;
		}
	}

	while (true) {
		size_t nodes = count;
		unsigned longest = 0;

		for (size_t i = 0; i < count; i++)
			weight[i] = table->freq[i];
		for (unsigned i = 0; i + 1 < used; i++) {
			size_t a = SIZE_MAX;
			size_t b = SIZE_MAX;

			for (size_t j = 0; j < nodes; j++) {
				if (weight[j] == 0)
					continue;
				if (a == SIZE_MAX || weight[j] < weight[a]) {
					b = a;
					a = j;
				} else if (b == SIZE_MAX ||
				    weight[j] < weight[b]) {
					b = j;
				}
			}
			weight[nodes] = weight[a] + weight[b];
			weight[a] = 0;
			weight[b] = 0;
			parent[a] = nodes;
			parent[b] = nodes;
			++nodes;
		}
		for (size_t i = 0; i < count; i++) {
			unsigned len = 0;

			if (table->freq[i] != 0) {
				for (size_t j = i; j != nodes - 1;
				    j = parent[j])
					++len;
			}
			table->lens[i] = len;
			longest = len > longest ? len : longest;
		}
		if (longest <= limit)
			break;
		for (size_t i = 0; i < count; i++) {
			if (table->freq[i] != 0)
				table->freq[i] = table->freq[i] / 4 + 1;
		}
	}

	for (size_t i = 0; i < count; i++)
		counts[table->lens[i]]++;
	counts[0] = 0;
	for (unsigned len = 1; len <= max_bits; len++) {
		code = (code + counts[len - 1]) << 1;
		next[len] = code;
	}
	for (size_t i = 0; i < count; i++) {
		if (table->lens[i] != 0) {
			table->codes[i] = reverse(next[table->lens[i]]++,
			    table->lens[i]);
		}
	}
}

static void put_symbol(encoder_t *enc, const table_t *table, unsigned symbol)
{
	put_bits(enc, table->codes[symbol], table->lens[symbol]);
}

static unsigned find_base(const uint16_t *base, size_t count, unsigned value)
{
	unsigned i = count - 1;

	while (base[i] > value)
		--i;
	return i;
}

static void put_block(encoder_t *enc, bool last)
{
	uint8_t lens[used_litlen + used_dist];
	const size_t nlens = sizeof(lens) / sizeof(lens[0]);

	enc->litlen.freq[256]++;
	table_make(&enc->litlen, used_litlen, max_bits);
	table_make(&enc->dist, used_dist, max_bits);
	memcpy(lens, enc->litlen.lens, used_litlen);
	memcpy(lens + used_litlen, enc->dist.lens, used_dist);

	/* Lengths of codes are compressed too, only zeros are joined */
	memset(&enc->order, 0, sizeof(enc->order));
	for (int pass = 0; pass < 2; pass++) {
		if (pass == 1) {
			table_make(&enc->order, max_order, 7);
			put_bits(enc, last ? 1 : 0, 1);
			put_bits(enc, 2, 2);
			put_bits(enc, used_litlen - 257, 5);
			put_bits(enc, used_dist - 1, 5);
			put_bits(enc, max_order - 4, 4);
			for (int i = 0; i < max_order; i++) {
				put_bits(enc, enc->order.lens[code_order[i]],
				    3);
			}
		}
		size_t i = 0;

		while (i < nlens) {
			size_t run = 0;

			while (i + run < nlens && lens[i + run] == 0 &&
			    run < 138)
				++run;
			if (run < 3) {
				if (pass == 0)
					enc->order.freq[lens[i]]++;
				else
					put_symbol(enc, &enc->order, lens[i]);
				++i;
				continue;
			}
			if (pass == 0) {
				enc->order.freq[run < 11 ? 17 : 18]++;
			} else if (run < 11) {
				put_symbol(enc, &enc->order, 17);
				put_bits(enc, run - 3, 3);
			} else {
				put_symbol(enc, &enc->order, 18);
				put_bits(enc, run - 11, 7);
			}
			i += run;
		}
	}

	for (size_t i = 0; i < enc->nsymbols; i++) {
		unsigned dist = enc->symbols[i] >> 16;
		unsigned value = enc->symbols[i] & 0xffff;
		unsigned code;

		if (dist == 0) {
			put_symbol(enc, &enc->litlen, value);
			continue;
		}
		code = find_base(len_base, sizeof(len_extra), value);
		put_symbol(enc, &enc->litlen, code + 257);
		put_bits(enc, value - len_base[code], len_extra[code]);
		code = find_base(dist_base, used_dist, dist);
		put_symbol(enc, &enc->dist, code);
		put_bits(enc, dist - dist_base[code], dist_extra[code]);
	}
	put_symbol(enc, &enc->litlen, 256);

	memset(&enc->litlen, 0, sizeof(enc->litlen));
	memset(&enc->dist, 0, sizeof(enc->dist));
	enc->nsymbols = 0;
}

static unsigned hash(const uint8_t *p)
{
	return ((p[0] << 10) ^ (p[1] << 5) ^ p[2] ^ (p[0] >> 3)) &
	    (hash_size - 1);
}

static void encode(encoder_t *enc, const uint8_t *src, size_t size)
{
	size_t pos = 0;

	for (int i = 0; i < hash_size; i++)
		enc->head[i] = -1;

	while (pos < size) {
		size_t best = 0;
		size_t dist = 0;
		size_t max = size - pos < max_match ? size - pos : max_match;

		if (max >= min_match) {
			int32_t cand = enc->head[hash(src + pos)];

			for (int i = 0; i < max_chain && cand >= 0 &&
			    pos - cand < window; i++) {
				size_t len = 0;

				if (best == 0 ||
				    src[cand + best] == src[pos + best]) {
					while (len < max && src[cand + len] ==
					    src[pos + len])
						++len;
				}
				if (len > best) {
					best = len;
					dist = pos - cand;
					if (len == max)
						break;
				}
				if (enc->prev[cand % window] >= cand)
					break;
				cand = enc->prev[cand % window];
			}
		}
		if (best < min_match) {
			best = 1;
			enc->litlen.freq[src[pos]]++;
			enc->symbols[enc->nsymbols++] = src[pos];
		} else {
			enc->litlen.freq[257 + find_base(len_base,
			    sizeof(len_extra), best)]++;
			enc->dist.freq[find_base(dist_base, used_dist, dist)]++;
			enc->symbols[enc->nsymbols++] = dist << 16 | best;
		}
		while (best-- > 0) {
			if (size - pos >= min_match) {
				unsigned h = hash(src + pos);

				enc->prev[pos % window] = enc->head[h];
				enc->head[h] = pos;
			}
			++pos;
		}
		if (enc->nsymbols == block_size)
			put_block(enc, false);
	}
	put_block(enc, true);
	/* Rest of the last byte */
	if (enc->nbits > 0)
		put_bits(enc, 0, 8 - enc->nbits);
}

/** Compress data.
 *
 * @param src Data
 * @param size Size of the data, less than 2 GB
 * @param zlib Add header and checksum of the format zlib
 * @param rdest Place to store the output, the caller frees it
 * @param rsize Place to store size of the output
 * @return EOK on success, ENOMEM if out of memory
 */
errno_t flate_encode(const void *src, size_t size, bool zlib, void **rdest,
    size_t *rsize)
{
	const uint8_t *p = src;
	encoder_t *enc;
	uint32_t a = 1;
	uint32_t b = 0;

	if (size > INT32_MAX)
		return ENOMEM;
	enc = calloc(1, sizeof(encoder_t));
	if (enc == NULL)
		return ENOMEM;
	enc->out.limit = SIZE_MAX / 2;
	if (zlib) {
		put_bits(enc, 0x78, 8);
		put_bits(enc, 0x9c, 8);
	}
	encode(enc, p, size);
	if (zlib) {
		for (size_t i = 0; i < size; i++) {
			a = (a + p[i]) % 65521;
			b = (b + a) % 65521;
		}
		put_bits(enc, b >> 8, 8);
		put_bits(enc, b & 255, 8);
		put_bits(enc, a >> 8, 8);
		put_bits(enc, a & 255, 8);
	}
	if (enc->failed) {
		free(enc->out.data);
		free(enc);
		return ENOMEM;
	}
	*rdest = enc->out.data;
	*rsize = enc->out.size;
	free(enc);
	return EOK;
}

/** @}
 */
