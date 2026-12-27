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
 * @file Open documents
 *
 * Every document has a fibril that gives work to the process of the document
 * and waits for results. The lock of the user interface is not held while
 * it waits.
 */

#include <errno.h>
#include <fibril.h>
#include <macros.h>
#include <math.h>
#include <mem.h>
#include <stdlib.h>
#include <str.h>
#include <str_error.h>
#include <vfs/vfs.h>
#include "preview.h"

enum {
	/** Memory for drawn parts of pages */
	max_tiles_size = 64 * 1024 * 1024,
	/** Pages whose text is in memory */
	max_texts = 24
};

/*
 * Drawn parts of pages
 */

static void tile_destroy(app_t *app, tile_t *tile)
{
	list_remove(&tile->link);
	app->tiles_size -= (size_t) tile->width * tile->height *
	    sizeof(uint32_t);
	free(tile->pixels);
	free(tile);
}

/** Find drawn part of a page.
 *
 * It can be out of date if the page has a newer version.
 *
 * @param scale Pixels per unit of the document
 * @return Tile or @c NULL
 */
tile_t *tile_find(document_t *document, bool thumb, size_t source, int rotate,
    double scale, int x, int y)
{
	app_t *app = document->app;

	list_foreach(app->tiles, link, tile_t, tile) {
		if (tile->document == document && tile->thumb == thumb &&
		    tile->source == source && tile->rotate == rotate &&
		    fabs(tile->scale - scale) < 1e-6 && tile->x == x &&
		    tile->y == y) {
			list_remove(&tile->link);
			list_prepend(&tile->link, &app->tiles);
			return tile;
		}
	}
	return NULL;
}

/** Forget all drawn parts of a document. */
void tiles_drop(document_t *document)
{
	list_foreach_safe(document->app->tiles, cur, next) {
		tile_t *tile = list_get_instance(cur, tile_t, link);

		if (tile->document == document)
			tile_destroy(document->app, tile);
	}
}

/** Add new tile, an older one with the same place is replaced. */
static void tile_add(app_t *app, tile_t *tile)
{
	tile_t *old = tile_find(tile->document, tile->thumb, tile->source,
	    tile->rotate, tile->scale, tile->x, tile->y);

	if (old != NULL)
		tile_destroy(app, old);
	list_prepend(&tile->link, &app->tiles);
	app->tiles_size += (size_t) tile->width * tile->height *
	    sizeof(uint32_t);
	while (app->tiles_size > max_tiles_size) {
		tile_t *last = list_get_instance(list_last(&app->tiles),
		    tile_t, link);

		if (last == tile)
			break;
		tile_destroy(app, last);
	}
}

/*
 * Properties
 */

const char *document_name(const document_t *document)
{
	const char *name = str_rchr(document->path, '/');

	return name != NULL && name[1] != '\0' ? name + 1 : document->path;
}

bool document_modified(const document_t *document)
{
	return document->state == doc_ready &&
	    document->model->change != document->saved;
}

/** Get size of a page as it is shown at 100 %.
 *
 * @param index Index of the page in the edited document
 */
void document_page_size(const document_t *document, size_t index,
    double *width, double *height)
{
	const page_t *page = &document->model->pages[index];
	const preview_page_t *size = preview_doc_page(document->doc,
	    page->source);
	double unit = document_unit(document);
	bool turned = page->rotate % 180 != 0;

	*width = (turned ? size->height : size->width) * unit;
	*height = (turned ? size->width : size->height) * unit;
}

/** Get number of pixels per unit of the document at 100 %. */
double document_unit(const document_t *document)
{
	return document->kind == preview_kind_pdf ? 96 / 72.0 : 1;
}

/** Get text of a page if it is in memory.
 *
 * @param source Number of the page in the file
 */
pdf_text_t *document_text(document_t *document, size_t source)
{
	page_text_t *text = &document->texts[source];

	if (!text->loaded)
		return NULL;
	text->used = ++document->app->counter;
	return &text->text;
}

static void add_text(document_t *document, size_t source, pdf_text_t *data)
{
	page_text_t *text = &document->texts[source];
	size_t count = 0, oldest = SIZE_MAX;

	text->text = *data;
	text->loaded = true;
	text->used = ++document->app->counter;
	for (size_t i = 0; i < preview_doc_page_count(document->doc); i++) {
		if (!document->texts[i].loaded)
			continue;
		count++;
		if (oldest == SIZE_MAX || document->texts[i].used <
		    document->texts[oldest].used)
			oldest = i;
	}
	if (count > max_texts) {
		pdf_text_fini(&document->texts[oldest].text);
		document->texts[oldest].loaded = false;
	}
}

/*
 * Worker
 */

static void op_fini(op_t *op)
{
	free(op->pages);
	free(op->path);
	memset(op, 0, sizeof(op_t));
}

static void free_contents(document_t *document)
{
	size_t count = document->doc != NULL ?
	    preview_doc_page_count(document->doc) : 0;

	for (size_t i = 0; i < count; i++) {
		if (document->texts != NULL && document->texts[i].loaded)
			pdf_text_fini(&document->texts[i].text);
		if (document->links != NULL)
			preview_items_free(document->links[i],
			    document->nlinks[i]);
	}
	free(document->texts);
	free(document->links);
	free(document->nlinks);
	free(document->links_state);
	free(document->versions);
	free(document->sent);
	free(document->found);
	document->texts = NULL;
	document->links = NULL;
	preview_items_free(document->outline, document->noutline);
	preview_items_free(document->info, document->ninfo);
	document->outline = NULL;
	document->info = NULL;
	model_destroy(document->model);
	document->model = NULL;
	for (size_t i = 0; i < document->nundo; i++)
		model_destroy(document->undo[i]);
	for (size_t i = 0; i < document->nredo; i++)
		model_destroy(document->redo[i]);
	document->nundo = 0;
	document->nredo = 0;
	preview_doc_close(document->doc);
	document->doc = NULL;
}

static void document_destroy(document_t *document)
{
	tiles_drop(document);
	free_contents(document);
	op_fini(&document->op);
	free(document->tops);
	free(document->find);
	free(document->password);
	free(document->path);
	free(document);
}

/** Open the file.
 *
 * All functions of the worker are called with the lock held.
 */
static void work_open(document_t *document)
{
	app_t *app = document->app;
	char *password = document->password;
	preview_doc_t *doc;
	size_t count;
	errno_t rc;

	document->password = NULL;
	ui_unlock(app->ui);
	rc = preview_doc_open(document->path, password, &doc);
	if (password != NULL)
		memset(password, 0, str_size(password));
	free(password);
	ui_lock(app->ui);

	if (rc == EOK) {
		count = preview_doc_page_count(doc);
		document->doc = doc;
		document->kind = preview_doc_kind(doc);
		document->model = model_create(count);
		document->texts = calloc(count, sizeof(page_text_t));
		document->links = calloc(count, sizeof(preview_item_t *));
		document->nlinks = calloc(count, sizeof(size_t));
		document->links_state = calloc(count, 1);
		document->versions = calloc(count, sizeof(unsigned));
		document->sent = calloc(count, sizeof(unsigned));
		document->found = malloc(count * sizeof(int));
		if (document->model == NULL || document->texts == NULL ||
		    document->links == NULL || document->nlinks == NULL ||
		    document->links_state == NULL ||
		    document->versions == NULL || document->sent == NULL ||
		    document->found == NULL) {
			free_contents(document);
			rc = ENOMEM;
		} else {
			memset(document->found, 255, count * sizeof(int));
		}
	}
	document->error = rc;
	document->state = rc == EOK ? doc_ready : doc_failed;
	document_loaded(document);
}

/** Send annotations or visible part of a changed page. */
static bool work_changes(document_t *document)
{
	const model_t *model = document->model;
	size_t count = preview_doc_page_count(document->doc);
	size_t source;
	pdf_note_t *notes = NULL;
	size_t nnotes = 0;
	double crop[4];
	unsigned version;
	errno_t rc = EOK;

	if (!document->notes_changed)
		return false;
	for (source = 0; source < count; source++) {
		if (document->sent[source] != document->versions[source])
			break;
	}
	if (source == count) {
		document->notes_changed = false;
		return false;
	}
	version = document->versions[source];
	memcpy(crop, model->crop, sizeof(crop));

	/* The annotations can be changed or destroyed while it waits */
	notes = calloc(model->nnotes + 1, sizeof(pdf_note_t));
	if (notes == NULL)
		rc = ENOMEM;
	for (size_t i = 0; i < model->nnotes && rc == EOK; i++) {
		const pdf_note_t *note = &model->notes[i].note;
		pdf_note_t *copy = &notes[nnotes];

		if (model->notes[i].source != source)
			continue;
		*copy = *note;
		copy->points = malloc(note->npoints * sizeof(vgfx_point_t));
		copy->text = note->text != NULL ? str_dup(note->text) : NULL;
		nnotes++;
		if (copy->points == NULL)
			rc = ENOMEM;
		else
			memcpy(copy->points, note->points, note->npoints *
			    sizeof(vgfx_point_t));
	}

	if (rc == EOK) {
		ui_unlock(document->app->ui);
		if (document->kind == preview_kind_pdf)
			rc = preview_doc_set_notes(document->doc, source,
			    notes, nnotes);
		else
			rc = preview_doc_set_crop(document->doc, source,
			    crop[2] > crop[0] ? crop : NULL);
		ui_lock(document->app->ui);
	}
	for (size_t i = 0; i < nnotes; i++) {
		free(notes[i].points);
		free(notes[i].text);
	}
	free(notes);
	document->sent[source] = version;
	document->layout_valid = false;
	if (rc != EOK)
		set_status(document->app, "The page cannot be changed: %s.",
		    str_error(rc));
	return true;
}

static void work_op(document_t *document)
{
	app_t *app = document->app;
	unsigned long change = document->model->change;
	op_t op = document->op;
	doc_t *print = NULL;
	errno_t rc;

	memset(&document->op, 0, sizeof(op_t));
	document->busy = true;
	set_status(app, op.kind == op_write ? "Saving %s..." :
	    "Preparing %s for printing...", op.kind == op_write ? op.path :
	    document_name(document));
	ui_unlock(app->ui);
	if (op.kind == op_write)
		rc = preview_doc_write(document->doc, &op.params, op.pages,
		    op.count, op.path);
	else
		rc = preview_doc_record(document->doc, op.pages, op.count,
		    &print);
	ui_lock(app->ui);
	document->busy = false;

	if (rc != EOK) {
		set_status(app, "%s: %s.", op.kind == op_write ?
		    "The file was not saved" : "It cannot be printed",
		    rc == ENOSPC ? "The disk is full" : rc == ENOTSUP ?
		    "This format cannot be written" : str_error(rc));
	} else if (op.kind == op_write) {
		set_status(app, "Saved to %s.", op.path);
		if (op.complete)
			document->saved = change;
	} else {
		clear_status(app);
		if (!document->closed)
			print_show(document, print);
		else
			doc_destroy(print);
	}
	op_fini(&op);
	command_update(app);
	window_caption(app);
	tools_paint(app);
}

/** Draw a part of a page. */
static bool work_tile(document_t *document)
{
	app_t *app = document->app;
	preview_render_t render;
	tile_t *tile;
	errno_t rc;

	tile = calloc(1, sizeof(tile_t));
	if (tile == NULL)
		return false;
	link_initialize(&tile->link);
	tile->document = document;
	if (document != app->current || (!view_next_tile(document, tile) &&
	    !side_next_tile(document, tile))) {
		free(tile);
		return false;
	}
	tile->version = document->versions[tile->source];
	tile->pixels = malloc((size_t) tile->width * tile->height *
	    sizeof(uint32_t));
	if (tile->pixels == NULL) {
		free(tile);
		return false;
	}
	render = (preview_render_t) {
		.page = tile->source,
		.rotate = tile->rotate,
		.scale = tile->scale,
		.x = tile->x,
		.y = tile->y,
		.width = tile->width,
		.height = tile->height,
		.pattern = true
	};

	document->drawing = tile;
	ui_unlock(app->ui);
	rc = preview_doc_render(document->doc, &render, tile->pixels,
	    &tile->missing);
	ui_lock(app->ui);
	document->drawing = NULL;

	if (rc == EINTR || document->closed) {
		free(tile->pixels);
		free(tile);
		return true;
	}
	if (rc != EOK) {
		/* Remember it so that it is not drawn again and again */
		memset(tile->pixels, 0xee, (size_t) tile->width *
		    tile->height * sizeof(uint32_t));
		if (rc == EHANGUP) {
			/* The process has crashed */
			free(tile->pixels);
			free(tile);
			document->state = doc_failed;
			document->error = EINVAL;
			if (document == app->current)
				window_paint(app);
			return true;
		}
		set_status(app, "A part of page %zu cannot be shown: %s.",
		    tile->source + 1, str_error(rc));
	} else if (tile->missing != 0 && !tile->thumb) {
		set_status(app, "%s", tile->missing & (pdf_missing_jpx |
		    pdf_missing_jbig2) ? "This page has a picture in a format "
		    "that is not supported (JPEG 2000 or JBIG2)." :
		    "Something on this page cannot be shown.");
	}
	tile_add(app, tile);
	if (document == app->current) {
		if (tile->thumb)
			side_paint(app);
		else
			view_paint(app);
	}
	return true;
}

/** Load text and links of a visible page. */
static bool work_text(document_t *document)
{
	app_t *app = document->app;
	size_t source = view_text_page(document, true);
	preview_item_t *items = NULL;
	size_t nitems = 0;
	pdf_text_t text = { NULL, 0 };
	errno_t rc;

	if (source == SIZE_MAX)
		return false;
	ui_unlock(app->ui);
	rc = preview_doc_text(document->doc, source, &text);
	if (rc == EOK && document->links_state[source] == links_none)
		(void) preview_doc_items(document->doc, preview_items_links,
		    source, &items, &nitems);
	ui_lock(app->ui);
	if (rc != EOK) {
		text.chars = NULL;
		text.count = 0;
	}
	add_text(document, source, &text);
	if (document->links_state[source] == links_none) {
		document->links[source] = items;
		document->nlinks[source] = nitems;
		document->links_state[source] = links_loaded;
	}
	if (document->find != NULL && document == app->current)
		view_paint(app);
	return true;
}

/** Look for the searched text on one more page. */
static bool work_search(document_t *document)
{
	size_t source = search_job(document);
	pdf_text_t text = { NULL, 0 };
	errno_t rc;

	if (source == SIZE_MAX)
		return false;
	if (document_text(document, source) != NULL) {
		search_found(document, source, document_text(document, source));
		return true;
	}
	ui_unlock(document->app->ui);
	rc = preview_doc_text(document->doc, source, &text);
	ui_lock(document->app->ui);
	if (rc != EOK) {
		text.chars = NULL;
		text.count = 0;
	}
	add_text(document, source, &text);
	search_found(document, source, &text);
	return true;
}

static bool work_items(document_t *document)
{
	app_t *app = document->app;

	if (document->items_loaded)
		return false;
	ui_unlock(app->ui);
	(void) preview_doc_items(document->doc, preview_items_info, 0,
	    &document->info, &document->ninfo);
	(void) preview_doc_items(document->doc, preview_items_outline, 0,
	    &document->outline, &document->noutline);
	ui_lock(app->ui);
	document->items_loaded = true;
	if (document == app->current)
		side_paint(app);
	return true;
}

/** Do the most important work.
 *
 * @return @c false if there is not any
 */
static bool work(document_t *document)
{
	if (document->state == doc_loading) {
		work_open(document);
		return true;
	}
	if (document->state != doc_ready)
		return false;
	if (work_changes(document))
		return true;
	if (document->op.kind != op_none) {
		work_op(document);
		return true;
	}
	return work_tile(document) || work_text(document) ||
	    work_search(document) || work_items(document);
}

static errno_t worker(void *arg)
{
	document_t *document = (document_t *) arg;
	ui_t *ui = document->app->ui;

	ui_lock(ui);
	while (!document->closed) {
		bool more = work(document);

		ui_unlock(ui);
		if (!more)
			fibril_semaphore_down(&document->work);
		ui_lock(ui);
	}
	document_destroy(document);
	ui_unlock(ui);
	return EOK;
}

/** Tell the worker that something has changed. */
void document_wake(document_t *document)
{
	/* Do not finish what is not visible any more */
	if (document->drawing != NULL && (document->closed ||
	    document != document->app->current ||
	    !view_needs(document, document->drawing)))
		preview_doc_cancel(document->doc);
	fibril_semaphore_up(&document->work);
}

/** Start work requested by a command. */
void document_start(document_t *document, op_t *op)
{
	op_fini(&document->op);
	document->op = *op;
	if (document->drawing != NULL)
		preview_doc_cancel(document->doc);
	document_wake(document);
}

/** Open document in a new tab.
 *
 * @param page Page from zero or @c SIZE_MAX
 * @return Document or @c NULL if out of memory
 */
document_t *document_open(app_t *app, const char *path, size_t page)
{
	document_t *document = calloc(1, sizeof(document_t));
	fid_t fibril;

	if (document == NULL)
		return NULL;
	link_initialize(&document->link);
	fibril_semaphore_initialize(&document->work, 0);
	document->app = app;
	document->path = str_dup(path);
	document->first_page = page;
	document->mode = zoom_width;
	document->zoom = 100;
	document->sel_note = SIZE_MAX;
	fibril = document->path != NULL ? fibril_create(worker, document) : 0;
	if (fibril == 0) {
		free(document->path);
		free(document);
		return NULL;
	}
	list_append(&document->link, &app->documents);
	fibril_add_ready(fibril);
	return document;
}

/** Close document. It is destroyed later. */
void document_close(document_t *document)
{
	list_remove(&document->link);
	document->closed = true;
	document_wake(document);
}

/** Try to open document again with a password. */
void document_retry(document_t *document, const char *password)
{
	free(document->password);
	document->password = str_dup(password);
	document->state = doc_loading;
	document_wake(document);
}

/** @}
 */
