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

#ifndef JSON_H
#define JSON_H

#include <stdbool.h>
#include <stddef.h>
#include <strbuf.h>

typedef enum {
	json_null,
	json_bool,
	json_number,
	json_string,
	json_array,
	json_object
} json_type_t;

/** Value */
typedef struct json {
	json_type_t type;
	/** Name in the object or @c NULL */
	char *name;
	/** Contents of a string, text of a number, "true" or "false" */
	char *str;
	/** The first member of an array or an object */
	struct json *child;
	/** Next member of the same array or object */
	struct json *next;
} json_t;

extern json_t *json_parse(const char *);
extern void json_free(json_t *);
extern json_t *json_get(const json_t *, const char *);
extern const char *json_str(const json_t *, const char *);
extern long json_int(const json_t *, const char *, long);
extern double json_double(const json_t *);
extern bool json_true(const json_t *, const char *);
extern void json_write(const json_t *, strbuf_t *);

#endif

/** @}
 */
