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

/** @addtogroup libdoc
 * @{
 */
/**
 * @file Dividing text to lines
 */

#include <doc/doc.h>
#include <errno.h>
#include <stdlib.h>
#include <str.h>
#include <vgfx/context.h>
#include <vgfx/fix.h>
#include <vgfx/font.h>
#include "../private/doc.h"

enum {
	/** Positions of tabulators in characters */
	tab_width = 8
};

/** Add glyphs of a string. */
static errno_t add_glyphs(text_t *text, const char *str, size_t size,
    size_t owner)
{
	vgfx_glyph_t *glyphs;
	size_t count;
	errno_t rc;

	rc = vgfx_font_map_str(text->fonts[owner], str, size, &glyphs, &count);
	if (rc != EOK)
		return rc;

	if (text->count + count > text->alloc) {
		size_t alloc = (text->count + count) * 3 / 2 + 64;
		vgfx_glyph_t *g = realloc(text->glyphs, alloc *
		    sizeof(vgfx_glyph_t));
		uint16_t *o;

		if (g == NULL) {
			free(glyphs);
			return ENOMEM;
		}
		text->glyphs = g;
		o = realloc(text->owner, alloc * sizeof(uint16_t));
		if (o == NULL) {
			free(glyphs);
			return ENOMEM;
		}
		text->owner = o;
		text->alloc = alloc;
	}

	for (size_t i = 0; i < count; i++) {
		text->glyphs[text->count] = glyphs[i];
		text->owner[text->count++] = owner;
	}
	free(glyphs);
	return EOK;
}

static errno_t add_line(text_t *text, size_t start, size_t end, bool last,
    bool exact)
{
	line_t *lines;
	size_t count = end - start;

	if (text->nlines == text->alines) {
		size_t alloc = text->alines * 2 + 8;

		lines = realloc(text->lines, alloc * sizeof(line_t));
		if (lines == NULL)
			return ENOMEM;
		text->lines = lines;
		text->alines = alloc;
	}

	while (count > 0 && !exact &&
	    text->glyphs[start + count - 1].unicode == ' ')
		--count;
	text->lines[text->nlines++] = (line_t) {
		.start = start,
		.count = count,
		.width = vgfx_glyphs_width(text->glyphs + start, count,
		    text->size),
		.last = last
	};
	return EOK;
}

/** Divide glyphs from one line of the source to lines. */
static errno_t break_lines(text_t *text, size_t start, vgfx_fix_t width,
    bool exact)
{
	int64_t limit = (int64_t) width * 1000 / text->size;
	size_t space = start;
	int64_t used = 0;
	errno_t rc;

	for (size_t i = start; i < text->count; i++) {
		uint32_t c = text->glyphs[i].unicode;

		if (c == ' ' && !exact) {
			/* Spaces may be behind the margin */
			used += text->glyphs[i].width;
			space = i + 1;
			continue;
		}
		used += text->glyphs[i].width;
		if (used > limit && i > start) {
			/* A word that is too long is divided anywhere */
			size_t end = space > start ? space : i;

			rc = add_line(text, start, end, false, exact);
			if (rc != EOK)
				return rc;
			start = end;
			space = end;
			i = end - 1;
			used = 0;
			continue;
		}
		if ((c == '-' || c == '/') && !exact && i > start)
			space = i + 1;
	}

	return add_line(text, start, text->count, true, exact);
}

/** Divide text to lines.
 *
 * @param spans Parts of the text
 * @param nspans Number of parts
 * @param size Size of the font
 * @param spacing Distance of lines in percent
 * @param width Width of the longest line
 * @param exact Keep spaces, break long lines anywhere
 * @param rtext Place to store the result
 */
errno_t text_create(const doc_span_t *spans, size_t nspans, vgfx_fix_t size,
    int spacing, vgfx_fix_t width, bool exact, text_t **rtext)
{
	text_t *text = calloc(1, sizeof(text_t));
	size_t start = 0;
	errno_t rc = EOK;

	if (text == NULL)
		return ENOMEM;
	text->size = size;
	text->height = (int64_t) size * spacing / 100;
	text->fonts = calloc(nspans + 1, sizeof(vgfx_font_t *));
	text->colors = calloc(nspans + 1, sizeof(vgfx_color_t));
	if (text->fonts == NULL || text->colors == NULL) {
		text_destroy(text);
		return ENOMEM;
	}

	for (size_t i = 0; i < nspans && rc == EOK; i++) {
		const char *s = spans[i].text;

		text->colors[i] = spans[i].color;
		rc = doc_font_get(spans[i].font, &text->fonts[i]);
		while (rc == EOK && *s != '\0') {
			size_t len = 0;

			while (s[len] != '\0' && s[len] != '\n' &&
			    s[len] != '\r' && s[len] != '\t')
				++len;
			rc = add_glyphs(text, s, len, i);
			s += len;
			if (rc != EOK || *s == '\0')
				break;
			if (*s == '\n') {
				rc = break_lines(text, start, width, exact);
				start = text->count;
			} else if (*s == '\t') {
				size_t n = exact ? tab_width -
				    (text->count - start) % tab_width : 1;

				rc = add_glyphs(text, "        ", n, i);
			}
			++s;
		}
	}

	/* Line feed at the end does not start another line */
	if (rc == EOK && (start < text->count || text->nlines == 0))
		rc = break_lines(text, start, width, exact);
	if (rc != EOK) {
		text_destroy(text);
		return rc;
	}
	*rtext = text;
	return EOK;
}

void text_destroy(text_t *text)
{
	if (text == NULL)
		return;
	free(text->glyphs);
	free(text->owner);
	free(text->fonts);
	free(text->colors);
	free(text->lines);
	free(text);
}

/** Draw line of a text.
 *
 * @param ctx Graphics context
 * @param text Text
 * @param n Index of the line
 * @param x Left end
 * @param y Top of the line
 * @param width Width of the area
 * @param align Alignment in the area
 */
errno_t text_draw_line(vgfx_context_t *ctx, const text_t *text, size_t n,
    vgfx_fix_t x, vgfx_fix_t y, vgfx_fix_t width, doc_align_t align)
{
	const line_t *line = &text->lines[n];
	const vgfx_glyph_t *glyphs = text->glyphs + line->start;
	const uint16_t *owner = text->owner + line->start;
	vgfx_fix_t rest = width - line->width;
	size_t gaps = 0;
	size_t gap = 0;
	int64_t units = 0;
	errno_t rc = EOK;
	/* Middle of the line is a bit above the middle of its glyphs */
	vgfx_fix_t base = y + text->height / 2 +
	    (int64_t) text->size * 35 / 100;

	if (rest < 0 || (align == doc_justify && line->last))
		align = doc_left;
	if (align == doc_center)
		x += rest / 2;
	if (align == doc_right)
		x += rest;
	if (align == doc_justify) {
		for (size_t i = 0; i < line->count; i++)
			gaps += glyphs[i].unicode == ' ';
	}

	for (size_t i = 0; i < line->count && rc == EOK; ) {
		size_t end = i;
		vgfx_run_t run;
		bool blank = true;

		/* Everything with the same font, words apart if justified */
		while (end < line->count && owner[end] == owner[i]) {
			blank &= glyphs[end].unicode == ' ';
			++end;
			if (gaps > 0 && glyphs[end - 1].unicode == ' ')
				break;
		}
		run = (vgfx_run_t) {
			.font = text->fonts[owner[i]],
			.pos = { vgfx_fix_sat(x + units * text->size / 1000 +
			    (gaps > 0 ? (int64_t) rest * gap / gaps : 0)),
			    base },
			.size = text->size,
			.glyphs = glyphs + i,
			.count = end - i
		};
		if (!blank) {
			vgfx_set_fill_color(ctx, text->colors[owner[i]]);
			rc = vgfx_draw_glyphs(ctx, &run);
		}
		if (glyphs[end - 1].unicode == ' ')
			++gap;
		for (; i < end; i++)
			units += glyphs[i].width;
	}
	return rc;
}

/** Draw one line of simple text. It is not limited to the area.
 *
 * @param ctx Graphics context or @c NULL only to measure
 * @param str Text
 * @param font Font
 * @param size Size
 * @param color Color
 * @param x Left end of the area
 * @param y Baseline
 * @param width Width of the area
 * @param align Alignment in the area
 * @param rwidth Place to store width of the text or @c NULL
 */
errno_t text_simple(vgfx_context_t *ctx, const char *str, doc_font_t font,
    vgfx_fix_t size, vgfx_color_t color, vgfx_fix_t x, vgfx_fix_t y,
    vgfx_fix_t width, doc_align_t align, vgfx_fix_t *rwidth)
{
	vgfx_run_t run = { .size = size };
	vgfx_glyph_t *glyphs;
	vgfx_fix_t w;
	errno_t rc;

	rc = doc_font_get(font, &run.font);
	if (rc == EOK)
		rc = vgfx_font_map_str(run.font, str, str_size(str), &glyphs,
		    &run.count);
	if (rc != EOK)
		return rc;

	w = vgfx_glyphs_width(glyphs, run.count, size);
	if (rwidth != NULL)
		*rwidth = w;
	if (align == doc_center)
		x += (width - w) / 2;
	if (align == doc_right)
		x += width - w;
	if (ctx != NULL) {
		run.pos.x = x;
		run.pos.y = y;
		run.glyphs = glyphs;
		vgfx_set_fill_color(ctx, color);
		rc = vgfx_draw_glyphs(ctx, &run);
	}
	free(glyphs);
	return rc;
}

/** @}
 */
