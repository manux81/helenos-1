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
 * @file Finding of objects in a file
 */

#include <mem.h>
#include <stdlib.h>
#include <str.h>
#include "../private/object.h"

enum {
	/** Greatest number of an object */
	max_objects = 8 * 1024 * 1024,
	/** Older versions of the file */
	max_versions = 1000
};

static errno_t reserve(pdf_doc_t *doc, size_t count)
{
	xref_t *xref;
	size_t alloc;

	if (count <= doc->nxref)
		return EOK;
	if (count > max_objects)
		return ELIMIT;
	/* Entries are added one by one during repair */
	alloc = count < 1024 ? 1024 : count + count / 4;
	xref = realloc(doc->xref, alloc * sizeof(xref_t));
	if (xref == NULL)
		return ENOMEM;
	memset(xref + doc->nxref, 0, (alloc - doc->nxref) * sizeof(xref_t));
	doc->xref = xref;
	doc->nxref = alloc;
	return EOK;
}

static bool is_digit(int c)
{
	return c >= '0' && c <= '9';
}

/** Newer trailer has priority, older ones only add what is missing. */
static void add_trailer(pdf_doc_t *doc, obj_t *dict)
{
	static const char *keys[] = { "Root", "Info", "Encrypt", "ID" };
	obj_t *merged;

	if (!is_dict(dict))
		return;
	if (doc->trailer == NULL) {
		doc->trailer = obj_new(&doc->pool, obj_dict);
		if (doc->trailer == &null_obj)
			return;
		merged = doc->trailer;
		merged->keys = pool_alloc(&doc->pool, 4 * sizeof(char *));
		merged->items = pool_alloc(&doc->pool, 4 * sizeof(obj_t *));
		if (merged->keys == NULL || merged->items == NULL)
			return;
	}
	merged = doc->trailer;
	for (int i = 0; i < 4 && merged->items != NULL; i++) {
		obj_t *item = dict_raw(dict, keys[i]);

		if (item->type == obj_null ||
		    dict_raw(merged, keys[i])->type != obj_null)
			continue;
		merged->keys[merged->count] = (char *) keys[i];
		merged->items[merged->count++] = item;
	}
}

/** Read number at a position. */
static bool read_num(pdf_doc_t *doc, size_t *pos, uint64_t *num)
{
	size_t p = *pos;
	size_t start;

	while (p < doc->size && (doc->data[p] == ' ' || doc->data[p] == '\n' ||
	    doc->data[p] == '\r' || doc->data[p] == '\t'))
		++p;
	start = p;
	*num = 0;
	while (p < doc->size && is_digit(doc->data[p]) && p - start < 19)
		*num = *num * 10 + doc->data[p++] - '0';
	*pos = p;
	return p > start;
}

/** Read table with positions.
 *
 * @param dict Place to store the trailer
 */
static errno_t read_table(pdf_doc_t *doc, size_t pos, obj_t **dict)
{
	lexer_t lex = { .data = doc->data, .size = doc->size, .pos = pos,
	    .pool = &doc->pool, .doc = doc };

	if (!lexer_next_is(&lex, "xref"))
		return EINVAL;
	while (!lexer_next_is(&lex, "trailer")) {
		uint64_t first, count;

		pos = lex.pos;
		if (!read_num(doc, &pos, &first) ||
		    !read_num(doc, &pos, &count))
			return EINVAL;
		if (first > max_objects || count > max_objects)
			return EINVAL;
		for (uint64_t i = 0; i < count; i++) {
			uint64_t offset, gen;
			xref_t *entry;

			if (!read_num(doc, &pos, &offset) ||
			    !read_num(doc, &pos, &gen))
				return EINVAL;
			while (pos < doc->size && doc->data[pos] == ' ')
				++pos;
			if (pos >= doc->size)
				return EINVAL;
			if (reserve(doc, first + i + 1) != EOK)
				return ENOMEM;
			entry = &doc->xref[first + i];
			if (doc->data[pos] == 'n' && entry->type == xref_free &&
			    entry->offset == 0 && offset < doc->size) {
				entry->type = xref_offset;
				entry->offset = offset;
				entry->gen = gen;
			} else if (doc->data[pos] == 'f' &&
			    entry->type == xref_free) {
				/* Deleted in a newer version */
				entry->offset = SIZE_MAX;
			}
			++pos;
		}
		lex.pos = pos;
	}
	*dict = obj_parse(&lex);
	return *dict != NULL && is_dict(*dict) ? EOK : EINVAL;
}

/** Read "number generation obj" and the object after it. */
static obj_t *read_object(pdf_doc_t *doc, size_t pos, uint32_t *rid,
    pool_t *pool)
{
	lexer_t lex = { .data = doc->data, .size = doc->size, .pool = pool,
	    .doc = doc };
	uint64_t id, gen;
	obj_t *obj;

	if (!read_num(doc, &pos, &id) || !read_num(doc, &pos, &gen))
		return NULL;
	lex.pos = pos;
	if (!lexer_next_is(&lex, "obj"))
		return NULL;
	if (*rid != 0 && *rid != id)
		return NULL;
	*rid = id;
	lex.id = id;
	lex.gen = gen;
	obj = obj_parse(&lex);
	if (obj == NULL || obj->type == obj_word)
		return &null_obj;

	if (obj->type == obj_dict && lexer_next_is(&lex, "stream")) {
		pos = lex.pos;
		if (pos < doc->size && doc->data[pos] == '\r')
			++pos;
		if (pos < doc->size && doc->data[pos] == '\n')
			++pos;
		obj->type = obj_stream;
		obj->start = pos;
		obj->id = id;
		obj->gen = gen;
		/* It is computed when it is needed */
		obj->length = SIZE_MAX;
	}
	return obj;
}

/** Find data of a stream. */
static void find_length(pdf_doc_t *doc, obj_t *obj)
{
	obj_t *len = dict_get(doc, obj, "Length");
	size_t end;

	obj->length = 0;
	if (obj->start >= doc->size)
		return;
	if (len->type == obj_int && len->num >= 0 &&
	    (uint64_t) len->num <= doc->size - obj->start) {
		lexer_t lex = { .data = doc->data, .size = doc->size,
		    .pos = obj->start + len->num };

		if (lexer_next_is(&lex, "endstream") ||
		    lexer_next_is(&lex, "endobj")) {
			obj->length = len->num;
			return;
		}
	}
	/* The length is wrong, find the end */
	for (end = obj->start; end + 9 <= doc->size; end++) {
		if (doc->data[end] == 'e' &&
		    memcmp(doc->data + end, "endstream", 9) == 0)
			break;
	}
	if (end + 9 > doc->size)
		end = doc->size;
	if (end > obj->start && doc->data[end - 1] == '\n')
		--end;
	if (end > obj->start && doc->data[end - 1] == '\r')
		--end;
	obj->length = end - obj->start;
}

/** Get data of a stream as they are in the file, only decrypted.
 *
 * @param rdata Place to store pointer to new memory
 */
errno_t stream_raw(pdf_doc_t *doc, const obj_t *stream, uint8_t **rdata,
    size_t *rsize)
{
	obj_t *obj = (obj_t *) stream;
	uint8_t *data;

	if (obj->type != obj_stream)
		return EINVAL;
	if (obj->length == SIZE_MAX)
		find_length(doc, obj);
	data = malloc(obj->length + 1);
	if (data == NULL)
		return ENOMEM;
	memcpy(data, doc->data + obj->start, obj->length);
	*rdata = data;
	*rsize = obj->length;
	if (doc->crypt.used && obj->id != 0 &&
	    !is_name(dict_get(doc, obj, "Type"), "XRef")) {
		obj_t *filter = dict_get(doc, obj, "Filter");

		/* A filter can say that data are not encrypted */
		if (filter->type == obj_array)
			filter = array_get(doc, filter, 0);
		if (!is_name(filter, "Crypt")) {
			*rsize = crypt_decode(doc, doc->crypt.streams, obj->id,
			    obj->gen, data, obj->length);
		}
	}
	return EOK;
}

/** Read stream with positions, which can be also inside of other streams. */
static errno_t read_xref_stream(pdf_doc_t *doc, size_t pos, obj_t **dict)
{
	uint32_t id = 0;
	obj_t *obj = read_object(doc, pos, &id, &doc->pool);
	double widths[3] = { 0, 0, 0 };
	double all[2];
	double range[2];
	obj_t *index;
	uint8_t *data;
	size_t size, row;
	size_t p = 0;
	size_t ranges;
	errno_t rc;

	if (obj == NULL || obj->type != obj_stream)
		return EINVAL;
	obj->id = 0;
	if (get_nums(doc, dict_get(doc, obj, "W"), widths, 3) < 3)
		return EINVAL;
	for (int i = 0; i < 3; i++) {
		if (widths[i] < 0 || widths[i] > 8)
			return EINVAL;
	}
	row = widths[0] + widths[1] + widths[2];
	if (row == 0)
		return EINVAL;
	rc = stream_data(doc, obj, &data, &size);
	if (rc != EOK)
		return rc;

	index = dict_get(doc, obj, "Index");
	all[0] = 0;
	all[1] = dict_num(doc, obj, "Size", 0);
	ranges = index->type == obj_array ? index->count / 2 : 1;
	for (size_t i = 0; i < ranges; i++) {
		if (index->type == obj_array) {
			range[0] = obj_num(array_get(doc, index, i * 2));
			range[1] = obj_num(array_get(doc, index, i * 2 + 1));
		} else {
			range[0] = all[0];
			range[1] = all[1];
		}
		if (range[0] < 0 || range[1] < 0 ||
		    range[0] + range[1] > max_objects)
			break;
		for (size_t j = 0; j < range[1] && size - p >= row; j++) {
			uint64_t v[3] = { 1, 0, 0 };
			xref_t *entry;

			for (int k = 0; k < 3; k++) {
				if (widths[k] > 0)
					v[k] = 0;
				for (int l = 0; l < widths[k]; l++)
					v[k] = v[k] << 8 | data[p++];
			}
			if (reserve(doc, range[0] + j + 1) != EOK)
				break;
			entry = &doc->xref[(size_t) range[0] + j];
			if (entry->type != xref_free || entry->offset != 0)
				continue;
			if (v[0] == 1 && v[1] < doc->size) {
				entry->type = xref_offset;
				entry->offset = v[1];
				entry->gen = v[2];
			} else if (v[0] == 2 && v[1] < max_objects) {
				entry->type = xref_packed;
				entry->offset = v[1];
				entry->gen = v[2];
			} else if (v[0] == 0) {
				entry->offset = SIZE_MAX;
			}
		}
	}
	free(data);
	*dict = obj;
	return EOK;
}

/** Read positions of objects. */
errno_t xref_read(pdf_doc_t *doc)
{
	size_t start = doc->size > 2048 ? doc->size - 2048 : 0;
	uint64_t pos = 0;
	bool found = false;

	for (size_t i = doc->size; i-- > start;) {
		if (doc->size - i >= 9 &&
		    memcmp(doc->data + i, "startxref", 9) == 0) {
			size_t p = i + 9;

			found = read_num(doc, &p, &pos);
			break;
		}
	}
	if (!found)
		return EINVAL;

	for (int i = 0; i < max_versions; i++) {
		obj_t *dict = NULL;
		obj_t *prev;
		errno_t rc;

		if (pos >= doc->size)
			return i > 0 ? EOK : EINVAL;
		rc = read_table(doc, pos, &dict);
		if (rc == EOK) {
			obj_t *extra = dict_raw(dict, "XRefStm");
			obj_t *unused;

			if (extra->type == obj_int && extra->num > 0)
				(void) read_xref_stream(doc, extra->num,
				    &unused);
		} else if (rc == EINVAL) {
			rc = read_xref_stream(doc, pos, &dict);
		}
		if (rc != EOK)
			return i > 0 && rc != ENOMEM ? EOK : rc;
		add_trailer(doc, dict);
		prev = dict_raw(dict, "Prev");
		if (!is_num(prev) || obj_num(prev) <= 0 ||
		    obj_num(prev) == (double) pos)
			break;
		pos = obj_num(prev);
	}
	return EOK;
}

/** Find objects by reading the whole file.
 *
 * It is used for files that are damaged or not complete.
 */
errno_t xref_repair(pdf_doc_t *doc)
{
	const uint8_t *d = doc->data;
	errno_t rc;

	doc->repaired = true;
	doc->trailer = NULL;
	doc->root = NULL;
	if (doc->xref != NULL)
		memset(doc->xref, 0, doc->nxref * sizeof(xref_t));

	for (size_t i = 0; i + 4 < doc->size; i++) {
		if (d[i] == 'o' && d[i + 1] == 'b' && d[i + 2] == 'j' &&
		    i >= 4 && d[i - 1] != 'd') {
			size_t p = i;
			size_t gen;
			uint64_t id;

			while (p > 0 && (d[p - 1] == ' ' || d[p - 1] == '\n' ||
			    d[p - 1] == '\r'))
				--p;
			gen = p;
			while (p > 0 && is_digit(d[p - 1]))
				--p;
			if (p == gen)
				continue;
			gen = p;
			while (p > 0 && (d[p - 1] == ' ' || d[p - 1] == '\n' ||
			    d[p - 1] == '\r'))
				--p;
			if (p == gen)
				continue;
			while (p > 0 && is_digit(d[p - 1]))
				--p;
			gen = p;
			if (!read_num(doc, &p, &id) || id == 0 ||
			    id > max_objects)
				continue;
			rc = reserve(doc, id + 1);
			if (rc != EOK)
				return rc;
			/* The last one is the newest */
			doc->xref[id].type = xref_offset;
			doc->xref[id].offset = gen;
			doc->xref[id].gen = 0;
			doc->xref[id].obj = NULL;
		} else if (d[i] == 't' && doc->size - i > 7 &&
		    memcmp(d + i, "trailer", 7) == 0) {
			lexer_t lex = { .data = d, .size = doc->size,
			    .pos = i + 7, .pool = &doc->pool, .doc = doc };
			obj_t *dict = obj_parse(&lex);
			obj_t *older = doc->trailer;

			if (dict != NULL && is_dict(dict) &&
			    dict_raw(dict, "Root")->type != obj_null) {
				doc->trailer = NULL;
				add_trailer(doc, dict);
				if (older != NULL)
					add_trailer(doc, older);
			}
		}
	}

	/* Objects inside of streams, and the catalog if it is not known */
	for (size_t id = 1; id < doc->nxref; id++) {
		obj_t *obj;
		obj_t *type;

		if (doc->xref[id].type != xref_offset)
			continue;
		obj = obj_load(doc, id);
		if (!is_dict(obj))
			continue;
		type = dict_get(doc, obj, "Type");
		if (is_name(type, "XRef")) {
			add_trailer(doc, obj);
		} else if (is_name(type, "ObjStm")) {
			uint8_t *data;
			size_t size;
			lexer_t lex = { .pool = &doc->pool };
			int count = dict_int(doc, obj, "N", 0);

			if (stream_data(doc, obj, &data, &size) != EOK)
				continue;
			lex.data = data;
			lex.size = size;
			for (int i = 0; i < count; i++) {
				obj_t *num = obj_parse(&lex);
				obj_t *offs = obj_parse(&lex);

				if (num == NULL || offs == NULL ||
				    num->type != obj_int || num->num <= 0 ||
				    num->num > max_objects)
					break;
				if (reserve(doc, num->num + 1) != EOK)
					break;
				if (doc->xref[num->num].type == xref_free) {
					doc->xref[num->num].type = xref_packed;
					doc->xref[num->num].offset = id;
					doc->xref[num->num].gen = i;
				}
			}
			free(data);
		}
	}
	if (doc->trailer == NULL ||
	    !is_dict(dict_get(doc, doc->trailer, "Root"))) {
		for (size_t id = 1; id < doc->nxref; id++) {
			obj_t *dict;
			obj_t *ref;

			if (doc->xref[id].type == xref_free ||
			    !is_name(dict_get(doc, obj_load(doc, id), "Type"),
			    "Catalog"))
				continue;
			dict = obj_new(&doc->pool, obj_dict);
			ref = obj_new(&doc->pool, obj_ref);
			if (dict == &null_obj || ref == &null_obj)
				return ENOMEM;
			ref->num = id;
			dict->keys = pool_alloc(&doc->pool, sizeof(char *));
			dict->items = pool_alloc(&doc->pool, sizeof(obj_t *));
			if (dict->keys == NULL || dict->items == NULL)
				return ENOMEM;
			dict->keys[0] = (char *) "Root";
			dict->items[0] = ref;
			dict->count = 1;
			doc->trailer = NULL;
			add_trailer(doc, dict);
		}
	}
	return doc->trailer != NULL ? EOK : EINVAL;
}

/** Read object from a stream with objects. */
static obj_t *load_packed(pdf_doc_t *doc, uint32_t id, uint32_t stream,
    uint32_t index)
{
	lexer_t lex = { .pool = &doc->pool };
	obj_t *dict;
	obj_t *result = &null_obj;
	int count, first;
	bool exact = false;

	/* A stream with objects cannot be in another one */
	if (stream >= doc->nxref || doc->xref[stream].type != xref_offset)
		return &null_obj;
	dict = obj_load(doc, stream);
	if (dict->type != obj_stream)
		return &null_obj;
	if (doc->objstm != stream || doc->objstm_data == NULL) {
		uint8_t *data;
		size_t size;

		if (stream_data(doc, dict, &data, &size) != EOK)
			return &null_obj;
		free(doc->objstm_data);
		doc->objstm = stream;
		doc->objstm_data = data;
		doc->objstm_size = size;
	}
	count = dict_int(doc, dict, "N", 0);
	first = dict_int(doc, dict, "First", 0);
	lex.data = doc->objstm_data;
	lex.size = doc->objstm_size;
	for (int i = 0; i < count && !exact; i++) {
		pool_t temp = { NULL };
		obj_t *num, *offs;
		size_t pos;

		lex.pool = &temp;
		num = obj_parse(&lex);
		offs = obj_parse(&lex);
		if (num == NULL || offs == NULL || num->type != obj_int ||
		    offs->type != obj_int) {
			pool_clear(&temp);
			break;
		}
		pos = first + offs->num;
		exact = num->num == id;
		if (exact || (uint32_t) i == index) {
			lexer_t body = { .data = lex.data, .size = lex.size,
			    .pos = pos, .pool = &doc->pool, .doc = doc };

			if (exact && pos < body.size) {
				result = obj_parse(&body);
				if (result == NULL ||
				    result->type == obj_word)
					result = &null_obj;
			}
		}
		pool_clear(&temp);
	}
	return result;
}

/** Get object by its number. */
obj_t *obj_load(pdf_doc_t *doc, uint32_t id)
{
	xref_t *entry;
	obj_t *obj;
	uint32_t found = id;

	if (id >= doc->nxref)
		return &null_obj;
	entry = &doc->xref[id];
	if (entry->obj != NULL)
		return entry->obj;
	/* An object can need itself only in a damaged file */
	if (entry->busy || entry->type == xref_free)
		return &null_obj;
	entry->busy = true;
	if (entry->type == xref_offset) {
		obj = read_object(doc, entry->offset, &found, &doc->pool);
		if (obj == NULL)
			obj = &null_obj;
	} else {
		obj = load_packed(doc, id, entry->offset, entry->gen);
	}
	/* The table could be moved meanwhile */
	entry = &doc->xref[id];
	entry->obj = obj;
	entry->busy = false;
	return obj;
}

/** @}
 */
