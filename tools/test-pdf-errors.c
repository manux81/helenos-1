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

/* Host-only lifecycle and unsupported-operation regression. */
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <vgfx/context.h>
#include <vgfx/fix.h>
#include <vgfx/path.h>
#include <vgfx/pdf.h>

int main(void)
{
	FILE *file = tmpfile();
	assert(file);
	vgfx_pdf_t *pdf = NULL;
	assert(vgfx_pdf_create(file, "bad \xc3\xa0", &pdf) == ENOTSUP);
	assert(pdf == NULL);
	assert(ftell(file) == 0);
	assert(vgfx_pdf_create(file, "Lifecycle", &pdf) == EOK);
	assert(vgfx_pdf_finish(pdf) == EINVAL);
	vgfx_context_t *ctx = NULL;
	assert(vgfx_pdf_begin_page(pdf, 0, VGFX_FIX(20), &ctx) == EINVAL);
	assert(vgfx_pdf_begin_page(pdf, VGFX_FIX(20), VGFX_FIX(20), &ctx) == EOK);
	vgfx_context_t *other;
	assert(vgfx_pdf_begin_page(pdf, VGFX_FIX(20), VGFX_FIX(20), &other) == EINVAL);
	assert(vgfx_pdf_finish(pdf) == EINVAL);
	vgfx_path_t *path;
	assert(vgfx_path_create(&path) == EOK);
	assert(vgfx_path_rect(path, 0, 0, VGFX_FIX(10), VGFX_FIX(10)) == EOK);
	vgfx_paint_t paint;
	vgfx_paint_linear_init(&paint, 0, 0, VGFX_FIX(10), 0);
	assert(vgfx_paint_add_stop(&paint, 0, 0xff000000) == EOK);
	assert(vgfx_paint_add_stop(&paint, vgfx_fix_one, 0xffffffff) == EOK);
	assert(vgfx_set_fill_paint(ctx, &paint) == EOK);
	assert(vgfx_fill(ctx, path, vgfx_fill_nonzero) == ENOTSUP);
	assert(vgfx_pdf_end_page(pdf) == ENOTSUP);
	assert(vgfx_pdf_finish(pdf) == ENOTSUP);
	vgfx_path_destroy(path);
	vgfx_pdf_destroy(pdf);
	assert(fclose(file) == 0);
	puts("PDF error and lifecycle tests passed");
	return 0;
}
