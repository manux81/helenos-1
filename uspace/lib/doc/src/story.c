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
 * @file Contents of a document that is not divided to pages yet
 */

#include <doc/story.h>
#include <errno.h>
#include <mem.h>
#include <stdlib.h>
#include <str.h>
#include <vgfx/fix.h>
#include <vgfx/record.h>
#include "../private/doc.h"

enum {
	columns_max = 64,
	cells_max = 1 << 20,
	values_max = 1 << 16,
	series_max = 64
};

/** Copy a text with its line feeds and tabs, str_dup() replaces them. */
static char *copy_text(const char *text)
{
	size_t size = str_size(text) + 1;
	char *copy = malloc(size);

	if (copy != NULL)
		memcpy(copy, text, size);
	return copy;
}

/** Create empty story.
 *
 * @param title Title of the document or @c NULL
 * @param rstory Place to store pointer to new story
 * @return EOK on success, ENOMEM if out of memory
 */
errno_t doc_story_create(const char *title, doc_story_t **rstory)
{
	doc_story_t *story = calloc(1, sizeof(doc_story_t));

	if (story == NULL)
		return ENOMEM;
	story->title = str_dup(title != NULL ? title : "");
	if (story->title == NULL) {
		free(story);
		return ENOMEM;
	}
	story->last = &story->first;
	*rstory = story;
	return EOK;
}

static void free_strings(const char *const *strings, size_t count)
{
	for (size_t i = 0; strings != NULL && i < count; i++)
		free((void *) strings[i]);
	free((void *) strings);
}

static void element_destroy(element_t *el)
{
	const doc_table_t *t = &el->table;
	const doc_chart_t *c = &el->chart;

	for (size_t i = 0; i < el->nspans; i++)
		free((void *) el->spans[i].text);
	free(el->spans);
	free((void *) el->style.marker);
	free_strings(t->cells, t->rows * t->columns);
	free((void *) t->widths);
	free((void *) t->align);
	free((void *) c->title);
	free_strings(c->labels, c->count);
	for (size_t i = 0; c->series != NULL && i < c->nseries; i++) {
		free((void *) c->series[i].name);
		free((void *) c->series[i].values);
	}
	free((void *) c->series);
	free((void *) el->image.pixels);
	free(el->caption);
	vgfx_record_destroy(el->record);
	free(el);
}

/** Destroy story.
 *
 * @param story Story or @c NULL
 */
void doc_story_destroy(doc_story_t *story)
{
	if (story == NULL)
		return;
	while (story->first != NULL) {
		element_t *el = story->first;

		story->first = el->next;
		element_destroy(el);
	}
	for (int i = 0; i < 3; i++) {
		free(story->header[i]);
		free(story->footer[i]);
	}
	free(story->title);
	free(story);
}

const char *doc_story_title(const doc_story_t *story)
{
	return story->title;
}

static errno_t set_strings(char *dst[3], const char *left, const char *center,
    const char *right)
{
	const char *src[3] = { left, center, right };

	for (int i = 0; i < 3; i++) {
		char *copy = NULL;

		if (src[i] != NULL) {
			copy = str_dup(src[i]);
			if (copy == NULL)
				return ENOMEM;
		}
		free(dst[i]);
		dst[i] = copy;
	}
	return EOK;
}

/** Set text above every page.
 *
 * {page}, {pages}, {title} and {date} are replaced.
 *
 * @param story Story
 * @param left Text on the left or @c NULL
 * @param center Text in the middle or @c NULL
 * @param right Text on the right or @c NULL
 */
errno_t doc_story_set_header(doc_story_t *story, const char *left,
    const char *center, const char *right)
{
	return set_strings(story->header, left, center, right);
}

/** Set text below every page, see doc_story_set_header(). */
errno_t doc_story_set_footer(doc_story_t *story, const char *left,
    const char *center, const char *right)
{
	return set_strings(story->footer, left, center, right);
}

static element_t *element_create(element_kind_t kind)
{
	element_t *el = calloc(1, sizeof(element_t));

	if (el != NULL)
		el->kind = kind;
	return el;
}

/** Add element to the end or destroy it if it is not complete. */
static errno_t finish(doc_story_t *story, element_t *el, errno_t rc)
{
	if (rc != EOK) {
		element_destroy(el);
		return rc;
	}
	*story->last = el;
	story->last = &el->next;
	return EOK;
}

/** Initialize style of a common paragraph. */
void doc_style_init(doc_style_t *style)
{
	*style = (doc_style_t) {
		.font = doc_font_sans,
		.size = VGFX_FRAC(21, 2),
		.color = DOC_INK,
		.spacing = 145,
		.after = VGFX_FIX(7)
	};
}

/** Initialize style of a heading, level 1 is the greatest one. */
void doc_style_heading(doc_style_t *style, int level)
{
	static const int sizes[] = { 22, 16, 13, 11 };
	int i = level < 1 ? 0 : level > 4 ? 3 : level - 1;

	doc_style_init(style);
	style->font = doc_font_bold;
	style->size = VGFX_FIX(sizes[i]);
	style->spacing = 125;
	style->before = VGFX_FIX(sizes[i]) * 3 / 4;
	style->after = VGFX_FIX(sizes[i]) / 2;
	style->keep = true;
	if (i == 1)
		style->color = DOC_ACCENT;
}

/** Add paragraph with different fonts and colors.
 *
 * @param story Story
 * @param style Style, strings in it are copied
 * @param spans Parts of the paragraph, color zero is the one of the style
 * @param count Number of parts
 */
errno_t doc_story_add_text(doc_story_t *story, const doc_style_t *style,
    const doc_span_t *spans, size_t count)
{
	element_t *el;

	if (style->size < VGFX_FIX(1) || style->size > VGFX_FIX(400) ||
	    style->spacing < 50 || style->spacing > 1000 ||
	    style->indent < 0 || style->before < 0 || style->after < 0 ||
	    count > UINT16_MAX)
		return EINVAL;

	el = element_create(el_text);
	if (el == NULL)
		return ENOMEM;
	el->style = *style;
	el->style.marker = NULL;
	if (style->marker != NULL) {
		el->style.marker = str_dup(style->marker);
		if (el->style.marker == NULL)
			return finish(story, el, ENOMEM);
	}
	el->spans = calloc(count + 1, sizeof(doc_span_t));
	if (el->spans == NULL)
		return finish(story, el, ENOMEM);
	for (size_t i = 0; i < count; i++) {
		doc_span_t *span = &el->spans[el->nspans];

		*span = spans[i];
		if (span->color == 0)
			span->color = style->color;
		span->text = copy_text(spans[i].text);
		if (span->text == NULL)
			return finish(story, el, ENOMEM);
		++el->nspans;
	}
	return finish(story, el, EOK);
}

static errno_t add_styled(doc_story_t *story, const doc_style_t *style,
    const char *text)
{
	const doc_span_t span = { .text = text, .font = style->font };

	return doc_story_add_text(story, style, &span, 1);
}

errno_t doc_story_add_paragraph(doc_story_t *story, const char *text)
{
	doc_style_t style;

	doc_style_init(&style);
	return add_styled(story, &style, text);
}

errno_t doc_story_add_heading(doc_story_t *story, int level, const char *text)
{
	doc_style_t style;

	doc_style_heading(&style, level);
	return add_styled(story, &style, text);
}

/** Add item of a list.
 *
 * @param story Story
 * @param marker Text before it, for example a number, or @c NULL for a bullet
 * @param text Text
 */
errno_t doc_story_add_item(doc_story_t *story, const char *marker,
    const char *text)
{
	doc_style_t style;

	doc_style_init(&style);
	style.marker = marker != NULL ? marker : "\u2022";
	style.indent = VGFX_FIX(20);
	style.after = VGFX_FIX(3);
	return add_styled(story, &style, text);
}

/** Add text with its own lines and spaces, for example a program. */
errno_t doc_story_add_exact(doc_story_t *story, const char *text,
    vgfx_fix_t size)
{
	doc_style_t style;

	doc_style_init(&style);
	style.font = doc_font_mono;
	style.size = size;
	style.spacing = 130;
	style.exact = true;
	return add_styled(story, &style, text);
}

/** Copy array of strings, missing ones become empty. */
static errno_t copy_strings(const char *const *src, size_t count,
    const char *const **rdst)
{
	const char **dst = calloc(count + 1, sizeof(char *));

	*rdst = dst;
	if (dst == NULL)
		return ENOMEM;
	for (size_t i = 0; i < count; i++) {
		dst[i] = copy_text(src[i] != NULL ? src[i] : "");
		if (dst[i] == NULL)
			return ENOMEM;
	}
	return EOK;
}

static void *copy(const void *src, size_t size)
{
	void *dst = malloc(size > 0 ? size : 1);

	if (dst != NULL)
		memcpy(dst, src, size);
	return dst;
}

/** Add table. Rows are not divided between pages if they fit to one. */
errno_t doc_story_add_table(doc_story_t *story, const doc_table_t *table)
{
	element_t *el;
	errno_t rc;

	if (table->columns == 0 || table->columns > columns_max ||
	    table->rows > cells_max / table->columns || table->size < 0 ||
	    table->size > VGFX_FIX(100))
		return EINVAL;
	for (size_t i = 0; table->widths != NULL && i < table->columns; i++) {
		/* False for NaN too */
		if (!(table->widths[i] > 0 && table->widths[i] < 1e6))
			return EINVAL;
	}

	el = element_create(el_table);
	if (el == NULL)
		return ENOMEM;
	el->table = *table;
	el->table.cells = NULL;
	el->table.widths = NULL;
	el->table.align = NULL;
	if (el->table.size == 0)
		el->table.size = VGFX_FIX(9);

	rc = copy_strings(table->cells, table->rows * table->columns,
	    &el->table.cells);
	if (rc == EOK && table->widths != NULL) {
		el->table.widths = copy(table->widths, table->columns *
		    sizeof(double));
		if (el->table.widths == NULL)
			rc = ENOMEM;
	}
	if (rc == EOK && table->align != NULL) {
		el->table.align = copy(table->align, table->columns *
		    sizeof(doc_align_t));
		if (el->table.align == NULL)
			rc = ENOMEM;
	}
	return finish(story, el, rc);
}

/** Add chart. It is drawn from lines and shapes, not from pixels. */
errno_t doc_story_add_chart(doc_story_t *story, const doc_chart_t *chart)
{
	doc_series_t *series;
	element_t *el;
	errno_t rc = EOK;

	if (chart->kind > doc_chart_pie || chart->count == 0 ||
	    chart->count > values_max || chart->nseries == 0 ||
	    chart->nseries > series_max || chart->height < 0 ||
	    chart->height > VGFX_FIX(2000))
		return EINVAL;
	for (size_t i = 0; i < chart->nseries; i++) {
		for (size_t j = 0; j < chart->count; j++) {
			double v = chart->series[i].values[j];

			/* Infinity and NaN cannot be drawn */
			if (!(v > -1e15 && v < 1e15) ||
			    (chart->kind == doc_chart_pie && v < 0))
				return EINVAL;
		}
	}

	el = element_create(el_chart);
	if (el == NULL)
		return ENOMEM;
	el->height = chart->height != 0 ? chart->height : VGFX_FIX(200);
	el->chart = *chart;
	el->chart.title = NULL;
	el->chart.labels = NULL;
	series = calloc(chart->nseries, sizeof(doc_series_t));
	el->chart.series = series;
	if (series == NULL)
		return finish(story, el, ENOMEM);

	if (chart->title != NULL) {
		el->chart.title = str_dup(chart->title);
		if (el->chart.title == NULL)
			rc = ENOMEM;
	}
	if (rc == EOK && chart->labels != NULL)
		rc = copy_strings(chart->labels, chart->count,
		    &el->chart.labels);
	for (size_t i = 0; i < chart->nseries && rc == EOK; i++) {
		series[i].color = chart->series[i].color;
		series[i].values = copy(chart->series[i].values,
		    chart->count * sizeof(double));
		if (series[i].values == NULL)
			rc = ENOMEM;
		if (rc == EOK && chart->series[i].name != NULL) {
			series[i].name = str_dup(chart->series[i].name);
			if (series[i].name == NULL)
				rc = ENOMEM;
		}
	}
	return finish(story, el, rc);
}

/** Add image.
 *
 * @param story Story
 * @param image Image, pixels are copied
 * @param width Width or zero to use 96 pixels per inch. It is never greater
 *              than the width of the page.
 * @param align Position on the page
 * @param caption Text below or @c NULL
 */
errno_t doc_story_add_image(doc_story_t *story, const vgfx_image_t *image,
    vgfx_fix_t width, doc_align_t align, const char *caption)
{
	uint32_t *pixels;
	element_t *el;

	if (image->pixels == NULL || image->width <= 0 || image->height <= 0 ||
	    image->width > INT16_MAX || image->height > INT16_MAX ||
	    image->stride < image->width || width < 0)
		return EINVAL;

	el = element_create(el_image);
	if (el == NULL)
		return ENOMEM;
	el->image = *image;
	el->image.stride = image->width;
	el->style.align = align;
	el->width = width != 0 ? width :
	    vgfx_fix_sat((int64_t) image->width * vgfx_fix_one * 72 / 96);
	pixels = malloc((size_t) image->width * image->height *
	    sizeof(uint32_t));
	el->image.pixels = pixels;
	if (pixels == NULL)
		return finish(story, el, ENOMEM);
	for (int y = 0; y < image->height; y++) {
		memcpy(pixels + (size_t) y * image->width, image->pixels +
		    (size_t) y * image->stride, image->width *
		    sizeof(uint32_t));
	}
	if (caption != NULL) {
		el->caption = copy_text(caption);
		if (el->caption == NULL)
			return finish(story, el, ENOMEM);
	}
	return finish(story, el, EOK);
}

/** Add own drawing.
 *
 * @param story Story
 * @param record Drawing, on success it belongs to the story
 * @param width Width, the drawing is made smaller if the page is narrower
 * @param height Height
 */
errno_t doc_story_add_drawing(doc_story_t *story, vgfx_record_t *record,
    vgfx_fix_t width, vgfx_fix_t height)
{
	element_t *el;

	if (width <= 0 || height <= 0 || !vgfx_coord_valid(width) ||
	    !vgfx_coord_valid(height))
		return EINVAL;
	el = element_create(el_drawing);
	if (el == NULL)
		return ENOMEM;
	el->record = record;
	el->width = width;
	el->height = height;
	return finish(story, el, EOK);
}

/** Add empty space, it is not used at the top of a page. */
errno_t doc_story_add_space(doc_story_t *story, vgfx_fix_t height)
{
	element_t *el;

	if (height < 0)
		return EINVAL;
	el = element_create(el_space);
	if (el == NULL)
		return ENOMEM;
	el->height = height;
	return finish(story, el, EOK);
}

/** Add horizontal line. */
errno_t doc_story_add_line(doc_story_t *story)
{
	element_t *el = element_create(el_line);

	return el != NULL ? finish(story, el, EOK) : ENOMEM;
}

/** Continue on a new page. */
errno_t doc_story_add_break(doc_story_t *story)
{
	element_t *el = element_create(el_break);

	return el != NULL ? finish(story, el, EOK) : ENOMEM;
}

/** @}
 */
