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

/* End-to-end native PDF backend smoke test. */
#include <stdio.h>
#include <errno.h>
#include <vgfx/fix.h>
#include <vgfx/path.h>
#include <vgfx/context.h>
#include <vgfx/pdf.h>
#include <toaru/pdf.h>

#define PT(n) VGFX_FIX(n)

static errno_t page(vgfx_pdf_t *pdf, tt_pdf_font_t *font, bool landscape)
{
	vgfx_context_t *ctx;
	vgfx_path_t *path;
	vgfx_fix_t w, h;
	errno_t rc = vgfx_pdf_paper_size(vgfx_paper_a4, landscape, &w, &h);
	if (rc != EOK)
		return rc;
	rc = vgfx_pdf_begin_page(pdf, w, h, &ctx);
	if (rc != EOK)
		return rc;
	rc = vgfx_path_create(&path);
	if (rc != EOK)
		return rc;
#define CHECK(op) do { rc = (op); if (rc != EOK) goto done; } while (0)
	vgfx_set_fill_color(ctx, 0xff142b43);
	CHECK(tt_pdf_text(font, PT(40), PT(60), PT(24),
	    landscape ? "HelenOS - second page" : "HelenOS - document report"));
	CHECK(tt_pdf_text(font, PT(40), PT(90), PT(12), "Unicode: qualità, Ω, €"));
	CHECK(vgfx_path_rect(path, PT(40), PT(120), PT(260), PT(120)));
	vgfx_set_fill_color(ctx, 0xff326e9d);
	CHECK(vgfx_fill(ctx, path, vgfx_fill_nonzero));
	CHECK(vgfx_save(ctx));
	CHECK(vgfx_clip(ctx, path, vgfx_fill_nonzero));
	vgfx_path_clear(path);
	CHECK(vgfx_path_ellipse(path, PT(230), PT(170), PT(150), PT(80)));
	vgfx_set_fill_color(ctx, 0x80ffad28);
	CHECK(vgfx_fill(ctx, path, vgfx_fill_nonzero));
	CHECK(vgfx_restore(ctx));
	vgfx_path_clear(path);
	CHECK(vgfx_path_move_to(path, PT(40), PT(280)));
	CHECK(vgfx_path_curve_to(path, PT(110), PT(210), PT(220), PT(350),
	    PT(300), PT(260)));
	vgfx_set_stroke_color(ctx, 0xff142b43);
	CHECK(vgfx_set_line_width(ctx, PT(2)));
	CHECK(vgfx_stroke(ctx, path));
	const uint32_t pixels[] = { 0xffff0000, 0xff00ff00, 0xff0000ff, 0x80808080 };
	const vgfx_image_t image = { .pixels = pixels, .width = 2, .height = 2,
	    .stride = 2 };
	CHECK(vgfx_draw_image(ctx, &image, PT(40), PT(320), PT(80), PT(80)));
	CHECK(vgfx_pdf_end_page(pdf));
done:
	vgfx_path_destroy(path);
	return rc;
#undef CHECK
}

int main(int argc, char **argv)
{
	if (argc != 2 && argc != 3) {
		printf("Usage: pdfdemo <output.pdf> [trusted-DejaVuSans-font]\n");
		return 1;
	}
	FILE *file = fopen(argv[1], "wb");
	if (!file) {
		printf("Cannot open output file.\n");
		return 1;
	}
	vgfx_pdf_t *pdf = NULL;
	tt_pdf_font_t *font = NULL;
	errno_t rc = vgfx_pdf_create(file, "HelenOS document report", &pdf);
	if (rc == EOK)
		rc = tt_pdf_font_open(pdf, argc == 3 ? argv[2] :
		    "/usr/share/fonts/default/sans-serif", "DejaVuSans", &font);
	if (rc == EOK)
		rc = page(pdf, font, false);
	if (rc == EOK)
		rc = page(pdf, font, true);
	if (rc == EOK)
		rc = vgfx_pdf_finish(pdf);
	tt_pdf_font_close(font);
	vgfx_pdf_destroy(pdf);
	if (fclose(file) != 0 && rc == EOK)
		rc = EIO;
	if (rc != EOK) {
		printf("PDF generation failed (%d). Output may be incomplete.\n", (int)rc);
		return 1;
	}
	printf("PDF saved: %s\n", argv[1]);
	return 0;
}
