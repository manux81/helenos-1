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
 * @file Tests of documents
 */

#include <doc/doc.h>
#include <doc/story.h>
#include <errno.h>
#include <pcut/pcut.h>
#include <vgfx/fix.h>
#include <vgfx/pdf.h>

PCUT_INIT;

PCUT_TEST_SUITE(doc);

static doc_setup_t setup;

PCUT_TEST_BEFORE
{
	doc_setup_init(&setup);
}

/** Setup is refused if nothing is left between margins */
PCUT_TEST(setup_check)
{
	vgfx_paper_t paper;

	PCUT_ASSERT_ERRNO_VAL(EOK, doc_setup_check(&setup));
	setup.left = VGFX_FIX(400);
	setup.right = VGFX_FIX(180);
	PCUT_ASSERT_ERRNO_VAL(EINVAL, doc_setup_check(&setup));
	PCUT_ASSERT_ERRNO_VAL(EOK, doc_paper_by_name("a5", &paper));
	PCUT_ASSERT_INT_EQUALS(vgfx_paper_a5, paper);
	PCUT_ASSERT_ERRNO_VAL(ENOENT, doc_paper_by_name("B17", &paper));
}

/** Every break starts a page, an empty story has one page */
PCUT_TEST(breaks)
{
	doc_story_t *story;
	doc_t *doc;

	PCUT_ASSERT_ERRNO_VAL(EOK, doc_story_create("Test", &story));
	PCUT_ASSERT_ERRNO_VAL(EOK, doc_story_layout(story, &setup, &doc));
	PCUT_ASSERT_INT_EQUALS(1, doc_page_count(doc));
	doc_destroy(doc);

	PCUT_ASSERT_ERRNO_VAL(EOK, doc_story_add_space(story, VGFX_FIX(9)));
	PCUT_ASSERT_ERRNO_VAL(EOK, doc_story_add_line(story));
	PCUT_ASSERT_ERRNO_VAL(EOK, doc_story_add_break(story));
	PCUT_ASSERT_ERRNO_VAL(EOK, doc_story_add_line(story));
	PCUT_ASSERT_ERRNO_VAL(EOK, doc_story_layout(story, &setup, &doc));
	PCUT_ASSERT_INT_EQUALS(2, doc_page_count(doc));
	doc_destroy(doc);
	doc_story_destroy(story);
}

/** Line feeds of a text are kept */
PCUT_TEST(lines)
{
	char text[201];
	doc_story_t *story;
	doc_setup_t setup;
	doc_t *doc;

	for (int i = 0; i < 200; i += 2) {
		text[i] = 'a';
		text[i + 1] = '\n';
	}
	text[200] = '\0';
	PCUT_ASSERT_ERRNO_VAL(EOK, doc_story_create("Text", &story));
	PCUT_ASSERT_ERRNO_VAL(EOK, doc_story_add_exact(story, text,
	    VGFX_FIX(9)));
	doc_setup_init(&setup);
	PCUT_ASSERT_ERRNO_VAL(EOK, doc_story_layout(story, &setup, &doc));
	PCUT_ASSERT_INT_EQUALS(2, doc_page_count(doc));
	doc_destroy(doc);
	doc_story_destroy(story);
}

/** Sheets have size of the paper in both orientations */
PCUT_TEST(sheets)
{
	doc_story_t *story;
	doc_t *doc;
	doc_t *sheets;
	vgfx_fix_t w, h, width, height;

	setup.landscape = true;
	setup.scale = 50;
	PCUT_ASSERT_ERRNO_VAL(EOK, doc_setup_size(&setup, &width, &height));
	PCUT_ASSERT_TRUE(width > height);
	PCUT_ASSERT_ERRNO_VAL(EOK, doc_story_create(NULL, &story));
	PCUT_ASSERT_ERRNO_VAL(EOK, doc_story_layout(story, &setup, &doc));
	doc_page_size(doc, 0, &w, &h);
	PCUT_ASSERT_INT_EQUALS(width * 2, w);
	PCUT_ASSERT_ERRNO_VAL(EOK, doc_make_sheets(doc, &setup, &sheets));
	doc_page_size(sheets, 0, &w, &h);
	PCUT_ASSERT_INT_EQUALS(width, w);
	PCUT_ASSERT_INT_EQUALS(height, h);
	doc_destroy(sheets);
	doc_destroy(doc);
	doc_story_destroy(story);
}

/** Values that cannot be drawn are refused */
PCUT_TEST(bad_values)
{
	const double values[] = { 1, -1 };
	const doc_series_t series = { .values = values };
	doc_chart_t chart = {
		.kind = doc_chart_pie,
		.count = 2,
		.series = &series,
		.nseries = 1
	};
	const doc_table_t table = { .columns = 0, .rows = 1 };
	doc_story_t *story;

	PCUT_ASSERT_ERRNO_VAL(EOK, doc_story_create(NULL, &story));
	PCUT_ASSERT_ERRNO_VAL(EINVAL, doc_story_add_chart(story, &chart));
	chart.kind = doc_chart_bar;
	PCUT_ASSERT_ERRNO_VAL(EOK, doc_story_add_chart(story, &chart));
	chart.count = 0;
	PCUT_ASSERT_ERRNO_VAL(EINVAL, doc_story_add_chart(story, &chart));
	PCUT_ASSERT_ERRNO_VAL(EINVAL, doc_story_add_table(story, &table));
	doc_story_destroy(story);
}

PCUT_EXPORT(doc);

/** @}
 */
