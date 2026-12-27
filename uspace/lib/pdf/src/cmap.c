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
 * @file Conversion of codes in texts to characters
 */

#include <mem.h>
#include <stdlib.h>
#include <str.h>
#include "../private/font.h"

enum {
	max_ranges = 200000,
	max_uses = 4
};

typedef struct {
	uint32_t low;
	uint32_t high;
	/** First identifier or character, or position in the texts */
	uint32_t value;
	/** Number of characters if there are more of them, otherwise zero */
	uint16_t count;
	/** Ordinal number, later ranges have priority */
	uint32_t order;
} range_t;

typedef struct {
	range_t *items;
	size_t count;
	size_t alloc;
} ranges_t;

struct cmap {
	/** Codes that have the same number of bytes */
	struct {
		unsigned bytes;
		uint32_t low;
		uint32_t high;
	} spaces[100];
	size_t nspaces;
	ranges_t cids;
	ranges_t chars;
	/** Characters that belong to one code */
	uint32_t *texts;
	size_t ntexts;
	size_t atexts;
	bool vertical;
	/** Identifiers are the same as codes */
	bool identity;
	/** Codes are characters in UTF-16 */
	bool utf16;
};

static bool add_range(ranges_t *ranges, uint32_t low, uint32_t high,
    uint32_t value, unsigned count)
{
	if (high < low || ranges->count >= max_ranges)
		return false;
	if (ranges->count == ranges->alloc) {
		size_t alloc = ranges->alloc * 2 + 64;
		range_t *items = realloc(ranges->items, alloc *
		    sizeof(range_t));

		if (items == NULL)
			return false;
		ranges->items = items;
		ranges->alloc = alloc;
	}
	ranges->items[ranges->count] = (range_t) { low, high, value, count,
	    ranges->count };
	ranges->count++;
	return true;
}

static int compare_ranges(const void *a, const void *b)
{
	const range_t *x = a;
	const range_t *y = b;

	if (x->low != y->low)
		return x->low < y->low ? -1 : 1;
	return x->order < y->order ? -1 : x->order > y->order ? 1 : 0;
}

static const range_t *find_range(const ranges_t *ranges, uint32_t code)
{
	size_t low = 0;
	size_t high = ranges->count;

	while (low < high) {
		size_t mid = (low + high) / 2;

		if (ranges->items[mid].low <= code)
			low = mid + 1;
		else
			high = mid;
	}
	/* Ranges can overlap, but only a few of them */
	for (int i = 0; i < 8 && low > 0; i++) {
		--low;
		if (ranges->items[low].high >= code)
			return &ranges->items[low];
	}
	return NULL;
}

static uint32_t get_code(const obj_t *obj)
{
	uint32_t code = 0;

	for (size_t i = 0; i < obj->len && i < 4; i++)
		code = code << 8 | (uint8_t) obj->str[i];
	return code;
}

/** Add characters for a range of codes from a string in UTF-16. */
static void add_text(cmap_t *cmap, uint32_t low, uint32_t high,
    const obj_t *text)
{
	const uint8_t *s = (const uint8_t *) text->str;
	uint32_t chars[32];
	unsigned count = 0;

	if (text->len == 1)
		chars[count++] = s[0];
	for (size_t i = 0; i + 1 < text->len && count < 32; i += 2) {
		uint32_t c = s[i] << 8 | s[i + 1];

		if (c >= 0xd800 && c < 0xdc00 && i + 3 < text->len) {
			c = 0x10000 + ((c - 0xd800) << 10) +
			    (s[i + 2] << 8 | s[i + 3]) - 0xdc00;
			i += 2;
		}
		chars[count++] = c;
	}
	if (count == 1) {
		(void) add_range(&cmap->chars, low, high, chars[0], 0);
		return;
	}
	if (count == 0 || high - low > 0xffff)
		return;
	for (uint32_t code = low; code <= high; code++) {
		if (cmap->ntexts + count > cmap->atexts) {
			size_t alloc = cmap->atexts * 2 + 256;
			uint32_t *texts = realloc(cmap->texts, alloc *
			    sizeof(uint32_t));

			if (texts == NULL)
				return;
			cmap->texts = texts;
			cmap->atexts = alloc;
		}
		memcpy(cmap->texts + cmap->ntexts, chars, count *
		    sizeof(uint32_t));
		if (!add_range(&cmap->chars, code, code, cmap->ntexts, count))
			return;
		cmap->ntexts += count;
		/* Only the last character changes */
		chars[count - 1]++;
	}
}

static void parse(pdf_doc_t *doc, cmap_t *cmap, const obj_t *stream, int uses);

/** Use predefined conversion. */
static void use_name(cmap_t *cmap, const char *name)
{
	size_t len = str_size(name);

	if (len >= 2 && str_cmp(name + len - 2, "-V") == 0)
		cmap->vertical = true;
	cmap->spaces[0].bytes = 2;
	cmap->spaces[0].low = 0;
	cmap->spaces[0].high = 0xffff;
	cmap->nspaces = 1;
	if (str_lcmp(name, "Identity", 8) == 0)
		cmap->identity = true;
	else if (str_str(name, "UCS2") != NULL ||
	    str_str(name, "UTF16") != NULL)
		cmap->utf16 = true;
}

static void parse(pdf_doc_t *doc, cmap_t *cmap, const obj_t *stream, int uses)
{
	obj_t *use = dict_get(doc, stream, "UseCMap");
	pool_t pool = { NULL };
	lexer_t lex = { .pool = &pool };
	obj_t *last[2] = { &null_obj, &null_obj };
	uint8_t *data;
	size_t size;

	if (use->type == obj_name)
		use_name(cmap, use->str);
	else if (use->type == obj_stream && uses < max_uses)
		parse(doc, cmap, use, uses + 1);

	if (stream_data(doc, stream, &data, &size) != EOK)
		return;
	lex.data = data;
	lex.size = size;
	while (lex.pos < lex.size) {
		obj_t *obj = obj_parse(&lex);
		const char *s;

		if (obj == NULL)
			continue;
		if (obj->type != obj_word) {
			last[0] = last[1];
			last[1] = obj;
			continue;
		}
		s = obj->str;
		if (str_cmp(s, "usecmap") == 0 && last[1]->type == obj_name) {
			use_name(cmap, last[1]->str);
		} else if (str_cmp(s, "def") == 0 &&
		    is_name(last[0], "WMode")) {
			cmap->vertical = obj_num(last[1]) == 1;
		} else if (str_lcmp(s, "begin", 5) == 0) {
			const bool space = str_cmp(s + 5,
			    "codespacerange") == 0;
			const bool cid_range = str_cmp(s + 5, "cidrange") == 0;
			const bool cid_char = str_cmp(s + 5, "cidchar") == 0;
			const bool bf_range = str_cmp(s + 5, "bfrange") == 0;
			const bool bf_char = str_cmp(s + 5, "bfchar") == 0;

			while (space || cid_range || cid_char || bf_range ||
			    bf_char) {
				obj_t *a = obj_parse(&lex);
				obj_t *b, *c;
				uint32_t low, high;

				if (a == NULL || a->type != obj_string)
					break;
				b = obj_parse(&lex);
				if (b == NULL)
					break;
				low = get_code(a);
				if (cid_char) {
					(void) add_range(&cmap->cids, low, low,
					    obj_num(b), 0);
					continue;
				}
				if (bf_char) {
					if (b->type == obj_string)
						add_text(cmap, low, low, b);
					continue;
				}
				if (b->type != obj_string)
					break;
				high = get_code(b);
				if (space) {
					if (cmap->nspaces < 100 && a->len > 0 &&
					    a->len <= 4) {
						size_t i = cmap->nspaces++;

						cmap->spaces[i].bytes = a->len;
						cmap->spaces[i].low = low;
						cmap->spaces[i].high = high;
					}
					continue;
				}
				c = obj_parse(&lex);
				if (c == NULL)
					break;
				if (cid_range) {
					(void) add_range(&cmap->cids, low,
					    high, obj_num(c), 0);
				} else if (c->type == obj_string) {
					add_text(cmap, low, high, c);
				} else if (c->type == obj_array) {
					for (size_t i = 0; i < c->count &&
					    low + i <= high; i++) {
						if (c->items[i]->type ==
						    obj_string)
							add_text(cmap, low + i,
							    low + i,
							    c->items[i]);
					}
				}
			}
		}
	}
	free(data);
	pool_clear(&pool);
}

/** Load conversion from a stream or by a predefined name. */
cmap_t *cmap_load(pdf_doc_t *doc, const obj_t *obj)
{
	cmap_t *cmap;

	if (obj->type != obj_name && obj->type != obj_stream)
		return NULL;
	cmap = calloc(1, sizeof(cmap_t));
	if (cmap == NULL)
		return NULL;
	if (obj->type == obj_name)
		use_name(cmap, obj->str);
	else
		parse(doc, cmap, obj, 0);
	if (dict_int(doc, obj, "WMode", 0) == 1)
		cmap->vertical = true;
	if (cmap->cids.count > 0)
		qsort(cmap->cids.items, cmap->cids.count, sizeof(range_t),
		    compare_ranges);
	if (cmap->chars.count > 0)
		qsort(cmap->chars.items, cmap->chars.count, sizeof(range_t),
		    compare_ranges);
	return cmap;
}

void cmap_destroy(cmap_t *cmap)
{
	if (cmap == NULL)
		return;
	free(cmap->cids.items);
	free(cmap->chars.items);
	free(cmap->texts);
	free(cmap);
}

/** Get next code of a string.
 *
 * @param code Place to store the code
 * @return Number of bytes
 */
unsigned cmap_next(const cmap_t *cmap, const uint8_t *s, size_t size,
    uint32_t *code)
{
	uint32_t value = 0;
	unsigned shortest = 4;

	if (cmap == NULL || cmap->nspaces == 0) {
		/* Two bytes are usual */
		*code = size >= 2 ? s[0] << 8 | s[1] : s[0];
		return size >= 2 ? 2 : 1;
	}
	for (unsigned n = 1; n <= 4 && n <= size; n++) {
		value = value << 8 | s[n - 1];
		for (size_t i = 0; i < cmap->nspaces; i++) {
			bool inside = cmap->spaces[i].bytes == n;

			/* Every byte has its own range */
			for (unsigned j = 0; inside && j < n * 8; j += 8) {
				uint32_t b = value >> j & 255;

				inside = b >= (cmap->spaces[i].low >> j &
				    255) && b <= (cmap->spaces[i].high >> j &
				    255);
			}
			if (inside) {
				*code = value;
				return n;
			}
		}
	}
	for (size_t i = 0; i < cmap->nspaces; i++) {
		if (cmap->spaces[i].bytes < shortest)
			shortest = cmap->spaces[i].bytes;
	}
	if (shortest > size)
		shortest = size;
	*code = 0;
	return shortest;
}

/** Convert code to an identifier. */
bool cmap_cid(const cmap_t *cmap, uint32_t code, unsigned bytes, uint32_t *cid)
{
	const range_t *range;

	(void) bytes;
	if (cmap == NULL) {
		*cid = code;
		return true;
	}
	range = find_range(&cmap->cids, code);
	if (range != NULL) {
		*cid = range->value + code - range->low;
		return true;
	}
	*cid = cmap->identity || cmap->cids.count == 0 ? code : 0;
	return cmap->identity;
}

/** Convert code to characters.
 *
 * @return Number of characters
 */
size_t cmap_unicode(const cmap_t *cmap, uint32_t code, uint32_t *chars,
    size_t max)
{
	const range_t *range;
	size_t n = 0;

	if (cmap == NULL || max == 0)
		return 0;
	range = find_range(&cmap->chars, code);
	if (range == NULL) {
		if (!cmap->utf16)
			return 0;
		chars[0] = code;
		return 1;
	}
	if (range->count == 0) {
		chars[0] = range->value + code - range->low;
		return 1;
	}
	for (; n < range->count && n < max; n++)
		chars[n] = cmap->texts[range->value + n];
	return n;
}

bool cmap_vertical(const cmap_t *cmap)
{
	return cmap != NULL && cmap->vertical;
}

/** @}
 */
