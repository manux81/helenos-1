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
 * @file Project files and matching
 */

#ifndef LITE_PROJECT_H
#define LITE_PROJECT_H

#include <errno.h>
#include <stdbool.h>
#include <stddef.h>

typedef struct {
	char *path;
	unsigned depth;
	bool directory;
	bool loaded;
	bool expanded;
} project_item_t;

typedef struct {
	char *root;
	project_item_t *items;
	size_t count;
	size_t top;
	/** Index of each visible entry in the tree. */
	size_t *visible;
	size_t rows;
	bool indexed;
	bool partial;
} project_t;

extern errno_t project_open(project_t *, const char *);
extern void project_close(project_t *);
extern errno_t project_expand(project_t *, size_t);
extern void project_index(project_t *);
extern const char *project_relative(project_t *, size_t);
extern int match_score(const char *, const char *);

#endif

/** @}
 */
