/*
 * Copyright (c) 2026 HelenOS contributors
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

/** @addtogroup lite
 * @{
 */
/**
 * @file Text buffer and positions in a document
 */

#ifndef LITE_DOCUMENT_H
#define LITE_DOCUMENT_H

#include <adt/list.h>
#include <errno.h>
#include <stdbool.h>
#include <stddef.h>
#include "syntax.h"

enum {
	document_limit = 16 * 1024 * 1024
};

/** A logical line can occupy several screen rows. */
typedef struct {
	size_t start;
	size_t row;
	size_t width;
	/** Syntax at the start of this line */
	syntax_t state;
} line_t;

typedef struct {
	link_t link;
	char *path;
	/** UTF-8, offsets are in bytes and always at character boundaries */
	char *text;
	size_t size;
	size_t capacity;
	size_t caret;
	size_t anchor;
	line_t *lines;
	size_t count;
	size_t allocated;
	size_t top;
	size_t left;
	/** Preferred column for vertical movement */
	size_t goal;
	/** First line whose screen position needs to be computed */
	size_t invalid;
	size_t rows;
	size_t wrap;
	size_t tab;
	language_t language;
	bool crlf;
	bool bom;
	list_t undo;
	list_t redo;
	size_t changes;
	size_t revision;
	size_t saved;
	size_t serial;
	/** Different for all documents */
	size_t id;
} document_t;

extern errno_t document_new(document_t **);
extern errno_t document_init_text(document_t *, const char *, size_t);
extern void document_destroy(document_t *);
extern errno_t document_load(const char *, document_t **);
extern errno_t document_save(document_t *, const char *, bool);
extern const char *document_name(document_t *);
extern errno_t document_replace(document_t *, const char *);
extern errno_t document_replace_all(document_t *, const char *, const char *);
extern errno_t document_undo(document_t *, bool);
extern void document_select(document_t *, size_t, size_t);
extern size_t document_prev(document_t *, size_t);
extern size_t document_next(document_t *, size_t);
extern size_t document_line(document_t *, size_t);
extern size_t document_end(document_t *, size_t);
extern size_t document_column(document_t *, size_t);
extern size_t document_position(document_t *, size_t, size_t);
extern void document_layout(document_t *, size_t, size_t);
extern size_t document_row(document_t *, size_t);
extern size_t document_at_row(document_t *, size_t);
extern size_t document_at_column(document_t *, size_t, size_t);
extern bool document_find(document_t *, const char *, bool);
extern bool text_valid(const char *, size_t);

#endif

/** @}
 */
