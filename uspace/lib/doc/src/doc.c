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
 * @file Document divided to pages
 */

#include <doc/doc.h>
#include <errno.h>
#include <mem.h>
#include <stdint.h>
#include <stdlib.h>
#include <str.h>
#include <vfs/vfs.h>
#include <vgfx/context.h>
#include <vgfx/fix.h>
#include <vgfx/path.h>
#include <vgfx/pdf.h>
#include <vgfx/record.h>
#include "../private/doc.h"

enum {
	pages_max = 10000,
	title_max = 4096
};

typedef struct {
	vgfx_fix_t width;
	vgfx_fix_t height;
	vgfx_record_t *record;
} page_t;

struct doc {
	unsigned refcnt;
	char *title;
	page_t *pages;
	size_t npages;
	size_t alloc;
	/** Scale of contents that was already used to divide it to pages */
	int scale;
};

static const char doc_magic[] = {
	'H', 'E', 'L', 'D', 'O', 'C', '1', '\n'
};

/** Create document without pages.
 *
 * @param title Title or @c NULL
 * @param rdoc Place to store pointer to new document
 * @return EOK on success, ENOMEM if out of memory
 */
errno_t doc_create(const char *title, doc_t **rdoc)
{
	doc_t *doc = calloc(1, sizeof(doc_t));

	if (doc == NULL)
		return ENOMEM;
	doc->title = str_dup(title != NULL ? title : "");
	if (doc->title == NULL) {
		free(doc);
		return ENOMEM;
	}
	doc->scale = 100;
	doc->refcnt = 1;
	*rdoc = doc;
	return EOK;
}

/** Add reference to a document, each one has to be destroyed. */
doc_t *doc_ref(doc_t *doc)
{
	++doc->refcnt;
	return doc;
}

/** Destroy document when nobody else uses it.
 *
 * @param doc Document or @c NULL
 */
void doc_destroy(doc_t *doc)
{
	if (doc == NULL || --doc->refcnt > 0)
		return;
	for (size_t i = 0; i < doc->npages; i++)
		vgfx_record_destroy(doc->pages[i].record);
	free(doc->pages);
	free(doc->title);
	free(doc);
}

const char *doc_title(const doc_t *doc)
{
	return doc->title;
}

/** Remember scale that was used for the layout. */
void doc_set_scale(doc_t *doc, int scale)
{
	doc->scale = scale;
}

/** Add page with existing contents, it takes over the record. */
static errno_t add_page(doc_t *doc, vgfx_fix_t width, vgfx_fix_t height,
    vgfx_record_t *record)
{
	page_t *pages;

	if (width <= 0 || height <= 0 || !vgfx_coord_valid(width) ||
	    !vgfx_coord_valid(height))
		return EINVAL;
	if (doc->npages >= pages_max)
		return ELIMIT;
	if (doc->npages == doc->alloc) {
		pages = realloc(doc->pages, (doc->alloc + 16) *
		    sizeof(page_t));
		if (pages == NULL)
			return ENOMEM;
		doc->pages = pages;
		doc->alloc += 16;
	}
	doc->pages[doc->npages++] = (page_t) { width, height, record };
	return EOK;
}

/** Add page.
 *
 * It does not have to be finished, more pages can be drawn at once.
 *
 * @param doc Document
 * @param width Width of the page
 * @param height Height of the page
 * @param rctx Place to store graphics context that draws to the page. It
 *             belongs to the document.
 */
errno_t doc_begin_page(doc_t *doc, vgfx_fix_t width, vgfx_fix_t height,
    vgfx_context_t **rctx)
{
	vgfx_record_t *record;
	errno_t rc;

	rc = vgfx_record_create(&record);
	if (rc != EOK)
		return rc;
	rc = add_page(doc, width, height, record);
	if (rc != EOK) {
		vgfx_record_destroy(record);
		return rc;
	}
	*rctx = vgfx_record_context(record);
	return EOK;
}

/** Get graphics context that adds to an existing page. */
vgfx_context_t *doc_page_context(doc_t *doc, size_t page)
{
	return vgfx_record_context(doc->pages[page].record);
}

size_t doc_page_count(const doc_t *doc)
{
	return doc->npages;
}

void doc_page_size(const doc_t *doc, size_t page, vgfx_fix_t *width,
    vgfx_fix_t *height)
{
	*width = doc->pages[page].width;
	*height = doc->pages[page].height;
}

/** Draw page with any backend.
 *
 * @param doc Document
 * @param page Index of the page
 * @param ctx Graphics context, one unit is one point unless it is transformed
 * @param visible Part of the page that is needed or @c NULL
 */
errno_t doc_draw_page(const doc_t *doc, size_t page, vgfx_context_t *ctx,
    const vgfx_rect_t *visible)
{
	return vgfx_record_replay(doc->pages[page].record, ctx, visible);
}

/** Put pages of a document on sheets of paper.
 *
 * Pages of other size are scaled to the paper. The result is what is shown
 * and printed.
 *
 * @param doc Document
 * @param setup Paper and scale
 * @param rsheets Place to store pointer to new document
 */
errno_t doc_make_sheets(const doc_t *doc, const doc_setup_t *setup,
    doc_t **rsheets)
{
	vgfx_fix_t width, height;
	doc_t *sheets;
	errno_t rc;

	rc = doc_setup_check(setup);
	if (rc == EOK)
		rc = doc_setup_size(setup, &width, &height);
	if (rc == EOK)
		rc = doc_create(doc->title, &sheets);
	if (rc != EOK)
		return rc;

	for (size_t i = 0; i < doc->npages && rc == EOK; i++) {
		const page_t *page = &doc->pages[i];
		vgfx_context_t *ctx;
		vgfx_path_t *path;
		vgfx_fix_t sx = vgfx_fix_div(width, page->width);
		vgfx_fix_t sy = vgfx_fix_div(height, page->height);
		vgfx_fix_t s = sx < sy ? sx : sy;

		s = (int64_t) s * setup->scale / doc->scale;

		rc = doc_begin_page(sheets, width, height, &ctx);
		if (rc != EOK)
			break;
		if (s >= vgfx_fix_one - 4 && s <= vgfx_fix_one + 4 &&
		    page->width == width && page->height == height) {
			rc = doc_draw_page(doc, i, ctx, NULL);
			continue;
		}

		vgfx_translate(ctx, (width - vgfx_fix_mul(page->width, s)) / 2,
		    (height - vgfx_fix_mul(page->height, s)) / 2);
		vgfx_scale(ctx, s, s);
		/* Nothing was visible outside of the original page */
		rc = vgfx_path_create(&path);
		if (rc != EOK)
			break;
		rc = vgfx_path_rect(path, 0, 0, page->width, page->height);
		if (rc == EOK)
			rc = vgfx_clip(ctx, path, vgfx_fill_nonzero);
		vgfx_path_destroy(path);
		if (rc == EOK)
			rc = doc_draw_page(doc, i, ctx, NULL);
	}

	if (rc != EOK) {
		doc_destroy(sheets);
		return rc;
	}
	*rsheets = sheets;
	return EOK;
}

static errno_t put32(FILE *f, uint32_t v)
{
	uint8_t b[4] = { v, v >> 8, v >> 16, v >> 24 };

	return fwrite(b, 1, 4, f) == 4 ? EOK : EIO;
}

static errno_t get32(FILE *f, uint32_t *v)
{
	uint8_t b[4];

	if (fread(b, 1, 4, f) != 4)
		return EIO;
	*v = b[0] | (b[1] << 8) | (b[2] << 16) | ((uint32_t) b[3] << 24);
	return EOK;
}

/** Write pages to a file which can be read by doc_load().
 *
 * @param doc Document
 * @param first Index of the first page
 * @param count Number of pages
 * @param f File
 */
errno_t doc_save(const doc_t *doc, size_t first, size_t count, FILE *f)
{
	size_t len = str_size(doc->title);
	errno_t rc;

	if (count == 0 || first >= doc->npages || count > doc->npages - first)
		return EINVAL;
	if (fwrite(doc_magic, 1, sizeof(doc_magic), f) != sizeof(doc_magic))
		return EIO;
	if (len >= title_max)
		len = title_max - 1;
	rc = put32(f, len);
	if (rc == EOK && fwrite(doc->title, 1, len, f) != len)
		rc = EIO;
	if (rc == EOK)
		rc = put32(f, count);

	for (size_t i = first; i < first + count && rc == EOK; i++) {
		rc = put32(f, doc->pages[i].width);
		if (rc == EOK)
			rc = put32(f, doc->pages[i].height);
		if (rc == EOK)
			rc = vgfx_record_save(doc->pages[i].record, f);
	}
	if (rc == EOK && fflush(f) != 0)
		rc = EIO;
	return rc;
}

/** Read document from a file. The file does not have to be trusted. */
errno_t doc_load(FILE *f, doc_t **rdoc)
{
	char magic[sizeof(doc_magic)];
	char title[title_max];
	uint32_t len, count;
	doc_t *doc;
	errno_t rc;

	if (fread(magic, 1, sizeof(magic), f) != sizeof(magic))
		return EIO;
	if (memcmp(magic, doc_magic, sizeof(magic)) != 0)
		return EINVAL;
	rc = get32(f, &len);
	if (rc != EOK)
		return rc;
	if (len >= title_max)
		return EINVAL;
	if (fread(title, 1, len, f) != len)
		return EIO;
	title[len] = '\0';
	rc = get32(f, &count);
	if (rc != EOK)
		return rc;
	if (count == 0 || count > pages_max)
		return EINVAL;

	rc = doc_create(title, &doc);
	if (rc != EOK)
		return rc;
	for (uint32_t i = 0; i < count && rc == EOK; i++) {
		uint32_t width = 0;
		uint32_t height = 0;
		vgfx_record_t *record;

		rc = get32(f, &width);
		if (rc == EOK)
			rc = get32(f, &height);
		if (rc == EOK)
			rc = vgfx_record_load(f, doc_font_find, NULL, &record);
		if (rc != EOK)
			break;
		rc = add_page(doc, width, height, record);
		if (rc != EOK)
			vgfx_record_destroy(record);
	}
	if (rc != EOK) {
		doc_destroy(doc);
		return rc;
	}
	*rdoc = doc;
	return EOK;
}

/** Write pages as PDF.
 *
 * @param doc Document
 * @param first Index of the first page
 * @param count Number of pages
 * @param f Empty file
 */
errno_t doc_write_pdf(const doc_t *doc, size_t first, size_t count, FILE *f)
{
	vgfx_context_t *ctx;
	vgfx_pdf_t *pdf;
	errno_t rc;

	if (count == 0 || first >= doc->npages || count > doc->npages - first)
		return EINVAL;
	rc = vgfx_pdf_create(f, doc->title, &pdf);
	if (rc != EOK)
		return rc;
	for (size_t i = first; i < first + count && rc == EOK; i++) {
		rc = vgfx_pdf_begin_page(pdf, doc->pages[i].width,
		    doc->pages[i].height, &ctx);
		if (rc == EOK)
			rc = doc_draw_page(doc, i, ctx, NULL);
		if (rc == EOK)
			rc = vgfx_pdf_end_page(pdf);
	}
	if (rc == EOK)
		rc = vgfx_pdf_finish(pdf);
	vgfx_pdf_destroy(pdf);
	return rc;
}

/** Save pages to a PDF file. An incomplete file is not left behind. */
errno_t doc_export_pdf(const doc_t *doc, size_t first, size_t count,
    const char *path)
{
	FILE *f = fopen(path, "wb");
	errno_t rc;

	if (f == NULL)
		return errno != EOK ? errno : EIO;
	rc = doc_write_pdf(doc, first, count, f);
	if (fclose(f) != 0 && rc == EOK)
		rc = EIO;
	if (rc != EOK)
		(void) vfs_unlink_path(path);
	return rc;
}

/** @}
 */
