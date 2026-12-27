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
 * @file Writing of documents made of pages of other ones
 *
 * Everything that the pages need is copied as it is, therefore nothing is lost
 * and no text or picture is encoded again.
 */

#include <inttypes.h>
#include <math.h>
#include <mem.h>
#include <pdf/pdf.h>
#include <doc/doc.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <str.h>
#include <vgfx/context.h>
#include <vgfx/fix.h>
#include <vgfx/font.h>
#include <vgfx/path.h>
#include <vgfx/stroke.h>
#include "../private/font.h"
#include "../private/names.h"
#include "../private/object.h"

enum {
	max_level = 64
};

/** Objects of one of the original documents */
typedef struct {
	pdf_doc_t *doc;
	/** New numbers of objects or zero */
	uint32_t *map;
} source_t;

/** Object that has to be written */
typedef struct {
	source_t *source;
	uint32_t id;
	uint32_t new_id;
} pending_t;

typedef struct {
	FILE *f;
	uint64_t pos;
	errno_t rc;
	/** Positions of written objects */
	uint64_t *offsets;
	uint32_t count;
	uint32_t alloc;
	source_t *sources;
	size_t nsources;
	pending_t *queue;
	size_t nqueue;
	size_t aqueue;
} writer_t;

static void put_data(writer_t *wr, const void *data, size_t size)
{
	if (wr->rc != EOK)
		return;
	if (fwrite(data, 1, size, wr->f) != size)
		wr->rc = EIO;
	wr->pos += size;
}

static void put_str(writer_t *wr, const char *str)
{
	put_data(wr, str, str_size(str));
}

static void put_int(writer_t *wr, int64_t value)
{
	char text[32];

	snprintf(text, sizeof(text), "%" PRId64, value);
	put_str(wr, text);
}

/** Write number with a space after it. */
static void put_num(writer_t *wr, double value)
{
	char text[48];
	int64_t v = floor(fabs(value) * 100000 + 0.5);

	if (v % 100000 == 0) {
		snprintf(text, sizeof(text), "%s%" PRId64 " ",
		    value < 0 && v != 0 ? "-" : "", v / 100000);
	} else {
		snprintf(text, sizeof(text), "%s%" PRId64 ".%05" PRId64 " ",
		    value < 0 ? "-" : "", v / 100000, v % 100000);
	}
	put_str(wr, text);
}

static uint32_t new_id(writer_t *wr)
{
	if (wr->count + 1 >= wr->alloc) {
		uint32_t alloc = wr->alloc * 2 + 256;
		uint64_t *offsets = realloc(wr->offsets, alloc *
		    sizeof(uint64_t));

		if (offsets == NULL) {
			wr->rc = ENOMEM;
			return 0;
		}
		memset(offsets + wr->alloc, 0, (alloc - wr->alloc) *
		    sizeof(uint64_t));
		wr->offsets = offsets;
		wr->alloc = alloc;
	}
	return ++wr->count;
}

static void begin_object(writer_t *wr, uint32_t id)
{
	if (id < wr->alloc)
		wr->offsets[id] = wr->pos;
	put_int(wr, id);
	put_str(wr, " 0 obj\n");
}

/** Get new number of an object, it will be written later. */
static uint32_t refer(writer_t *wr, source_t *source, uint32_t id)
{
	uint32_t *entry;
	obj_t *obj;

	if (id >= source->doc->nxref)
		return 0;
	entry = &source->map[id];
	if (*entry != 0)
		return *entry;
	/* Pages that are not in the new document would take the others too */
	obj = obj_load(source->doc, id);
	if (obj->type == obj_null)
		return 0;
	if (is_dict(obj)) {
		obj_t *type = dict_get(source->doc, obj, "Type");

		if (is_name(type, "Page") || is_name(type, "Pages") ||
		    is_name(type, "Catalog"))
			return 0;
	}
	if (wr->nqueue == wr->aqueue) {
		size_t alloc = wr->aqueue * 2 + 64;
		pending_t *queue = realloc(wr->queue, alloc *
		    sizeof(pending_t));

		if (queue == NULL) {
			wr->rc = ENOMEM;
			return 0;
		}
		wr->queue = queue;
		wr->aqueue = alloc;
	}
	*entry = new_id(wr);
	wr->queue[wr->nqueue++] = (pending_t) { source, id, *entry };
	return *entry;
}

static void put_name(writer_t *wr, const char *name)
{
	put_str(wr, "/");
	for (const uint8_t *p = (const uint8_t *) name; *p != '\0'; p++) {
		char text[4];

		if (*p > ' ' && *p < 127 && str_chr("()<>[]{}/%#", *p) ==
		    NULL) {
			put_data(wr, p, 1);
		} else {
			snprintf(text, sizeof(text), "#%02X", *p);
			put_str(wr, text);
		}
	}
}

static void put_string(writer_t *wr, const void *data, size_t size)
{
	const uint8_t *p = data;

	put_str(wr, "(");
	for (size_t i = 0; i < size; i++) {
		char text[8];

		if (p[i] == '(' || p[i] == ')' || p[i] == '\\')
			put_str(wr, "\\");
		if (p[i] < ' ' || p[i] > 126) {
			snprintf(text, sizeof(text), "\\%03o", p[i]);
			put_str(wr, text);
		} else {
			put_data(wr, p + i, 1);
		}
	}
	put_str(wr, ")");
}

static void put_ref(writer_t *wr, uint32_t id)
{
	if (id == 0) {
		put_str(wr, "null");
		return;
	}
	put_int(wr, id);
	put_str(wr, " 0 R");
}

/** Write object that is not a stream. */
static void put_object(writer_t *wr, source_t *source, const obj_t *obj,
    int level)
{
	if (level > max_level) {
		put_str(wr, "null");
		return;
	}
	switch (obj->type) {
	case obj_bool:
		put_str(wr, obj->num != 0 ? "true" : "false");
		break;
	case obj_int:
		put_int(wr, obj->num);
		break;
	case obj_real:
		put_num(wr, obj->real);
		break;
	case obj_string:
		put_string(wr, obj->str, obj->len);
		break;
	case obj_name:
		put_name(wr, obj->str);
		break;
	case obj_ref:
		put_ref(wr, refer(wr, source, obj->num));
		break;
	case obj_array:
		put_str(wr, "[");
		for (size_t i = 0; i < obj->count; i++) {
			if (i > 0)
				put_str(wr, " ");
			put_object(wr, source, obj->items[i], level + 1);
		}
		put_str(wr, "]");
		break;
	case obj_dict:
	case obj_stream:
		put_str(wr, "<<");
		for (size_t i = 0; i < obj->count; i++) {
			/* Length of a stream is written with its data */
			if (obj->type == obj_stream &&
			    str_cmp(obj->keys[i], "Length") == 0)
				continue;
			put_name(wr, obj->keys[i]);
			put_str(wr, " ");
			put_object(wr, source, obj->items[i], level + 1);
			put_str(wr, "\n");
		}
		if (obj->type == obj_dict)
			put_str(wr, ">>");
		break;
	default:
		put_str(wr, "null");
	}
}

/** Write objects that were referred, they can refer more of them. */
static void put_pending(writer_t *wr)
{
	for (size_t i = 0; i < wr->nqueue && wr->rc == EOK; i++) {
		pending_t item = wr->queue[i];
		obj_t *obj = obj_load(item.source->doc, item.id);

		begin_object(wr, item.new_id);
		put_object(wr, item.source, obj, 0);
		if (obj->type == obj_stream) {
			uint8_t *data;
			size_t size;

			if (stream_raw(item.source->doc, obj, &data, &size) !=
			    EOK) {
				wr->rc = ENOMEM;
				break;
			}
			put_str(wr, "/Length ");
			put_int(wr, size);
			put_str(wr, ">>\nstream\n");
			put_data(wr, data, size);
			put_str(wr, "\nendstream");
			free(data);
		}
		put_str(wr, "\nendobj\n");
	}
	wr->nqueue = 0;
}

/** Get transformation from the displayed page to its coordinates. */
static mat_t from_display(const page_t *page)
{
	const double *b = page->box;

	switch (page->rotate) {
	case 90:
		return (mat_t) { 0, 1, 1, 0, b[0], b[1] };
	case 180:
		return (mat_t) { -1, 0, 0, 1, b[2], b[1] };
	case 270:
		return (mat_t) { 0, -1, -1, 0, b[2], b[3] };
	default:
		return (mat_t) { 1, 0, 0, -1, b[0], b[3] };
	}
}

/** Contents of an annotation being made */
typedef struct {
	char *data;
	size_t size;
	size_t alloc;
	bool failed;
} text_t;

static void add_text(text_t *text, const char *fmt, ...)
{
	va_list args;
	char part[128];
	int n;

	va_start(args, fmt);
	n = vsnprintf(part, sizeof(part), fmt, args);
	va_end(args);
	if (n < 0 || (size_t) n >= sizeof(part)) {
		text->failed = true;
		return;
	}
	if (text->size + n > text->alloc) {
		size_t alloc = text->alloc * 2 + 1024;
		char *data = realloc(text->data, alloc);

		if (data == NULL) {
			text->failed = true;
			return;
		}
		text->data = data;
		text->alloc = alloc;
	}
	memcpy(text->data + text->size, part, n);
	text->size += n;
}

static void add_num(text_t *text, double value)
{
	int64_t v = floor(fabs(value) * 10000 + 0.5);

	add_text(text, "%s%" PRId64 ".%04" PRId64 " ", value < 0 ? "-" : "",
	    v / 10000, v % 10000);
}

static void add_point(text_t *text, const mat_t *m, const vgfx_point_t *p,
    double *box)
{
	double x = (double) p->x / vgfx_fix_one;
	double y = (double) p->y / vgfx_fix_one;
	double px = m->a * x + m->c * y + m->e;
	double py = m->b * x + m->d * y + m->f;

	add_num(text, px);
	add_num(text, py);
	box[0] = fmin(box[0], px);
	box[1] = fmin(box[1], py);
	box[2] = fmax(box[2], px);
	box[3] = fmax(box[3], py);
}

static void add_color(text_t *text, vgfx_color_t c, const char *op)
{
	add_num(text, (c >> 16 & 255) / 255.0);
	add_num(text, (c >> 8 & 255) / 255.0);
	add_num(text, (c & 255) / 255.0);
	add_text(text, "%s\n", op);
}

/** Find code of a character in WinAnsiEncoding. */
int text_code(uint32_t c)
{
	if (c >= ' ' && c < 127)
		return c;
	for (int i = 128; i < 256; i++) {
		const char *name = encoding_name("WinAnsiEncoding", i);

		if (name != NULL && glyph_unicode(name) == c)
			return i;
	}
	return '?';
}

/** Add four corners of a rectangle in the order of QuadPoints. */
static void add_quad(text_t *text, const mat_t *m, const vgfx_point_t *p,
    double *box)
{
	const vgfx_point_t q[4] = {
		{ p[0].x, p[0].y }, { p[1].x, p[0].y }, { p[0].x, p[1].y },
		{ p[1].x, p[1].y }
	};

	for (int i = 0; i < 4; i++)
		add_point(text, m, &q[i], box);
}

/** Write annotation and its appearance.
 *
 * @return Number of the annotation
 */
static uint32_t put_note(writer_t *wr, const page_t *page,
    const pdf_note_t *note)
{
	static const char *names[] = { "Highlight", "Underline", "StrikeOut",
		"FreeText", "Square", "Ink" };
	const mat_t m = from_display(page);
	const double size = (double) note->size / vgfx_fix_one;
	const vgfx_point_t *p = note->points;
	double box[4] = { 1e9, 1e9, -1e9, -1e9 };
	uint32_t id = new_id(wr);
	uint32_t form = new_id(wr);
	uint32_t font = note->kind == pdf_note_text ? new_id(wr) : 0;
	text_t content = { NULL, 0, 0, false };
	text_t extra = { NULL, 0, 0, false };
	bool multiply = note->kind == pdf_note_highlight;

	if (note->npoints < 2)
		return 0;
	switch (note->kind) {
	case pdf_note_highlight:
	case pdf_note_underline:
	case pdf_note_strikeout:
		add_text(&extra, "/QuadPoints [");
		if (multiply)
			add_text(&content, "/M gs\n");
		add_color(&content, note->color, multiply ? "rg" : "RG");
		for (size_t i = 0; i + 1 < note->npoints; i += 2) {
			vgfx_point_t a = p[i];
			vgfx_point_t b = p[i + 1];
			vgfx_fix_t h = b.y - a.y;

			add_quad(&extra, &m, &p[i], box);
			if (multiply) {
				const vgfx_point_t c[4] = {
					a, { b.x, a.y }, b, { a.x, b.y }
				};

				for (int j = 0; j < 4; j++) {
					add_point(&content, &m, &c[j], box);
					add_text(&content, j == 0 ? "m\n" :
					    "l\n");
				}
				add_text(&content, "f\n");
				continue;
			}
			a.y += note->kind == pdf_note_underline ? h * 9 / 10 :
			    h * 3 / 5;
			b.y = a.y;
			add_num(&content, (double) h / vgfx_fix_one / 15);
			add_text(&content, "w ");
			add_point(&content, &m, &a, box);
			add_text(&content, "m ");
			add_point(&content, &m, &b, box);
			add_text(&content, "l S\n");
		}
		add_text(&extra, "]");
		break;
	case pdf_note_text:
	{
		const char *s = note->text != NULL ? note->text : "";
		text_t unused = { NULL, 0, 0, false };
		vgfx_point_t start = p[0];
		size_t offs = 0;
		char32_t c;
		double x, y;

		add_point(&unused, &m, &p[0], box);
		add_point(&unused, &m, &p[1], box);
		free(unused.data);
		start.x += 2 * vgfx_fix_one;
		start.y += note->size;
		x = (double) start.x / vgfx_fix_one;
		y = (double) start.y / vgfx_fix_one;
		add_text(&extra, "/DA (/F ");
		add_num(&extra, size);
		add_text(&extra, "Tf ");
		add_color(&extra, note->color, "rg)");
		add_text(&content, "BT /F ");
		add_num(&content, size);
		add_text(&content, "Tf ");
		add_color(&content, note->color, "rg");
		/* The text is upright on the displayed page */
		add_num(&content, m.a);
		add_num(&content, m.b);
		add_num(&content, -m.c);
		add_num(&content, -m.d);
		add_num(&content, m.a * x + m.c * y + m.e);
		add_num(&content, m.b * x + m.d * y + m.f);
		add_text(&content, "Tm ");
		add_num(&content, size * 1.2);
		add_text(&content, "TL\n(");
		while ((c = str_decode(s, &offs, STR_NO_LIMIT)) != '\0') {
			int code = text_code(c);

			if (c == '\n')
				add_text(&content, ") Tj T* (");
			else if (code == '(' || code == ')' || code == '\\')
				add_text(&content, "\\%c", code);
			else if (code > 126)
				add_text(&content, "\\%03o", code);
			else
				add_text(&content, "%c", code);
		}
		add_text(&content, ") Tj ET\n");
		break;
	}
	case pdf_note_box:
	case pdf_note_ink:
		add_color(&content, note->color, "RG");
		add_num(&content, size);
		add_text(&content, "w 1 J 1 j\n");
		if (note->kind == pdf_note_box) {
			const vgfx_point_t c[4] = {
				p[0], { p[1].x, p[0].y }, p[1],
				{ p[0].x, p[1].y }
			};

			for (int j = 0; j < 4; j++) {
				add_point(&content, &m, &c[j], box);
				add_text(&content, j == 0 ? "m\n" : "l\n");
			}
			add_text(&content, "s\n");
		} else {
			add_text(&extra, "/InkList [[");
			for (size_t i = 0; i < note->npoints; i++) {
				add_point(&content, &m, &p[i], box);
				add_text(&content, i == 0 ? "m\n" : "l\n");
				add_point(&extra, &m, &p[i], box);
			}
			add_text(&extra, "]]");
			add_text(&content, "S\n");
		}
		add_text(&extra, "/BS <</W ");
		add_num(&extra, size);
		add_text(&extra, ">>");
		box[0] -= size;
		box[1] -= size;
		box[2] += size;
		box[3] += size;
		break;
	}
	if (content.failed || extra.failed) {
		wr->rc = ENOMEM;
		free(content.data);
		free(extra.data);
		return 0;
	}

	begin_object(wr, id);
	put_str(wr, "<</Type /Annot /Subtype /");
	put_str(wr, names[note->kind]);
	put_str(wr, " /F 4 /Rect [");
	for (int i = 0; i < 4; i++)
		put_num(wr, box[i]);
	put_str(wr, "] /C [");
	put_num(wr, (note->color >> 16 & 255) / 255.0);
	put_num(wr, (note->color >> 8 & 255) / 255.0);
	put_num(wr, (note->color & 255) / 255.0);
	put_str(wr, "]\n");
	put_data(wr, extra.data, extra.size);
	if (note->text != NULL) {
		size_t offs = 0;
		char32_t c;

		put_str(wr, "/Contents <FEFF");
		while ((c = str_decode(note->text, &offs, STR_NO_LIMIT)) !=
		    '\0') {
			char part[16];

			if (c >= 0x10000) {
				snprintf(part, sizeof(part), "%04X%04X",
				    (unsigned) (0xd800 + ((c - 0x10000) >>
				    10)), (unsigned) (0xdc00 + ((c - 0x10000) &
				    0x3ff)));
			} else {
				snprintf(part, sizeof(part), "%04X",
				    (unsigned) c);
			}
			put_str(wr, part);
		}
		put_str(wr, ">");
	}
	put_str(wr, "/AP <</N ");
	put_ref(wr, form);
	put_str(wr, ">>>>\nendobj\n");

	begin_object(wr, form);
	put_str(wr, "<</Type /XObject /Subtype /Form /BBox [");
	for (int i = 0; i < 4; i++)
		put_num(wr, box[i]);
	put_str(wr, "] /Resources <<");
	if (multiply)
		put_str(wr, "/ExtGState <</M <</BM /Multiply>>>>");
	if (font != 0) {
		put_str(wr, "/Font <</F ");
		put_ref(wr, font);
		put_str(wr, ">>");
	}
	put_str(wr, ">>");
	/* The mode would not have any effect outside of a group */
	if (multiply)
		put_str(wr, " /Group <</S /Transparency>>");
	put_str(wr, " /Length ");
	put_int(wr, content.size);
	put_str(wr, ">>\nstream\n");
	put_data(wr, content.data, content.size);
	put_str(wr, "\nendstream\nendobj\n");
	if (font != 0) {
		begin_object(wr, font);
		put_str(wr, "<</Type /Font /Subtype /Type1 /BaseFont "
		    "/Helvetica /Encoding /WinAnsiEncoding>>\nendobj\n");
	}
	free(content.data);
	free(extra.data);
	return id;
}

static source_t *find_source(writer_t *wr, pdf_doc_t *doc)
{
	for (size_t i = 0; i < wr->nsources; i++) {
		if (wr->sources[i].doc == doc)
			return &wr->sources[i];
	}
	return NULL;
}

/** Write page with references to everything it needs. */
static void put_page(writer_t *wr, const pdf_page_ref_t *ref, uint32_t id,
    uint32_t parent)
{
	static const char *keys[] = { "Contents", "Group", "UserUnit" };
	source_t *source = find_source(wr, ref->doc);
	const page_t *page = &ref->doc->pages[ref->page];
	const obj_t *annots = dict_get(ref->doc, page->dict, "Annots");
	uint32_t *notes = NULL;

	if (ref->nnotes > 0) {
		notes = calloc(ref->nnotes, sizeof(uint32_t));
		if (notes == NULL) {
			wr->rc = ENOMEM;
			return;
		}
		for (size_t i = 0; i < ref->nnotes; i++)
			notes[i] = put_note(wr, page, &ref->notes[i]);
	}

	begin_object(wr, id);
	put_str(wr, "<</Type /Page /Parent ");
	put_ref(wr, parent);
	put_str(wr, " /MediaBox [");
	for (int i = 0; i < 4; i++)
		put_num(wr, page->box[i]);
	put_str(wr, "]\n/Rotate ");
	put_int(wr, ((page->rotate + ref->rotate) % 360 + 360) % 360);
	put_str(wr, "\n/Resources ");
	put_object(wr, source, page->resources->type == obj_null ?
	    dict_raw(page->dict, "Resources") : page->resources, 0);
	put_str(wr, "\n");
	for (int i = 0; i < 3; i++) {
		const obj_t *item = dict_raw(page->dict, keys[i]);

		if (item->type == obj_null)
			continue;
		put_name(wr, keys[i]);
		put_str(wr, " ");
		put_object(wr, source, item, 0);
		put_str(wr, "\n");
	}
	if (annots->type == obj_array || ref->nnotes > 0) {
		put_str(wr, "/Annots [");
		for (size_t i = 0; annots->type == obj_array &&
		    i < annots->count; i++) {
			put_object(wr, source, annots->items[i], 0);
			put_str(wr, " ");
		}
		for (size_t i = 0; i < ref->nnotes; i++) {
			if (notes[i] != 0) {
				put_ref(wr, notes[i]);
				put_str(wr, " ");
			}
		}
		put_str(wr, "]");
	}
	put_str(wr, ">>\nendobj\n");
	free(notes);
}

/** Write new document.
 *
 * Properties of the whole document are from the document of the first page.
 *
 * @param pages Pages in the order in which they are written, they can be from
 *              more documents and also repeat
 * @param count Number of pages
 * @param f File opened for writing
 * @return EOK on success or an error code
 */
errno_t pdf_write_pages(const pdf_page_ref_t *pages, size_t count, FILE *f)
{
	static const char *keys[] = { "Outlines", "Names", "Dests", "AcroForm",
		"OCProperties", "Lang", "PageLabels" };
	writer_t writer = { .f = f, .rc = EOK };
	writer_t *wr = &writer;
	uint32_t *ids;
	uint32_t root, tree, info = 0;
	uint64_t start;
	bool same;

	if (count == 0)
		return EINVAL;
	ids = calloc(count, sizeof(uint32_t));
	wr->sources = calloc(count, sizeof(source_t));
	if (ids == NULL || wr->sources == NULL)
		wr->rc = ENOMEM;
	same = count == pages[0].doc->npages;
	root = new_id(wr);
	tree = new_id(wr);
	for (size_t i = 0; i < count && wr->rc == EOK; i++) {
		source_t *source = find_source(wr, pages[i].doc);

		if (pages[i].page >= pages[i].doc->npages) {
			wr->rc = ENOENT;
			break;
		}
		if (source == NULL) {
			source = &wr->sources[wr->nsources++];
			source->doc = pages[i].doc;
			source->map = calloc(pages[i].doc->nxref + 1,
			    sizeof(uint32_t));
			if (source->map == NULL) {
				wr->rc = ENOMEM;
				break;
			}
		}
		ids[i] = new_id(wr);
		same = same && pages[i].doc == pages[0].doc &&
		    pages[i].page == i;
		/* Links lead to the first copy of a page */
		if (pages[i].doc->pages[pages[i].page].id != 0 &&
		    source->map[pages[i].doc->pages[pages[i].page].id] == 0)
			source->map[pages[i].doc->pages[pages[i].page].id] =
			    ids[i];
	}

	put_str(wr, "%PDF-1.7\n%\xe2\xe3\xcf\xd3\n");
	for (size_t i = 0; i < count && wr->rc == EOK; i++) {
		put_page(wr, &pages[i], ids[i], tree);
		put_pending(wr);
	}
	if (wr->rc == EOK) {
		pdf_doc_t *doc = pages[0].doc;
		source_t *source = &wr->sources[0];
		const obj_t *raw = dict_raw(doc->trailer, "Info");

		begin_object(wr, tree);
		put_str(wr, "<</Type /Pages /Count ");
		put_int(wr, count);
		put_str(wr, " /Kids [");
		for (size_t i = 0; i < count; i++) {
			put_ref(wr, ids[i]);
			put_str(wr, i % 8 == 7 ? "\n" : " ");
		}
		put_str(wr, "]>>\nendobj\n");

		begin_object(wr, root);
		put_str(wr, "<</Type /Catalog /Pages ");
		put_ref(wr, tree);
		put_str(wr, "\n");
		for (int i = 0; i < 7; i++) {
			const obj_t *item = dict_raw(doc->root, keys[i]);

			/* Labels are for the original order of pages */
			if (item->type == obj_null || (i == 6 && !same))
				continue;
			put_name(wr, keys[i]);
			put_str(wr, " ");
			put_object(wr, source, item, 0);
			put_str(wr, "\n");
		}
		put_str(wr, ">>\nendobj\n");
		if (raw->type == obj_ref)
			info = refer(wr, source, raw->num);
		put_pending(wr);
	}

	start = wr->pos;
	put_str(wr, "xref\n0 ");
	put_int(wr, wr->count + 1);
	put_str(wr, "\n0000000000 65535 f \n");
	for (uint32_t i = 1; i <= wr->count && wr->rc == EOK; i++) {
		char text[32];

		snprintf(text, sizeof(text), "%010" PRIu64 " %05d %c \n",
		    wr->offsets[i], 0, wr->offsets[i] != 0 ? 'n' : 'f');
		put_str(wr, text);
	}
	put_str(wr, "trailer\n<</Size ");
	put_int(wr, wr->count + 1);
	put_str(wr, " /Root ");
	put_ref(wr, root);
	if (info != 0) {
		put_str(wr, " /Info ");
		put_ref(wr, info);
	}
	put_str(wr, ">>\nstartxref\n");
	put_int(wr, start);
	put_str(wr, "\n%%EOF\n");

	for (size_t i = 0; wr->sources != NULL && i < wr->nsources; i++)
		free(wr->sources[i].map);
	free(wr->sources);
	free(wr->queue);
	free(wr->offsets);
	free(ids);
	return wr->rc;
}

/** Draw new annotations of a page as they will be saved.
 *
 * @param ctx Context with the coordinates of the displayed page
 */
errno_t pdf_draw_notes(vgfx_context_t *ctx, const pdf_note_t *notes,
    size_t count)
{
	errno_t rc = EOK;

	for (size_t n = 0; n < count && rc == EOK; n++) {
		const pdf_note_t *note = &notes[n];
		const vgfx_point_t *p = note->points;
		vgfx_stroke_style_t style;
		vgfx_path_t *path;

		if (note->npoints < 2)
			continue;
		rc = vgfx_save(ctx);
		if (rc != EOK)
			break;
		rc = vgfx_path_create(&path);
		if (rc != EOK) {
			(void) vgfx_restore(ctx);
			break;
		}
		vgfx_stroke_style_init(&style);
		style.width = note->size;
		vgfx_set_fill_color(ctx, 0xff000000 | note->color);
		vgfx_set_stroke_color(ctx, 0xff000000 | note->color);
		switch (note->kind) {
		case pdf_note_highlight:
		case pdf_note_underline:
		case pdf_note_strikeout:
			(void) vgfx_set_op(ctx, note->kind ==
			    pdf_note_highlight ? vgfx_op_multiply :
			    vgfx_op_over);
			for (size_t i = 0; i + 1 < note->npoints; i += 2) {
				vgfx_fix_t h = p[i + 1].y - p[i].y;
				vgfx_fix_t w = p[i + 1].x - p[i].x;
				vgfx_fix_t y = p[i].y;

				if (note->kind != pdf_note_highlight) {
					y += note->kind == pdf_note_underline ?
					    h * 9 / 10 - h / 30 :
					    h * 3 / 5 - h / 30;
					h = h / 15;
				}
				(void) vgfx_path_rect(path, p[i].x, y, w, h);
			}
			rc = vgfx_fill(ctx, path, vgfx_fill_nonzero);
			break;
		case pdf_note_box:
		case pdf_note_ink:
			style.cap = vgfx_cap_round;
			style.join = vgfx_join_round;
			(void) vgfx_set_stroke_style(ctx, &style);
			if (note->kind == pdf_note_box) {
				(void) vgfx_path_rect(path, p[0].x, p[0].y,
				    p[1].x - p[0].x, p[1].y - p[0].y);
			} else {
				(void) vgfx_path_move_to(path, p[0].x, p[0].y);
				for (size_t i = 1; i < note->npoints; i++)
					(void) vgfx_path_line_to(path, p[i].x,
					    p[i].y);
			}
			rc = vgfx_stroke(ctx, path);
			break;
		case pdf_note_text:
		{
			const char *s = note->text != NULL ? note->text : "";
			vgfx_fix_t y = p[0].y + note->size;
			vgfx_font_t *font;

			rc = doc_font_get(doc_font_sans, &font);
			while (rc == EOK && *s != '\0') {
				const char *end = str_chr(s, '\n');
				size_t len = end != NULL ? (size_t) (end - s) :
				    str_size(s);
				char *line = str_ndup(s, len);

				if (line == NULL) {
					rc = ENOMEM;
					break;
				}
				rc = vgfx_draw_text(ctx, font, p[0].x + 2 *
				    vgfx_fix_one, y, note->size, line);
				free(line);
				y += note->size * 6 / 5;
				s += len + (end != NULL ? 1 : 0);
			}
			break;
		}
		}
		vgfx_path_destroy(path);
		(void) vgfx_restore(ctx);
	}
	return rc;
}

/** @}
 */
