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

#ifndef _PDF_PRIVATE_OBJECT_H
#define _PDF_PRIVATE_OBJECT_H

#include <errno.h>
#include <pdf/pdf.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/** Memory which is freed at once */
typedef struct pool_block {
	struct pool_block *next;
	size_t size;
	size_t used;
} pool_block_t;

typedef struct {
	pool_block_t *blocks;
} pool_t;

typedef enum {
	obj_null,
	obj_bool,
	obj_int,
	obj_real,
	obj_string,
	obj_name,
	obj_array,
	obj_dict,
	/** Dictionary with data */
	obj_stream,
	obj_ref,
	/** Operator in the contents of a page */
	obj_word
} obj_type_t;

typedef struct obj obj_t;

struct obj {
	obj_type_t type;
	union {
		/** Integer, boolean or number of a referred object */
		int64_t num;
		double real;
		/** String, name or word, a zero follows it */
		struct {
			char *str;
			size_t len;
		};
		struct {
			/** Keys of a dictionary */
			char **keys;
			obj_t **items;
			size_t count;
			/** Data of a stream in the file */
			size_t start;
			size_t length;
			/** Number of the object for decryption */
			uint32_t id;
			uint32_t gen;
		};
	};
};

/** Reader of tokens */
typedef struct {
	const uint8_t *data;
	size_t size;
	size_t pos;
	pool_t *pool;
	/** Document for references or @c NULL inside of the contents */
	pdf_doc_t *doc;
	/** Object being read, its strings are decrypted */
	uint32_t id;
	uint32_t gen;
	int depth;
} lexer_t;

typedef enum {
	/** Object does not exist */
	xref_free,
	/** Object is at a position in the file */
	xref_offset,
	/** Object is inside of a stream */
	xref_packed
} xref_type_t;

typedef struct {
	xref_type_t type;
	/** Position or number of the stream */
	size_t offset;
	/** Generation or index in the stream */
	uint32_t gen;
	/** The object is being read */
	bool busy;
	obj_t *obj;
} xref_t;

/** Encryption */
typedef enum {
	crypt_none,
	crypt_rc4,
	crypt_aes128,
	crypt_aes256
} crypt_method_t;

typedef struct {
	bool used;
	crypt_method_t streams;
	crypt_method_t strings;
	uint8_t key[32];
	size_t key_len;
} crypt_t;

typedef struct {
	obj_t *dict;
	/** Attributes that can be inherited */
	obj_t *resources;
	double box[4];
	int rotate;
	uint32_t id;
} page_t;

struct font;
struct ocg;

struct pdf_doc {
	uint8_t *data;
	size_t size;
	pool_t pool;
	xref_t *xref;
	size_t nxref;
	obj_t *trailer;
	obj_t *root;
	crypt_t crypt;
	/** Dictionary with encryption, its strings are not encrypted */
	uint32_t crypt_id;
	page_t *pages;
	size_t npages;
	size_t apages;
	char version[8];
	bool repaired;
	struct font *fonts;
	/** Unpacked stream with objects that was used last */
	uint32_t objstm;
	uint8_t *objstm_data;
	size_t objstm_size;
};

extern obj_t null_obj;

extern void *pool_alloc(pool_t *, size_t);
extern void pool_clear(pool_t *);
extern void pool_reset(pool_t *);

extern obj_t *obj_new(pool_t *, obj_type_t);
extern obj_t *obj_new_name(pool_t *, const char *);
extern obj_t *obj_parse(lexer_t *);
extern bool lexer_next_is(lexer_t *, const char *);
extern void lexer_skip_space(lexer_t *);

/* These follow references and return null_obj if there is nothing */
extern obj_t *obj_resolve(pdf_doc_t *, obj_t *);
extern obj_t *obj_load(pdf_doc_t *, uint32_t);
extern obj_t *dict_get(pdf_doc_t *, const obj_t *, const char *);
extern obj_t *dict_get2(pdf_doc_t *, const obj_t *, const char *,
    const char *);
/** The same without following a reference */
extern obj_t *dict_raw(const obj_t *, const char *);
extern obj_t *array_get(pdf_doc_t *, const obj_t *, size_t);

extern bool is_num(const obj_t *);
extern bool is_dict(const obj_t *);
extern bool is_name(const obj_t *, const char *);
extern double obj_num(const obj_t *);
extern int obj_int_value(const obj_t *, int);
extern int dict_int(pdf_doc_t *, const obj_t *, const char *, int);
extern double dict_num(pdf_doc_t *, const obj_t *, const char *, double);
extern size_t get_nums(pdf_doc_t *, const obj_t *, double *, size_t);

extern errno_t xref_read(pdf_doc_t *);
extern errno_t xref_repair(pdf_doc_t *);

/** What remained after decoding of filters */
typedef enum {
	filter_none,
	filter_jpeg,
	filter_jpx,
	filter_jbig2,
	filter_ccitt
} filter_t;

extern errno_t stream_raw(pdf_doc_t *, const obj_t *, uint8_t **, size_t *);
extern errno_t stream_data(pdf_doc_t *, const obj_t *, uint8_t **, size_t *);
extern errno_t stream_image(pdf_doc_t *, const obj_t *, uint8_t **, size_t *,
    filter_t *, obj_t **);
extern errno_t filter_data(pdf_doc_t *, const obj_t *, uint8_t *, size_t,
    uint8_t **, size_t *, filter_t *, obj_t **);

extern errno_t crypt_init(pdf_doc_t *, const char *);
extern size_t crypt_decode(pdf_doc_t *, crypt_method_t, uint32_t, uint32_t,
    uint8_t *, size_t);

extern char *text_to_utf8(const obj_t *);

#endif

/** @}
 */
