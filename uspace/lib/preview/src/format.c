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

/** @addtogroup libpreview
 * @{
 */
/**
 * @file Names of files and geometry of pages
 */

#include <preview/document.h>
#include <stddef.h>
#include <str.h>

typedef struct {
	const char *ext;
	preview_format_t format;
} ext_t;

/** What can be opened, formats that cannot be written have none */
static const ext_t exts[] = {
	{ "pdf", preview_format_pdf },
	{ "png", preview_format_png },
	{ "jpg", preview_format_jpeg },
	{ "jpeg", preview_format_jpeg },
	{ "bmp", preview_format_bmp },
	{ "tif", preview_format_tiff },
	{ "tiff", preview_format_tiff },
	{ "gif", preview_format_same },
	{ "tga", preview_format_same }
};

static const ext_t *find(const char *path)
{
	const char *ext = str_rchr(path, '.');

	if (ext == NULL || str_chr(ext, '/') != NULL)
		return NULL;
	for (size_t i = 0; i < sizeof(exts) / sizeof(exts[0]); i++) {
		if (str_casecmp(ext + 1, exts[i].ext) == 0)
			return &exts[i];
	}
	return NULL;
}

/** Find out if a file can be shown according to its name. */
bool preview_supported(const char *path)
{
	return find(path) != NULL;
}

/** Get format in which a file should be written.
 *
 * @return Format or @c preview_format_same if it is not known
 */
preview_format_t preview_format_by_name(const char *path)
{
	const ext_t *ext = find(path);

	return ext != NULL ? ext->format : preview_format_same;
}

/** Transform coordinates of a page to coordinates of the turned page. */
void preview_rotate_point(const preview_page_t *page, int rotate, double x,
    double y, double *rx, double *ry)
{
	switch (rotate) {
	case 90:
		*rx = page->height - y;
		*ry = x;
		break;
	case 180:
		*rx = page->width - x;
		*ry = page->height - y;
		break;
	case 270:
		*rx = y;
		*ry = page->width - x;
		break;
	default:
		*rx = x;
		*ry = y;
	}
}

/** Transform coordinates of the turned page to coordinates of the page. */
void preview_unrotate_point(const preview_page_t *page, int rotate, double x,
    double y, double *rx, double *ry)
{
	switch (rotate) {
	case 90:
		*rx = y;
		*ry = page->height - x;
		break;
	case 180:
		*rx = page->width - x;
		*ry = page->height - y;
		break;
	case 270:
		*rx = page->width - y;
		*ry = x;
		break;
	default:
		*rx = x;
		*ry = y;
	}
}

/** @}
 */
