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

/** @addtogroup libpdf
 * @{
 */
/**
 * @file Tests of documents
 */

#include <errno.h>
#include <mem.h>
#include <pcut/pcut.h>
#include <pdf/pdf.h>
#include <stdio.h>
#include <stdlib.h>
#include <str.h>
#include <vgfx/bitmap.h>
#include <vgfx/context.h>
#include <vgfx/fix.h>
#include <vgfx/matrix.h>

PCUT_INIT;

PCUT_TEST_SUITE(pdf);

/** Document without positions of objects, they have to be found */
static const char *document =
    "%PDF-1.4\n"
    "1 0 obj <</Type /Catalog /Pages 2 0 R>> endobj\n"
    "2 0 obj <</Type /Pages /Kids [3 0 R 4 0 R] /Count 2 "
    "/MediaBox [0 0 200 100] /Resources <</Font <</F 5 0 R>>>>>> endobj\n"
    "3 0 obj <</Type /Page /Parent 2 0 R /Contents 6 0 R>> endobj\n"
    "4 0 obj <</Type /Page /Parent 2 0 R /Rotate 90>> endobj\n"
    "5 0 obj <</Type /Font /Subtype /Type1 /BaseFont /Helvetica>> endobj\n"
    "6 0 obj <</Length 0>> stream\n"
    "1 0 0 rg 0 0 100 100 re f\n"
    "BT /F 12 Tf 10 50 Td (Hello) Tj 40 0 Td (World) Tj "
    "-40 -20 Td [(Se) 20 (cond)] TJ ET\n"
    "endstream endobj\n"
    "7 0 obj <</Title (A \\(title\\))>> endobj\n"
    "trailer <</Root 1 0 R /Info 7 0 R>>\n";

static pdf_doc_t *open_document(const char *text)
{
	size_t size = str_size(text);
	char *data = malloc(size);
	pdf_doc_t *doc = NULL;

	PCUT_ASSERT_NOT_NULL(data);
	memcpy(data, text, size);
	PCUT_ASSERT_ERRNO_VAL(EOK, pdf_open_data(data, size, NULL, &doc));
	return doc;
}

/** Damaged document is repaired */
PCUT_TEST(open)
{
	pdf_doc_t *doc = open_document(document);
	vgfx_fix_t w, h;
	char *title;

	PCUT_ASSERT_INT_EQUALS(2, pdf_page_count(doc));
	PCUT_ASSERT_ERRNO_VAL(EOK, pdf_page_size(doc, 1, &w, &h));
	PCUT_ASSERT_INT_EQUALS(100, w / vgfx_fix_one);
	PCUT_ASSERT_INT_EQUALS(200, h / vgfx_fix_one);
	title = pdf_info(doc, "Title");
	PCUT_ASSERT_STR_EQUALS("A (title)", title);
	free(title);
	pdf_close(doc);
}

/** Something else is refused */
PCUT_TEST(invalid)
{
	pdf_doc_t *doc;

	PCUT_ASSERT_ERRNO_VAL(EINVAL, pdf_open_data(calloc(1, 100), 100, NULL,
	    &doc));
}

/** Text has spaces and lines */
PCUT_TEST(text)
{
	pdf_doc_t *doc = open_document(document);
	pdf_text_t text;
	size_t start, end;
	char *str;

	PCUT_ASSERT_ERRNO_VAL(EOK, pdf_page_text(doc, 0, &text));
	str = pdf_text_str(&text, 0, text.count);
	PCUT_ASSERT_STR_EQUALS("Hello World\nSecond", str);
	free(str);
	PCUT_ASSERT_TRUE(pdf_text_find(&text, "world sec", 0, &start, &end));
	PCUT_ASSERT_INT_EQUALS(6, start);
	PCUT_ASSERT_INT_EQUALS(15, end);
	PCUT_ASSERT_FALSE(pdf_text_find(&text, "third", 0, &start, &end));
	pdf_text_fini(&text);
	pdf_close(doc);
}

/** Get color of a point of a page. */
static uint32_t draw_point(pdf_doc_t *doc, size_t page, int x, int y)
{
	static uint32_t pixels[200 * 200];
	const vgfx_surface_t surface = { pixels, 200, 200, 200 };
	pdf_draw_t draw = { .scale = 1 };
	vgfx_context_t *ctx;

	memset(pixels, 255, sizeof(pixels));
	PCUT_ASSERT_ERRNO_VAL(EOK, vgfx_bitmap_context_create(&surface, NULL,
	    &ctx));
	PCUT_ASSERT_ERRNO_VAL(EOK, pdf_draw_page(doc, page, ctx, &draw));
	vgfx_context_destroy(ctx);
	return pixels[y * 200 + x];
}

/** Drawing uses the right coordinates */
PCUT_TEST(draw)
{
	pdf_doc_t *doc = open_document(document);

	PCUT_ASSERT_INT_EQUALS(0xffff0000, draw_point(doc, 0, 5, 5));
	PCUT_ASSERT_INT_EQUALS(0xffffffff, draw_point(doc, 0, 150, 5));
	pdf_close(doc);
}

/** Pages can be written in another order with an annotation */
PCUT_TEST(write)
{
	pdf_doc_t *doc = open_document(document);
	vgfx_point_t points[2] = {
		{ VGFX_FIX(120), VGFX_FIX(20) }, { VGFX_FIX(160), VGFX_FIX(40) }
	};
	const pdf_note_t note = {
		.kind = pdf_note_highlight, .color = 0x00ff00,
		.points = points, .npoints = 2, .size = vgfx_fix_one
	};
	const pdf_page_ref_t pages[2] = {
		{ .doc = doc, .page = 1 },
		{ .doc = doc, .page = 0, .notes = &note, .nnotes = 1 }
	};
	pdf_doc_t *copy;
	vgfx_fix_t w, h;
	char *data;
	long size;
	FILE *f;

	f = fopen("/tmp/test.pdf", "wb+");
	PCUT_ASSERT_NOT_NULL(f);
	PCUT_ASSERT_ERRNO_VAL(EOK, pdf_write_pages(pages, 2, f));
	size = ftell(f);
	rewind(f);
	data = malloc(size);
	PCUT_ASSERT_NOT_NULL(data);
	PCUT_ASSERT_INT_EQUALS(size, fread(data, 1, size, f));
	fclose(f);
	(void) remove("/tmp/test.pdf");

	PCUT_ASSERT_ERRNO_VAL(EOK, pdf_open_data(data, size, NULL, &copy));
	PCUT_ASSERT_INT_EQUALS(2, pdf_page_count(copy));
	PCUT_ASSERT_ERRNO_VAL(EOK, pdf_page_size(copy, 0, &w, &h));
	PCUT_ASSERT_INT_EQUALS(100, w / vgfx_fix_one);
	PCUT_ASSERT_INT_EQUALS(0xffff0000, draw_point(copy, 1, 5, 5));
	PCUT_ASSERT_INT_EQUALS(0xff00ff00, draw_point(copy, 1, 140, 30));
	pdf_close(copy);
	pdf_close(doc);
}

PCUT_EXPORT(pdf);

/** @}
 */
