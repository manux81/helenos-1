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
 * @file PDF document
 */

#include <mem.h>
#include <stdio.h>
#include <stdlib.h>
#include <str.h>
#include <vgfx/fix.h>
#include "../private/font.h"
#include "../private/object.h"

enum {
	max_file = 512 * 1024 * 1024,
	max_pages = 200000,
	max_levels = 64,
	max_items = 10000
};

/** Get box of a page with ordered corners. */
static bool get_box(pdf_doc_t *doc, const obj_t *dict, const char *key,
    double *box)
{
	double b[4];

	if (get_nums(doc, dict_get(doc, dict, key), b, 4) < 4)
		return false;
	box[0] = b[0] < b[2] ? b[0] : b[2];
	box[1] = b[1] < b[3] ? b[1] : b[3];
	box[2] = b[0] < b[2] ? b[2] : b[0];
	box[3] = b[1] < b[3] ? b[3] : b[1];
	return box[2] - box[0] >= 1 && box[3] - box[1] >= 1 &&
	    box[2] - box[0] <= 20000 && box[3] - box[1] <= 20000;
}

/** Add pages from a part of the tree.
 *
 * @param inherited Attributes from the parents
 */
static errno_t add_pages(pdf_doc_t *doc, obj_t *ref, const page_t *inherited,
    int level)
{
	obj_t *dict = obj_resolve(doc, ref);
	page_t page = *inherited;
	double crop[4];
	obj_t *obj;
	obj_t *kids;

	if (!is_dict(dict) || level > max_levels)
		return EOK;

	obj = dict_get(doc, dict, "Resources");
	if (is_dict(obj))
		page.resources = obj;
	(void) get_box(doc, dict, "MediaBox", page.box);
	if (get_box(doc, dict, "CropBox", crop)) {
		/* It cannot be greater than the page */
		double media[4];

		if (!get_box(doc, dict, "MediaBox", media))
			memcpy(media, inherited->box, sizeof(media));
		if (crop[0] < media[2] && crop[2] > media[0] &&
		    crop[1] < media[3] && crop[3] > media[1]) {
			page.box[0] = crop[0] > media[0] ? crop[0] : media[0];
			page.box[1] = crop[1] > media[1] ? crop[1] : media[1];
			page.box[2] = crop[2] < media[2] ? crop[2] : media[2];
			page.box[3] = crop[3] < media[3] ? crop[3] : media[3];
		}
	}
	obj = dict_get(doc, dict, "Rotate");
	if (is_num(obj))
		page.rotate = ((obj_int_value(obj, 0) / 90 * 90) % 360 + 360) %
		    360;

	kids = dict_get(doc, dict, "Kids");
	if (kids->type == obj_array &&
	    !is_name(dict_get(doc, dict, "Type"), "Page")) {
		for (size_t i = 0; i < kids->count; i++) {
			errno_t rc = add_pages(doc, kids->items[i], &page,
			    level + 1);

			if (rc != EOK)
				return rc;
		}
		return EOK;
	}

	if (doc->npages >= max_pages)
		return EOK;
	if (doc->npages == doc->apages) {
		size_t alloc = doc->apages * 2 + 16;
		page_t *pages = realloc(doc->pages, alloc * sizeof(page_t));

		if (pages == NULL)
			return ENOMEM;
		doc->pages = pages;
		doc->apages = alloc;
	}
	page.dict = dict;
	page.id = ref->type == obj_ref ? ref->num : 0;
	doc->pages[doc->npages++] = page;
	return EOK;
}

static errno_t find_pages(pdf_doc_t *doc)
{
	const page_t first = {
		.resources = &null_obj,
		.box = { 0, 0, 612, 792 }
	};
	errno_t rc;

	doc->npages = 0;
	doc->root = dict_get(doc, doc->trailer, "Root");
	if (!is_dict(doc->root))
		return EINVAL;
	rc = add_pages(doc, dict_raw(doc->root, "Pages"), &first, 0);
	if (rc != EOK)
		return rc;
	return doc->npages > 0 ? EOK : EINVAL;
}

/** Pages without a tree in a damaged file. */
static errno_t find_lost_pages(pdf_doc_t *doc)
{
	const page_t first = {
		.resources = &null_obj,
		.box = { 0, 0, 612, 792 }
	};

	for (size_t id = 1; id < doc->nxref; id++) {
		obj_t ref = { .type = obj_ref, .num = id };
		errno_t rc;

		if (doc->xref[id].type == xref_free || !is_name(dict_get(doc,
		    obj_load(doc, id), "Type"), "Page"))
			continue;
		rc = add_pages(doc, &ref, &first, 0);
		if (rc != EOK)
			return rc;
	}
	return doc->npages > 0 ? EOK : EINVAL;
}

/** Open document in memory.
 *
 * @param data File in memory from malloc(), it is freed with the document or
 *             if it cannot be opened
 * @param size Size of the file
 * @param password Password in UTF-8 or @c NULL
 * @param rdoc Place to store pointer to the document
 * @return EOK on success, EPERM if a password is needed or if it is not
 *         right, EINVAL if it is not a PDF document, ENOTSUP if its
 *         encryption is not supported, ENOMEM if out of memory
 */
errno_t pdf_open_data(void *data, size_t size, const char *password,
    pdf_doc_t **rdoc)
{
	pdf_doc_t *doc = calloc(1, sizeof(pdf_doc_t));
	size_t start = 0;
	errno_t rc;

	if (doc == NULL) {
		free(data);
		return ENOMEM;
	}
	doc->data = data;
	doc->size = size;

	/* Something else can precede the header */
	while (start + 8 < size && start < 1024 &&
	    memcmp(doc->data + start, "%PDF-", 5) != 0)
		++start;
	if (start + 8 >= size || start >= 1024) {
		pdf_close(doc);
		return EINVAL;
	}
	if (start > 0) {
		/* Positions are relative to the header */
		memmove(doc->data, doc->data + start, size - start);
		doc->size -= start;
	}
	for (int i = 0; i < 3 && doc->data[5 + i] > ' '; i++)
		doc->version[i] = doc->data[5 + i];

	rc = xref_read(doc);
	if (rc == EOK && doc->trailer != NULL)
		rc = crypt_init(doc, password);
	else if (rc == EOK)
		rc = EINVAL;
	if (rc == EOK)
		rc = find_pages(doc);
	if (rc == EINVAL) {
		memset(&doc->crypt, 0, sizeof(doc->crypt));
		doc->crypt_id = 0;
		rc = xref_repair(doc);
		if (rc == EOK)
			rc = crypt_init(doc, password);
		if (rc == EOK) {
			rc = find_pages(doc);
			if (rc == EINVAL)
				rc = find_lost_pages(doc);
		}
	}
	if (rc != EOK) {
		pdf_close(doc);
		return rc;
	}
	*rdoc = doc;
	return EOK;
}

/** Open document, see pdf_open_data(). */
errno_t pdf_open(const char *path, const char *password, pdf_doc_t **rdoc)
{
	uint8_t *data;
	errno_t rc = EOK;
	long size;
	FILE *f;

	f = fopen(path, "rb");
	if (f == NULL)
		return errno;
	setvbuf(f, NULL, _IOFBF, BUFSIZ);
	if (fseek(f, 0, SEEK_END) != 0 || (size = ftell(f)) < 0 ||
	    fseek(f, 0, SEEK_SET) != 0) {
		fclose(f);
		return EIO;
	}
	if (size > max_file) {
		fclose(f);
		return ELIMIT;
	}
	data = malloc(size + 1);
	if (data == NULL)
		rc = ENOMEM;
	else if (fread(data, 1, size, f) != (size_t) size)
		rc = EIO;
	fclose(f);
	if (rc != EOK) {
		free(data);
		return rc;
	}
	return pdf_open_data(data, size, password, rdoc);
}

void pdf_close(pdf_doc_t *doc)
{
	if (doc == NULL)
		return;
	fonts_destroy(doc);
	pool_clear(&doc->pool);
	free(doc->objstm_data);
	free(doc->xref);
	free(doc->pages);
	free(doc->data);
	free(doc);
}

size_t pdf_page_count(const pdf_doc_t *doc)
{
	return doc->npages;
}

/** Get size of a page in points as it is displayed. */
errno_t pdf_page_size(pdf_doc_t *doc, size_t index, vgfx_fix_t *width,
    vgfx_fix_t *height)
{
	const page_t *page;
	vgfx_fix_t w, h;

	if (index >= doc->npages)
		return ENOENT;
	page = &doc->pages[index];
	w = (page->box[2] - page->box[0]) * vgfx_fix_one;
	h = (page->box[3] - page->box[1]) * vgfx_fix_one;
	*width = page->rotate % 180 != 0 ? h : w;
	*height = page->rotate % 180 != 0 ? w : h;
	return EOK;
}

const char *pdf_version(const pdf_doc_t *doc)
{
	return doc->version;
}

bool pdf_encrypted(const pdf_doc_t *doc)
{
	return doc->crypt.used;
}

/** Get information about a document.
 *
 * @param key Title, Author, Subject, Keywords, Creator, Producer,
 *            CreationDate or ModDate
 * @return New string in UTF-8 or @c NULL if it is not known
 */
char *pdf_info(pdf_doc_t *doc, const char *key)
{
	return text_to_utf8(dict_get(doc, dict_get(doc, doc->trailer, "Info"),
	    key));
}

/** Find page of a destination. */
static size_t find_page(pdf_doc_t *doc, const obj_t *dest)
{
	const obj_t *raw;

	if (dest->type != obj_array || dest->count == 0)
		return SIZE_MAX;
	raw = dest->items[0];
	if (raw->type == obj_int && raw->num >= 0 &&
	    (uint64_t) raw->num < doc->npages)
		return raw->num;
	if (raw->type == obj_ref && raw->num != 0) {
		for (size_t i = 0; i < doc->npages; i++) {
			if (doc->pages[i].id == raw->num)
				return i;
		}
	}
	return SIZE_MAX;
}

/** Find destination by its name in a tree. */
static obj_t *find_name(pdf_doc_t *doc, const obj_t *node, const obj_t *name,
    int level)
{
	obj_t *names = dict_get(doc, node, "Names");
	obj_t *kids = dict_get(doc, node, "Kids");

	for (size_t i = 0; names->type == obj_array && i + 1 < names->count;
	    i += 2) {
		obj_t *key = array_get(doc, names, i);

		if (key->type == obj_string && key->len == name->len &&
		    memcmp(key->str, name->str, key->len) == 0)
			return array_get(doc, names, i + 1);
	}
	for (size_t i = 0; kids->type == obj_array && level < 16 &&
	    i < kids->count; i++) {
		obj_t *kid = array_get(doc, kids, i);
		obj_t *limits = dict_get(doc, kid, "Limits");
		obj_t *low = array_get(doc, limits, 0);
		obj_t *high = array_get(doc, limits, 1);
		obj_t *found;

		if (low->type == obj_string && high->type == obj_string) {
			size_t n = low->len < name->len ? low->len : name->len;
			int c = memcmp(name->str, low->str, n);

			if (c < 0 || (c == 0 && name->len < low->len))
				continue;
			n = high->len < name->len ? high->len : name->len;
			c = memcmp(name->str, high->str, n);
			if (c > 0 || (c == 0 && name->len > high->len))
				continue;
		}
		found = find_name(doc, kid, name, level + 1);
		if (found->type != obj_null)
			return found;
	}
	return &null_obj;
}

/** Find page to which a link or an item of the outline leads.
 *
 * @param uri Place to store new string with an address or @c NULL
 */
static size_t find_target(pdf_doc_t *doc, const obj_t *dict, char **uri)
{
	obj_t *dest = dict_get(doc, dict, "Dest");
	obj_t *action = dict_get(doc, dict, "A");

	*uri = NULL;
	if (dest->type == obj_null) {
		if (is_name(dict_get(doc, action, "S"), "URI"))
			*uri = text_to_utf8(dict_get(doc, action, "URI"));
		if (is_name(dict_get(doc, action, "S"), "GoTo"))
			dest = dict_get(doc, action, "D");
	}
	if (dest->type == obj_name) {
		dest = dict_get(doc, dict_get(doc, doc->root, "Dests"),
		    dest->str);
	} else if (dest->type == obj_string) {
		dest = find_name(doc, dict_get(doc, dict_get(doc, doc->root,
		    "Names"), "Dests"), dest, 0);
	}
	if (is_dict(dest))
		dest = dict_get(doc, dest, "D");
	return find_page(doc, dest);
}

/** Outline being read */
typedef struct {
	pdf_outline_t *items;
	size_t count;
	size_t alloc;
	/** Visited items, a damaged file could have a loop */
	size_t visited;
} bookmarks_t;

static void add_outline(pdf_doc_t *doc, bookmarks_t *out, obj_t *item,
    unsigned level)
{
	while (is_dict(item) && out->visited++ < max_items) {
		pdf_outline_t *entry;
		char *uri;

		if (out->count == out->alloc) {
			size_t alloc = out->alloc * 2 + 16;
			pdf_outline_t *items = realloc(out->items, alloc *
			    sizeof(pdf_outline_t));

			if (items == NULL)
				return;
			out->items = items;
			out->alloc = alloc;
		}
		entry = &out->items[out->count];
		entry->title = text_to_utf8(dict_get(doc, item, "Title"));
		entry->level = level;
		entry->page = find_target(doc, item, &uri);
		free(uri);
		if (entry->title != NULL)
			++out->count;
		if (level < 16)
			add_outline(doc, out, dict_get(doc, item, "First"),
			    level + 1);
		item = dict_get(doc, item, "Next");
	}
}

/** Get outline of a document.
 *
 * @param ritems Place to store pointer to items, pdf_outline_free() frees them
 * @param rcount Place to store their number, which can be zero
 */
errno_t pdf_outline(pdf_doc_t *doc, pdf_outline_t **ritems, size_t *rcount)
{
	bookmarks_t out = { NULL, 0, 0, 0 };

	add_outline(doc, &out, dict_get(doc, dict_get(doc, doc->root,
	    "Outlines"), "First"), 0);
	*ritems = out.items;
	*rcount = out.count;
	return EOK;
}

void pdf_outline_free(pdf_outline_t *items, size_t count)
{
	for (size_t i = 0; i < count; i++)
		free(items[i].title);
	free(items);
}

/** Convert point from the coordinates of a page to the display. */
static void to_display(const page_t *page, double x, double y, double *dx,
    double *dy)
{
	const double *b = page->box;

	switch (page->rotate) {
	case 90:
		*dx = y - b[1];
		*dy = x - b[0];
		break;
	case 180:
		*dx = b[2] - x;
		*dy = y - b[1];
		break;
	case 270:
		*dx = b[3] - y;
		*dy = b[2] - x;
		break;
	default:
		*dx = x - b[0];
		*dy = b[3] - y;
	}
}

/** Get links on a page.
 *
 * @param rlinks Place to store pointer to links, pdf_links_free() frees them
 */
errno_t pdf_links(pdf_doc_t *doc, size_t index, pdf_link_t **rlinks,
    size_t *rcount)
{
	const page_t *page;
	obj_t *annots;
	pdf_link_t *links;
	size_t count = 0;

	*rlinks = NULL;
	*rcount = 0;
	if (index >= doc->npages)
		return ENOENT;
	page = &doc->pages[index];
	annots = dict_get(doc, page->dict, "Annots");
	if (annots->type != obj_array || annots->count == 0)
		return EOK;
	links = calloc(annots->count, sizeof(pdf_link_t));
	if (links == NULL)
		return ENOMEM;
	for (size_t i = 0; i < annots->count; i++) {
		obj_t *annot = array_get(doc, annots, i);
		pdf_link_t *link = &links[count];
		double r[4];
		double x0, y0, x1, y1;

		if (!is_name(dict_get(doc, annot, "Subtype"), "Link") ||
		    get_nums(doc, dict_get(doc, annot, "Rect"), r, 4) < 4)
			continue;
		link->page = find_target(doc, annot, &link->uri);
		if (link->page == SIZE_MAX && link->uri == NULL)
			continue;
		to_display(page, r[0], r[1], &x0, &y0);
		to_display(page, r[2], r[3], &x1, &y1);
		link->rect.p0.x = fix(x0 < x1 ? x0 : x1);
		link->rect.p0.y = fix(y0 < y1 ? y0 : y1);
		link->rect.p1.x = fix(x0 < x1 ? x1 : x0);
		link->rect.p1.y = fix(y0 < y1 ? y1 : y0);
		++count;
	}
	*rlinks = links;
	*rcount = count;
	return EOK;
}

void pdf_links_free(pdf_link_t *links, size_t count)
{
	for (size_t i = 0; i < count; i++)
		free(links[i].uri);
	free(links);
}

/** @}
 */
