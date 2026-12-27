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

/** @addtogroup libvgfx
 * @{
 */
/**
 * @file Font
 *
 * Font engines are elsewhere. This makes the same glyphs available to all
 * backends: those which know fonts get glyphs, others get their outlines.
 */

#include <errno.h>
#include <fibril_synch.h>
#include <stdbool.h>
#include <stdlib.h>
#include <str.h>
#include <vgfx/context.h>
#include <vgfx/fix.h>
#include <vgfx/font.h>
#include <vgfx/matrix.h>
#include <vgfx/path.h>
#include "../private/context.h"

enum {
	common_chars = 0x250
};

struct vgfx_font {
	unsigned refcnt;
	const vgfx_font_ops_t *ops;
	void *arg;
	vgfx_font_info_t info;
	/** The engine may block when it reads the file */
	fibril_mutex_t lock;
	/** Glyphs of the most common characters which were already found */
	vgfx_glyph_t common[common_chars];
	/** Outlines that were already used, by index of the glyph */
	vgfx_path_t **outlines;
	size_t noutlines;
};

/** Create font.
 *
 * @param ops Operations of the font engine
 * @param arg Argument to @a ops, it belongs to the font on success
 * @param info Properties, strings are copied
 * @param rfont Place to store pointer to new font
 * @return EOK on success, ENOMEM if out of memory
 */
errno_t vgfx_font_create(const vgfx_font_ops_t *ops, void *arg,
    const vgfx_font_info_t *info, vgfx_font_t **rfont)
{
	vgfx_font_t *font = calloc(1, sizeof(vgfx_font_t));

	if (font == NULL)
		return ENOMEM;

	font->info = *info;
	font->info.id = str_dup(info->id);
	font->info.name = str_dup(info->name);
	if (font->info.id == NULL || font->info.name == NULL) {
		free((char *) font->info.id);
		free((char *) font->info.name);
		free(font);
		return ENOMEM;
	}

	font->refcnt = 1;
	font->ops = ops;
	font->arg = arg;
	fibril_mutex_initialize(&font->lock);
	*rfont = font;
	return EOK;
}

/** Add reference to a font. */
vgfx_font_t *vgfx_font_ref(vgfx_font_t *font)
{
	++font->refcnt;
	return font;
}

/** Drop reference to a font.
 *
 * @param font Font or @c NULL
 */
void vgfx_font_unref(vgfx_font_t *font)
{
	if (font == NULL || --font->refcnt > 0)
		return;

	for (size_t i = 0; i < font->noutlines; i++)
		vgfx_path_destroy(font->outlines[i]);
	free(font->outlines);
	font->ops->destroy(font->arg);
	free((char *) font->info.id);
	free((char *) font->info.name);
	free(font);
}

const vgfx_font_info_t *vgfx_font_get_info(vgfx_font_t *font)
{
	return &font->info;
}

/** Open file with the font. */
errno_t vgfx_font_open(vgfx_font_t *font, FILE **rfile)
{
	return font->ops->open(font->arg, rfile);
}

/** Find glyph for a character.
 *
 * @return EOK on success, ENOENT if the font does not have it
 */
errno_t vgfx_font_map(vgfx_font_t *font, uint32_t unicode, vgfx_glyph_t *glyph)
{
	errno_t rc;

	if (unicode < common_chars && font->common[unicode].glyph != 0) {
		*glyph = font->common[unicode];
		return EOK;
	}

	fibril_mutex_lock(&font->lock);
	rc = font->ops->map(font->arg, unicode, glyph);
	fibril_mutex_unlock(&font->lock);
	if (rc == EOK && unicode < common_chars)
		font->common[unicode] = *glyph;
	return rc;
}

/** Get outline of a glyph.
 *
 * @param rpath Place to store the outline, it belongs to the font
 */
errno_t vgfx_font_outline(vgfx_font_t *font, uint16_t glyph,
    const vgfx_path_t **rpath)
{
	vgfx_path_t *path;
	errno_t rc = EOK;

	fibril_mutex_lock(&font->lock);
	if (glyph >= font->noutlines) {
		size_t count = ((size_t) glyph | 0xff) + 1;
		vgfx_path_t **outlines = realloc(font->outlines,
		    count * sizeof(vgfx_path_t *));

		if (outlines == NULL) {
			rc = ENOMEM;
			goto exit;
		}
		for (size_t i = font->noutlines; i < count; i++)
			outlines[i] = NULL;
		font->outlines = outlines;
		font->noutlines = count;
	}

	if (font->outlines[glyph] == NULL) {
		rc = vgfx_path_create(&path);
		if (rc != EOK)
			goto exit;
		rc = font->ops->outline(font->arg, glyph, path);
		if (rc != EOK) {
			vgfx_path_destroy(path);
			goto exit;
		}
		font->outlines[glyph] = path;
	}
	*rpath = font->outlines[glyph];
exit:
	fibril_mutex_unlock(&font->lock);
	return rc;
}

/** Convert string to glyphs.
 *
 * Characters which the font does not have are replaced by U+FFFD or by
 * a question mark. Control characters are replaced by spaces.
 *
 * @param font Font
 * @param str String in UTF-8
 * @param size Size of the string in bytes
 * @param rglyphs Place to store array of glyphs, to be freed by the caller
 * @param rcount Place to store number of glyphs
 */
errno_t vgfx_font_map_str(vgfx_font_t *font, const char *str, size_t size,
    vgfx_glyph_t **rglyphs, size_t *rcount)
{
	vgfx_glyph_t *glyphs = calloc(size + 1, sizeof(vgfx_glyph_t));
	size_t count = 0;
	size_t off = 0;
	errno_t rc;

	if (glyphs == NULL)
		return ENOMEM;

	while (off < size) {
		char32_t c = str_decode(str, &off, size);

		if (c == '\0')
			break;
		if (c < ' ' || c == 0x7f)
			c = ' ';
		rc = vgfx_font_map(font, c, &glyphs[count]);
		if (rc == ENOENT)
			rc = vgfx_font_map(font, 0xfffd, &glyphs[count]);
		if (rc == ENOENT)
			rc = vgfx_font_map(font, '?', &glyphs[count]);
		if (rc != EOK) {
			free(glyphs);
			return rc;
		}
		++count;
	}

	*rglyphs = glyphs;
	*rcount = count;
	return EOK;
}

/** Get width of glyphs. */
vgfx_fix_t vgfx_glyphs_width(const vgfx_glyph_t *glyphs, size_t count,
    vgfx_fix_t size)
{
	int64_t width = 0;

	for (size_t i = 0; i < count; i++)
		width += glyphs[i].width;
	return vgfx_fix_sat(width * size / 1000);
}

/** Draw glyphs using their outlines. */
static errno_t draw_outlines(vgfx_context_t *ctx, const vgfx_run_t *run)
{
	vgfx_path_t *all;
	int64_t width = 0;
	errno_t rc;

	rc = vgfx_path_create(&all);
	if (rc != EOK)
		return rc;

	for (size_t i = 0; i < run->count && rc == EOK; i++) {
		const vgfx_path_t *outline;
		vgfx_matrix_t m;

		rc = vgfx_font_outline(run->font, run->glyphs[i].glyph,
		    &outline);
		if (rc != EOK)
			break;
		vgfx_matrix_scaling(run->size / vgfx_font_em,
		    run->size / vgfx_font_em, &m);
		m.e = vgfx_fix_sat(run->pos.x + width * run->size / 1000);
		m.f = run->pos.y;
		width += run->glyphs[i].width;
		if (vgfx_path_is_empty(outline))
			continue;

		/* Separate glyphs do not make holes where they overlap */
		vgfx_path_clear(all);
		rc = vgfx_path_append(all, outline, &m);
		if (rc == EOK)
			rc = vgfx_fill(ctx, all, vgfx_fill_nonzero);
	}

	vgfx_path_destroy(all);
	return rc;
}

/** Draw glyphs of one font with the paint for filling.
 *
 * @return EOK on success, EINVAL if the run is not valid or an error code
 */
errno_t vgfx_draw_glyphs(vgfx_context_t *ctx, const vgfx_run_t *run)
{
	errno_t rc;

	if (run->font == NULL || run->size <= 0 ||
	    !vgfx_coord_valid(run->size) || !vgfx_coord_valid(run->pos.x) ||
	    !vgfx_coord_valid(run->pos.y))
		return EINVAL;
	if (run->count == 0)
		return EOK;

	rc = vgfx_context_glyphs(ctx, run);
	return rc != ENOTSUP ? rc : draw_outlines(ctx, run);
}

/** Draw one line of text.
 *
 * @param ctx Graphics context
 * @param font Font
 * @param x Start of the line
 * @param y Baseline
 * @param size Size of the font
 * @param str String in UTF-8
 */
errno_t vgfx_draw_text(vgfx_context_t *ctx, vgfx_font_t *font, vgfx_fix_t x,
    vgfx_fix_t y, vgfx_fix_t size, const char *str)
{
	vgfx_run_t run = { .font = font, .pos = { x, y }, .size = size };
	vgfx_glyph_t *glyphs;
	errno_t rc;

	rc = vgfx_font_map_str(font, str, str_size(str), &glyphs, &run.count);
	if (rc != EOK)
		return rc;
	run.glyphs = glyphs;
	rc = vgfx_draw_glyphs(ctx, &run);
	free(glyphs);
	return rc;
}

/** @}
 */
