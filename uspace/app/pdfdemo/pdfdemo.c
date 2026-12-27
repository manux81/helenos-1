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

/** @addtogroup pdfdemo
 * @{
 */
/**
 * @file Demonstration of documents
 *
 * Makes a report with text, tables, a picture and charts. It is shown in the
 * print dialog or saved to a file.
 */

#include <doc/doc.h>
#include <doc/story.h>
#include <errno.h>
#include <print/dialog.h>
#include <stdio.h>
#include <stdlib.h>
#include <str.h>
#include <str_error.h>
#include <vgfx/fix.h>

#define NAME "pdfdemo"

enum {
	picture_w = 240,
	picture_h = 120
};

/** Draw a picture of hills, so that no file is needed. */
static errno_t add_picture(doc_story_t *story)
{
	vgfx_image_t image = {
		.width = picture_w,
		.height = picture_h,
		.stride = picture_w
	};
	uint32_t *pixels = malloc(picture_w * picture_h * sizeof(uint32_t));
	errno_t rc;

	if (pixels == NULL)
		return ENOMEM;
	for (int y = 0; y < picture_h; y++) {
		for (int x = 0; x < picture_w; x++) {
			int far = 62 + abs(x % 80 - 40) / 2 - x / 12;
			int near = 88 + abs((x + 30) % 120 - 60) / 4;
			int sun = (x - 185) * (x - 185) + (y - 30) * (y - 30);
			uint32_t color = 0xff000000 |
			    ((140 + y) << 16) | ((185 + y / 2) << 8) | 235;

			if (sun < 14 * 14)
				color = 0xffffd76a;
			if (y > far)
				color = 0xff5f86a3;
			if (y > near)
				color = 0xff3a6b4c;
			pixels[y * picture_w + x] = color;
		}
	}
	image.pixels = pixels;
	rc = doc_story_add_image(story, &image, VGFX_FIX(300), doc_center,
	    "Figure 1. A picture made of pixels");
	free(pixels);
	return rc;
}

static errno_t add_charts(doc_story_t *story)
{
	static const char *const quarters[] = { "Q1", "Q2", "Q3", "Q4" };
	static const double bitmap[] = { 118, 74, 41, 22 };
	static const double vector[] = { 160, 96, 52, 31 };
	const doc_series_t series[] = {
		{ .name = "Bitmap", .values = bitmap },
		{ .name = "Vector", .values = vector }
	};
	static const char *const parts[] = { "Text", "Tables", "Pictures" };
	static const double shares[] = { 55, 30, 15 };
	const doc_series_t share = { .values = shares };
	doc_chart_t chart = {
		.kind = doc_chart_bar,
		.title = "Example values, bars",
		.labels = quarters,
		.count = 4,
		.series = series,
		.nseries = 2
	};
	errno_t rc;

	rc = doc_story_add_chart(story, &chart);
	chart.kind = doc_chart_line;
	chart.title = "Example values, lines";
	if (rc == EOK)
		rc = doc_story_add_chart(story, &chart);
	chart = (doc_chart_t) {
		.kind = doc_chart_pie,
		.title = "Parts of a whole",
		.labels = parts,
		.count = 3,
		.series = &share,
		.nseries = 1,
		.height = VGFX_FIX(150)
	};
	if (rc == EOK)
		rc = doc_story_add_chart(story, &chart);
	return rc;
}

static errno_t add_table(doc_story_t *story)
{
	enum {
		columns = 4,
		rows = 46
	};
	static const doc_align_t align[] = {
		doc_right, doc_left, doc_left, doc_right
	};
	const char *cells[columns * rows] = { "No.", "Item", "Note", "Value" };
	char text[rows][2][16];
	const doc_table_t table = {
		.columns = columns,
		.rows = rows,
		.cells = cells,
		.header = true,
		.align = align
	};

	for (int i = 1; i < rows; i++) {
		(void) snprintf(text[i][0], sizeof(text[i][0]), "%d", i);
		(void) snprintf(text[i][1], sizeof(text[i][1]), "%d.%02d",
		    i * 37 % 100, i * 53 % 100);
		cells[i * columns] = text[i][0];
		cells[i * columns + 1] = i % 2 != 0 ? "Paper" : "Ink";
		cells[i * columns + 2] = i % 9 != 0 ? "In stock" :
		    "This note is long, therefore it is divided to more lines "
		    "and the whole row becomes higher";
		cells[i * columns + 3] = text[i][1];
	}
	return doc_story_add_table(story, &table);
}

static errno_t make_story(doc_story_t **rstory)
{
	static const doc_span_t spans[] = {
		{ "Words in one paragraph can be ", doc_font_sans, 0 },
		{ "bold", doc_font_bold, 0 },
		{ ", ", doc_font_sans, 0 },
		{ "colored", doc_font_sans, 0xffb8443c },
		{ " or have ", doc_font_sans, 0 },
		{ "a fixed width", doc_font_mono, 0 },
		{ ". Accents and symbols work too: qualità, perché, Ω, €.",
		    doc_font_sans, 0 }
	};
	doc_story_t *story;
	doc_style_t style;
	errno_t rc;

	rc = doc_story_create("HelenOS document report", &story);
	if (rc != EOK)
		return rc;

	doc_style_init(&style);
	style.align = doc_justify;
	rc = doc_story_set_header(story, "{title}", NULL, "{date}");
	if (rc == EOK)
		rc = doc_story_set_footer(story, "HelenOS", NULL,
		    "Page {page} of {pages}");
	if (rc == EOK)
		rc = doc_story_add_heading(story, 1, "HelenOS document report");
	if (rc == EOK)
		rc = doc_story_add_paragraph(story, "This report was divided "
		    "to pages, drawn and saved by HelenOS itself. The preview, "
		    "the PDF file and the printer get the same drawing "
		    "operations with the same coordinates.");
	if (rc == EOK)
		rc = doc_story_add_text(story, &style, spans,
		    sizeof(spans) / sizeof(spans[0]));
	if (rc == EOK)
		rc = doc_story_add_heading(story, 2, "Picture");
	if (rc == EOK)
		rc = add_picture(story);
	if (rc == EOK)
		rc = doc_story_add_heading(story, 2, "Charts");
	if (rc == EOK)
		rc = add_charts(story);
	if (rc == EOK)
		rc = doc_story_add_heading(story, 2, "Table");
	if (rc == EOK)
		rc = doc_story_add_paragraph(story, "The header of the table "
		    "is repeated on every page.");
	if (rc == EOK)
		rc = add_table(story);
	if (rc != EOK) {
		doc_story_destroy(story);
		return rc;
	}
	*rstory = story;
	return EOK;
}

static errno_t save(const doc_story_t *story, const char *path)
{
	doc_setup_t setup;
	doc_t *doc;
	errno_t rc;

	doc_setup_init(&setup);
	rc = doc_story_layout(story, &setup, &doc);
	if (rc != EOK)
		return rc;
	rc = doc_export_pdf(doc, 0, doc_page_count(doc), path);
	doc_destroy(doc);
	return rc;
}

int main(int argc, char *argv[])
{
	print_source_t source;
	doc_story_t *story;
	bool printed;
	errno_t rc;

	if (argc > 2 || (argc == 2 && argv[1][0] == '-')) {
		printf("Syntax: %s [<output.pdf>]\n", NAME);
		return 1;
	}

	rc = make_story(&story);
	if (rc != EOK) {
		printf("%s: Cannot make the document: %s\n", NAME,
		    str_error(rc));
		return 1;
	}

	if (argc == 2) {
		rc = save(story, argv[1]);
		if (rc == EOK)
			printf("PDF saved: %s\n", argv[1]);
	} else {
		print_source_story(story, &source);
		rc = print_dialog_run(&source, NULL, &printed);
	}
	if (rc != EOK)
		printf("%s: %s\n", NAME, str_error(rc));
	doc_story_destroy(story);
	return rc == EOK ? 0 : 1;
}

/** @}
 */
