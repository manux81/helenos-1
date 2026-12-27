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
#include <flate.h>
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
#include <vgfx/font.h>
#include <vgfx/matrix.h>
#include <vgfx/path.h>
#include <vgfx/pdf.h>
#include <vgfx/stroke.h>
#include "../private/context.h"
#include "../private/sfnt.h"

/* The catalog, page tree and shared resources use reserved object IDs. */
enum { catalog_id = 1, pages_id, resources_id, info_id, first_id };

typedef struct {
	char *data;
	size_t len, cap;
} buffer_t;

/** Font used by the document */
typedef struct vgfx_pdf_font {
	struct vgfx_pdf_font *next;
	vgfx_font_t *font;
	char name[80];
	size_t id, descendant, descriptor, cmap, gidmap, file;
	vgfx_glyph_t *glyphs;
	size_t nglyphs, cap;
} vgfx_pdf_font_t;

/** Image that is already in the document */
typedef struct {
	size_t id;
	int width, height;
	uint64_t hash;
} pdf_image_t;

struct vgfx_pdf {
	FILE *out;
	errno_t error;
	bool finished;
	uint64_t pos;
	uint64_t *offsets;
	size_t nobjects, object_cap;
	size_t *pages, npages, page_cap;
	pdf_image_t *images;
	size_t nimages, image_cap;
	size_t *shadings, nshadings, shading_cap;
	size_t alpha[256];
	vgfx_pdf_font_t *fonts;
	vgfx_context_t *context;
	vgfx_fix_t width, height;
	buffer_t content;
};

/* Names of operators from vgfx_op_multiply. */
static const char *blend_modes[] = {
	"Multiply", "Screen", "Overlay", "Darken", "Lighten", "ColorDodge",
	"ColorBurn", "HardLight", "SoftLight", "Difference", "Exclusion"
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
	if (state->op != vgfx_op_over)
		emit(pdf, true, "/B%d gs\n", state->op);
	matrix(pdf, &state->ctm);
}

static errno_t supported(vgfx_pdf_t *pdf, const vgfx_state_t *state,
    const vgfx_paint_t *paint)
{
	if (pdf->error != EOK)
		return pdf->error;
	if (state->op != vgfx_op_over && state->op < vgfx_op_multiply)
		return fail(pdf, ENOTSUP);
	/* Gradients can only be transparent as a whole */
	for (size_t i = 1; paint && paint->kind != vgfx_paint_solid &&
	    i < paint->nstops; ++i)
		if (paint->stops[i].color >> 24 != paint->stops[0].color >> 24)
			return fail(pdf, ENOTSUP);
	return EOK;
}

/* Colors of a gradient stop as an array for a shading function. */
static void stop_color(vgfx_pdf_t *pdf, const char *key, vgfx_color_t c)
{
	emit(pdf, false, "/%s [", key);
	for (int shift = 16; shift >= 0; shift -= 8)
		number(pdf, false, VGFX_FRAC((c >> shift) & 255, 255));
	emit(pdf, false, "] ");
}

/* Write gradient as a native shading, colors between stops are computed by
 * the reader. */
static size_t shading(vgfx_pdf_t *pdf, const vgfx_paint_t *paint)
{
	vgfx_stop_t stops[vgfx_stops_max + 2];
	size_t n = 0;

	/* The function has to be defined from 0 to 1 */
	if (paint->stops[0].offset > 0)
		stops[n++] = (vgfx_stop_t) { 0, paint->stops[0].color };
	for (size_t i = 0; i < paint->nstops; ++i)
		stops[n++] = paint->stops[i];
	if (n == 1 || stops[n - 1].offset < vgfx_fix_one) {
		stops[n] = (vgfx_stop_t) { vgfx_fix_one, stops[n - 1].color };
		++n;
	}

	size_t id = reserve(pdf);
	errno_t rc = grow((void **)&pdf->shadings, &pdf->shading_cap,
	    pdf->nshadings + 1, sizeof(size_t));
	if (rc != EOK) {
		fail(pdf, rc);
		return 0;
	}
	pdf->shadings[pdf->nshadings++] = id;

	object(pdf, id);
	emit(pdf, false, "<< /ShadingType %d /ColorSpace /DeviceRGB "
	    "/Extend [true true] /Coords [",
	    paint->kind == vgfx_paint_linear ? 2 : 3);
	number(pdf, false, paint->p0.x);
	number(pdf, false, paint->p0.y);
	if (paint->kind == vgfx_paint_linear) {
		number(pdf, false, paint->p1.x);
		number(pdf, false, paint->p1.y);
	} else {
		emit(pdf, false, "0 ");
		number(pdf, false, paint->p0.x);
		number(pdf, false, paint->p0.y);
		number(pdf, false, paint->radius);
	}
	emit(pdf, false, "] /Function << /FunctionType 3 /Domain [0 1] "
	    "/Bounds [");
	for (size_t i = 1; i + 1 < n; ++i)
		number(pdf, false, stops[i].offset);
	emit(pdf, false, "] /Encode [");
	for (size_t i = 1; i < n; ++i)
		emit(pdf, false, "0 1 ");
	emit(pdf, false, "] /Functions [\n");
	for (size_t i = 1; i < n; ++i) {
		emit(pdf, false, "<< /FunctionType 2 /N 1 /Domain [0 1] ");
		stop_color(pdf, "C0", stops[i - 1].color);
		stop_color(pdf, "C1", stops[i].color);
		emit(pdf, false, ">>\n");
	}
	emit(pdf, false, "] >> >>");
	endobj(pdf);
	return id;
}

/* Fill a path with a gradient. */
static errno_t fill_gradient(vgfx_pdf_t *pdf, const vgfx_state_t *state,
    const vgfx_paint_t *paint, const vgfx_path_t *p, vgfx_fill_rule_t rule)
{
	size_t id = shading(pdf, paint);

	begin_draw(pdf, state);
	opacity(pdf, state->alpha, paint->stops[0].color >> 24);
	path(pdf, p);
	emit(pdf, true, "%s n\n/S%zu sh\nQ\n", rule == vgfx_fill_even_odd ?
	    "W*" : "W", id);
	return pdf->error;
}

static errno_t pdf_fill(void *arg, const vgfx_state_t *state,
    const vgfx_path_t *p, vgfx_fill_rule_t rule)
{
	vgfx_pdf_t *pdf = arg;
	if (supported(pdf, state, &state->fill) != EOK)
		return pdf->error;
	if (vgfx_path_is_empty(p))
		return EOK;
	if (state->fill.kind != vgfx_paint_solid)
		return fill_gradient(pdf, state, &state->fill, p, rule);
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
	if (state->stroke.kind != vgfx_paint_solid) {
		vgfx_path_t *outline;
		errno_t rc = vgfx_path_create(&outline);
		if (rc != EOK)
			return fail(pdf, rc);
		rc = vgfx_stroke_to_path(p, &state->style, VGFX_FIX(8),
		    outline);
		if (rc == EOK)
			rc = fill_gradient(pdf, state, &state->stroke, outline,
			    vgfx_fill_nonzero);
		vgfx_path_destroy(outline);
		return rc == EOK ? EOK : fail(pdf, rc);
	}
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

/* Write compressed data, the dictionary is already opened. */
static void stream(vgfx_pdf_t *pdf, const void *data, size_t size)
{
	void *packed;
	size_t npacked;

	if (pdf->error != EOK)
		return;
	errno_t rc = flate_encode(data, size, true, &packed, &npacked);
	if (rc != EOK) {
		fail(pdf, rc);
		return;
	}
	emit(pdf, false, "/Filter /FlateDecode /Length %zu >>\nstream\n",
	    npacked);
	output(pdf, packed, npacked);
	emit(pdf, false, "\nendstream");
	free(packed);
}

static void image_stream(vgfx_pdf_t *pdf, size_t id, const vgfx_image_t *img,
    bool mask, size_t mask_id)
{
	unsigned channels = mask ? 1 : 3;
	size_t len = (size_t)img->width * img->height * channels;
	uint8_t *data = malloc(len);
	uint8_t *out = data;

	if (!data) {
		fail(pdf, ENOMEM);
		return;
	}
	for (int y = 0; y < img->height; ++y) {
		const uint32_t *row = img->pixels + (size_t)y * img->stride;
		for (int x = 0; x < img->width; ++x) {
			uint32_t p = row[x];
			unsigned a = p >> 24;
			if (mask) {
				*out++ = a;
			} else {
				*out++ = unpremultiply((p >> 16) & 255, a);
				*out++ = unpremultiply((p >> 8) & 255, a);
				*out++ = unpremultiply(p & 255, a);
			}
		}
	}
	object(pdf, id);
	emit(pdf, false, "<< /Type /XObject /Subtype /Image /Width %d /Height %d "
	    "/ColorSpace /Device%s /BitsPerComponent 8 ",
	    img->width, img->height, mask ? "Gray" : "RGB");
	if (mask_id)
		emit(pdf, false, "/SMask %zu 0 R ", mask_id);
	stream(pdf, data, len);
	endobj(pdf);
	free(data);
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
	    pdf->nimages + 1, sizeof(pdf_image_t));
	if (rc != EOK)
		return fail(pdf, rc);
	bool transparent = false;
	uint64_t hash = UINT64_C(14695981039346656037);
	for (int y = 0; y < img->height; ++y)
		for (int x = 0; x < img->width; ++x) {
			uint32_t pixel = img->pixels[(size_t)y * img->stride + x];
			transparent |= (pixel >> 24) != 255;
			hash = (hash ^ pixel) * UINT64_C(1099511628211);
		}
	/* A logo on every page is written only once. */
	size_t id = 0;
	for (size_t i = 0; i < pdf->nimages; ++i)
		if (pdf->images[i].hash == hash &&
		    pdf->images[i].width == img->width &&
		    pdf->images[i].height == img->height)
			id = pdf->images[i].id;
	if (!id) {
		id = reserve(pdf);
		size_t mask_id = transparent ? reserve(pdf) : 0;
		if (mask_id)
			image_stream(pdf, mask_id, img, true, 0);
		image_stream(pdf, id, img, false, mask_id);
		pdf->images[pdf->nimages++] = (pdf_image_t) { id, img->width,
		    img->height, hash };
	}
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

/* Find font in the document or add it. The file is written at the end, when
 * it is known which glyphs are needed. */
static vgfx_pdf_font_t *use_font(vgfx_pdf_t *pdf, vgfx_font_t *vfont)
{
	for (vgfx_pdf_font_t *font = pdf->fonts; font; font = font->next)
		if (font->font == vfont)
			return font;
	const char *name = vgfx_font_get_info(vfont)->name;
	size_t len = str_size(name);
	if (!len || len >= sizeof(((vgfx_pdf_font_t *)0)->name)) {
		fail(pdf, EINVAL);
		return NULL;
	}
	for (size_t i = 0; i < len; ++i) {
		char c = name[i];
		if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
		    (c >= '0' && c <= '9') || c == '-')) {
			fail(pdf, EINVAL);
			return NULL;
		}
	}
	vgfx_pdf_font_t *font = calloc(1, sizeof(*font));
	if (!font) {
		fail(pdf, ENOMEM);
		return NULL;
	}
	font->font = vgfx_font_ref(vfont);
	font->next = pdf->fonts;
	pdf->fonts = font;
	font->id = reserve(pdf);
	font->descendant = reserve(pdf);
	font->descriptor = reserve(pdf);
	font->cmap = reserve(pdf);
	font->gidmap = reserve(pdf);
	font->file = reserve(pdf);
	/* Six letters say that it is a subset */
	if (vgfx_font_get_info(vfont)->subset)
		snprintf(font->name, sizeof(font->name), "HEL%c%c%c+%s",
		    (int)('A' + font->id / 676 % 26), (int)('A' + font->id / 26 % 26),
		    (int)('A' + font->id % 26), name);
	else
		snprintf(font->name, sizeof(font->name), "%s", name);
	return font;
}

/* Embed file of a font, only with the used glyphs if the license allows it. */
static void embed_font(vgfx_pdf_t *pdf, vgfx_pdf_font_t *font)
{
	const vgfx_font_info_t *info = vgfx_font_get_info(font->font);
	FILE *file;
	errno_t rc = vgfx_font_open(font->font, &file);
	if (rc != EOK) {
		fail(pdf, rc);
		return;
	}
	long len = 0;
	uint8_t *data = NULL;
	if (fseek(file, 0, SEEK_END) == 0)
		len = ftell(file);
	if (len >= 12 && fseek(file, 0, SEEK_SET) == 0)
		data = malloc(len);
	if (data && fread(data, 1, len, file) != (size_t)len) {
		free(data);
		data = NULL;
	}
	fclose(file);
	if (!data) {
		fail(pdf, EIO);
		return;
	}
	size_t size = len;
	if (memcmp(data, "\x00\x01\x00\x00", 4) != 0) {
		fail(pdf, ENOTSUP);
	} else if (info->subset) {
		uint8_t *used = calloc(65536, 1);
		uint8_t *subset = NULL;
		rc = used ? EOK : ENOMEM;
		for (size_t i = 0; used && i < font->nglyphs; ++i)
			used[font->glyphs[i].glyph] = 1;
		if (rc == EOK)
			rc = vgfx_sfnt_subset(data, len, used, &subset, &size);
		free(used);
		if (rc != EOK) {
			fail(pdf, rc);
		} else {
			free(data);
			data = subset;
		}
	}
	object(pdf, font->file);
	emit(pdf, false, "<< /Length %zu /Length1 %zu >>\nstream\n", size, size);
	output(pdf, data, size);
	emit(pdf, false, "\nendstream");
	endobj(pdf);
	free(data);
	object(pdf, font->descriptor);
	emit(pdf, false, "<< /Type /FontDescriptor /FontName /%s /Flags 32 ",
	    font->name);
	emit(pdf, false, "/FontBBox [%d %d %d %d] /ItalicAngle 0 /Ascent %d "
	    "/Descent %d /CapHeight %d /StemV 80 /FontFile2 %zu 0 R >>",
	    info->bbox[0], info->bbox[1], info->bbox[2], info->bbox[3],
	    info->ascent, info->descent, info->ascent, font->file);
	endobj(pdf);
}

static unsigned glyph_cid(vgfx_pdf_t *pdf, vgfx_pdf_font_t *font,
    const vgfx_glyph_t *g)
{
	for (size_t i = 0; i < font->nglyphs; ++i) {
		const vgfx_glyph_t *old = &font->glyphs[i];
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

static errno_t pdf_glyphs(void *arg, const vgfx_state_t *state,
    const vgfx_run_t *run)
{
	vgfx_pdf_t *pdf = arg;
	const vgfx_glyph_t *glyphs = run->glyphs;
	/* Letters with gradients are drawn as paths */
	if (state->fill.kind != vgfx_paint_solid)
		return ENOTSUP;
	if (supported(pdf, state, &state->fill) != EOK)
		return pdf->error;
	vgfx_pdf_font_t *font = use_font(pdf, run->font);
	if (!font)
		return pdf->error;
	for (size_t i = 0; i < run->count; ++i) {
		uint32_t u = glyphs[i].unicode;
		if (!glyphs[i].glyph || u > 0x10ffff || (u >= 0xd800 && u <= 0xdfff))
			return fail(pdf, EINVAL);
	}
	begin_draw(pdf, state);
	opacity(pdf, state->alpha, state->fill.color >> 24);
	color(pdf, state->fill.color, false);
	emit(pdf, true, "BT /F%zu ", font->id);
	number(pdf, true, run->size);
	emit(pdf, true, "Tf 1 0 0 -1 ");
	number(pdf, true, run->pos.x);
	number(pdf, true, run->pos.y);
	emit(pdf, true, "Tm <");
	for (size_t i = 0; i < run->count; ++i) {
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
	embed_font(pdf, font);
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
	.image = pdf_image,
	.glyphs = pdf_glyphs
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
	case vgfx_paper_a5: width = VGFX_FRAC(148 * 720, 254);
		height = VGFX_FRAC(210 * 720, 254); break;
	case vgfx_paper_legal: width = VGFX_FIX(612); height = VGFX_FIX(1008); break;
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
	vgfx_pdf_t *pdf = calloc(1, sizeof(*pdf));
	if (!pdf)
		return ENOMEM;
	pdf->out = out;
	pdf->error = EOK;
	for (unsigned i = 1; i < first_id; ++i)
		reserve(pdf);
	emit(pdf, false, "%%PDF-1.4\n%%\342\343\317\323\n");
	object(pdf, info_id);
	emit(pdf, false, "<< /Producer (HelenOS libvgfx) /Title <FEFF");
	size_t off = 0;
	char32_t c;
	while (title && (c = str_decode(title, &off, STR_NO_LIMIT)) != 0) {
		if (c > 0xffff) {
			c -= 0x10000;
			emit(pdf, false, "%04X", (unsigned)(0xd800 + (c >> 10)));
			c = 0xdc00 + (c & 1023);
		}
		emit(pdf, false, "%04X", (unsigned)c);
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
	emit(pdf, false, "<< ");
	stream(pdf, pdf->content.data, pdf->content.len);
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
	for (unsigned i = 0; i < sizeof(blend_modes) / sizeof(blend_modes[0]);
	    ++i)
		emit(pdf, false, "/B%u << /BM /%s >> ", vgfx_op_multiply + i,
		    blend_modes[i]);
	emit(pdf, false, ">> /XObject << ");
	for (size_t i = 0; i < pdf->nimages; ++i)
		emit(pdf, false, "/I%zu %zu 0 R ", pdf->images[i].id,
		    pdf->images[i].id);
	emit(pdf, false, ">> /Shading << ");
	for (size_t i = 0; i < pdf->nshadings; ++i)
		emit(pdf, false, "/S%zu %zu 0 R ", pdf->shadings[i],
		    pdf->shadings[i]);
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
		vgfx_font_unref(font->font);
		free(font->glyphs);
		free(font);
	}
	free(pdf->offsets);
	free(pdf->pages);
	free(pdf->images);
	free(pdf->shadings);
	free(pdf->content.data);
	free(pdf);
}
