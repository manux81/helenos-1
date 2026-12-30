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

/** @addtogroup websrv
 * @{
 */
/**
 * @file Export of pages to PDF
 */

/*
 * NetSurf has a part for printing, but it needs a copy of the document and
 * HTML cannot be copied there. Therefore the page itself gets the width of
 * paper for a while. It is divided to sheets between lines of text.
 */

#include <doc/doc.h>
#include <errno.h>
#include <macros.h>
#include <vgfx/context.h>
#include <vgfx/fix.h>
#include "server.h"

#include "content/content.h"
#include "content/hlcache.h"
#include "html/box.h"
#include "html/box_inspect.h"
#include "html/private.h"

enum {
	/** Margins in points */
	margin = 40,
	/** Points for 100 pixels of the page */
	scale = 72,
	max_sheets = 500
};

/** Find where to end a sheet so that no line or picture is cut.
 *
 * @param y Absolute position of @a box
 * @param top Start of the sheet
 * @param cut Greatest possible end, it is moved up
 */
static void find_cut(struct box *box, int y, int top, int *cut)
{
	for (; box != NULL; box = box->next) {
		int y0 = y + box->y;
		int y1 = y0 + box->padding[0] + box->height + box->padding[2];
		bool leaf = box->text != NULL || box->object != NULL ||
		    box->gadget != NULL;

		/* What is higher than a sheet has to be cut */
		if (leaf && y0 < *cut && y1 > *cut && y0 > top)
			*cut = y0;
		if (box->children != NULL)
			find_cut(box->children, y0, top, cut);
	}
}

/** Save the page to a file. */
errno_t export_pdf(struct gui_window *view, const char *path)
{
	struct hlcache_handle *page = browser_window_get_content(view->bw);
	vgfx_fix_t paper_width, paper_height;
	int width, sheet, height, top = 0;
	struct box *layout = NULL;
	doc_t *doc;
	errno_t rc;

	if (page == NULL)
		return ENOENT;
	rc = vgfx_pdf_paper_size(vgfx_paper_a4, false, &paper_width,
	    &paper_height);
	if (rc == EOK)
		rc = doc_create(view->title, &doc);
	if (rc != EOK)
		return rc;
	width = ((paper_width >> vgfx_fix_shift) - 2 * margin) * 100 / scale;
	sheet = ((paper_height >> vgfx_fix_shift) - 2 * margin) * 100 / scale;
	content_reformat(page, false, width, sheet);
	height = content_get_height(page);
	if (content_get_type(page) == CONTENT_HTML)
		layout = ((html_content *) hlcache_handle_get_content(page))->
		    layout;

	while (rc == EOK && top < max(height, 1) &&
	    doc_page_count(doc) < max_sheets) {
		plot_target_t target;
		struct redraw_context ctx = {
			.interactive = false,
			.background_images = true,
			.plot = &plot_table,
			.priv = &target
		};
		struct content_redraw_data data = {
			.y = -top,
			.width = width,
			.height = height,
			.background_colour = 0xffffff,
			.scale = scale / 100.0f
		};
		vgfx_context_t *context;
		struct rect clip = { 0 };
		int cut = top + sheet;

		if (cut < height)
			find_cut(layout, 0, top, &cut);
		clip.x1 = width * scale / 100;
		clip.y1 = (cut - top) * scale / 100;
		rc = doc_begin_page(doc, paper_width, paper_height, &context);
		if (rc != EOK)
			break;
		rc = vgfx_save(context);
		if (rc != EOK)
			break;
		vgfx_translate(context, margin * vgfx_fix_one,
		    margin * vgfx_fix_one);
		plot_begin_context(&target, context);
		target.clip = clip;
		if (!content_redraw(page, &data, &clip, &ctx))
			rc = EIO;
		plot_end(&target);
		(void) vgfx_restore(context);
		top = cut;
	}
	/* Back to the size of the view */
	content_reformat(page, false, view->width, view->height);
	(void) browser_window_schedule_reformat(view->bw);
	if (rc == EOK)
		rc = doc_export_pdf(doc, 0, doc_page_count(doc), path);
	doc_destroy(doc);
	return rc;
}

/** @}
 */
