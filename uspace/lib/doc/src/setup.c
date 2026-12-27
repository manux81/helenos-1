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
 * @file Paper and fonts
 */

#include <doc/doc.h>
#include <errno.h>
#include <stdlib.h>
#include <str.h>
#include <toaru/font.h>
#include <vgfx/fix.h>
#include <vgfx/font.h>
#include <vgfx/pdf.h>

static const char *const paper_names[] = {
	[vgfx_paper_a4] = "A4",
	[vgfx_paper_a3] = "A3",
	[vgfx_paper_letter] = "Letter",
	[vgfx_paper_a5] = "A5",
	[vgfx_paper_legal] = "Legal"
};

static const char *const font_files[doc_font_count] = {
	[doc_font_sans] = "/usr/share/fonts/default/sans-serif",
	[doc_font_bold] = "/usr/share/fonts/default/sans-serif.bold",
	[doc_font_mono] = "/usr/share/fonts/default/monospace"
};

/** Fonts are kept until the program ends */
static vgfx_font_t *fonts[doc_font_count];

/** Initialize setup to A4 in portrait with margins of 20 mm. */
void doc_setup_init(doc_setup_t *setup)
{
	vgfx_fix_t margin = VGFX_FRAC(20 * 720, 254);

	*setup = (doc_setup_t) {
		.paper = vgfx_paper_a4,
		.left = margin,
		.top = margin,
		.right = margin,
		.bottom = margin,
		.scale = 100
	};
}

/** Get size of paper in its orientation. */
errno_t doc_setup_size(const doc_setup_t *setup, vgfx_fix_t *width,
    vgfx_fix_t *height)
{
	return vgfx_pdf_paper_size(setup->paper, setup->landscape, width,
	    height);
}

/** Determine whether it is possible to use the setup.
 *
 * @return EOK if it is, EINVAL if not, for example because nothing is left
 *         between the margins
 */
errno_t doc_setup_check(const doc_setup_t *setup)
{
	vgfx_fix_t width, height;
	errno_t rc = doc_setup_size(setup, &width, &height);

	if (rc != EOK)
		return rc;
	if (setup->scale < doc_scale_min || setup->scale > doc_scale_max ||
	    setup->left < 0 || setup->right < 0 || setup->top < 0 ||
	    setup->bottom < 0 ||
	    (int64_t) setup->left + setup->right > width - VGFX_FIX(72) ||
	    (int64_t) setup->top + setup->bottom > height - VGFX_FIX(72))
		return EINVAL;
	return EOK;
}

const char *doc_paper_name(vgfx_paper_t paper)
{
	if ((size_t) paper >= sizeof(paper_names) / sizeof(paper_names[0]))
		return NULL;
	return paper_names[paper];
}

errno_t doc_paper_by_name(const char *name, vgfx_paper_t *paper)
{
	for (size_t i = 0; i < sizeof(paper_names) / sizeof(paper_names[0]);
	    i++) {
		if (str_casecmp(name, paper_names[i]) == 0) {
			*paper = (vgfx_paper_t) i;
			return EOK;
		}
	}
	return ENOENT;
}

/** Get one of the standard fonts.
 *
 * @param id Font
 * @param rfont Place to store it, the reference belongs to the library
 */
errno_t doc_font_get(doc_font_t id, vgfx_font_t **rfont)
{
	errno_t rc;

	if ((size_t) id >= doc_font_count)
		return EINVAL;
	if (fonts[id] == NULL) {
		vgfx_font_t *font;

		rc = tt_vgfx_font_open(font_files[id], &font);
		if (rc != EOK)
			return rc;
		/* Another fibril could have been faster */
		if (fonts[id] == NULL)
			fonts[id] = font;
		else
			vgfx_font_unref(font);
	}
	*rfont = fonts[id];
	return EOK;
}

/** Find font by its identifier for a document from a file.
 *
 * Other files cannot be used, the document does not have to be trusted.
 */
errno_t doc_font_find(void *arg, const char *id, vgfx_font_t **rfont)
{
	(void) arg;

	for (int i = 0; i < doc_font_count; i++) {
		if (str_cmp(id, font_files[i]) == 0) {
			errno_t rc = doc_font_get((doc_font_t) i, rfont);

			if (rc == EOK)
				(void) vgfx_font_ref(*rfont);
			return rc;
		}
	}
	return ENOENT;
}

/** @}
 */
