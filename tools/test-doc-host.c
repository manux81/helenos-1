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

/* Host test of documents: layout, saving and loading, PDF and errors. */
#include <assert.h>
#include <doc/doc.h>
#include <doc/story.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <vgfx/context.h>
#include <vgfx/fix.h>
#include <vgfx/path.h>
#include <vgfx/pdf.h>

static void lifecycle(void)
{
	FILE *file = tmpfile();
	vgfx_pdf_t *pdf;
	vgfx_context_t *ctx, *other;
	vgfx_path_t *path;

	assert(file);
	assert(vgfx_pdf_create(file, "Lifecycle", &pdf) == EOK);
	assert(vgfx_pdf_finish(pdf) == EINVAL);
	assert(vgfx_pdf_begin_page(pdf, 0, VGFX_FIX(20), &ctx) == EINVAL);
	assert(vgfx_pdf_begin_page(pdf, VGFX_FIX(20), VGFX_FIX(20), &ctx) == EOK);
	assert(vgfx_pdf_begin_page(pdf, VGFX_FIX(20), VGFX_FIX(20), &other) == EINVAL);
	assert(vgfx_pdf_finish(pdf) == EINVAL);
	assert(vgfx_path_create(&path) == EOK);
	assert(vgfx_path_rect(path, 0, 0, VGFX_FIX(10), VGFX_FIX(10)) == EOK);
	/* PDF has no such operator, the document cannot be finished */
	assert(vgfx_set_op(ctx, vgfx_op_clear) == EOK);
	assert(vgfx_fill(ctx, path, vgfx_fill_nonzero) == ENOTSUP);
	assert(vgfx_pdf_end_page(pdf) == ENOTSUP);
	assert(vgfx_pdf_finish(pdf) == ENOTSUP);
	vgfx_path_destroy(path);
	vgfx_pdf_destroy(pdf);
	fclose(file);
}

static void contents(doc_story_t *story)
{
	static const double values[] = { 12, 19.5, 7, 22 };
	static const char *const labels[] = { "Q1", "Q2", "Q3", "Q4" };
	static const char *const cells[] = { "Name", "Price", "Paper", "4.50" };
	static const uint32_t pixels[] = {
		0xffff0000, 0xff00ff00, 0xff0000ff, 0x80808080
	};
	const vgfx_image_t image = { pixels, 2, 2, 2 };
	const doc_series_t series = { .name = "Sales", .values = values };
	doc_chart_t chart = {
		.title = "Sales", .labels = labels, .count = 4,
		.series = &series, .nseries = 1
	};
	const doc_table_t table = {
		.columns = 2, .rows = 2, .cells = cells, .header = true
	};

	assert(doc_story_set_footer(story, "{title}", NULL,
	    "Page {page} of {pages}") == EOK);
	assert(doc_story_add_heading(story, 1, "Heading") == EOK);
	assert(doc_story_add_paragraph(story, "Unicode: qualità, Ω, €") == EOK);
	assert(doc_story_add_image(story, &image, VGFX_FIX(80), doc_left,
	    "Picture") == EOK);
	for (int kind = doc_chart_bar; kind <= doc_chart_pie; kind++) {
		chart.kind = kind;
		assert(doc_story_add_chart(story, &chart) == EOK);
	}
	assert(doc_story_add_table(story, &table) == EOK);
}

int main(int argc, char **argv)
{
	doc_story_t *story;
	doc_setup_t setup;
	doc_t *doc, *sheets, *copy;
	FILE *spool = tmpfile();
	char *path;

	assert(argc == 2 && spool);
	lifecycle();
	assert(doc_story_create("Relazione, qualità", &story) == EOK);
	contents(story);
	doc_setup_init(&setup);
	assert(doc_story_layout(story, &setup, &doc) == EOK);
	assert(doc_make_sheets(doc, &setup, &sheets) == EOK);
	assert(doc_save(sheets, 0, doc_page_count(sheets), spool) == EOK);
	rewind(spool);
	assert(doc_load(spool, &copy) == EOK);
	assert(doc_page_count(copy) == doc_page_count(sheets));

	/* The same PDF is made from the original and from the loaded copy */
	assert(doc_export_pdf(sheets, 0, doc_page_count(sheets), argv[1]) == EOK);
	path = malloc(strlen(argv[1]) + 6);
	assert(path);
	sprintf(path, "%s.copy", argv[1]);
	assert(doc_export_pdf(copy, 0, doc_page_count(copy), path) == EOK);
	printf("%zu pages\n", doc_page_count(copy));

	free(path);
	fclose(spool);
	doc_destroy(doc);
	doc_destroy(sheets);
	doc_destroy(copy);
	doc_story_destroy(story);
	return 0;
}
