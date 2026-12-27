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
 * @file Dividing a story to pages
 */

#include <doc/doc.h>
#include <doc/story.h>
#include <errno.h>
#include <mem.h>
#include <stdio.h>
#include <stdlib.h>
#include <str.h>
#include <time.h>
#include <vgfx/context.h>
#include <vgfx/fix.h>
#include <vgfx/path.h>
#include <vgfx/record.h>
#include "../private/doc.h"

/** Space inside of cells of a table */
#define CELL_X  VGFX_FIX(5)
#define CELL_Y  VGFX_FIX(3)

/** Layout in progress */
typedef struct {
	doc_t *doc;
	vgfx_path_t *path;
	/** Size of pages */
	vgfx_fix_t page_width;
	vgfx_fix_t page_height;
	/** Area for the contents */
	vgfx_fix_t x;
	vgfx_fix_t width;
	vgfx_fix_t top;
	vgfx_fix_t bottom;
	/** Current page or @c NULL if a new one is needed */
	vgfx_context_t *ctx;
	/** Where the next element starts */
	vgfx_fix_t y;
	/** Space below the previous element */
	vgfx_fix_t after;
} layout_t;

static errno_t new_page(layout_t *l)
{
	l->y = l->top;
	l->after = 0;
	return doc_begin_page(l->doc, l->page_width, l->page_height, &l->ctx);
}

/** Start new page unless there is enough space on the current one. */
static errno_t need(layout_t *l, vgfx_fix_t height)
{
	if (l->ctx == NULL)
		return new_page(l);
	if (l->y == l->top || (int64_t) l->y + height <= l->bottom)
		return EOK;
	return new_page(l);
}

/** Leave space above an element, not at the top of a page. */
static void space_before(layout_t *l, vgfx_fix_t before)
{
	if (l->ctx != NULL && l->y > l->top)
		l->y = vgfx_fix_sat((int64_t) l->y +
		    (before > l->after ? before : l->after));
	l->after = 0;
}

static errno_t fill_rect(layout_t *l, vgfx_fix_t x, vgfx_fix_t y, vgfx_fix_t w,
    vgfx_fix_t h, vgfx_color_t color)
{
	errno_t rc;

	vgfx_path_clear(l->path);
	rc = vgfx_path_rect(l->path, x, y, w, h);
	if (rc != EOK)
		return rc;
	vgfx_set_fill_color(l->ctx, color);
	return vgfx_fill(l->ctx, l->path, vgfx_fill_nonzero);
}

/** Get how much of an element should be on the same page as a heading above. */
static vgfx_fix_t least_height(const layout_t *l, const element_t *el)
{
	int64_t height = VGFX_FIX(32);

	if (el == NULL)
		return 0;
	if (el->kind == el_chart)
		height = el->height + VGFX_FIX(8);
	else if (el->kind == el_drawing)
		height = el->height;
	else if (el->kind == el_image)
		height = (int64_t) (el->width < l->width ? el->width :
		    l->width) * el->image.height / el->image.width +
		    VGFX_FIX(20);
	else if (el->kind == el_table)
		height = (int64_t) el->table.size * 6;
	/* Large things are alone on their page anyway */
	return height < (l->bottom - l->top) * 3 / 4 ? height : VGFX_FIX(32);
}

static errno_t layout_text(layout_t *l, const element_t *el)
{
	const doc_style_t *st = &el->style;
	vgfx_fix_t x = l->x + st->indent;
	vgfx_fix_t width = l->width - st->indent;
	text_t *text;
	errno_t rc;

	if (width < st->size)
		return EINVAL;
	rc = text_create(el->spans, el->nspans, st->size, st->spacing, width,
	    st->exact, &text);
	if (rc != EOK)
		return rc;

	space_before(l, st->before);
	for (size_t i = 0; i < text->nlines && rc == EOK; i++) {
		int64_t height = text->height;

		/* Neither the first nor the last line should be alone */
		if ((i == 0 && text->nlines > 1) ||
		    (text->nlines > 2 && i == text->nlines - 2))
			height *= 2;
		if (i == 0 && st->keep)
			height = (int64_t) text->height * text->nlines +
			    st->after + least_height(l, el->next);
		rc = need(l, vgfx_fix_sat(height));
		if (rc != EOK)
			break;
		if (i == 0 && st->marker != NULL) {
			rc = text_simple(l->ctx, st->marker, st->font,
			    st->size, st->color, l->x, l->y + text->height / 2 +
			    (int64_t) st->size * 35 / 100, st->indent -
			    st->size / 2, doc_right, NULL);
		}
		if (rc == EOK)
			rc = text_draw_line(l->ctx, text, i, x, l->y, width,
			    st->align);
		l->y += text->height;
	}
	l->after = st->after;
	text_destroy(text);
	return rc;
}

/*
 * Tables
 */

/** Table being divided to pages */
typedef struct {
	const doc_table_t *t;
	vgfx_fix_t *x;
	vgfx_fix_t *width;
	/** Texts of the cells in the current row */
	text_t **cells;
	text_t **header;
	vgfx_fix_t line;
} table_t;

static void free_row(table_t *tab, text_t **cells)
{
	for (size_t c = 0; cells != NULL && c < tab->t->columns; c++) {
		text_destroy(cells[c]);
		cells[c] = NULL;
	}
}

static errno_t make_row(table_t *tab, size_t row, text_t **cells)
{
	const doc_table_t *t = tab->t;
	bool header = t->header && row == 0;

	for (size_t c = 0; c < t->columns; c++) {
		doc_span_t span = {
			.text = t->cells[row * t->columns + c],
			.font = header ? doc_font_bold : doc_font_sans,
			.color = header ? 0xffffffff : DOC_INK
		};
		errno_t rc = text_create(&span, 1, t->size, 135,
		    tab->width[c] - 2 * CELL_X, false, &cells[c]);

		if (rc != EOK)
			return rc;
	}
	return EOK;
}

static size_t row_lines(const table_t *tab, text_t **cells)
{
	size_t lines = 1;

	for (size_t c = 0; c < tab->t->columns; c++)
		lines = cells[c]->nlines > lines ? cells[c]->nlines : lines;
	return lines;
}

/** Draw some lines of a row. */
static errno_t draw_row(layout_t *l, const table_t *tab, text_t **cells,
    size_t first, size_t count, vgfx_color_t color)
{
	vgfx_fix_t height = tab->line * count + 2 * CELL_Y;
	errno_t rc = EOK;

	if (color != 0)
		rc = fill_rect(l, l->x, l->y, l->width, height, color);
	for (size_t c = 0; c < tab->t->columns && rc == EOK; c++) {
		for (size_t i = first; i < first + count && rc == EOK &&
		    i < cells[c]->nlines; i++) {
			rc = text_draw_line(l->ctx, cells[c], i,
			    tab->x[c] + CELL_X, l->y + CELL_Y + tab->line *
			    (i - first), tab->width[c] - 2 * CELL_X,
			    tab->t->align != NULL ? tab->t->align[c] :
			    doc_left);
		}
	}
	l->y += height;
	if (rc == EOK)
		rc = fill_rect(l, l->x, l->y - VGFX_FRAC(1, 2), l->width,
		    VGFX_FRAC(1, 2), DOC_LINE);
	return rc;
}

/** Choose widths of columns. */
static errno_t table_columns(const layout_t *l, table_t *tab)
{
	const doc_table_t *t = tab->t;
	vgfx_fix_t least = 2 * CELL_X + 2 * t->size;
	double *weight = calloc(t->columns, sizeof(double));
	double total = 0;
	int64_t rest;
	vgfx_fix_t x = l->x;

	if (weight == NULL)
		return ENOMEM;
	for (size_t c = 0; c < t->columns; c++) {
		if (t->widths != NULL) {
			weight[c] = t->widths[c];
		} else {
			/* Long texts are divided, they need less */
			for (size_t r = 0; r < t->rows; r++) {
				double n = str_length(t->cells[r * t->columns +
				    c]);

				n = n > 40 ? 40 : n < 4 ? 4 : n;
				weight[c] = n > weight[c] ? n : weight[c];
			}
			weight[c] += 1;
		}
		total += weight[c];
	}

	rest = (int64_t) l->width - (int64_t) least * t->columns;
	if (rest < 0) {
		free(weight);
		return ELIMIT;
	}
	for (size_t c = 0; c < t->columns; c++) {
		vgfx_fix_t w = least + (vgfx_fix_t) (rest * (weight[c] /
		    total));

		tab->x[c] = x;
		tab->width[c] = c + 1 < t->columns ? w : l->x + l->width - x;
		x += w;
	}
	free(weight);
	return EOK;
}

static errno_t table_rows(layout_t *l, table_t *tab)
{
	const doc_table_t *t = tab->t;
	size_t start = t->header ? 1 : 0;
	vgfx_fix_t header = 0;
	bool begin = true;
	errno_t rc = EOK;

	if (t->header && t->rows > 0) {
		rc = make_row(tab, 0, tab->header);
		if (rc != EOK)
			return rc;
		header = tab->line * row_lines(tab, tab->header) + 2 * CELL_Y;
	}
	if (t->rows == start && t->header && rc == EOK) {
		rc = need(l, header);
		if (rc == EOK)
			rc = draw_row(l, tab, tab->header, 0,
			    row_lines(tab, tab->header), DOC_ACCENT);
	}

	for (size_t r = start; r < t->rows && rc == EOK; r++) {
		size_t lines, first = 0;

		rc = make_row(tab, r, tab->cells);
		if (rc != EOK)
			break;
		lines = row_lines(tab, tab->cells);

		while (first < lines && rc == EOK) {
			int64_t height = (int64_t) tab->line * (lines - first) +
			    2 * CELL_Y;
			vgfx_context_t *old = l->ctx;
			int64_t fits;

			rc = need(l, vgfx_fix_sat(height + (begin ? header :
			    0)));
			if (rc != EOK)
				break;
			if ((begin || l->ctx != old) && header != 0) {
				rc = draw_row(l, tab, tab->header, 0,
				    row_lines(tab, tab->header), DOC_ACCENT);
			}
			begin = false;

			/* A row that is taller than a page is divided */
			fits = ((int64_t) l->bottom - l->y - 2 * CELL_Y) /
			    tab->line;
			if (fits < 1)
				fits = 1;
			if ((size_t) fits > lines - first)
				fits = lines - first;
			if (rc == EOK)
				rc = draw_row(l, tab, tab->cells, first, fits,
				    (r - start) % 2 != 0 ? DOC_SHADE : 0);
			first += fits;
			if (first < lines)
				l->ctx = NULL;
		}
		free_row(tab, tab->cells);
	}
	return rc;
}

static errno_t layout_table(layout_t *l, const element_t *el)
{
	size_t n = el->table.columns;
	table_t tab = {
		.t = &el->table,
		.x = calloc(n, sizeof(vgfx_fix_t)),
		.width = calloc(n, sizeof(vgfx_fix_t)),
		.cells = calloc(n, sizeof(text_t *)),
		.header = calloc(n, sizeof(text_t *)),
		.line = (int64_t) el->table.size * 135 / 100
	};
	errno_t rc = ENOMEM;

	if (tab.x != NULL && tab.width != NULL && tab.cells != NULL &&
	    tab.header != NULL) {
		space_before(l, VGFX_FIX(4));
		rc = table_columns(l, &tab);
		if (rc == EOK)
			rc = table_rows(l, &tab);
	}
	l->after = VGFX_FIX(10);
	free_row(&tab, tab.cells);
	free_row(&tab, tab.header);
	free(tab.x);
	free(tab.width);
	free(tab.cells);
	free(tab.header);
	return rc;
}

/*
 * Pictures
 */

static errno_t layout_picture(layout_t *l, const element_t *el)
{
	vgfx_fix_t caption = el->caption != NULL ? VGFX_FIX(16) : 0;
	vgfx_fix_t max = l->bottom - l->top - caption;
	int64_t w = el->width < l->width ? el->width : l->width;
	int64_t ratio_w = el->kind == el_image ? el->image.width : el->width;
	int64_t ratio_h = el->kind == el_image ? el->image.height : el->height;
	int64_t h = w * ratio_h / ratio_w;
	vgfx_fix_t x = l->x;
	errno_t rc;

	/* The whole picture has to be on one page */
	if (h > max) {
		h = max;
		w = h * ratio_w / ratio_h;
	}
	if (w < 1 || h < 1)
		return EOK;
	if (el->style.align == doc_center)
		x += (l->width - w) / 2;
	if (el->style.align == doc_right)
		x += l->width - w;

	space_before(l, VGFX_FIX(4));
	rc = need(l, h + caption);
	if (rc != EOK)
		return rc;

	if (el->kind == el_image) {
		rc = vgfx_draw_image(l->ctx, &el->image, x, l->y, w, h);
	} else {
		rc = vgfx_save(l->ctx);
		if (rc != EOK)
			return rc;
		vgfx_translate(l->ctx, x, l->y);
		vgfx_scale(l->ctx, vgfx_fix_div(w, el->width),
		    vgfx_fix_div(w, el->width));
		rc = vgfx_record_replay(el->record, l->ctx, NULL);
		(void) vgfx_restore(l->ctx);
	}
	l->y += h;
	if (rc == EOK && el->caption != NULL) {
		rc = text_simple(l->ctx, el->caption, doc_font_sans,
		    VGFX_FRAC(17, 2), DOC_DIM, x, l->y + VGFX_FIX(12), w,
		    doc_center, NULL);
		l->y += caption;
	}
	l->after = VGFX_FIX(10);
	return rc;
}

static errno_t layout_chart(layout_t *l, const element_t *el)
{
	vgfx_fix_t height = el->height < l->bottom - l->top ? el->height :
	    l->bottom - l->top;
	errno_t rc;

	space_before(l, VGFX_FIX(8));
	rc = need(l, height);
	if (rc == EOK)
		rc = chart_draw(l->ctx, &el->chart, l->x, l->y, l->width,
		    height);
	l->y += height;
	l->after = VGFX_FIX(12);
	return rc;
}

static errno_t layout_element(layout_t *l, const element_t *el)
{
	errno_t rc = EOK;

	switch (el->kind) {
	case el_text:
		return layout_text(l, el);
	case el_table:
		return layout_table(l, el);
	case el_chart:
		return layout_chart(l, el);
	case el_image:
	case el_drawing:
		return layout_picture(l, el);
	case el_space:
		space_before(l, el->height);
		break;
	case el_line:
		space_before(l, VGFX_FIX(6));
		rc = need(l, VGFX_FIX(1));
		if (rc == EOK)
			rc = fill_rect(l, l->x, l->y, l->width,
			    VGFX_FRAC(3, 4), DOC_LINE);
		l->y += VGFX_FIX(1);
		l->after = VGFX_FIX(8);
		break;
	case el_break:
		/* The page after the break exists even if it is empty */
		if (l->ctx == NULL)
			rc = new_page(l);
		if (rc == EOK)
			rc = new_page(l);
		break;
	}
	return rc;
}

/*
 * Headers and footers
 */

/** Replace names in braces. */
static errno_t expand(const char *src, const doc_t *doc, size_t page,
    char **res)
{
	char buf[64];
	char *out = str_dup("");
	struct tm tm;

	while (out != NULL && *src != '\0') {
		const char *value = NULL;
		size_t len = 1;
		char *next;
		const char *end = src[0] == '{' ? str_chr(src, '}') : NULL;

		if (end != NULL) {
			len = end - src + 1;
			if (str_lcmp(src, "{page}", 6) == 0) {
				(void) snprintf(buf, sizeof(buf), "%zu",
				    page + 1);
				value = buf;
			} else if (str_lcmp(src, "{pages}", 7) == 0) {
				(void) snprintf(buf, sizeof(buf), "%zu",
				    doc_page_count(doc));
				value = buf;
			} else if (str_lcmp(src, "{title}", 7) == 0) {
				value = doc_title(doc);
			} else if (str_lcmp(src, "{date}", 6) == 0) {
				if (time_local2tm(time(NULL), &tm) != EOK ||
				    strftime(buf, sizeof(buf), "%d %B %Y",
				    &tm) == 0)
					buf[0] = '\0';
				value = buf;
			}
		}
		if (value == NULL) {
			/* Copy everything up to the next brace */
			len = 1;
			while (src[len] != '\0' && src[len] != '{')
				++len;
			if (asprintf(&next, "%s%.*s", out, (int) len, src) < 0)
				next = NULL;
		} else if (asprintf(&next, "%s%s", out, value) < 0) {
			next = NULL;
		}
		free(out);
		out = next;
		src += len;
	}
	*res = out;
	return out != NULL ? EOK : ENOMEM;
}

static errno_t draw_margins(layout_t *l, const doc_story_t *story)
{
	static const doc_align_t aligns[] = {
		doc_left, doc_center, doc_right
	};
	const vgfx_fix_t size = VGFX_FRAC(17, 2);

	for (size_t p = 0; p < doc_page_count(l->doc); p++) {
		vgfx_context_t *ctx = doc_page_context(l->doc, p);

		for (int i = 0; i < 6; i++) {
			const char *src = i < 3 ? story->header[i] :
			    story->footer[i - 3];
			vgfx_fix_t y = i < 3 ? l->top * 3 / 5 :
			    l->page_height - (l->page_height - l->bottom) / 2;
			char *str;
			errno_t rc;

			if (src == NULL)
				continue;
			rc = expand(src, l->doc, p, &str);
			if (rc == EOK) {
				rc = text_simple(ctx, str, doc_font_sans, size,
				    DOC_DIM, l->x, y, l->width, aligns[i % 3],
				    NULL);
				free(str);
			}
			if (rc != EOK)
				return rc;
		}
	}
	return EOK;
}

/** Divide story to pages.
 *
 * @param story Story
 * @param setup Paper, margins and scale
 * @param rdoc Place to store pointer to new document
 * @return EOK on success, ELIMIT if a table has too many columns for the
 *         page or there are too many pages, or an error code
 */
errno_t doc_story_layout(const doc_story_t *story, const doc_setup_t *setup,
    doc_t **rdoc)
{
	layout_t l;
	vgfx_fix_t width, height;
	int64_t scale = setup->scale;
	errno_t rc;

	rc = doc_setup_check(setup);
	if (rc == EOK)
		rc = doc_setup_size(setup, &width, &height);
	if (rc != EOK)
		return rc;

	/* Smaller contents are the same as larger paper */
	memset(&l, 0, sizeof(l));
	l.page_width = (int64_t) width * 100 / scale;
	l.page_height = (int64_t) height * 100 / scale;
	l.x = (int64_t) setup->left * 100 / scale;
	l.width = l.page_width - l.x - (int64_t) setup->right * 100 / scale;
	l.top = (int64_t) setup->top * 100 / scale;
	l.bottom = l.page_height - (int64_t) setup->bottom * 100 / scale;

	rc = vgfx_path_create(&l.path);
	if (rc != EOK)
		return rc;
	rc = doc_create(story->title, &l.doc);
	if (rc != EOK) {
		vgfx_path_destroy(l.path);
		return rc;
	}
	doc_set_scale(l.doc, setup->scale);

	for (const element_t *el = story->first; el != NULL && rc == EOK;
	    el = el->next)
		rc = layout_element(&l, el);
	if (rc == EOK && doc_page_count(l.doc) == 0)
		rc = new_page(&l);
	if (rc == EOK)
		rc = draw_margins(&l, story);

	vgfx_path_destroy(l.path);
	if (rc != EOK) {
		doc_destroy(l.doc);
		return rc;
	}
	*rdoc = l.doc;
	return EOK;
}

/** @}
 */
