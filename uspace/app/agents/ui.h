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

/** @addtogroup agents
 * @{
 */
/**
 * @file Drawing and text fields
 */

#ifndef UI_H
#define UI_H

#include <stdbool.h>
#include <stdint.h>
#include <toaru/frame.h>
#include <toaru/graphics.h>
#include <toaru/theme.h>
#include <toaru/vector.h>

#define COLOR(name) THEME_OPAQUE(THEME_##name)
#define COLOR_GOOD  0xff62d26f
#define COLOR_BAD   0xffff7b7b

/** Text field with one line */
typedef struct {
	char text[4000];
	int len;
	/** Position in bytes */
	int cursor;
} field_t;

/** Part of a line which fits to a width */
typedef struct {
	int start;
	int len;
} line_t;

/** Text divided to lines */
typedef struct {
	unsigned version;
	int width;
	int count;
	line_t lines[];
} lines_t;

extern int text_width(int, float, const char *, int);
extern int text_draw(gfx_context_t *, int, float, int, int, const char *, int,
    uint32_t);
extern void text_draw_fit(gfx_context_t *, int, float, int, int, int,
    const char *, uint32_t);
extern lines_t *text_wrap(int, float, const char *, int);

extern void field_draw(gfx_context_t *, const field_t *, int, int, int,
    const char *, bool);
extern void field_insert(field_t *, const char *);
extern bool field_key(field_t *, unsigned, unsigned, unsigned);
extern void field_clear(field_t *);

#endif

/** @}
 */
