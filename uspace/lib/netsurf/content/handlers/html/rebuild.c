/*
 * Copyright 2026 Manuele Conti
 *
 * This file is part of NetSurf, http://www.netsurf-browser.org/
 *
 * NetSurf is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; version 2 of the License.
 *
 * NetSurf is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <http://www.gnu.org/licenses/>.
 */

/**
 * \file
 * Boxes of a page are made again after scripts have changed it.
 *
 * All changes which come together are used at once. Pictures and frames which
 * are still in the page are kept, and so is the place of the caret.
 */

#include <assert.h>
#include <netsurf_port.h>
#include <stdlib.h>
#include <string.h>
#include <dom/dom.h>
#include <nsutils/time.h>

#include "utils/corestrings.h"
#include "utils/errors.h"
#include "utils/nsurl.h"
#include "utils/talloc.h"
#include "netsurf/misc.h"
#include "netsurf/content.h"
#include "content/content_protected.h"
#include "content/hlcache.h"
#include "css/select.h"
#include "desktop/frames.h"
#include "desktop/gui_internal.h"
#include "desktop/selection.h"
#include "desktop/textarea.h"

#include "html/html.h"
#include "html/private.h"
#include "html/box.h"
#include "html/box_construct.h"
#include "html/box_inspect.h"
#include "html/css.h"
#include "html/form_internal.h"
#include "html/imagemap.h"
#include "html/interaction.h"
#include "html/object.h"
#include "html/rebuild.h"

/** Shortest delay between a change and its display, in milliseconds */
#define REBUILD_DELAY 20

/** How long a page can make boxes while it is being loaded, in milliseconds */
#define EARLY_LIMIT 5000

/** Parts of the page which belong to its boxes */
struct box_state {
	int *bctx;
	struct box *layout;
	struct form *forms;
	struct content_html_iframe *iframe;
};

/** Result of the last conversion, they never overlap */
static bool converted;


/** Set a result of a conversion which has ended. */
static void html_rebuild_converted(html_content *html, bool success)
{
	html->box_conversion_context = NULL;
	converted = success;
}


/** Forget what depends on boxes that are going to be freed. */
static void html_rebuild_leave_boxes(html_content *html)
{
	union html_drag_owner drag_owner = { .no_owner = true };
	union html_selection_owner selection_owner = { .none = true };
	union html_focus_owner focus_owner = { .self = true };

	if (html->visible_select_menu != NULL) {
		html->visible_select_menu = NULL;
	}
	if (html->drag_type != HTML_DRAG_NONE) {
		html_set_drag_type(html, HTML_DRAG_NONE, drag_owner, NULL);
	}
	if (html->selection_type != HTML_SELECTION_NONE) {
		selection_clear(html->sel, false);
		html_set_selection(html, HTML_SELECTION_NONE,
				selection_owner, true);
	}
	if (html->focus_type != HTML_FOCUS_SELF) {
		html_set_focus(html, HTML_FOCUS_SELF, focus_owner,
				true, 0, 0, 0, NULL);
	}
}


/** Free a tree of boxes. */
static void html_rebuild_free_box(struct box *box)
{
	for (struct box *b = box; b != NULL; b = b->next) {
		struct form_control *gadget = b->gadget;

		html_rebuild_free_box(b->children);

		/* A control without a form has no other owner */
		if (gadget != NULL && gadget->form == NULL &&
		    gadget->box == b) {
			b->gadget = NULL;
			gadget->box = NULL;
			form_free_control(gadget);
		}
	}
}


/** Free what a state owns. */
static void html_rebuild_free_state(struct box_state *state)
{
	struct form *form, *prev;

	html_rebuild_free_box(state->layout);
	for (form = state->forms; form != NULL; form = prev) {
		prev = form->prev;
		form_free(form);
	}
	html_destroy_iframe(state->iframe);
	talloc_free(state->bctx);
}


/** Are frames in the page the same as they were? */
static bool html_rebuild_same_frames(const struct content_html_iframe *a,
		const struct content_html_iframe *b)
{
	for (; a != NULL && b != NULL; a = a->next, b = b->next) {
		if ((a->url == NULL) != (b->url == NULL) ||
		    (a->url != NULL && !nsurl_compare(a->url, b->url,
				NSURL_COMPLETE))) {
			return false;
		}
	}

	return a == NULL && b == NULL;
}


/** Put the caret back to the control where it was. */
static void html_rebuild_focus(html_content *html, dom_node *node, int caret)
{
	struct box *box = box_for_node(node);

	if (box == NULL || box->gadget == NULL || (
	    box->gadget->type != GADGET_TEXTAREA &&
	    box->gadget->type != GADGET_TEXTBOX &&
	    box->gadget->type != GADGET_PASSWORD) ||
	    box->gadget->data.text.ta == NULL) {
		return;
	}

	textarea_set_caret(box->gadget->data.text.ta, caret);
}


/** Make boxes again now. */
static void html_rebuild(void *p)
{
	html_content *html = p;
	struct box_state old, unused;
	struct content_html_object *objects;
	dom_node *focus = NULL;
	dom_node *root = NULL;
	css_select_ctx *select_ctx;
	uint64_t start, end;
	int caret = 0;
	nserror error;

	html->rebuild_pending = false;
	if (html->layout == NULL || !html->had_initial_layout ||
	    html->box_conversion_context != NULL || html->aborted ||
	    html->reflowing || html->frameset != NULL ||
	    (html->base.status != CONTENT_STATUS_READY &&
	    html->base.status != CONTENT_STATUS_DONE)) {
		return;
	}
	if (dom_document_get_document_element(html->document, &root) !=
			DOM_NO_ERR || root == NULL) {
		return;
	}

	html->rebuilding = true;
	html->rebuilds++;
	nsu_getmonotonic_ms(&start);

	if (html->styles_changed || html_css_sheets_changed(html)) {
		if (html_css_new_selection_context(html, &select_ctx) ==
				NSERROR_OK) {
			html_css_free_selection_context(html, html->select_ctx);
			html->select_ctx = select_ctx;
			html_announce_fonts(html);
		}
		html->styles_changed = false;
	}

	if (html->focus_type == HTML_FOCUS_TEXTAREA &&
	    html->focus_owner.textarea->gadget != NULL &&
	    html->focus_owner.textarea->node != NULL) {
		focus = dom_node_ref(html->focus_owner.textarea->node);
		caret = textarea_get_caret(html->focus_owner.textarea->
				gadget->data.text.ta);
	}
	html_rebuild_leave_boxes(html);

	old.bctx = html->bctx;
	old.layout = html->layout;
	old.forms = html->forms;
	old.iframe = html->iframe;
	objects = html->object_list;

	html->bctx = NULL;
	html->layout = NULL;
	html->forms = html_forms_get_forms(html->encoding,
			(dom_html_document *) html->document);
	for (struct form *f = html->forms; f != NULL; f = f->prev) {
		html_resolve_form(html, f);
	}
	html->iframe = NULL;
	html->object_list = NULL;
	html->old_objects = objects;

	converted = false;
	error = dom_to_box_now(root, html, html_rebuild_converted,
			&html->box_conversion_context);
	dom_node_unref(root);

	if (error != NSERROR_OK || !converted || html->layout == NULL) {
		/* The page stays as it was, but without pictures */
		unused.bctx = html->bctx;
		unused.layout = html->layout;
		unused.forms = html->forms;
		unused.iframe = html->iframe;
		html->bctx = old.bctx;
		html->layout = old.layout;
		html->forms = old.forms;
		html->iframe = old.iframe;
		html_object_return_objects(html);
		html_rebuild_free_state(&unused);
		if (focus != NULL) {
			dom_node_unref(focus);
		}
		html->rebuilding = false;
		return;
	}

	imagemap_destroy(html);
	(void) imagemap_extract(html);

	/* Windows of frames need their new boxes before the layout */
	if (html->bw != NULL && html_rebuild_same_frames(old.iframe,
			html->iframe)) {
		browser_window_move_iframes(html->bw, html->iframe);
	} else if (html->bw != NULL) {
		browser_window_destroy_iframes(html->bw);
	}

	html_object_free_old_objects(html);
	html_rebuild_free_state(&old);

	if (html->base.active > 0) {
		html->base.status = CONTENT_STATUS_READY;
	}
	content__reformat(&html->base, false, html->base.available_width,
			html->base.available_height);
	if (html->bw != NULL && html->iframe != NULL &&
	    !browser_window_has_iframes(html->bw)) {
		browser_window_create_iframes(html->bw);
	}

	if (focus != NULL) {
		html_rebuild_focus(html, focus, caret);
		dom_node_unref(focus);
	}

	html->rebuilding = false;
	nsu_getmonotonic_ms(&end);
	html->rebuild_time = end - start;
}


/* exported function documented in html/rebuild.h */
void html_leave_early(html_content *html)
{
	struct box_state old;

	if (!html->early) {
		return;
	}

	old.bctx = html->bctx;
	old.layout = html->layout;
	old.forms = html->forms;
	old.iframe = html->iframe;
	html->bctx = NULL;
	html->layout = NULL;
	html->forms = NULL;
	html->iframe = NULL;
	html_rebuild_free_state(&old);

	html_css_free_selection_context(html, html->select_ctx);
	html->select_ctx = NULL;
	html->unit_len_ctx.root_style = NULL;
	html->had_initial_layout = false;
	html->early = false;
}


/* exported function documented in html/rebuild.h */
void html_layout_early(html_content *html)
{
	dom_node *root = NULL;
	dom_string *name = NULL;
	char *encoding = html->encoding;
	uint64_t start, end;
	bool usable;

	if (html->early && (!html->early_old ||
	    html->early_time > EARLY_LIMIT)) {
		return;
	}
	if ((!html->early && (html->layout != NULL ||
	    html->select_ctx != NULL)) || html->rebuilding ||
	    html->box_conversion_context != NULL || html->aborted ||
	    html->bw != NULL || html->frameset != NULL ||
	    html->base.status != CONTENT_STATUS_LOADING ||
	    html->stylesheet_count == 0 ||
	    html->stylesheets[STYLESHEET_BASE].sheet == NULL) {
		return;
	}
	if (dom_document_get_document_element(html->document, &root) !=
			DOM_NO_ERR || root == NULL) {
		return;
	}
	usable = dom_node_get_node_name(root, &name) == DOM_NO_ERR &&
			name != NULL && dom_string_caseless_lwc_isequal(name,
			corestring_lwc_html);
	if (name != NULL) {
		dom_string_unref(name);
	}
	if (!usable) {
		dom_node_unref(root);
		return;
	}

	nsu_getmonotonic_ms(&start);
	html_leave_early(html);
	if (html_css_new_selection_context(html, &html->select_ctx) !=
			NSERROR_OK) {
		html->select_ctx = NULL;
		dom_node_unref(root);
		return;
	}

	/* Nothing of this is shown, so there is nobody to tell about it */
	html->rebuilding = true;
	html->early = true;
	html->rebuilds++;
	html->early_old = false;
	html->styles_changed = false;
	html_get_dimensions(html);

	if (html->encoding == NULL) {
		html->encoding = strdup("UTF-8");
	}
	html->forms = html_forms_get_forms(html->encoding,
			(dom_html_document *) html->document);
	for (struct form *f = html->forms; f != NULL; f = f->prev) {
		(void) html_resolve_form(html, f);
	}
	converted = false;
	if (dom_to_box_now(root, html, html_rebuild_converted,
			&html->box_conversion_context) != NSERROR_OK ||
			!converted || html->layout == NULL) {
		html_leave_early(html);
	} else {
		html_layout(html, FIXTOINT(html->media.width),
				FIXTOINT(html->media.height));
	}
	if (encoding == NULL) {
		/* The right one is known at the end of the document */
		free(html->encoding);
		html->encoding = NULL;
	}
	dom_node_unref(root);
	html->rebuilding = false;

	nsu_getmonotonic_ms(&end);
	html->early_time += end - start;
}


/* exported function documented in html/rebuild.h */
void html_rebuild_later(html_content *html, bool styles)
{
	int delay;

	if (styles) {
		html->styles_changed = true;
	}
	if (html->early) {
		html->early_old = true;
		return;
	}
	if (html->rebuild_pending || html->layout == NULL) {
		return;
	}

	/* Scripts can change the page all the time, leave some for others */
	delay = html->rebuild_time * 3;
	if (delay < REBUILD_DELAY) {
		delay = REBUILD_DELAY;
	}
	html->rebuild_pending =
		guit->misc->schedule(delay, html_rebuild, html) == NSERROR_OK;
}


/* exported function documented in html/rebuild.h */
void html_rebuild_now(html_content *html)
{
	if (html->rebuild_pending && !html->rebuilding) {
		html_rebuild_cancel(html);
		html_rebuild(html);
	}
}


/* exported function documented in html/rebuild.h */
void html_rebuild_cancel(html_content *html)
{
	if (html->rebuild_pending) {
		guit->misc->schedule(-1, html_rebuild, html);
		html->rebuild_pending = false;
	}
}
