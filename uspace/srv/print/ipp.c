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

/** @addtogroup printsrv
 * @{
 */
/**
 * @file Messages of the Internet Printing Protocol
 */

#include <errno.h>
#include <mem.h>
#include <stdlib.h>
#include <str.h>
#include "ipp.h"

enum {
	/** Printers usually send less than a thousand values */
	values_max = 20000
};

/*
 * Making messages
 */

static void put(ipp_out_t *out, const void *data, size_t size)
{
	if (out->rc != EOK || size == 0)
		return;
	if (out->size + size > out->alloc) {
		size_t alloc = (out->size + size) * 2 + 256;
		uint8_t *bigger = realloc(out->data, alloc);

		if (bigger == NULL) {
			out->rc = ENOMEM;
			return;
		}
		out->data = bigger;
		out->alloc = alloc;
	}
	memcpy(out->data + out->size, data, size);
	out->size += size;
}

static void put_num(ipp_out_t *out, uint32_t v, unsigned size)
{
	uint8_t b[4] = { v >> 24, v >> 16, v >> 8, v };

	put(out, b + 4 - size, size);
}

/** Start a request.
 *
 * @param version Version of the protocol, for example 0x200
 * @param operation Operation
 * @param id Number of the request
 */
void ipp_begin(ipp_out_t *out, unsigned version, uint16_t operation,
    uint32_t id)
{
	memset(out, 0, sizeof(*out));
	put_num(out, version, 2);
	put_num(out, operation, 2);
	put_num(out, id, 4);
	ipp_group(out, ipp_tag_operation);
	/* These have to be the first ones */
	ipp_add_string(out, ipp_tag_charset, "attributes-charset", "utf-8");
	ipp_add_string(out, ipp_tag_language, "attributes-natural-language",
	    "en");
}

void ipp_group(ipp_out_t *out, uint8_t tag)
{
	put_num(out, tag, 1);
}

static void add(ipp_out_t *out, uint8_t tag, const char *name,
    const void *data, size_t size)
{
	size_t name_size = name != NULL ? str_size(name) : 0;

	put_num(out, tag, 1);
	put_num(out, name_size, 2);
	put(out, name, name_size);
	put_num(out, size, 2);
	put(out, data, size);
}

/** Add attribute.
 *
 * @param tag Kind of the value
 * @param name Name or @c NULL to add another value to the last attribute
 * @param value Value
 */
void ipp_add_string(ipp_out_t *out, uint8_t tag, const char *name,
    const char *value)
{
	size_t size = str_size(value);

	/* Names are limited, do not cut a character */
	if (tag == ipp_tag_name && size > 255) {
		size = 255;
		while (size > 0 && (value[size] & 0xc0) == 0x80)
			--size;
	}
	add(out, tag, name, value, size);
}

void ipp_add_number(ipp_out_t *out, uint8_t tag, const char *name,
    int32_t value)
{
	uint32_t v = value;
	uint8_t b[4] = { v >> 24, v >> 16, v >> 8, v };

	if (tag == ipp_tag_boolean)
		add(out, tag, name, b + 3, 1);
	else
		add(out, tag, name, b, 4);
}

/** Add resolution in dots per inch. */
void ipp_add_resolution(ipp_out_t *out, const char *name, int32_t dpi)
{
	uint32_t v = dpi;
	uint8_t b[9] = {
		v >> 24, v >> 16, v >> 8, v, v >> 24, v >> 16, v >> 8, v, 3
	};

	add(out, ipp_tag_resolution, name, b, sizeof(b));
}

void ipp_end(ipp_out_t *out)
{
	put_num(out, ipp_tag_end, 1);
}

void ipp_out_fini(ipp_out_t *out)
{
	free(out->data);
	memset(out, 0, sizeof(*out));
}

/*
 * Reading messages
 */

static uint32_t get_num(const uint8_t *p, unsigned size)
{
	uint32_t v = 0;

	while (size-- > 0)
		v = (v << 8) | *p++;
	return v;
}

/** Read a message.
 *
 * Members of collections are values without a name after the beginning of the
 * collection. They are kept in the order in which they were received.
 *
 * @param data Data, they belong to the message on success
 * @param size Size of the data
 * @param in Place to store the message
 * @return EOK on success, EINVAL if it is not a valid message
 */
errno_t ipp_parse(uint8_t *data, size_t size, ipp_in_t *in)
{
	const char *name = NULL;
	size_t name_size = 0;
	size_t alloc = 0;
	uint8_t group = 0;
	size_t pos = 8;

	memset(in, 0, sizeof(*in));
	if (size < 9 || data[0] < 1 || data[0] > 2)
		return EINVAL;
	in->status = get_num(data + 2, 2);

	while (pos < size) {
		uint8_t tag = data[pos++];
		size_t n;
		ipp_value_t *v;

		if (tag == ipp_tag_end) {
			in->data = data;
			return EOK;
		}
		if (tag < ipp_tag_values) {
			group = tag;
			name = NULL;
			continue;
		}

		if (size - pos < 2)
			break;
		n = get_num(data + pos, 2);
		pos += 2;
		if (size - pos < n + 2)
			break;
		if (n > 0) {
			name = (const char *) data + pos;
			name_size = n;
		}
		pos += n;
		n = get_num(data + pos, 2);
		pos += 2;
		if (size - pos < n || name == NULL)
			break;

		if (in->count == alloc) {
			alloc = alloc * 2 + 64;
			if (alloc > values_max)
				break;
			v = realloc(in->values, alloc * sizeof(ipp_value_t));
			if (v == NULL) {
				ipp_in_fini(in);
				return ENOMEM;
			}
			in->values = v;
		}
		in->values[in->count++] = (ipp_value_t) {
			.name = name, .name_size = name_size, .group = group,
			.tag = tag, .data = data + pos, .size = n
		};
		pos += n;
	}

	free(in->values);
	memset(in, 0, sizeof(*in));
	return EINVAL;
}

void ipp_in_fini(ipp_in_t *in)
{
	free(in->values);
	free(in->data);
	memset(in, 0, sizeof(*in));
}

/** Find the first value of an attribute. */
const ipp_value_t *ipp_find(const ipp_in_t *in, uint8_t group,
    const char *name)
{
	size_t size = str_size(name);

	for (size_t i = 0; i < in->count; i++) {
		const ipp_value_t *v = &in->values[i];

		if (v->group == group && v->name_size == size &&
		    memcmp(v->name, name, size) == 0)
			return v;
	}
	return NULL;
}

/** Get the next value of the same attribute or @c NULL. */
const ipp_value_t *ipp_next(const ipp_in_t *in, const ipp_value_t *value)
{
	const ipp_value_t *next = value + 1;

	if (next == in->values + in->count || next->name != value->name)
		return NULL;
	return next;
}

static bool is_number(const ipp_value_t *v)
{
	return (v->tag == ipp_tag_integer || v->tag == ipp_tag_enum) &&
	    v->size == 4;
}

/** Get number, @a def is returned if there is none. */
int32_t ipp_get_number(const ipp_in_t *in, uint8_t group, const char *name,
    int32_t def)
{
	const ipp_value_t *v = ipp_find(in, group, name);

	if (v == NULL)
		return def;
	if (v->tag == ipp_tag_boolean && v->size == 1)
		return v->data[0] != 0;
	/* The upper bound is interesting for all supported ranges */
	if (v->tag == ipp_tag_range && v->size == 8)
		return get_num(v->data + 4, 4);
	return is_number(v) ? (int32_t) get_num(v->data, 4) : def;
}

/** Copy text of a value. Control characters are replaced. */
void ipp_value_string(const ipp_value_t *value, char *str, size_t size)
{
	const uint8_t *data = value->data;
	size_t len = value->size;

	/* Text with a language has both of them with their sizes */
	if (value->tag == ipp_tag_text_lang || value->tag == ipp_tag_name_lang) {
		size_t lang = len >= 4 ? get_num(data, 2) : 0;

		if (len < 4 || lang > len - 4) {
			str[0] = '\0';
			return;
		}
		data += lang + 4;
		len -= lang + 4;
	}
	if (len >= size) {
		len = size - 1;
		while (len > 0 && (data[len] & 0xc0) == 0x80)
			--len;
	}
	for (size_t i = 0; i < len; i++)
		str[i] = data[i] < ' ' || data[i] == 0x7f ? ' ' : data[i];
	str[len] = '\0';
}

/** Get text of the first value.
 *
 * @return @c false if there is none, the string is empty then
 */
bool ipp_get_string(const ipp_in_t *in, uint8_t group, const char *name,
    char *str, size_t size)
{
	const ipp_value_t *v = ipp_find(in, group, name);

	str[0] = '\0';
	if (v == NULL || v->tag < ipp_tag_text_lang)
		return false;
	ipp_value_string(v, str, size);
	return str[0] != '\0';
}

/** Determine whether an attribute has the given text among its values. */
bool ipp_has(const ipp_in_t *in, uint8_t group, const char *name,
    const char *value)
{
	size_t size = str_size(value);

	for (const ipp_value_t *v = ipp_find(in, group, name); v != NULL;
	    v = ipp_next(in, v)) {
		if (v->size == size && memcmp(v->data, value, size) == 0)
			return true;
	}
	return false;
}

/** @}
 */
