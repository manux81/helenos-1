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

/* Native PDF 1.4 backend for libvgfx. No rasterization of vector paths. */
#include <errno.h>
#include <inttypes.h>
#include <mem.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <str.h>
#include <vgfx/context.h>
#include <vgfx/fix.h>
#include <vgfx/path.h>
#include <vgfx/pdf.h>
#include "../private/context.h"

/* The catalog, page tree and shared resources use reserved object IDs. */
enum { catalog_id = 1, pages_id, resources_id, info_id, first_id };

typedef struct {
	char *data;
	size_t len, cap;
} buffer_t;

struct vgfx_pdf_font {
	struct vgfx_pdf_font *next;
	vgfx_pdf_t *pdf;
	char name[80];
	size_t id, descendant, descriptor, cmap, gidmap;
	vgfx_pdf_glyph_t *glyphs;
	size_t nglyphs, cap;
};

struct vgfx_pdf {
	FILE *out;
	errno_t error;
	bool finished;
	uint64_t pos;
	uint64_t *offsets;
	size_t nobjects, object_cap;
	size_t *pages, npages, page_cap;
	size_t *images, nimages, image_cap;
	size_t alpha[256];
	vgfx_pdf_font_t *fonts;
	vgfx_context_t *context;
	vgfx_fix_t width, height;
	buffer_t content;
};

static errno_t fail(vgfx_pdf_t *pdf, errno_t rc)
{
	if (pdf->error == EOK)
		pdf->error = rc;
	return pdf->error;
}

static errno_t grow(void **ptr, size_t *cap, size_t count, size_t item)
{
	if (count <= *cap)
		return EOK;
	if (count > SIZE_MAX / item)
		return ELIMIT;
	size_t newcap = *cap ? *cap : 16;
	while (newcap < count) {
		if (newcap > SIZE_MAX / 2 / item) {
			newcap = count;
			break;
		}
		newcap *= 2;
	}
	if (newcap > SIZE_MAX / item)
		newcap = count;
	void *p = realloc(*ptr, newcap * item);
	if (!p)
		return ENOMEM;
	*ptr = p;
	*cap = newcap;
	return EOK;
}

static void output(vgfx_pdf_t *pdf, const void *data, size_t len)
{
	if (pdf->error != EOK || len == 0)
		return;
	/* Classic PDF cross-reference entries have ten decimal offset digits. */
	if (len > UINT64_C(9999999999) - pdf->pos) {
		fail(pdf, ELIMIT);
		return;
	}
	if (fwrite(data, 1, len, pdf->out) != len) {
		fail(pdf, EIO);
		return;
	}
	pdf->pos += len;
}

static void emit(vgfx_pdf_t *pdf, bool page, const char *fmt, ...)
{
	if (pdf->error != EOK)
		return;
	char small[256];
	va_list args;
	va_start(args, fmt);
	int n = vsnprintf(small, sizeof(small), fmt, args);
	va_end(args);
	if (n < 0 || (size_t)n >= sizeof(small)) {
		fail(pdf, ELIMIT);
		return;
	}
	if (!page) {
		output(pdf, small, (size_t)n);
		return;
	}
	buffer_t *b = &pdf->content;
	if ((size_t)n > SIZE_MAX - b->len) {
		fail(pdf, ELIMIT);
		return;
	}
	errno_t rc = grow((void **)&b->data, &b->cap, b->len + n, 1);
	if (rc != EOK) {
		fail(pdf, rc);
		return;
	}
	memcpy(b->data + b->len, small, n);
	b->len += n;
}

/* Format fixed-point numbers without floating point or locale dependency. */
static void number(vgfx_pdf_t *pdf, bool page, int64_t value)
{
	uint64_t magnitude = value < 0 ? (uint64_t)(-value) : (uint64_t)value;
	uint64_t fraction = ((magnitude & 65535) * 100000 + 32768) / 65536;
	emit(pdf, page, "%s%" PRIu64 ".%05" PRIu64 " ", value < 0 ? "-" : "",
	    magnitude >> 16, fraction);
}

static size_t reserve(vgfx_pdf_t *pdf)
{
	if (pdf->error != EOK)
		return 0;
	errno_t rc = grow((void **)&pdf->offsets, &pdf->object_cap,
	    pdf->nobjects + 2, sizeof(uint64_t));
	if (rc != EOK) {
		fail(pdf, rc);
		return 0;
	}
	pdf->offsets[++pdf->nobjects] = 0;
	return pdf->nobjects;
}

static void object(vgfx_pdf_t *pdf, size_t id)
{
	if (pdf->error != EOK)
		return;
	if (!id || id > pdf->nobjects || pdf->offsets[id] != 0) {
		fail(pdf, EINVAL);
		return;
	}
	pdf->offsets[id] = pdf->pos;
	emit(pdf, false, "%zu 0 obj\n", id);
}

static void endobj(vgfx_pdf_t *pdf)
{
	emit(pdf, false, "\nendobj\n");
}

static void path(vgfx_pdf_t *pdf, const vgfx_path_t *p)
{
	vgfx_path_iter_t iterator;
	vgfx_verb_t verb;
	const vgfx_point_t *points;
	vgfx_path_first(p, &iterator);
	while (vgfx_path_next(&iterator, &verb, &points)) {
		unsigned n = verb == vgfx_curve_to ? 3 : verb == vgfx_close ? 0 : 1;
		for (unsigned i = 0; i < n; ++i) {
			number(pdf, true, points[i].x);
			number(pdf, true, points[i].y);
		}
		emit(pdf, true, "%s\n", verb == vgfx_move_to ? "m" :
		    verb == vgfx_line_to ? "l" : verb == vgfx_curve_to ? "c" : "h");
	}
}

static void matrix(vgfx_pdf_t *pdf, const vgfx_matrix_t *m)
{
	number(pdf, true, m->a); number(pdf, true, m->b);
	number(pdf, true, m->c); number(pdf, true, m->d);
	number(pdf, true, m->e); number(pdf, true, m->f);
	emit(pdf, true, "cm\n");
}

static void opacity(vgfx_pdf_t *pdf, vgfx_fix_t alpha, unsigned component)
{
	unsigned a = (unsigned)(((int64_t)alpha * component + 32768) / 65536);
	if (a == 255)
		return;
	if (!pdf->alpha[a]) {
		size_t id = reserve(pdf);
		pdf->alpha[a] = id;
		object(pdf, id);
		emit(pdf, false, "<< /Type /ExtGState /ca ");
		number(pdf, false, VGFX_FRAC(a, 255));
		emit(pdf, false, "/CA ");
		number(pdf, false, VGFX_FRAC(a, 255));
		emit(pdf, false, ">>");
		endobj(pdf);
	}
	emit(pdf, true, "/A%u gs\n", a);
}

static void color(vgfx_pdf_t *pdf, vgfx_color_t c, bool stroke)
{
	number(pdf, true, VGFX_FRAC((c >> 16) & 255, 255));
	number(pdf, true, VGFX_FRAC((c >> 8) & 255, 255));
	number(pdf, true, VGFX_FRAC(c & 255, 255));
	emit(pdf, true, stroke ? "RG\n" : "rg\n");
}

/* Clip paths are already transformed into device coordinates by libvgfx.
 * Their intersection is independent of order. Clip before applying the CTM. */
static void begin_draw(vgfx_pdf_t *pdf, const vgfx_state_t *state)
{
	emit(pdf, true, "q\n");
	for (const vgfx_clip_t *c = state->clip; c; c = c->parent) {
		if (vgfx_path_is_empty(c->path))
			emit(pdf, true, "0 0 0 0 re\n");
		else
			path(pdf, c->path);
		emit(pdf, true, c->rule == vgfx_fill_even_odd ? "W* n\n" : "W n\n");
	}
	matrix(pdf, &state->ctm);
}

static errno_t supported(vgfx_pdf_t *pdf, const vgfx_state_t *state,
    const vgfx_paint_t *paint)
{
	if (pdf->error != EOK)
		return pdf->error;
	if (state->op != vgfx_op_over || (paint && paint->kind != vgfx_paint_solid))
		return fail(pdf, ENOTSUP);
	return EOK;
}

static errno_t pdf_fill(void *arg, const vgfx_state_t *state,
    const vgfx_path_t *p, vgfx_fill_rule_t rule)
{
	vgfx_pdf_t *pdf = arg;
	if (supported(pdf, state, &state->fill) != EOK)
		return pdf->error;
	if (vgfx_path_is_empty(p))
		return EOK;
	begin_draw(pdf, state);
	opacity(pdf, state->alpha, state->fill.color >> 24);
	color(pdf, state->fill.color, false);
	path(pdf, p);
	emit(pdf, true, rule == vgfx_fill_even_odd ? "f*\nQ\n" : "f\nQ\n");
	return pdf->error;
}

static errno_t pdf_stroke(void *arg, const vgfx_state_t *state,
    const vgfx_path_t *p)
{
	vgfx_pdf_t *pdf = arg;
	if (supported(pdf, state, &state->stroke) != EOK)
		return pdf->error;
	if (vgfx_path_is_empty(p) || state->style.width == 0)
		return EOK;
	begin_draw(pdf, state);
	opacity(pdf, state->alpha, state->stroke.color >> 24);
	color(pdf, state->stroke.color, true);
	const vgfx_stroke_style_t *s = &state->style;
	number(pdf, true, s->width);
	emit(pdf, true, "w\n%d J\n%d j\n", (int)s->cap, (int)s->join);
	number(pdf, true, s->miter_limit);
	emit(pdf, true, "M\n[");
	for (size_t i = 0; i < s->ndash; ++i)
		number(pdf, true, s->dash[i]);
	emit(pdf, true, "] ");
	number(pdf, true, s->dash_phase);
	emit(pdf, true, "d\n");
	path(pdf, p);
	emit(pdf, true, "S\nQ\n");
	return pdf->error;
}

/* Pixel data is written row by row to a PDF image XObject. The existing
 * bitmap backend supplies premultiplied ARGB; PDF expects straight RGB. */
static unsigned char unpremultiply(unsigned component, unsigned alpha)
{
	if (!alpha)
		return 0;
	unsigned c = (component * 255 + alpha / 2) / alpha;
	return c > 255 ? 255 : c;
}

static void image_stream(vgfx_pdf_t *pdf, size_t id, const vgfx_image_t *img,
    bool mask, size_t mask_id)
{
	unsigned channels = mask ? 1 : 3;
	uint64_t len = (uint64_t)img->width * img->height * channels;
	object(pdf, id);
	emit(pdf, false, "<< /Type /XObject /Subtype /Image /Width %d /Height %d "
	    "/ColorSpace /Device%s /BitsPerComponent 8 /Length %" PRIu64 " ",
	    img->width, img->height, mask ? "Gray" : "RGB", len);
	if (mask_id)
		emit(pdf, false, "/SMask %zu 0 R ", mask_id);
	emit(pdf, false, ">>\nstream\n");
	unsigned char chunk[768];
	size_t used = 0;
	for (int y = 0; y < img->height && pdf->error == EOK; ++y) {
		const uint32_t *row = img->pixels + (size_t)y * img->stride;
		for (int x = 0; x < img->width; ++x) {
			uint32_t p = row[x];
			unsigned a = p >> 24;
			if (mask) {
				chunk[used++] = a;
			} else {
				chunk[used++] = unpremultiply((p >> 16) & 255, a);
				chunk[used++] = unpremultiply((p >> 8) & 255, a);
				chunk[used++] = unpremultiply(p & 255, a);
			}
			if (used == sizeof(chunk)) {
				output(pdf, chunk, used);
				used = 0;
			}
		}
	}
	output(pdf, chunk, used);
	emit(pdf, false, "\nendstream");
	endobj(pdf);
}

static errno_t pdf_image(void *arg, const vgfx_state_t *state,
    const vgfx_image_t *img, const vgfx_rect_t *rect)
{
	vgfx_pdf_t *pdf = arg;
	if (supported(pdf, state, NULL) != EOK)
		return pdf->error;
	if (!img->pixels || (size_t)img->stride > SIZE_MAX / sizeof(uint32_t) /
	    (size_t)img->height)
		return fail(pdf, EINVAL);
	errno_t rc = grow((void **)&pdf->images, &pdf->image_cap,
	    pdf->nimages + 1, sizeof(size_t));
	if (rc != EOK)
		return fail(pdf, rc);
	bool transparent = false;
	for (int y = 0; y < img->height && !transparent; ++y)
		for (int x = 0; x < img->width; ++x)
			if ((img->pixels[(size_t)y * img->stride + x] >> 24) != 255) {
				transparent = true;
				break;
			}
	size_t id = reserve(pdf);
	size_t mask_id = transparent ? reserve(pdf) : 0;
	if (mask_id)
		image_stream(pdf, mask_id, img, true, 0);
	image_stream(pdf, id, img, false, mask_id);
	pdf->images[pdf->nimages++] = id;
	begin_draw(pdf, state);
	opacity(pdf, state->alpha, 255);
	/* PDF images run top-to-bottom inside a bottom-up unit square. */
	number(pdf, true, (int64_t)rect->p1.x - rect->p0.x);
	emit(pdf, true, "0 0 ");
	number(pdf, true, (int64_t)rect->p0.y - rect->p1.y);
	number(pdf, true, rect->p0.x);
	number(pdf, true, rect->p1.y);
	emit(pdf, true, "cm\n/I%zu Do\nQ\n", id);
	return pdf->error;
}

/* The SFNT is embedded without interpreting its tables. The already-loaded
 * font supplies glyph IDs and metrics, keeping layout in the font engine. */
errno_t vgfx_pdf_embed_font(vgfx_pdf_t *pdf, FILE *file,
    const vgfx_pdf_font_info_t *info, vgfx_pdf_font_t **result)
{
	if (!pdf || !file || file == pdf->out || !info || !info->name ||
	    !result || pdf->finished)
		return EINVAL;
	if (pdf->error != EOK)
		return pdf->error;
	size_t namelen = str_size(info->name);
	if (!namelen || namelen >= sizeof(((vgfx_pdf_font_t *)0)->name))
		return EINVAL;
	for (size_t i = 0; i < namelen; ++i) {
		char c = info->name[i];
		if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
		    (c >= '0' && c <= '9') || c == '-'))
			return EINVAL;
	}
	if (fseek(file, 0, SEEK_END) != 0)
		return EIO;
	long len = ftell(file);
	if (len < 12 || fseek(file, 0, SEEK_SET) != 0)
		return EINVAL;
	unsigned char signature[4];
	if (fread(signature, 1, 4, file) != 4)
		return EIO;
	if (memcmp(signature, "\x00\x01\x00\x00", 4) != 0 ||
	    fseek(file, 0, SEEK_SET) != 0)
		return ENOTSUP;
	vgfx_pdf_font_t *font = calloc(1, sizeof(*font));
	if (!font)
		return fail(pdf, ENOMEM);
	memcpy(font->name, info->name, namelen + 1);
	font->pdf = pdf;
	font->next = pdf->fonts;
	pdf->fonts = font;
	font->id = reserve(pdf);
	font->descendant = reserve(pdf);
	font->descriptor = reserve(pdf);
	font->cmap = reserve(pdf);
	font->gidmap = reserve(pdf);
	size_t file_id = reserve(pdf);
	object(pdf, file_id);
	emit(pdf, false, "<< /Length %ld /Length1 %ld >>\nstream\n", len, len);
	unsigned char buf[4096];
	long left = len;
	while (left > 0 && pdf->error == EOK) {
		size_t count = left > (long)sizeof(buf) ? sizeof(buf) : (size_t)left;
		if (fread(buf, 1, count, file) != count) {
			fail(pdf, EIO);
			break;
		}
		output(pdf, buf, count);
		left -= count;
	}
	emit(pdf, false, "\nendstream");
	endobj(pdf);
	object(pdf, font->descriptor);
	emit(pdf, false, "<< /Type /FontDescriptor /FontName /%s /Flags 32 ",
	    font->name);
	emit(pdf, false, "/FontBBox [%d %d %d %d] /ItalicAngle 0 /Ascent %d "
	    "/Descent %d /CapHeight %d /StemV 80 /FontFile2 %zu 0 R >>",
	    info->bbox[0], info->bbox[1], info->bbox[2], info->bbox[3],
	    info->ascent, info->descent, info->ascent, file_id);
	endobj(pdf);
	if (pdf->error == EOK)
		*result = font;
	return pdf->error;
}

static unsigned glyph_cid(vgfx_pdf_t *pdf, vgfx_pdf_font_t *font,
    const vgfx_pdf_glyph_t *g)
{
	for (size_t i = 0; i < font->nglyphs; ++i) {
		const vgfx_pdf_glyph_t *old = &font->glyphs[i];
		if (old->unicode == g->unicode && old->glyph == g->glyph &&
		    old->width == g->width)
			return (unsigned)i + 1;
	}
	if (font->nglyphs == 65535) {
		fail(pdf, ELIMIT);
		return 0;
	}
	errno_t rc = grow((void **)&font->glyphs, &font->cap, font->nglyphs + 1,
	    sizeof(*g));
	if (rc != EOK) {
		fail(pdf, rc);
		return 0;
	}
	font->glyphs[font->nglyphs++] = *g;
	return (unsigned)font->nglyphs;
}

errno_t vgfx_pdf_draw_glyphs(vgfx_pdf_t *pdf, vgfx_pdf_font_t *font,
    vgfx_fix_t x, vgfx_fix_t y, vgfx_fix_t size,
    const vgfx_pdf_glyph_t *glyphs, size_t count)
{
	if (!pdf || !font || font->pdf != pdf || !pdf->context || size <= 0 ||
	    (!glyphs && count))
		return EINVAL;
	const vgfx_state_t *state = vgfx_context_get_state(pdf->context);
	if (supported(pdf, state, &state->fill) != EOK)
		return pdf->error;
	for (size_t i = 0; i < count; ++i) {
		uint32_t u = glyphs[i].unicode;
		if (!glyphs[i].glyph || u > 0x10ffff || (u >= 0xd800 && u <= 0xdfff))
			return fail(pdf, ENOTSUP);
	}
	begin_draw(pdf, state);
	opacity(pdf, state->alpha, state->fill.color >> 24);
	color(pdf, state->fill.color, false);
	emit(pdf, true, "BT /F%zu ", font->id);
	number(pdf, true, size);
	emit(pdf, true, "Tf 1 0 0 -1 ");
	number(pdf, true, x);
	number(pdf, true, y);
	emit(pdf, true, "Tm <");
	for (size_t i = 0; i < count; ++i) {
		/* Bound PDF string length; successive Tj operators retain position. */
		if (i && i % 2048 == 0)
			emit(pdf, true, "> Tj <");
		emit(pdf, true, "%04X", glyph_cid(pdf, font, &glyphs[i]));
	}
	emit(pdf, true, "> Tj ET\nQ\n");
	return pdf->error;
}

static void finish_font(vgfx_pdf_t *pdf, vgfx_pdf_font_t *font)
{
	object(pdf, font->id);
	emit(pdf, false, "<< /Type /Font /Subtype /Type0 /BaseFont /%s "
	    "/Encoding /Identity-H /DescendantFonts [%zu 0 R] /ToUnicode %zu 0 R >>",
	    font->name, font->descendant, font->cmap);
	endobj(pdf);
	object(pdf, font->descendant);
	emit(pdf, false, "<< /Type /Font /Subtype /CIDFontType2 /BaseFont /%s ",
	    font->name);
	emit(pdf, false, "/CIDSystemInfo << /Registry (Adobe) /Ordering (Identity) "
	    "/Supplement 0 >> /FontDescriptor %zu 0 R /CIDToGIDMap %zu 0 R /DW 1000 ",
	    font->descriptor, font->gidmap);
	if (font->nglyphs) {
		emit(pdf, false, "/W [1 [");
		for (size_t i = 0; i < font->nglyphs; ++i)
			emit(pdf, false, "%u ", (unsigned)font->glyphs[i].width);
		emit(pdf, false, "]] ");
	}
	emit(pdf, false, ">>");
	endobj(pdf);
	object(pdf, font->gidmap);
	emit(pdf, false, "<< /Length %zu >>\nstream\n", (font->nglyphs + 1) * 2);
	const unsigned char zero[2] = {0, 0};
	output(pdf, zero, 2);
	for (size_t i = 0; i < font->nglyphs; ++i) {
		uint16_t gid = font->glyphs[i].glyph;
		unsigned char bytes[2] = { gid >> 8, gid & 255 };
		output(pdf, bytes, 2);
	}
	emit(pdf, false, "\nendstream");
	endobj(pdf);
	/* An indirect length keeps the CMap streaming and bounded in memory. */
	size_t length_id = reserve(pdf);
	object(pdf, font->cmap);
	emit(pdf, false, "<< /Length %zu 0 R >>\nstream\n", length_id);
	uint64_t start = pdf->pos;
	emit(pdf, false, "/CIDInit /ProcSet findresource begin\n12 dict begin\n"
	    "begincmap\n/CIDSystemInfo << /Registry (Adobe) /Ordering (UCS) "
	    "/Supplement 0 >> def\n/CMapName /HelenOS-UCS def\n/CMapType 2 def\n"
	    "1 begincodespacerange\n<0000> <FFFF>\nendcodespacerange\n");
	for (size_t i = 0; i < font->nglyphs; ) {
		size_t count = font->nglyphs - i;
		if (count > 100)
			count = 100;
		emit(pdf, false, "%zu beginbfchar\n", count);
		for (size_t j = 0; j < count; ++j, ++i) {
			uint32_t u = font->glyphs[i].unicode;
			emit(pdf, false, "<%04X> <", (unsigned)i + 1);
			if (u <= 0xffff)
				emit(pdf, false, "%04X", (unsigned)u);
			else {
				u -= 0x10000;
				emit(pdf, false, "%04X%04X", (unsigned)(0xd800 + (u >> 10)),
				    (unsigned)(0xdc00 + (u & 1023)));
			}
			emit(pdf, false, ">\n");
		}
		emit(pdf, false, "endbfchar\n");
	}
	emit(pdf, false, "endcmap\nCMapName currentdict /CMap defineresource pop\nend\nend\n");
	uint64_t len = pdf->pos - start;
	emit(pdf, false, "\nendstream");
	endobj(pdf);
	object(pdf, length_id);
	emit(pdf, false, "%" PRIu64, len);
	endobj(pdf);
}

static const vgfx_backend_ops_t ops = {
	.fill = pdf_fill,
	.stroke = pdf_stroke,
	.image = pdf_image
};

errno_t vgfx_pdf_paper_size(vgfx_paper_t paper, bool landscape,
    vgfx_fix_t *w, vgfx_fix_t *h)
{
	if (!w || !h)
		return EINVAL;
	vgfx_fix_t width, height;
	switch (paper) {
	case vgfx_paper_a4: width = VGFX_FRAC(210 * 720, 254);
		height = VGFX_FRAC(297 * 720, 254); break;
	case vgfx_paper_a3: width = VGFX_FRAC(297 * 720, 254);
		height = VGFX_FRAC(420 * 720, 254); break;
	case vgfx_paper_letter: width = VGFX_FIX(612); height = VGFX_FIX(792); break;
	default: return EINVAL;
	}
	*w = landscape ? height : width;
	*h = landscape ? width : height;
	return EOK;
}

errno_t vgfx_pdf_create(FILE *out, const char *title, vgfx_pdf_t **result)
{
	if (!out || !result)
		return EINVAL;
	*result = NULL;
	/* Metadata is currently ASCII; reject non-ASCII rather than corrupt it. */
	if (title) {
		for (const unsigned char *p = (const unsigned char *)title; *p; ++p)
			if (*p >= 128)
				return ENOTSUP;
	}
	vgfx_pdf_t *pdf = calloc(1, sizeof(*pdf));
	if (!pdf)
		return ENOMEM;
	pdf->out = out;
	pdf->error = EOK;
	for (unsigned i = 1; i < first_id; ++i)
		reserve(pdf);
	emit(pdf, false, "%%PDF-1.4\n%%\342\343\317\323\n");
	object(pdf, info_id);
	emit(pdf, false, "<< /Producer (HelenOS libvgfx) /Title <");
	if (title) {
		for (const unsigned char *p = (const unsigned char *)title; *p; ++p)
			emit(pdf, false, "%02X", (unsigned)*p);
	}
	emit(pdf, false, "> >>");
	endobj(pdf);
	if (pdf->error != EOK) {
		errno_t rc = pdf->error;
		vgfx_pdf_destroy(pdf);
		return rc;
	}
	*result = pdf;
	return EOK;
}

errno_t vgfx_pdf_begin_page(vgfx_pdf_t *pdf, vgfx_fix_t w, vgfx_fix_t h,
    vgfx_context_t **ctx)
{
	if (!pdf || !ctx || pdf->finished || pdf->context || w <= 0 || h <= 0 ||
	    !vgfx_coord_valid(w) || !vgfx_coord_valid(h))
		return EINVAL;
	if (pdf->error != EOK)
		return pdf->error;
	errno_t rc = vgfx_context_create(&ops, pdf, NULL, &pdf->context);
	if (rc != EOK)
		return fail(pdf, rc);
	pdf->width = w;
	pdf->height = h;
	pdf->content.len = 0;
	emit(pdf, true, "q\n1 0 0 -1 0 ");
	number(pdf, true, h);
	emit(pdf, true, "cm\n");
	if (pdf->error == EOK)
		*ctx = pdf->context;
	return pdf->error;
}

errno_t vgfx_pdf_end_page(vgfx_pdf_t *pdf)
{
	if (!pdf || !pdf->context || pdf->finished)
		return EINVAL;
	vgfx_context_destroy(pdf->context);
	pdf->context = NULL;
	if (pdf->error != EOK)
		return pdf->error;
	emit(pdf, true, "Q\n");
	errno_t rc = grow((void **)&pdf->pages, &pdf->page_cap, pdf->npages + 1,
	    sizeof(size_t));
	if (rc != EOK)
		return fail(pdf, rc);
	size_t content = reserve(pdf), page = reserve(pdf);
	object(pdf, content);
	emit(pdf, false, "<< /Length %zu >>\nstream\n", pdf->content.len);
	output(pdf, pdf->content.data, pdf->content.len);
	emit(pdf, false, "\nendstream");
	endobj(pdf);
	object(pdf, page);
	emit(pdf, false, "<< /Type /Page /Parent %d 0 R /Resources %d 0 R "
	    "/Contents %zu 0 R /MediaBox [0 0 ", pages_id, resources_id, content);
	number(pdf, false, pdf->width);
	number(pdf, false, pdf->height);
	emit(pdf, false, "] >>");
	endobj(pdf);
	pdf->pages[pdf->npages++] = page;
	return pdf->error;
}

errno_t vgfx_pdf_finish(vgfx_pdf_t *pdf)
{
	if (!pdf || pdf->finished || pdf->context)
		return EINVAL;
	if (pdf->error != EOK)
		return pdf->error;
	if (!pdf->npages)
		return EINVAL;
	object(pdf, catalog_id);
	emit(pdf, false, "<< /Type /Catalog /Pages %d 0 R >>", pages_id);
	endobj(pdf);
	object(pdf, pages_id);
	emit(pdf, false, "<< /Type /Pages /Count %zu /Kids [", pdf->npages);
	for (size_t i = 0; i < pdf->npages; ++i)
		emit(pdf, false, "%zu 0 R ", pdf->pages[i]);
	emit(pdf, false, "] >>");
	endobj(pdf);
	for (vgfx_pdf_font_t *font = pdf->fonts; font; font = font->next)
		finish_font(pdf, font);
	object(pdf, resources_id);
	emit(pdf, false, "<< /Font << ");
	for (vgfx_pdf_font_t *font = pdf->fonts; font; font = font->next)
		emit(pdf, false, "/F%zu %zu 0 R ", font->id, font->id);
	emit(pdf, false, ">> /ExtGState << ");
	for (unsigned i = 0; i < 256; ++i)
		if (pdf->alpha[i])
			emit(pdf, false, "/A%u %zu 0 R ", i, pdf->alpha[i]);
	emit(pdf, false, ">> /XObject << ");
	for (size_t i = 0; i < pdf->nimages; ++i)
		emit(pdf, false, "/I%zu %zu 0 R ", pdf->images[i], pdf->images[i]);
	emit(pdf, false, ">> >>");
	endobj(pdf);
	uint64_t xref = pdf->pos;
	emit(pdf, false, "xref\n0 %zu\n0000000000 65535 f \n", pdf->nobjects + 1);
	for (size_t i = 1; i <= pdf->nobjects && pdf->error == EOK; ++i) {
		if (!pdf->offsets[i])
			return fail(pdf, EIO);
		emit(pdf, false, "%010" PRIu64 " 00000 n \n", pdf->offsets[i]);
	}
	emit(pdf, false, "trailer\n<< /Size %zu /Root %d 0 R /Info %d 0 R >>\n"
	    "startxref\n%" PRIu64 "\n%%%%EOF\n", pdf->nobjects + 1, catalog_id,
	    info_id, xref);
	if (fflush(pdf->out) != 0)
		fail(pdf, EIO);
	pdf->finished = true;
	return pdf->error;
}

void vgfx_pdf_destroy(vgfx_pdf_t *pdf)
{
	if (!pdf)
		return;
	vgfx_context_destroy(pdf->context);
	while (pdf->fonts) {
		vgfx_pdf_font_t *font = pdf->fonts;
		pdf->fonts = font->next;
		free(font->glyphs);
		free(font);
	}
	free(pdf->offsets);
	free(pdf->pages);
	free(pdf->images);
	free(pdf->content.data);
	free(pdf);
}
