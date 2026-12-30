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

/** @addtogroup libjson
 * @{
 */
/**
 * @file Reader of JSON
 */

#include <stdint.h>
#include <stdlib.h>
#include <str.h>
#include <json.h>

enum {
	max_depth = 64
};

/** Text being read */
typedef struct {
	const char *p;
	int depth;
} reader_t;

static json_t *read_value(reader_t *);

static void skip_space(reader_t *r)
{
	while (*r->p == ' ' || *r->p == '\t' || *r->p == '\r' || *r->p == '\n')
		r->p++;
}

static bool read_hex4(reader_t *r, uint32_t *value)
{
	*value = 0;
	for (int i = 0; i < 4; i++) {
		char c = *r->p;

		if (c >= '0' && c <= '9')
			c -= '0';
		else if (c >= 'a' && c <= 'f')
			c -= 'a' - 10;
		else if (c >= 'A' && c <= 'F')
			c -= 'A' - 10;
		else
			return false;
		*value = *value * 16 + c;
		r->p++;
	}
	return true;
}

/** Read an escape sequence after the backslash. */
static bool read_escape(reader_t *r, strbuf_t *sb)
{
	static const char from[] = "\"\\/bfnrt";
	static const char to[] = "\"\\/\b\f\n\r\t";
	uint32_t c;
	uint32_t low;
	char enc[8];
	size_t off = 0;

	for (int i = 0; from[i] != '\0'; i++) {
		if (*r->p == from[i]) {
			strbuf_add_bytes(sb, &to[i], 1);
			r->p++;
			return true;
		}
	}

	if (*r->p != 'u')
		return false;
	r->p++;
	if (!read_hex4(r, &c))
		return false;

	if (c >= 0xd800 && c < 0xdc00) {
		/* The first half of a pair */
		if (r->p[0] == '\\' && r->p[1] == 'u') {
			const char *back = r->p;

			r->p += 2;
			if (!read_hex4(r, &low))
				return false;
			if (low >= 0xdc00 && low < 0xe000) {
				c = 0x10000 + ((c - 0xd800) << 10) +
				    (low - 0xdc00);
			} else {
				c = 0xfffd;
				r->p = back;
			}
		} else {
			c = 0xfffd;
		}
	} else if ((c >= 0xdc00 && c < 0xe000) || c == 0) {
		/* Our strings cannot contain a zero */
		c = 0xfffd;
	}

	if (chr_encode(c, enc, &off, sizeof(enc)) != EOK)
		return false;
	strbuf_add_bytes(sb, enc, off);
	return true;
}

static char *read_string(reader_t *r)
{
	strbuf_t sb = { 0 };
	const char *start;

	if (*r->p != '"')
		return NULL;
	r->p++;
	strbuf_add_bytes(&sb, "", 0);

	while (true) {
		start = r->p;
		while (*r->p != '"' && *r->p != '\\' && (uint8_t) *r->p >= 0x20)
			r->p++;
		strbuf_add_bytes(&sb, start, r->p - start);

		if (*r->p == '"') {
			r->p++;
			break;
		}
		if (*r->p != '\\')
			goto error;
		r->p++;
		if (!read_escape(r, &sb))
			goto error;
	}

	if (sb.failed)
		goto error;
	return sb.str;
error:
	strbuf_free(&sb);
	return NULL;
}

static bool read_members(reader_t *r, json_t *value, char end)
{
	json_t **last = &value->child;
	json_t *item;
	char *name;

	r->p++;
	skip_space(r);
	if (*r->p == end) {
		r->p++;
		return true;
	}

	while (true) {
		name = NULL;
		skip_space(r);
		if (value->type == json_object) {
			name = read_string(r);
			if (name == NULL)
				return false;
			skip_space(r);
			if (*r->p != ':') {
				free(name);
				return false;
			}
			r->p++;
		}

		item = read_value(r);
		if (item == NULL) {
			free(name);
			return false;
		}
		item->name = name;
		*last = item;
		last = &item->next;

		skip_space(r);
		if (*r->p == end) {
			r->p++;
			return true;
		}
		if (*r->p != ',')
			return false;
		r->p++;
	}
}

static bool read_word(reader_t *r, json_t *value, json_type_t type,
    const char *word)
{
	size_t len = str_size(word);

	if (str_lcmp(r->p, word, len) != 0)
		return false;
	r->p += len;
	value->type = type;
	value->str = str_dup(word);
	return value->str != NULL;
}

static bool read_number(reader_t *r, json_t *value)
{
	const char *start = r->p;
	bool digit = false;

	while ((*r->p >= '0' && *r->p <= '9') || *r->p == '-' ||
	    *r->p == '+' || *r->p == '.' || *r->p == 'e' || *r->p == 'E') {
		digit |= *r->p >= '0' && *r->p <= '9';
		r->p++;
	}

	if (!digit)
		return false;
	value->type = json_number;
	value->str = str_ndup(start, r->p - start);
	return value->str != NULL;
}

static json_t *read_value(reader_t *r)
{
	json_t *value;
	bool ok;

	if (r->depth >= max_depth)
		return NULL;

	value = calloc(1, sizeof(json_t));
	if (value == NULL)
		return NULL;

	r->depth++;
	skip_space(r);
	switch (*r->p) {
	case '{':
		value->type = json_object;
		ok = read_members(r, value, '}');
		break;
	case '[':
		value->type = json_array;
		ok = read_members(r, value, ']');
		break;
	case '"':
		value->type = json_string;
		value->str = read_string(r);
		ok = value->str != NULL;
		break;
	case 't':
		ok = read_word(r, value, json_bool, "true");
		break;
	case 'f':
		ok = read_word(r, value, json_bool, "false");
		break;
	case 'n':
		ok = read_word(r, value, json_null, "null");
		break;
	default:
		ok = read_number(r, value);
		break;
	}
	r->depth--;

	if (!ok) {
		json_free(value);
		return NULL;
	}
	return value;
}

/** Read a JSON document.
 *
 * @param text Text
 * @return Value or @c NULL if it is not valid
 */
json_t *json_parse(const char *text)
{
	reader_t r = { text, 0 };
	json_t *value = read_value(&r);

	skip_space(&r);
	if (value != NULL && *r.p != '\0') {
		json_free(value);
		return NULL;
	}
	return value;
}

/** Free a value and everything in it. */
void json_free(json_t *value)
{
	json_t *next;

	while (value != NULL) {
		next = value->next;
		json_free(value->child);
		free(value->name);
		free(value->str);
		free(value);
		value = next;
	}
}

/** Get member of an object.
 *
 * @param value Object or @c NULL
 * @param name Name
 * @return Member or @c NULL
 */
json_t *json_get(const json_t *value, const char *name)
{
	if (value == NULL || value->type != json_object)
		return NULL;
	for (json_t *item = value->child; item != NULL; item = item->next) {
		if (str_cmp(item->name, name) == 0)
			return item;
	}
	return NULL;
}

/** Get string from an object, an empty one if it is not there. */
const char *json_str(const json_t *value, const char *name)
{
	json_t *item = json_get(value, name);

	return item != NULL && item->type == json_string ? item->str : "";
}

/** Get integer from an object. */
long json_int(const json_t *value, const char *name, long other)
{
	json_t *item = json_get(value, name);

	return item != NULL && item->type == json_number ?
	    strtol(item->str, NULL, 10) : other;
}

/** Determine if a member of an object is true. */
bool json_true(const json_t *value, const char *name)
{
	json_t *item = json_get(value, name);

	return item != NULL && item->type == json_bool && item->str[0] == 't';
}

/** Write a value.
 *
 * @param value Value
 * @param sb String to append to
 */
void json_write(const json_t *value, strbuf_t *sb)
{
	switch (value->type) {
	case json_string:
		strbuf_json(sb, value->str);
		break;
	case json_array:
	case json_object:
		strbuf_add(sb, value->type == json_array ? "[" : "{");
		for (json_t *item = value->child; item != NULL;
		    item = item->next) {
			if (value->type == json_object) {
				strbuf_json(sb, item->name);
				strbuf_add(sb, ":");
			}
			json_write(item, sb);
			if (item->next != NULL)
				strbuf_add(sb, ",");
		}
		strbuf_add(sb, value->type == json_array ? "]" : "}");
		break;
	default:
		strbuf_add(sb, value->str);
		break;
	}
}

/** Get value of a number.
 *
 * @param json Number, others are zero
 */
double json_double(const json_t *json)
{
	const char *p = json->type == json_number ? json->str : "";
	bool negative = *p == '-';
	bool fraction = false;
	double value = 0;
	double scale = 1;
	int power = 0;

	if (negative)
		p++;
	for (; (*p >= '0' && *p <= '9') || *p == '.'; p++) {
		if (*p == '.') {
			fraction = true;
			continue;
		}
		value = value * 10 + (*p - '0');
		if (fraction)
			power--;
	}
	if (*p == 'e' || *p == 'E')
		power += (int) strtol(p + 1, NULL, 10);
	/* Nothing larger is useful */
	if (power > 300 || power < -300)
		return 0;
	for (int i = power < 0 ? -power : power; i > 0; i--)
		scale *= 10;
	value = power < 0 ? value / scale : value * scale;
	return negative ? -value : value;
}

/** @}
 */
