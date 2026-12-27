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
 * @file Objects of PDF
 */

#include <mem.h>
#include <stdlib.h>
#include <str.h>
#include "../private/object.h"

enum {
	pool_block = 16384,
	max_depth = 64,
	/** References that follow each other */
	max_refs = 16
};

obj_t null_obj = { .type = obj_null };

/** Allocate zeroed memory. */
void *pool_alloc(pool_t *pool, size_t size)
{
	pool_block_t *block = pool->blocks;
	void *p;

	size = (size + 15) / 16 * 16;
	if (block == NULL || block->size - block->used < size) {
		size_t alloc = size > pool_block ? size : pool_block;

		if (alloc > SIZE_MAX / 2)
			return NULL;
		block = calloc(1, sizeof(pool_block_t) + 16 + alloc);
		if (block == NULL)
			return NULL;
		block->size = alloc;
		block->next = pool->blocks;
		pool->blocks = block;
	}
	p = (uint8_t *) block + (sizeof(pool_block_t) + 15) / 16 * 16 +
	    block->used;
	block->used += size;
	return p;
}

/** Free all memory. The last block stays if it was not big. */
void pool_clear(pool_t *pool)
{
	while (pool->blocks != NULL) {
		pool_block_t *next = pool->blocks->next;

		free(pool->blocks);
		pool->blocks = next;
	}
}

/** Forget everything in memory, but keep a block for next use. */
void pool_reset(pool_t *pool)
{
	pool_block_t *block = pool->blocks;

	if (block == NULL)
		return;
	if (block->next != NULL || block->size > pool_block) {
		pool_clear(pool);
		return;
	}
	memset(block + 1, 0, (sizeof(pool_block_t) + 15) / 16 * 16 -
	    sizeof(pool_block_t) + block->used);
	block->used = 0;
}

obj_t *obj_new(pool_t *pool, obj_type_t type)
{
	obj_t *obj = pool_alloc(pool, sizeof(obj_t));

	if (obj == NULL)
		return &null_obj;
	obj->type = type;
	return obj;
}

static obj_t *new_string(pool_t *pool, obj_type_t type, const void *data,
    size_t len)
{
	obj_t *obj = obj_new(pool, type);
	char *str = pool_alloc(pool, len + 1);

	if (obj == &null_obj || str == NULL)
		return &null_obj;
	memcpy(str, data, len);
	obj->str = str;
	obj->len = len;
	return obj;
}

obj_t *obj_new_name(pool_t *pool, const char *name)
{
	return new_string(pool, obj_name, name, str_size(name));
}

static bool is_space(int c)
{
	return c == ' ' || c == '\n' || c == '\r' || c == '\t' || c == '\f' ||
	    c == '\0';
}

static bool is_delim(int c)
{
	return c == '(' || c == ')' || c == '<' || c == '>' || c == '[' ||
	    c == ']' || c == '{' || c == '}' || c == '/' || c == '%';
}

static int hex_digit(int c)
{
	if (c >= '0' && c <= '9')
		return c - '0';
	if (c >= 'a' && c <= 'f')
		return c - 'a' + 10;
	if (c >= 'A' && c <= 'F')
		return c - 'A' + 10;
	return -1;
}

void lexer_skip_space(lexer_t *lex)
{
	while (lex->pos < lex->size) {
		int c = lex->data[lex->pos];

		if (c == '%') {
			while (lex->pos < lex->size &&
			    lex->data[lex->pos] != '\n' &&
			    lex->data[lex->pos] != '\r')
				lex->pos++;
		} else if (is_space(c)) {
			lex->pos++;
		} else {
			break;
		}
	}
}

/** Skip a word if it is next. */
bool lexer_next_is(lexer_t *lex, const char *word)
{
	size_t len = str_size(word);

	lexer_skip_space(lex);
	if (lex->size - lex->pos < len ||
	    memcmp(lex->data + lex->pos, word, len) != 0)
		return false;
	lex->pos += len;
	return true;
}

/** Read number, returns @c false if there is none. */
static bool parse_number(lexer_t *lex, obj_t *num)
{
	size_t pos = lex->pos;
	bool minus = false;
	bool digits = false;
	bool real = false;
	int64_t value = 0;
	double dvalue = 0;
	double unit = 1;

	while (pos < lex->size && (lex->data[pos] == '+' ||
	    lex->data[pos] == '-')) {
		minus = lex->data[pos] == '-';
		++pos;
	}
	for (; pos < lex->size; pos++) {
		int c = lex->data[pos];

		if (c >= '0' && c <= '9') {
			digits = true;
			if (real) {
				unit /= 10;
				dvalue += (c - '0') * unit;
			} else {
				if (value < INT64_MAX / 20)
					value = value * 10 + c - '0';
				dvalue = dvalue * 10 + c - '0';
			}
		} else if (c == '.' && !real) {
			real = true;
		} else if (c == '-' && digits) {
			/* Some programs write 12.-34, ignore the rest */
			while (pos < lex->size && !is_space(lex->data[pos]) &&
			    !is_delim(lex->data[pos]))
				++pos;
			break;
		} else {
			break;
		}
	}
	if (!digits && !real)
		return false;
	if (pos < lex->size && !is_space(lex->data[pos]) &&
	    !is_delim(lex->data[pos]) && !digits)
		return false;
	lex->pos = pos;
	if (real) {
		num->type = obj_real;
		num->real = minus ? -dvalue : dvalue;
	} else {
		num->type = obj_int;
		num->num = minus ? -value : value;
	}
	return true;
}

static obj_t *parse_string(lexer_t *lex)
{
	size_t start = ++lex->pos;
	size_t end = start;
	int nested = 1;
	size_t len = 0;
	char *str;
	obj_t *obj;

	/* Find the end first */
	while (end < lex->size) {
		int c = lex->data[end];

		if (c == '\\') {
			++end;
		} else if (c == '(') {
			++nested;
		} else if (c == ')' && --nested == 0) {
			break;
		}
		++end;
	}
	if (end > lex->size)
		end = lex->size;
	str = pool_alloc(lex->pool, end - start + 1);
	obj = obj_new(lex->pool, obj_string);
	if (str == NULL || obj == &null_obj)
		return &null_obj;

	for (size_t i = start; i < end; i++) {
		int c = lex->data[i];

		if (c == '\r') {
			if (i + 1 < end && lex->data[i + 1] == '\n')
				++i;
			c = '\n';
		} else if (c == '\\' && i + 1 < end) {
			c = lex->data[++i];
			if (c >= '0' && c <= '7') {
				int v = c - '0';

				for (int j = 0; j < 2 && i + 1 < end &&
				    lex->data[i + 1] >= '0' &&
				    lex->data[i + 1] <= '7'; j++)
					v = v * 8 + lex->data[++i] - '0';
				c = v & 255;
			} else if (c == 'n') {
				c = '\n';
			} else if (c == 'r') {
				c = '\r';
			} else if (c == 't') {
				c = '\t';
			} else if (c == 'b') {
				c = '\b';
			} else if (c == 'f') {
				c = '\f';
			} else if (c == '\n') {
				continue;
			} else if (c == '\r') {
				if (i + 1 < end && lex->data[i + 1] == '\n')
					++i;
				continue;
			}
		}
		str[len++] = c;
	}
	lex->pos = end < lex->size ? end + 1 : end;
	obj->str = str;
	obj->len = len;
	return obj;
}

static obj_t *parse_hex(lexer_t *lex)
{
	size_t end = ++lex->pos;
	int digits = 0;
	int value = 0;
	size_t len = 0;
	char *str;
	obj_t *obj;

	while (end < lex->size && lex->data[end] != '>')
		++end;
	str = pool_alloc(lex->pool, (end - lex->pos) / 2 + 2);
	obj = obj_new(lex->pool, obj_string);
	if (str == NULL || obj == &null_obj)
		return &null_obj;
	for (; lex->pos < end; lex->pos++) {
		int d = hex_digit(lex->data[lex->pos]);

		if (d < 0)
			continue;
		value = value << 4 | d;
		if (++digits % 2 == 0) {
			str[len++] = value;
			value = 0;
		}
	}
	if (digits % 2 != 0)
		str[len++] = value << 4;
	if (lex->pos < lex->size)
		lex->pos++;
	obj->str = str;
	obj->len = len;
	return obj;
}

static obj_t *parse_name(lexer_t *lex)
{
	size_t end = ++lex->pos;
	size_t len = 0;
	char *str;
	obj_t *obj;

	while (end < lex->size && !is_space(lex->data[end]) &&
	    !is_delim(lex->data[end]))
		++end;
	str = pool_alloc(lex->pool, end - lex->pos + 1);
	obj = obj_new(lex->pool, obj_name);
	if (str == NULL || obj == &null_obj)
		return &null_obj;
	for (; lex->pos < end; lex->pos++) {
		int c = lex->data[lex->pos];

		if (c == '#' && end - lex->pos > 2 &&
		    hex_digit(lex->data[lex->pos + 1]) >= 0 &&
		    hex_digit(lex->data[lex->pos + 2]) >= 0) {
			c = hex_digit(lex->data[lex->pos + 1]) << 4 |
			    hex_digit(lex->data[lex->pos + 2]);
			lex->pos += 2;
		}
		str[len++] = c;
	}
	obj->str = str;
	obj->len = len;
	return obj;
}

/** Items being collected */
typedef struct {
	obj_t **items;
	size_t count;
	size_t alloc;
} list_t;

static void add_item(list_t *list, obj_t *obj)
{
	if (list->count == list->alloc) {
		size_t alloc = list->alloc * 2 + 8;
		obj_t **items = realloc(list->items, alloc * sizeof(obj_t *));

		if (items == NULL)
			return;
		list->items = items;
		list->alloc = alloc;
	}
	list->items[list->count++] = obj;
}

/** Read items to the end of an array or a dictionary. */
static obj_t *parse_items(lexer_t *lex, bool dict)
{
	list_t list = { NULL, 0, 0 };
	obj_t *obj = obj_new(lex->pool, dict ? obj_dict : obj_array);
	size_t n = 0;

	while (true) {
		obj_t *item;

		lexer_skip_space(lex);
		if (lex->pos >= lex->size)
			break;
		if (lex->data[lex->pos] == (dict ? '>' : ']')) {
			lex->pos++;
			if (dict && lex->pos < lex->size &&
			    lex->data[lex->pos] == '>')
				lex->pos++;
			break;
		}
		item = obj_parse(lex);
		if (item == NULL)
			continue;
		if (item->type == obj_word) {
			/* The end is missing */
			if (str_cmp(item->str, "endobj") == 0 ||
			    str_cmp(item->str, "stream") == 0) {
				lex->pos -= 6;
				break;
			}
			item = &null_obj;
		}
		add_item(&list, item);
	}

	if (obj == &null_obj) {
		free(list.items);
		return obj;
	}
	obj->items = pool_alloc(lex->pool, (list.count + 1) * sizeof(obj_t *));
	if (dict)
		obj->keys = pool_alloc(lex->pool, (list.count + 1) *
		    sizeof(char *));
	if (obj->items == NULL || (dict && obj->keys == NULL)) {
		free(list.items);
		return &null_obj;
	}
	for (size_t i = 0; i < list.count; i++) {
		if (dict) {
			if (list.items[i]->type != obj_name ||
			    i + 1 >= list.count)
				continue;
			obj->keys[n] = list.items[i++]->str;
		}
		obj->items[n++] = list.items[i];
	}
	obj->count = n;
	free(list.items);
	return obj;
}

/** Read an object.
 *
 * @return Object, word, or @c NULL if there is nothing or a delimiter that
 *         does not belong here
 */
obj_t *obj_parse(lexer_t *lex)
{
	obj_t num;
	obj_t *obj = NULL;
	size_t start;
	int c;

	lexer_skip_space(lex);
	if (lex->pos >= lex->size)
		return NULL;
	c = lex->data[lex->pos];

	if ((c >= '0' && c <= '9') || c == '+' || c == '-' || c == '.') {
		if (parse_number(lex, &num)) {
			size_t pos = lex->pos;
			obj_t gen;

			/* It can be a reference: number generation R */
			if (lex->doc != NULL && num.type == obj_int &&
			    num.num >= 0 && num.num <= UINT32_MAX) {
				lexer_skip_space(lex);
				if (lex->pos < lex->size &&
				    lex->data[lex->pos] >= '0' &&
				    lex->data[lex->pos] <= '9' &&
				    parse_number(lex, &gen) &&
				    gen.type == obj_int &&
				    lexer_next_is(lex, "R") &&
				    (lex->pos >= lex->size ||
				    is_space(lex->data[lex->pos]) ||
				    is_delim(lex->data[lex->pos])))
					num.type = obj_ref;
				else
					lex->pos = pos;
			}
			obj = obj_new(lex->pool, num.type);
			if (obj != &null_obj)
				*obj = num;
			return obj;
		}
	}

	switch (c) {
	case '(':
		obj = parse_string(lex);
		break;
	case '/':
		return parse_name(lex);
	case '[':
	case '<':
		if (c == '<' && (lex->pos + 1 >= lex->size ||
		    lex->data[lex->pos + 1] != '<')) {
			obj = parse_hex(lex);
			break;
		}
		lex->pos += c == '<' ? 2 : 1;
		if (lex->depth >= max_depth)
			return &null_obj;
		lex->depth++;
		obj = parse_items(lex, c == '<');
		lex->depth--;
		return obj;
	case ')':
	case '>':
	case ']':
	case '{':
	case '}':
		lex->pos++;
		return NULL;
	default:
		start = lex->pos;
		do {
			lex->pos++;
		} while (lex->pos < lex->size &&
		    !is_space(lex->data[lex->pos]) &&
		    !is_delim(lex->data[lex->pos]));
		obj = new_string(lex->pool, obj_word, lex->data + start,
		    lex->pos - start);
		if (obj == &null_obj || str_cmp(obj->str, "null") == 0)
			return &null_obj;
		if (str_cmp(obj->str, "true") == 0 ||
		    str_cmp(obj->str, "false") == 0) {
			bool value = obj->str[0] == 't';

			obj->type = obj_bool;
			obj->num = value ? 1 : 0;
		}
		return obj;
	}

	/* Strings inside of an encrypted document */
	if (obj != &null_obj && lex->doc != NULL && lex->doc->crypt.used &&
	    lex->id != 0 && lex->id != lex->doc->crypt_id) {
		obj->len = crypt_decode(lex->doc, lex->doc->crypt.strings,
		    lex->id, lex->gen, (uint8_t *) obj->str, obj->len);
		obj->str[obj->len] = '\0';
	}
	return obj;
}

obj_t *obj_resolve(pdf_doc_t *doc, obj_t *obj)
{
	for (int i = 0; i < max_refs; i++) {
		if (obj == NULL)
			return &null_obj;
		if (obj->type != obj_ref)
			return obj;
		obj = obj_load(doc, obj->num);
	}
	return &null_obj;
}

obj_t *dict_raw(const obj_t *dict, const char *key)
{
	if (is_dict(dict)) {
		for (size_t i = 0; i < dict->count; i++) {
			if (str_cmp(dict->keys[i], key) == 0)
				return dict->items[i];
		}
	}
	return &null_obj;
}

obj_t *dict_get(pdf_doc_t *doc, const obj_t *dict, const char *key)
{
	return obj_resolve(doc, dict_raw(dict, key));
}

/** Get item with a full or a short name. */
obj_t *dict_get2(pdf_doc_t *doc, const obj_t *dict, const char *key,
    const char *alt)
{
	obj_t *obj = dict_get(doc, dict, key);

	return obj->type != obj_null ? obj : dict_get(doc, dict, alt);
}

obj_t *array_get(pdf_doc_t *doc, const obj_t *array, size_t index)
{
	if (array->type != obj_array || index >= array->count)
		return &null_obj;
	return obj_resolve(doc, array->items[index]);
}

bool is_num(const obj_t *obj)
{
	return obj->type == obj_int || obj->type == obj_real;
}

bool is_dict(const obj_t *obj)
{
	return obj->type == obj_dict || obj->type == obj_stream;
}

bool is_name(const obj_t *obj, const char *name)
{
	return obj->type == obj_name && str_cmp(obj->str, name) == 0;
}

double obj_num(const obj_t *obj)
{
	double v = obj->type == obj_int ? (double) obj->num :
	    obj->type == obj_real ? obj->real : 0;

	/* Greater numbers cannot be used for anything */
	return v > 1e9 ? 1e9 : v < -1e9 ? -1e9 : v;
}

int obj_int_value(const obj_t *obj, int def)
{
	if (!is_num(obj))
		return def;
	return (int) obj_num(obj);
}

int dict_int(pdf_doc_t *doc, const obj_t *dict, const char *key, int def)
{
	return obj_int_value(dict_get(doc, dict, key), def);
}

double dict_num(pdf_doc_t *doc, const obj_t *dict, const char *key, double def)
{
	obj_t *obj = dict_get(doc, dict, key);

	return is_num(obj) ? obj_num(obj) : def;
}

/** Get numbers from an array.
 *
 * @return Number of stored numbers
 */
size_t get_nums(pdf_doc_t *doc, const obj_t *array, double *nums, size_t max)
{
	size_t n = 0;

	if (array->type != obj_array)
		return 0;
	for (; n < array->count && n < max; n++)
		nums[n] = obj_num(array_get(doc, array, n));
	return n;
}

/** Characters of PDFDocEncoding that are not the same as in Latin 1 */
static const uint16_t doc_encoding[] = {
	0x2022, 0x2020, 0x2021, 0x2026, 0x2014, 0x2013, 0x0192, 0x2044,
	0x2039, 0x203a, 0x2212, 0x2030, 0x201e, 0x201c, 0x201d, 0x2018,
	0x2019, 0x201a, 0x2122, 0xfb01, 0xfb02, 0x0141, 0x0152, 0x0160,
	0x0178, 0x017d, 0x0131, 0x0142, 0x0153, 0x0161, 0x017e, 0x0000,
	0x20ac
};

/** Convert string for people to UTF-8.
 *
 * @return New string or @c NULL
 */
char *text_to_utf8(const obj_t *obj)
{
	const uint8_t *s = (const uint8_t *) obj->str;
	size_t size, offs = 0;
	bool le, wide;
	char *out;

	if (obj->type != obj_string)
		return NULL;
	size = obj->len * 4 + 1;
	out = malloc(size);
	if (out == NULL)
		return NULL;
	if (obj->len >= 3 && s[0] == 0xef && s[1] == 0xbb && s[2] == 0xbf) {
		str_cpy(out, size, obj->str + 3);
		return out;
	}
	le = obj->len >= 2 && s[0] == 0xff && s[1] == 0xfe;
	wide = le || (obj->len >= 2 && s[0] == 0xfe && s[1] == 0xff);
	for (size_t i = wide ? 2 : 0; i + (wide ? 1 : 0) < obj->len;
	    i += wide ? 2 : 1) {
		char32_t c = s[i];

		if (wide) {
			c = le ? s[i] | s[i + 1] << 8 : s[i] << 8 | s[i + 1];
			if (c >= 0xd800 && c < 0xdc00 && i + 3 < obj->len) {
				char32_t d = le ? s[i + 2] | s[i + 3] << 8 :
				    s[i + 2] << 8 | s[i + 3];

				c = 0x10000 + ((c - 0xd800) << 10) +
				    (d - 0xdc00);
				i += 2;
			}
		} else if (c >= 0x80 && c <= 0xa0) {
			c = doc_encoding[c - 0x80];
		}
		if (c == '\r')
			c = '\n';
		if ((c < ' ' && c != '\n' && c != '\t') ||
		    chr_encode(c, out, &offs, size - 1) != EOK)
			continue;
	}
	out[offs] = '\0';
	return out;
}

/** @}
 */
