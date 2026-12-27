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

/** @addtogroup lua
 * @{
 */
/**
 * @file Style of the system in programs
 */

#ifndef LUA_STYLE_H
#define LUA_STYLE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <toaru/theme.h>

/** What a color is used for */
typedef enum {
	style_fill,
	style_line,
	style_text
} style_use_t;

/** How big an area is */
typedef enum {
	style_part,
	/** A bar from one side of the window to the other one */
	style_wide,
	/** Background of the whole window */
	style_window
} style_size_t;

/** Background for which a program has chosen its colors */
typedef enum {
	style_unknown,
	style_dark,
	style_light
} style_design_t;

extern const char *style_name(size_t);
extern uint32_t style_value(const theme_t *, size_t);
extern const char *style_find(uint32_t);
extern void style_remember(void);
extern uint32_t style_update(uint32_t);
extern uint32_t style_replace(uint32_t, style_use_t, style_size_t, double, double,
    style_design_t *);
extern uint32_t style_readable(uint32_t, uint32_t, int);

#endif

/** @}
 */
