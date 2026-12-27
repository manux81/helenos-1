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

/** @addtogroup preview
 * @{
 */
/**
 * @file Writing of new files
 */

#include <doc/doc.h>
#include <errno.h>
#include <gfximage/image.h>
#include <macros.h>
#include <pdf/pdf.h>
#include <stdio.h>
#include <stdlib.h>
#include <str.h>
#include <vfs/vfs.h>
#include <vgfx/context.h>
#include <vgfx/fix.h>
#include <vgfx/pdf.h>
#include "server.h"

enum {
	/** Resolution of pictures that do not have any */
	default_dpi = 96,
	copy_size = 64 * 1024
};

/** Writes contents of a file */
typedef errno_t (*writer_t)(FILE *, void *);

typedef struct {
	document_t *document;
	const preview_page_data_t *pages;
	size_t count;
} pages_t;

typedef struct {
	const void *data;
	size_t size;
} data_t;

static errno_t write_data(FILE *f, void *arg)
{
	const data_t *data = arg;

	return fwrite(data->data, 1, data->size, f) == data->size ? EOK : EIO;
}

/** Write file and check that everything is there. */
static errno_t write_whole(const char *path, writer_t writer, void *arg)
{
	FILE *f;
	errno_t rc;

	errno = EOK;
	f = fopen(path, "wb");
	if (f == NULL)
		return errno != EOK ? errno : EIO;
	errno = EOK;
	rc = writer(f, arg);
	if (rc == EOK && fflush(f) != 0)
		rc = EIO;
	if (fclose(f) != 0 && rc == EOK)
		rc = EIO;
	if (rc == EIO && errno != EOK)
		rc = errno;
	if (rc != EOK)
		(void) vfs_unlink_path(path);
	return rc;
}

/** Copy contents of a file to another one that already exists. */
static errno_t copy_file(const char *from, const char *to)
{
	char *buf = malloc(copy_size);
	FILE *in = fopen(from, "rb");
	FILE *out = in != NULL ? fopen(to, "wb") : NULL;
	errno_t rc = buf != NULL && out != NULL ? EOK : EIO;
	size_t n;

	while (rc == EOK && (n = fread(buf, 1, copy_size, in)) > 0) {
		if (fwrite(buf, 1, n, out) != n)
			rc = EIO;
	}
	if (out != NULL && fclose(out) != 0)
		rc = EIO;
	if (in != NULL)
		(void) fclose(in);
	free(buf);
	return rc;
}

/** Write file, an existing one is replaced when the new one is complete. */
static errno_t replace(const char *path, writer_t writer, void *arg)
{
	vfs_stat_t stat;
	char *temp;
	errno_t rc;

	if (vfs_stat_path(path, &stat) != EOK)
		return write_whole(path, writer, arg);
	if (!stat.is_file)
		return EINVAL;
	if (asprintf(&temp, "%s~", path) < 0)
		return ENOMEM;
	rc = write_whole(temp, writer, arg);
	if (rc == EOK && vfs_rename_path(temp, path) != EOK) {
		/* Some file systems cannot rename. The complete file stays
		 * next to the original if this fails.
		 */
		rc = copy_file(temp, path);
		if (rc == EOK)
			(void) vfs_unlink_path(temp);
	}
	free(temp);
	return rc;
}

static errno_t write_pages(FILE *f, void *arg)
{
	const pages_t *pages = arg;
	pdf_page_ref_t *refs = calloc(pages->count, sizeof(pdf_page_ref_t));
	errno_t rc;

	if (refs == NULL)
		return ENOMEM;
	for (size_t i = 0; i < pages->count; i++) {
		const notes_t *notes =
		    &pages->document->notes[pages->pages[i].page];

		refs[i].doc = pages->document->pdf;
		refs[i].page = pages->pages[i].page;
		refs[i].rotate = pages->pages[i].rotate;
		refs[i].notes = notes->notes;
		refs[i].nnotes = notes->count;
	}
	rc = pdf_write_pages(refs, pages->count, f);
	free(refs);
	return rc;
}

static const char *file_name(const char *path)
{
	const char *name = str_rchr(path, '/');

	return name != NULL ? name + 1 : path;
}

/** Get size of a page with a picture in points. */
static void picture_points(document_t *document, const gfximage_t *image,
    int rotate, vgfx_fix_t *w, vgfx_fix_t *h)
{
	const gfximage_info_t *info = &document->info;
	unsigned dpi_x = info->dpi_x != 0 ? info->dpi_x : default_dpi;
	unsigned dpi_y = info->dpi_y != 0 ? info->dpi_y : default_dpi;
	double pw, ph, s;

	if (rotate % 180 != 0) {
		unsigned dpi = dpi_x;

		dpi_x = dpi_y;
		dpi_y = dpi;
	}
	pw = image->width * 72.0 / dpi_x;
	ph = image->height * 72.0 / dpi_y;
	/* Largest page that is allowed by the format */
	s = min(1.0, 14400.0 / max(pw, ph));
	*w = pw * s * vgfx_fix_one;
	*h = ph * s * vgfx_fix_one;
}

static errno_t draw_picture(const gfximage_t *image, vgfx_context_t *ctx,
    vgfx_fix_t w, vgfx_fix_t h)
{
	const vgfx_image_t source = {
		.pixels = image->pixels,
		.width = image->width,
		.height = image->height,
		.stride = image->width
	};

	return vgfx_draw_image(ctx, &source, 0, 0, w, h);
}

/** Write PDF file with pictures. */
static errno_t write_pictures(FILE *f, void *arg)
{
	const pages_t *pages = arg;
	vgfx_pdf_t *pdf;
	errno_t rc;

	rc = vgfx_pdf_create(f, file_name(pages->document->path), &pdf);
	for (size_t i = 0; rc == EOK && i < pages->count; i++) {
		int rotate = pages->pages[i].rotate;
		vgfx_context_t *ctx;
		gfximage_t image;
		vgfx_fix_t w, h;

		rc = picture_get(pages->document, pages->pages[i].page, rotate,
		    &image);
		if (rc != EOK)
			break;
		picture_points(pages->document, &image, rotate, &w, &h);
		rc = vgfx_pdf_begin_page(pdf, w, h, &ctx);
		if (rc == EOK)
			rc = draw_picture(&image, ctx, w, h);
		if (rc == EOK)
			rc = vgfx_pdf_end_page(pdf);
		gfximage_fini(&image);
	}
	if (rc == EOK)
		rc = vgfx_pdf_finish(pdf);
	vgfx_pdf_destroy(pdf);
	return rc;
}

/** Get picture of a page. */
static errno_t get_picture(document_t *document, const preview_write_t *params,
    const preview_page_data_t *page, gfximage_t *image)
{
	preview_render_t what = {
		.page = page->page,
		.rotate = page->rotate,
		.scale = params->dpi / 72.0
	};
	vgfx_fix_t w, h;
	errno_t rc;

	if (document->kind == preview_kind_picture)
		return picture_get(document, page->page, page->rotate, image);
	rc = pdf_page_size(document->pdf, page->page, &w, &h);
	if (rc != EOK)
		return rc;
	what.width = max((int) (w * what.scale / vgfx_fix_one + 0.5), 1);
	what.height = max((int) (h * what.scale / vgfx_fix_one + 0.5), 1);
	if (what.width > 20000 || what.height > 20000)
		return ELIMIT;
	if (page->rotate % 180 != 0) {
		int width = what.width;

		what.width = what.height;
		what.height = width;
	}
	rc = gfximage_create(what.width, what.height, image);
	if (rc != EOK)
		return rc;
	rc = render(document, &what, NULL, image->pixels);
	if (rc != EOK)
		gfximage_fini(image);
	return rc;
}

/** Write one picture. */
static errno_t write_picture(document_t *document,
    const preview_write_t *params, gfximage_format_t format,
    const preview_page_data_t *page, const char *path)
{
	gfximage_t image;
	void *file;
	data_t data;
	errno_t rc;

	rc = get_picture(document, params, page, &image);
	if (rc != EOK)
		return rc;
	rc = gfximage_encode(&image, format, params->quality, &file,
	    &data.size);
	gfximage_fini(&image);
	if (rc != EOK)
		return rc;
	data.data = file;
	rc = replace(path, write_data, &data);
	free(file);
	return rc;
}

/** Write new file.
 *
 * More pages in a format of pictures are saved to files with numbers.
 */
errno_t write_file(document_t *document, const preview_write_t *params,
    const preview_page_data_t *pages, size_t count, const char *path)
{
	pages_t list = { document, pages, count };
	gfximage_format_t format;
	const char *ext;
	errno_t rc = EOK;

	switch (params->format) {
	case preview_format_png:
		format = gfximage_png;
		break;
	case preview_format_jpeg:
		format = gfximage_jpeg;
		break;
	case preview_format_bmp:
		format = gfximage_bmp;
		break;
	case preview_format_tiff:
		format = gfximage_tiff;
		break;
	case preview_format_same:
		if (document->kind == preview_kind_picture) {
			format = document->info.format;
			break;
		}
		/* Fallthrough */
	case preview_format_pdf:
		return replace(path, document->kind == preview_kind_pdf ?
		    write_pages : write_pictures, &list);
	default:
		return ENOTSUP;
	}

	if (count == 1)
		return write_picture(document, params, format, pages, path);
	ext = str_rchr(path, '.');
	if (ext == NULL || str_chr(ext, '/') != NULL)
		ext = path + str_size(path);
	for (size_t i = 0; i < count && rc == EOK; i++) {
		char *name;

		if (asprintf(&name, "%.*s-%zu%s", (int) (ext - path), path,
		    i + 1, ext) < 0)
			return ENOMEM;
		rc = write_picture(document, params, format, &pages[i], name);
		free(name);
	}
	return rc;
}

static errno_t record_page(document_t *document,
    const preview_page_data_t *page, doc_t *doc)
{
	pdf_draw_t draw = { .scale = 200 / 72.0 };
	const notes_t *notes;
	vgfx_context_t *ctx;
	vgfx_matrix_t m = { vgfx_fix_one, 0, 0, vgfx_fix_one, 0, 0 };
	vgfx_fix_t w, h;
	errno_t rc;

	if (document->kind == preview_kind_picture) {
		gfximage_t image;

		rc = picture_get(document, page->page, page->rotate, &image);
		if (rc != EOK)
			return rc;
		picture_points(document, &image, page->rotate, &w, &h);
		rc = doc_begin_page(doc, w, h, &ctx);
		if (rc == EOK)
			rc = draw_picture(&image, ctx, w, h);
		gfximage_fini(&image);
		return rc;
	}

	notes = &document->notes[page->page];
	rc = pdf_page_size(document->pdf, page->page, &w, &h);
	if (rc != EOK)
		return rc;
	if (page->rotate % 180 != 0)
		rc = doc_begin_page(doc, h, w, &ctx);
	else
		rc = doc_begin_page(doc, w, h, &ctx);
	if (rc != EOK)
		return rc;
	if (page->rotate == 90)
		m = (vgfx_matrix_t) { 0, m.a, -m.a, 0, h, 0 };
	else if (page->rotate == 180)
		m = (vgfx_matrix_t) { -m.a, 0, 0, -m.a, w, h };
	else if (page->rotate == 270)
		m = (vgfx_matrix_t) { 0, -m.a, m.a, 0, 0, w };
	vgfx_transform(ctx, &m);
	rc = pdf_draw_page(document->pdf, page->page, ctx, &draw);
	if (rc == EOK)
		rc = pdf_draw_notes(ctx, notes->notes, notes->count);
	return rc;
}

static errno_t save_doc(FILE *f, void *arg)
{
	const doc_t *doc = arg;

	return doc_save(doc, 0, doc_page_count(doc), f);
}

/** Write drawing of pages that can be printed. */
errno_t write_record(document_t *document, const preview_page_data_t *pages,
    size_t count, const char *path)
{
	doc_t *doc;
	errno_t rc;

	rc = doc_create(file_name(document->path), &doc);
	if (rc != EOK)
		return rc;
	for (size_t i = 0; i < count && rc == EOK; i++)
		rc = record_page(document, &pages[i], doc);
	if (rc == EOK)
		rc = write_whole(path, save_doc, doc);
	doc_destroy(doc);
	return rc;
}

/** @}
 */
