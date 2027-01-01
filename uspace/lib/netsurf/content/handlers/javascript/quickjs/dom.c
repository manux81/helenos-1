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
 * Nodes of the document for scripts.
 *
 * Only what has to be fast or needs libdom is here, the rest is in web.js.
 * The object of a node exists as long as the node can be found again, because
 * scripts add their own properties to it.
 */

#include <assert.h>
#include <ctype.h>
#include <stdlib.h>
#include <string.h>

#include "javascript/quickjs/binding.h"

#define HTML_NS "http://www.w3.org/1999/xhtml"
#define SVG_NS "http://www.w3.org/2000/svg"
/** Elements of XML which have no namespace, libdom takes them for HTML */
#define NO_NS "none"

/** Number of new nodes after which unused ones are looked for */
#define SWEEP_COUNT 8000

JSClassID qjs_node_class;


static struct jsthread *thread_of(JSContext *ctx)
{
	return JS_GetContextOpaque(ctx);
}


static size_t hash_node(const struct dom_node *node)
{
	uintptr_t p = (uintptr_t) node >> 4;

	return p ^ (p >> 9) ^ (p >> 18);
}


/** Find a node or a place for it. */
static qjs_entry_t *find_entry(struct jsthread *t, struct dom_node *node)
{
	size_t i = hash_node(node) & (t->nodes_size - 1);

	while (t->nodes[i].node != NULL && t->nodes[i].node != node) {
		i = (i + 1) & (t->nodes_size - 1);
	}

	return &t->nodes[i];
}


/** Is the node in a tree which scripts or the page can still reach? */
static bool is_reachable(struct jsthread *t, struct dom_node *node)
{
	struct dom_node *next;

	/* References are held by the tree itself */
	while (node != NULL) {
		qjs_entry_t *e;

		if (node == (struct dom_node *) t->doc) {
			return true;
		}
		e = find_entry(t, node);
		if (e->node != NULL && JS_GetRefCount(e->object) > 1) {
			return true;
		}
		if (dom_node_get_parent_node(node, &next) != DOM_NO_ERR) {
			return true;
		}
		if (next != NULL) {
			dom_node_unref(next);
		}
		node = next;
	}

	return false;
}


/** Make the table greater and forget nodes which are not used. */
static bool rebuild_table(struct jsthread *t)
{
	qjs_entry_t *old = t->nodes;
	size_t old_size = t->nodes_size;
	size_t kept = 0, size;
	bool *keep = NULL;

	if (old_size > 0) {
		keep = calloc(old_size, sizeof(bool));
		if (keep == NULL) {
			return false;
		}
	}
	for (size_t i = 0; i < old_size; i++) {
		keep[i] = old[i].node != NULL && is_reachable(t, old[i].node);
		kept += keep[i] ? 1 : 0;
	}

	size = 1024;
	while (size < (kept + SWEEP_COUNT) * 2) {
		size *= 2;
	}
	t->nodes = calloc(size, sizeof(qjs_entry_t));
	if (t->nodes == NULL) {
		t->nodes = old;
		free(keep);
		return false;
	}
	t->nodes_size = size;
	t->nodes_count = kept;
	t->nodes_limit = kept + SWEEP_COUNT;
	for (size_t i = 0; i < old_size; i++) {
		if (keep[i]) {
			*find_entry(t, old[i].node) = old[i];
		}
	}
	/* Objects can free others, the table has to be ready by now */
	for (size_t i = 0; i < old_size; i++) {
		if (old[i].node != NULL && !keep[i]) {
			JS_FreeValue(t->ctx, old[i].object);
		}
	}
	free(old);
	free(keep);

	return true;
}


static void node_finalizer(JSRuntime *rt, JSValueConst v)
{
	struct dom_node *node = JS_GetOpaque(v, qjs_node_class);

	if (node != NULL) {
		dom_node_unref(node);
	}
}


static JSClassDef node_class = {
	"Node",
	.finalizer = node_finalizer
};


/** Get a text of libdom and forget it. */
static JSValue take_string(JSContext *ctx, dom_exception exc, dom_string *s)
{
	JSValue v;

	if (exc != DOM_NO_ERR || s == NULL) {
		return JS_NULL;
	}
	v = JS_NewStringLen(ctx, dom_string_data(s),
			dom_string_byte_length(s));
	dom_string_unref(s);

	return v;
}


/** Make a text of libdom. */
static dom_string *to_string(JSContext *ctx, JSValueConst v)
{
	dom_string *s = NULL;
	size_t size;
	const char *text = JS_ToCStringLen(ctx, &size, v);

	if (text == NULL) {
		return NULL;
	}
	if (dom_string_create((const uint8_t *) text, size, &s) !=
			DOM_NO_ERR) {
		s = NULL;
		JS_ThrowOutOfMemory(ctx);
	}
	JS_FreeCString(ctx, text);

	return s;
}


/** Is an element from a namespace? Those without one are from HTML. */
static bool is_namespace(struct dom_node *node, const char *name)
{
	dom_string *ns = NULL;
	bool same;

	if (dom_node_get_namespace(node, &ns) != DOM_NO_ERR || ns == NULL) {
		return strcmp(name, HTML_NS) == 0;
	}
	same = dom_string_byte_length(ns) == strlen(name) &&
		memcmp(dom_string_data(ns), name, strlen(name)) == 0;
	dom_string_unref(ns);

	return same;
}


/** Is an element from HTML? Other ones have names with case. */
static bool is_html(struct dom_node *node)
{
	return is_namespace(node, HTML_NS);
}


/** Get a name as a text with small or capital letters. */
static JSValue take_name(JSContext *ctx, dom_string *s, bool upper)
{
	size_t size = dom_string_byte_length(s);
	char buffer[64], *text = size < sizeof(buffer) ? buffer : malloc(size);
	JSValue v;

	if (text == NULL) {
		dom_string_unref(s);
		return JS_ThrowOutOfMemory(ctx);
	}
	for (size_t i = 0; i < size; i++) {
		unsigned char c = dom_string_data(s)[i];

		text[i] = upper ? toupper(c) : tolower(c);
	}
	v = JS_NewStringLen(ctx, text, size);
	if (text != buffer) {
		free(text);
	}
	dom_string_unref(s);

	return v;
}


static JSValue local_name(JSContext *ctx, struct dom_node *node)
{
	dom_string *s = NULL;

	if (dom_node_get_local_name(node, &s) != DOM_NO_ERR || s == NULL) {
		if (dom_node_get_node_name(node, &s) != DOM_NO_ERR ||
				s == NULL) {
			return JS_NULL;
		}
	}
	if (is_html(node)) {
		return take_name(ctx, s, false);
	}

	return take_string(ctx, DOM_NO_ERR, s);
}


/** Find the prototype of a new object. */
static JSValue find_proto(JSContext *ctx, struct dom_node *node)
{
	struct jsthread *t = thread_of(ctx);
	dom_node_type type = DOM_ELEMENT_NODE;
	JSValue name, proto;
	JSAtom atom;

	(void) dom_node_get_node_type(node, &type);
	if (type != DOM_ELEMENT_NODE) {
		return JS_GetPropertyUint32(ctx, t->protos, type);
	}
	if (!is_html(node)) {
		return JS_GetPropertyUint32(ctx, t->protos,
				is_namespace(node, SVG_NS) ? 0 : 5);
	}
	name = local_name(ctx, node);
	atom = JS_ValueToAtom(ctx, name);
	JS_FreeValue(ctx, name);
	proto = JS_GetProperty(ctx, t->tags, atom);
	JS_FreeAtom(ctx, atom);
	if (!JS_IsObject(proto)) {
		proto = JS_GetPropertyUint32(ctx, t->protos, type);
	}

	return proto;
}


/* exported function documented in binding.h, it does not take the node */
JSValue qjs_wrap(JSContext *ctx, struct dom_node *node)
{
	struct jsthread *t = thread_of(ctx);
	qjs_entry_t *e;
	JSValue proto, object;

	if (node == NULL) {
		return JS_NULL;
	}

	e = find_entry(t, node);
	if (e->node != NULL) {
		return JS_DupValue(ctx, e->object);
	}

	proto = find_proto(ctx, node);
	object = JS_NewObjectProtoClass(ctx, proto, qjs_node_class);
	JS_FreeValue(ctx, proto);
	if (JS_IsException(object)) {
		return object;
	}
	JS_SetOpaque(object, dom_node_ref(node));

	if (t->nodes_count >= t->nodes_limit && !rebuild_table(t)) {
		JS_FreeValue(ctx, object);
		return JS_ThrowOutOfMemory(ctx);
	}
	e = find_entry(t, node);
	e->node = node;
	e->object = JS_DupValue(ctx, object);
	t->nodes_count++;

	return object;
}


/** Make an object and drop the reference of the caller. */
static JSValue take_node(JSContext *ctx, dom_exception exc,
		struct dom_node *node)
{
	JSValue v;

	if (exc != DOM_NO_ERR || node == NULL) {
		return JS_NULL;
	}
	v = qjs_wrap(ctx, node);
	dom_node_unref(node);

	return v;
}


/* exported function documented in binding.h */
struct dom_node *qjs_node(JSContext *ctx, JSValueConst v)
{
	return JS_GetOpaque2(ctx, v, qjs_node_class);
}


/** Throw an exception of the DOM. */
static JSValue throw_dom(JSContext *ctx, dom_exception exc)
{
	struct jsthread *t = thread_of(ctx);
	const char *name = "InvalidStateError";
	JSValue args[2], f, error;

	switch (exc & 0xff) {
	case DOM_HIERARCHY_REQUEST_ERR:
		name = "HierarchyRequestError";
		break;
	case DOM_NOT_FOUND_ERR:
		name = "NotFoundError";
		break;
	case DOM_INVALID_CHARACTER_ERR:
		name = "InvalidCharacterError";
		break;
	case DOM_WRONG_DOCUMENT_ERR:
		name = "WrongDocumentError";
		break;
	case DOM_NOT_SUPPORTED_ERR:
		name = "NotSupportedError";
		break;
	default:
		break;
	}
	args[0] = JS_NewString(ctx, "The operation is not possible");
	args[1] = JS_NewString(ctx, name);
	f = JS_GetPropertyStr(ctx, t->ns, "error");
	error = JS_Call(ctx, f, JS_UNDEFINED, 2, (JSValueConst *) args);
	JS_FreeValue(ctx, f);
	JS_FreeValue(ctx, args[0]);
	JS_FreeValue(ctx, args[1]);
	if (JS_IsException(error)) {
		return error;
	}

	return JS_Throw(ctx, error);
}


/** Make an array with children of a node, null if nobody wants to know. */
static JSValue children_for_change(JSContext *ctx, struct dom_node *node)
{
	struct dom_node *child = NULL, *next;
	uint32_t count = 0;
	JSValue list;

	if (!thread_of(ctx)->watching) {
		return JS_NULL;
	}
	list = JS_NewArray(ctx);
	(void) dom_node_get_first_child(node, &child);
	while (child != NULL) {
		JS_SetPropertyUint32(ctx, list, count++, qjs_wrap(ctx, child));
		next = NULL;
		(void) dom_node_get_next_sibling(child, &next);
		dom_node_unref(child);
		child = next;
	}

	return list;
}


/** Make an array with one node. */
static JSValue list_of(JSContext *ctx, struct dom_node *node)
{
	JSValue list = JS_NewArray(ctx);

	JS_SetPropertyUint32(ctx, list, 0, qjs_wrap(ctx, node));

	return list;
}


/** Tell observers about a change, this takes the values. */
static void tell_change(JSContext *ctx, const char *what,
		struct dom_node *target, JSValue added, JSValue removed,
		JSValue name, JSValue old)
{
	JSValue args[6] = { JS_NewString(ctx, what), qjs_wrap(ctx, target),
			added, removed, name, old };
	JSValue f = JS_GetPropertyStr(ctx, thread_of(ctx)->ns, "changed");
	JSValue v = JS_Call(ctx, f, JS_UNDEFINED, 6, (JSValueConst *) args);

	if (JS_IsException(v)) {
		JS_FreeValue(ctx, JS_GetException(ctx));
	}
	JS_FreeValue(ctx, v);
	JS_FreeValue(ctx, f);
	for (int i = 0; i < 6; i++) {
		JS_FreeValue(ctx, args[i]);
	}
}


/* Properties of nodes -------------------------------------------------------*/

enum {
	next_sibling, previous_sibling, parent_node, first_child, last_child,
	owner_document
};

static JSValue get_relative(JSContext *ctx, JSValueConst this, int which)
{
	struct dom_node *node = qjs_node(ctx, this), *other = NULL;
	dom_exception exc = DOM_NO_ERR;

	if (node == NULL) {
		return JS_EXCEPTION;
	}
	switch (which) {
	case next_sibling:
		exc = dom_node_get_next_sibling(node, &other);
		break;
	case previous_sibling:
		exc = dom_node_get_previous_sibling(node, &other);
		break;
	case parent_node:
		exc = dom_node_get_parent_node(node, &other);
		break;
	case first_child:
		exc = dom_node_get_first_child(node, &other);
		break;
	case last_child:
		exc = dom_node_get_last_child(node, &other);
		break;
	case owner_document:
		if (node == (struct dom_node *) thread_of(ctx)->doc) {
			return JS_NULL;
		}
		other = dom_node_ref((struct dom_node *) thread_of(ctx)->doc);
		break;
	}

	return take_node(ctx, exc, other);
}


static bool is_element(struct dom_node *node)
{
	dom_node_type type;

	return dom_node_get_node_type(node, &type) == DOM_NO_ERR &&
		type == DOM_ELEMENT_NODE;
}


/** Find an element among relatives, so that no objects are made for texts. */
static JSValue get_element(JSContext *ctx, JSValueConst this, int which)
{
	struct dom_node *node = qjs_node(ctx, this), *other = NULL, *next;
	dom_exception exc;
	bool forward = which == next_sibling || which == first_child;

	if (node == NULL) {
		return JS_EXCEPTION;
	}
	switch (which) {
	case next_sibling:
		exc = dom_node_get_next_sibling(node, &other);
		break;
	case previous_sibling:
		exc = dom_node_get_previous_sibling(node, &other);
		break;
	case parent_node:
		exc = dom_node_get_parent_node(node, &other);
		if (exc == DOM_NO_ERR && other != NULL &&
				!is_element(other)) {
			dom_node_unref(other);
			other = NULL;
		}
		return take_node(ctx, exc, other);
	case first_child:
		exc = dom_node_get_first_child(node, &other);
		break;
	default:
		exc = dom_node_get_last_child(node, &other);
		break;
	}
	while (exc == DOM_NO_ERR && other != NULL && !is_element(other)) {
		next = NULL;
		exc = forward ? dom_node_get_next_sibling(other, &next) :
				dom_node_get_previous_sibling(other, &next);
		dom_node_unref(other);
		other = next;
	}

	return take_node(ctx, exc, other);
}


/** Make an array with children, only elements if the argument is true. */
static JSValue node_children(JSContext *ctx, JSValueConst this, int argc,
		JSValueConst *argv)
{
	struct dom_node *node = qjs_node(ctx, this), *child = NULL, *next;
	bool elements = JS_ToBool(ctx, argv[0]);
	uint32_t count = 0;
	JSValue list;

	if (node == NULL) {
		return JS_EXCEPTION;
	}
	list = JS_NewArray(ctx);
	if (dom_node_get_first_child(node, &child) != DOM_NO_ERR) {
		return list;
	}
	while (child != NULL) {
		if (!elements || is_element(child)) {
			JS_SetPropertyUint32(ctx, list, count++,
					qjs_wrap(ctx, child));
		}
		next = NULL;
		(void) dom_node_get_next_sibling(child, &next);
		dom_node_unref(child);
		child = next;
	}

	return list;
}


enum { node_type, node_name, node_local_name, node_namespace };

static JSValue get_info(JSContext *ctx, JSValueConst this, int which)
{
	struct dom_node *node = qjs_node(ctx, this);
	dom_node_type type = 0;
	dom_string *s = NULL;
	dom_exception exc;

	if (node == NULL) {
		return JS_EXCEPTION;
	}
	(void) dom_node_get_node_type(node, &type);
	switch (which) {
	case node_type:
		return JS_NewInt32(ctx, type);
	case node_name:
		if (dom_node_get_node_name(node, &s) != DOM_NO_ERR ||
				s == NULL) {
			return JS_NULL;
		}
		if (type == DOM_ELEMENT_NODE && is_html(node)) {
			return take_name(ctx, s, true);
		}
		return take_string(ctx, DOM_NO_ERR, s);
	case node_local_name:
		return local_name(ctx, node);
	default:
		if (is_html(node)) {
			return JS_NewString(ctx, HTML_NS);
		}
		if (is_namespace(node, NO_NS)) {
			return JS_NULL;
		}
		exc = dom_node_get_namespace(node, &s);
		return take_string(ctx, exc, s);
	}
}


static JSValue get_value(JSContext *ctx, JSValueConst this)
{
	struct dom_node *node = qjs_node(ctx, this);
	dom_string *s = NULL;
	dom_exception exc;

	if (node == NULL) {
		return JS_EXCEPTION;
	}
	exc = dom_node_get_node_value(node, &s);
	if (exc == DOM_NO_ERR && s == NULL) {
		dom_node_type type = 0;

		(void) dom_node_get_node_type(node, &type);
		if (type == DOM_TEXT_NODE || type == DOM_COMMENT_NODE ||
				type == DOM_CDATA_SECTION_NODE || type ==
				DOM_PROCESSING_INSTRUCTION_NODE) {
			return JS_NewString(ctx, "");
		}
	}

	return take_string(ctx, exc, s);
}


static JSValue set_value(JSContext *ctx, JSValueConst this, JSValueConst v)
{
	struct dom_node *node = qjs_node(ctx, this);
	dom_node_type type = 0;
	dom_string *s = NULL;
	dom_exception exc;
	JSValue old = JS_NULL;

	thread_of(ctx)->version++;
	if (node == NULL) {
		return JS_EXCEPTION;
	}
	(void) dom_node_get_node_type(node, &type);
	if (type != DOM_TEXT_NODE && type != DOM_COMMENT_NODE &&
			type != DOM_CDATA_SECTION_NODE &&
			type != DOM_PROCESSING_INSTRUCTION_NODE) {
		return JS_UNDEFINED;
	}
	if (JS_IsNull(v)) {
		(void) dom_string_create(NULL, 0, &s);
	} else {
		s = to_string(ctx, v);
	}
	if (s == NULL) {
		return JS_EXCEPTION;
	}
	if (thread_of(ctx)->watching) {
		old = get_value(ctx, this);
	}
	/* This one tells others about the change, nodeValue does not */
	exc = type == DOM_PROCESSING_INSTRUCTION_NODE ?
			dom_node_set_node_value(node, s) :
			dom_characterdata_set_data((dom_characterdata *) node,
			s);
	dom_string_unref(s);
	if (thread_of(ctx)->watching) {
		tell_change(ctx, "t", node, JS_NULL, JS_NULL, JS_NULL, old);
	}

	return exc == DOM_NO_ERR ? JS_UNDEFINED : throw_dom(ctx, exc);
}


/** Remove all children. */
static void remove_children(struct dom_node *node)
{
	struct dom_node *child = NULL, *removed;

	while (dom_node_get_first_child(node, &child) == DOM_NO_ERR &&
			child != NULL) {
		dom_exception exc = dom_node_remove_child(node, child,
				&removed);

		dom_node_unref(child);
		child = NULL;
		if (exc != DOM_NO_ERR) {
			break;
		}
		dom_node_unref(removed);
	}
}


static JSValue get_text(JSContext *ctx, JSValueConst this)
{
	struct dom_node *node = qjs_node(ctx, this);
	dom_node_type type = 0;
	dom_string *s = NULL;
	dom_exception exc;
	JSValue v;

	if (node == NULL) {
		return JS_EXCEPTION;
	}
	(void) dom_node_get_node_type(node, &type);
	if (type == DOM_DOCUMENT_NODE) {
		return JS_NULL;
	}
	if (type != DOM_ELEMENT_NODE && type != DOM_DOCUMENT_FRAGMENT_NODE) {
		return get_value(ctx, this);
	}
	exc = dom_node_get_text_content(node, &s);
	v = take_string(ctx, exc, s);

	return JS_IsNull(v) ? JS_NewString(ctx, "") : v;
}


static JSValue set_text(JSContext *ctx, JSValueConst this, JSValueConst v)
{
	struct jsthread *t = thread_of(ctx);
	struct dom_node *node = qjs_node(ctx, this), *added = NULL;
	struct dom_text *text = NULL;
	dom_node_type type = 0;
	dom_string *s = NULL;
	JSValue removed;

	thread_of(ctx)->version++;
	if (node == NULL) {
		return JS_EXCEPTION;
	}
	(void) dom_node_get_node_type(node, &type);
	if (type != DOM_ELEMENT_NODE && type != DOM_DOCUMENT_FRAGMENT_NODE) {
		return set_value(ctx, this, v);
	}
	if (!JS_IsNull(v)) {
		s = to_string(ctx, v);
		if (s == NULL) {
			return JS_EXCEPTION;
		}
	}
	removed = children_for_change(ctx, node);
	remove_children(node);
	if (s != NULL) {
		if (dom_string_byte_length(s) > 0 &&
				dom_document_create_text_node(t->doc, s,
				&text) == DOM_NO_ERR) {
			if (dom_node_append_child(node,
					(struct dom_node *) text, &added) ==
					DOM_NO_ERR) {
				dom_node_unref(added);
			}
			dom_node_unref(text);
		}
		dom_string_unref(s);
	}
	if (t->watching) {
		tell_change(ctx, "c", node, children_for_change(ctx, node),
				removed, JS_NULL, JS_NULL);
	}

	return JS_UNDEFINED;
}


/* Changes of the tree -------------------------------------------------------*/

enum { insert_before, append_child, replace_child };

static JSValue insert(JSContext *ctx, JSValueConst this, int argc,
		JSValueConst *argv, int how)
{
	struct dom_node *node = qjs_node(ctx, this);
	struct dom_node *child = qjs_node(ctx, argv[0]);
	struct dom_node *other = NULL, *result = NULL, *from = NULL;
	dom_node_type type = 0;
	dom_exception exc;
	JSValue added = JS_NULL;
	bool watching = thread_of(ctx)->watching;

	thread_of(ctx)->version++;
	if (node == NULL || child == NULL) {
		return JS_EXCEPTION;
	}
	if (how != append_child && !JS_IsNull(argv[1]) &&
			!JS_IsUndefined(argv[1])) {
		other = qjs_node(ctx, argv[1]);
		if (other == NULL) {
			return JS_EXCEPTION;
		}
	}
	if (how == insert_before && other == child) {
		return JS_DupValue(ctx, argv[0]);
	}
	if (watching) {
		(void) dom_node_get_node_type(child, &type);
		(void) dom_node_get_parent_node(child, &from);
		added = type == DOM_DOCUMENT_FRAGMENT_NODE ?
				children_for_change(ctx, child) :
				list_of(ctx, child);
	}
	if (how == replace_child) {
		exc = dom_node_replace_child(node, child, other, &result);
	} else if (other == NULL) {
		exc = dom_node_append_child(node, child, &result);
	} else {
		exc = dom_node_insert_before(node, child, other, &result);
	}
	if (exc == DOM_NO_ERR && result != NULL) {
		dom_node_unref(result);
	}
	if (watching) {
		if (exc == DOM_NO_ERR) {
			if (from != NULL) {
				tell_change(ctx, "c", from, JS_NULL,
						list_of(ctx, child), JS_NULL,
						JS_NULL);
			}
			tell_change(ctx, "c", node, added,
					how == replace_child ?
					list_of(ctx, other) : JS_NULL,
					JS_NULL, JS_NULL);
		} else {
			JS_FreeValue(ctx, added);
		}
		if (from != NULL) {
			dom_node_unref(from);
		}
	}
	if (exc != DOM_NO_ERR) {
		return throw_dom(ctx, exc);
	}

	return JS_DupValue(ctx, argv[how == replace_child ? 1 : 0]);
}


static JSValue remove_child(JSContext *ctx, JSValueConst this, int argc,
		JSValueConst *argv)
{
	struct dom_node *node = qjs_node(ctx, this);
	struct dom_node *child = qjs_node(ctx, argv[0]);
	struct dom_node *result = NULL;
	dom_exception exc;

	thread_of(ctx)->version++;
	if (node == NULL || child == NULL) {
		return JS_EXCEPTION;
	}
	exc = dom_node_remove_child(node, child, &result);
	if (exc != DOM_NO_ERR) {
		return throw_dom(ctx, exc);
	}
	if (result != NULL) {
		dom_node_unref(result);
	}
	if (thread_of(ctx)->watching) {
		tell_change(ctx, "c", node, JS_NULL, list_of(ctx, child),
				JS_NULL, JS_NULL);
	}

	return JS_DupValue(ctx, argv[0]);
}


static JSValue clone_node(JSContext *ctx, JSValueConst this, int argc,
		JSValueConst *argv)
{
	struct dom_node *node = qjs_node(ctx, this), *copy = NULL;
	dom_exception exc;

	if (node == NULL) {
		return JS_EXCEPTION;
	}
	exc = dom_node_clone_node(node, JS_ToBool(ctx, argv[0]), &copy);

	return take_node(ctx, exc, copy);
}


static JSValue contains(JSContext *ctx, JSValueConst this, int argc,
		JSValueConst *argv)
{
	struct dom_node *node = qjs_node(ctx, this), *other, *next;

	if (node == NULL) {
		return JS_EXCEPTION;
	}
	other = JS_GetOpaque(argv[0], qjs_node_class);
	if (other != NULL) {
		dom_node_ref(other);
	}
	while (other != NULL && other != node) {
		next = NULL;
		(void) dom_node_get_parent_node(other, &next);
		dom_node_unref(other);
		other = next;
	}
	if (other == NULL) {
		return JS_FALSE;
	}
	dom_node_unref(other);

	return JS_TRUE;
}


/* Elements ------------------------------------------------------------------*/

/** Get the name of an attribute as the document has it. */
static dom_string *to_attribute(JSContext *ctx, struct dom_node *node,
		JSValueConst v)
{
	dom_string *s = to_string(ctx, v), *lower = NULL;
	const char *text;

	if (s == NULL) {
		return NULL;
	}
	text = dom_string_data(s);
	for (size_t i = 0; i < dom_string_byte_length(s); i++) {
		if (text[i] >= 'A' && text[i] <= 'Z') {
			if (is_html(node) && dom_string_tolower(s, true,
					&lower) == DOM_NO_ERR) {
				dom_string_unref(s);
				return lower;
			}
			break;
		}
	}

	return s;
}


enum { get_attribute, has_attribute, remove_attribute };

static JSValue attribute(JSContext *ctx, JSValueConst this, int argc,
		JSValueConst *argv, int what)
{
	struct dom_node *node = qjs_node(ctx, this);
	dom_string *name, *value = NULL;
	dom_exception exc;
	bool has = false;
	JSValue v = JS_UNDEFINED;

	thread_of(ctx)->version++;
	if (node == NULL) {
		return JS_EXCEPTION;
	}
	name = to_attribute(ctx, node, argv[0]);
	if (name == NULL) {
		return JS_EXCEPTION;
	}
	switch (what) {
	case get_attribute:
		exc = dom_element_get_attribute(node, name, &value);
		v = take_string(ctx, exc, value);
		break;
	case has_attribute:
		exc = dom_element_has_attribute(node, name, &has);
		v = JS_NewBool(ctx, exc == DOM_NO_ERR && has);
		break;
	case remove_attribute:
		/* It would tell others about a change */
		exc = dom_element_has_attribute(node, name, &has);
		if (exc != DOM_NO_ERR || !has) {
			break;
		}
		(void) dom_element_get_attribute(node, name, &value);
		(void) dom_element_remove_attribute(node, name);
		if (thread_of(ctx)->watching) {
			tell_change(ctx, "a", node, JS_NULL, JS_NULL,
				take_string(ctx, DOM_NO_ERR,
				dom_string_ref(name)),
				take_string(ctx, DOM_NO_ERR, value));
		} else if (value != NULL) {
			dom_string_unref(value);
		}
		break;
	}
	dom_string_unref(name);

	return v;
}


static JSValue set_attribute(JSContext *ctx, JSValueConst this, int argc,
		JSValueConst *argv)
{
	struct dom_node *node = qjs_node(ctx, this);
	dom_string *name, *value, *old = NULL;
	dom_exception exc = DOM_NO_ERR;

	thread_of(ctx)->version++;
	if (node == NULL) {
		return JS_EXCEPTION;
	}
	name = to_attribute(ctx, node, argv[0]);
	if (name == NULL) {
		return JS_EXCEPTION;
	}
	value = to_string(ctx, argv[1]);
	if (value == NULL) {
		dom_string_unref(name);
		return JS_EXCEPTION;
	}
	/* The page is made again after a change, so there has to be one */
	(void) dom_element_get_attribute(node, name, &old);
	if (old == NULL || !dom_string_isequal(old, value)) {
		exc = dom_element_set_attribute(node, name, value);
	}
	if (thread_of(ctx)->watching && exc == DOM_NO_ERR) {
		tell_change(ctx, "a", node, JS_NULL, JS_NULL, take_string(ctx,
				DOM_NO_ERR, dom_string_ref(name)),
				take_string(ctx, DOM_NO_ERR, old));
	} else if (old != NULL) {
		dom_string_unref(old);
	}
	dom_string_unref(name);
	dom_string_unref(value);

	return exc == DOM_NO_ERR ? JS_UNDEFINED : throw_dom(ctx, exc);
}


/** Get names and values of attributes in one array. */
static JSValue attributes(JSContext *ctx, JSValueConst this, int argc,
		JSValueConst *argv)
{
	struct dom_node *node = qjs_node(ctx, this);
	dom_namednodemap *map = NULL;
	dom_ulong length = 0;
	uint32_t count = 0;
	JSValue list;

	if (node == NULL) {
		return JS_EXCEPTION;
	}
	list = JS_NewArray(ctx);
	if (dom_node_get_attributes(node, &map) != DOM_NO_ERR || map == NULL) {
		return list;
	}
	(void) dom_namednodemap_get_length(map, &length);
	for (dom_ulong i = 0; i < length; i++) {
		dom_attr *attr = NULL;
		dom_string *name = NULL, *value = NULL;

		if (dom_namednodemap_item(map, i, (void *) &attr) !=
				DOM_NO_ERR || attr == NULL) {
			continue;
		}
		if (dom_attr_get_name(attr, &name) == DOM_NO_ERR) {
			(void) dom_attr_get_value(attr, &value);
			JS_SetPropertyUint32(ctx, list, count++,
					take_string(ctx, DOM_NO_ERR, name));
			JS_SetPropertyUint32(ctx, list, count++,
					value == NULL ? JS_NewString(ctx, "") :
					take_string(ctx, DOM_NO_ERR, value));
		}
		dom_node_unref(attr);
	}
	dom_namednodemap_unref(map);

	return list;
}


static JSValue get_html(JSContext *ctx, JSValueConst this, int outer)
{
	struct dom_node *node = qjs_node(ctx, this);

	return node == NULL ? JS_EXCEPTION : qjs_get_html(ctx, node, outer);
}


static JSValue set_html(JSContext *ctx, JSValueConst this, JSValueConst v)
{
	struct dom_node *node = qjs_node(ctx, this);
	const char *text;
	size_t size;
	JSValue removed;

	thread_of(ctx)->version++;
	if (node == NULL) {
		return JS_EXCEPTION;
	}
	text = JS_IsNull(v) ? NULL : JS_ToCStringLen(ctx, &size, v);
	if (text == NULL && !JS_IsNull(v)) {
		return JS_EXCEPTION;
	}
	removed = children_for_change(ctx, node);
	remove_children(node);
	if (text != NULL) {
		if (size > 0) {
			(void) qjs_set_html(node, text, size);
		}
		JS_FreeCString(ctx, text);
	}
	if (thread_of(ctx)->watching) {
		tell_change(ctx, "c", node, children_for_change(ctx, node),
				removed, JS_NULL, JS_NULL);
	}

	return JS_UNDEFINED;
}


enum { query_one, query_all, query_matches, query_closest };

static JSValue query(JSContext *ctx, JSValueConst this, int argc,
		JSValueConst *argv, int what)
{
	struct dom_node *node = qjs_node(ctx, this);
	const char *text;
	JSValue v;

	if (node == NULL) {
		return JS_EXCEPTION;
	}
	text = JS_ToCString(ctx, argv[0]);
	if (text == NULL) {
		return JS_EXCEPTION;
	}
	if (what == query_one || what == query_all) {
		v = qjs_query(ctx, node, text, what == query_all);
	} else {
		v = qjs_matches(ctx, node, text, what == query_closest);
	}
	JS_FreeCString(ctx, text);

	return v;
}


enum { input_value, input_checked, input_selected };

/** Get the state of a control, which is not the same as its attributes. */
static JSValue get_state(JSContext *ctx, JSValueConst this, int argc,
		JSValueConst *argv, int what)
{
	struct dom_node *node = qjs_node(ctx, this);
	dom_html_element_type tag = DOM_HTML_ELEMENT_TYPE__UNKNOWN;
	dom_string *s = NULL;
	dom_exception exc = DOM_NOT_SUPPORTED_ERR;
	bool on = false;

	if (node == NULL) {
		return JS_EXCEPTION;
	}
	(void) dom_html_element_get_tag_type(node, &tag);
	switch (what) {
	case input_checked:
		if (tag == DOM_HTML_ELEMENT_TYPE_INPUT) {
			(void) dom_html_input_element_get_checked(
				(dom_html_input_element *) node, &on);
		}
		return JS_NewBool(ctx, on);
	case input_selected:
		if (tag == DOM_HTML_ELEMENT_TYPE_OPTION) {
			(void) dom_html_option_element_get_selected(
				(dom_html_option_element *) node, &on);
		}
		return JS_NewBool(ctx, on);
	default:
		if (tag == DOM_HTML_ELEMENT_TYPE_INPUT) {
			exc = dom_html_input_element_get_value(
				(dom_html_input_element *) node, &s);
		} else if (tag == DOM_HTML_ELEMENT_TYPE_TEXTAREA) {
			exc = dom_html_text_area_element_get_value(
				(dom_html_text_area_element *) node, &s);
		}
		if (exc == DOM_NO_ERR && s == NULL) {
			return JS_NewString(ctx, "");
		}
		return take_string(ctx, exc, s);
	}
}


static JSValue set_state(JSContext *ctx, JSValueConst this, int argc,
		JSValueConst *argv, int what)
{
	struct jsthread *t = thread_of(ctx);
	struct dom_node *node = qjs_node(ctx, this);
	dom_html_element_type tag = DOM_HTML_ELEMENT_TYPE__UNKNOWN;
	dom_string *s;

	if (node == NULL) {
		return JS_EXCEPTION;
	}
	(void) dom_html_element_get_tag_type(node, &tag);
	switch (what) {
	case input_checked:
		if (tag == DOM_HTML_ELEMENT_TYPE_INPUT) {
			(void) dom_html_input_element_set_checked(
				(dom_html_input_element *) node,
				JS_ToBool(ctx, argv[0]));
			t->host->state_changed(t->page, node);
		}
		return JS_TRUE;
	case input_selected:
		if (tag == DOM_HTML_ELEMENT_TYPE_OPTION) {
			(void) dom_html_option_element_set_selected(
				(dom_html_option_element *) node,
				JS_ToBool(ctx, argv[0]));
			t->host->state_changed(t->page, node);
		}
		return JS_TRUE;
	default:
		s = to_string(ctx, argv[0]);
		if (s == NULL) {
			return JS_EXCEPTION;
		}
		t->host->value_changing(t->page, true);
		if (tag == DOM_HTML_ELEMENT_TYPE_INPUT) {
			(void) dom_html_input_element_set_value(
				(dom_html_input_element *) node, s);
		} else if (tag == DOM_HTML_ELEMENT_TYPE_TEXTAREA) {
			(void) dom_html_text_area_element_set_value(
				(dom_html_text_area_element *) node, s);
		}
		t->host->value_changing(t->page, false);
		dom_string_unref(s);
		return JS_TRUE;
	}
}


/* Document ------------------------------------------------------------------*/

static JSValue get_document_element(JSContext *ctx, JSValueConst this)
{
	struct dom_node *node = qjs_node(ctx, this);
	struct dom_element *root = NULL;
	dom_exception exc;

	if (node == NULL) {
		return JS_EXCEPTION;
	}
	exc = dom_document_get_document_element((struct dom_document *) node,
			&root);

	return take_node(ctx, exc, (struct dom_node *) root);
}


enum { new_element, new_text, new_comment, new_fragment, new_cdata, new_pi };

static JSValue create(JSContext *ctx, JSValueConst this, int argc,
		JSValueConst *argv, int what)
{
	struct dom_document *doc = thread_of(ctx)->doc;
	struct dom_node *node = NULL;
	dom_exception exc;
	dom_string *s = NULL, *data;

	if (what != new_fragment) {
		s = to_string(ctx, argv[0]);
		if (s == NULL) {
			return JS_EXCEPTION;
		}
	}
	switch (what) {
	case new_element:
		exc = dom_document_create_element(doc, s,
				(struct dom_element **) &node);
		break;
	case new_text:
		exc = dom_document_create_text_node(doc, s,
				(struct dom_text **) &node);
		break;
	case new_comment:
		exc = dom_document_create_comment(doc, s,
				(struct dom_comment **) &node);
		break;
	case new_cdata:
		exc = dom_document_create_cdata_section(doc, s,
				(struct dom_cdata_section **) &node);
		break;
	case new_pi:
		data = to_string(ctx, argv[1]);
		if (data == NULL) {
			dom_string_unref(s);
			return JS_EXCEPTION;
		}
		exc = dom_document_create_processing_instruction(doc, s, data,
				(struct dom_processing_instruction **) &node);
		dom_string_unref(data);
		break;
	default:
		exc = dom_document_create_document_fragment(doc,
				(struct dom_document_fragment **) &node);
		break;
	}
	if (s != NULL) {
		dom_string_unref(s);
	}
	if (exc != DOM_NO_ERR) {
		return throw_dom(ctx, exc);
	}

	return take_node(ctx, exc, node);
}


static JSValue create_element_ns(JSContext *ctx, JSValueConst this, int argc,
		JSValueConst *argv)
{
	struct dom_element *node = NULL;
	dom_string *ns, *name;
	dom_exception exc;

	ns = to_string(ctx, argv[0]);
	name = ns != NULL ? to_string(ctx, argv[1]) : NULL;
	if (name == NULL) {
		if (ns != NULL) {
			dom_string_unref(ns);
		}
		return JS_EXCEPTION;
	}
	if (strcmp(dom_string_data(ns), HTML_NS) == 0) {
		exc = dom_document_create_element(thread_of(ctx)->doc, name,
				&node);
	} else {
		exc = dom_document_create_element_ns(thread_of(ctx)->doc, ns,
				name, &node);
	}
	dom_string_unref(ns);
	dom_string_unref(name);
	if (exc != DOM_NO_ERR) {
		return throw_dom(ctx, exc);
	}

	return take_node(ctx, exc, (struct dom_node *) node);
}


/** Make a type of documents: name, public and system identifier. */
static JSValue create_doctype(JSContext *ctx, JSValueConst this, int argc,
		JSValueConst *argv)
{
	struct dom_document_type *node = NULL;
	const char *text[3];
	dom_exception exc = DOM_NO_MEM_ERR;

	for (int i = 0; i < 3; i++) {
		text[i] = JS_ToCString(ctx, argv[i]);
	}
	if (text[0] != NULL && text[1] != NULL && text[2] != NULL) {
		exc = dom_implementation_create_document_type(text[0], text[1],
				text[2], &node);
	}
	for (int i = 0; i < 3; i++) {
		JS_FreeCString(ctx, text[i]);
	}
	if (exc != DOM_NO_ERR) {
		return throw_dom(ctx, exc);
	}

	return take_node(ctx, exc, (struct dom_node *) node);
}


/** Get the public or the system identifier of a type of documents. */
static JSValue doctype_id(JSContext *ctx, JSValueConst this, int argc,
		JSValueConst *argv, int is_system)
{
	struct dom_node *node = qjs_node(ctx, argv[0]);
	dom_node_type type = 0;
	dom_string *s = NULL;
	dom_exception exc;

	if (node == NULL) {
		return JS_EXCEPTION;
	}
	(void) dom_node_get_node_type(node, &type);
	if (type != DOM_DOCUMENT_TYPE_NODE) {
		return JS_NULL;
	}
	exc = is_system ? dom_document_type_get_system_id(node, &s) :
			dom_document_type_get_public_id(node, &s);

	return take_string(ctx, exc, s);
}


static JSValue get_element_by_id(JSContext *ctx, JSValueConst this, int argc,
		JSValueConst *argv)
{
	struct dom_element *node = NULL;
	dom_string *id = to_string(ctx, argv[0]);
	dom_exception exc;

	if (id == NULL) {
		return JS_EXCEPTION;
	}
	exc = dom_document_get_element_by_id(thread_of(ctx)->doc, id, &node);
	dom_string_unref(id);

	return take_node(ctx, exc, (struct dom_node *) node);
}


static const JSCFunctionListEntry node_functions[] = {
	JS_CGETSET_MAGIC_DEF("nextSibling", get_relative, NULL, next_sibling),
	JS_CGETSET_MAGIC_DEF("previousSibling", get_relative, NULL,
			previous_sibling),
	JS_CGETSET_MAGIC_DEF("parentNode", get_relative, NULL, parent_node),
	JS_CGETSET_MAGIC_DEF("parentElement", get_element, NULL, parent_node),
	JS_CGETSET_MAGIC_DEF("firstChild", get_relative, NULL, first_child),
	JS_CGETSET_MAGIC_DEF("lastChild", get_relative, NULL, last_child),
	JS_CGETSET_MAGIC_DEF("ownerDocument", get_relative, NULL,
			owner_document),
	JS_CGETSET_MAGIC_DEF("nextElementSibling", get_element, NULL,
			next_sibling),
	JS_CGETSET_MAGIC_DEF("previousElementSibling", get_element, NULL,
			previous_sibling),
	JS_CGETSET_MAGIC_DEF("firstElementChild", get_element, NULL,
			first_child),
	JS_CGETSET_MAGIC_DEF("lastElementChild", get_element, NULL,
			last_child),
	JS_CGETSET_MAGIC_DEF("nodeType", get_info, NULL, node_type),
	JS_CGETSET_MAGIC_DEF("nodeName", get_info, NULL, node_name),
	JS_CGETSET_DEF("nodeValue", get_value, set_value),
	JS_CGETSET_DEF("textContent", get_text, set_text),
	JS_CFUNC_DEF("listChildren", 1, node_children),
	JS_CFUNC_MAGIC_DEF("insertBefore", 2, insert, insert_before),
	JS_CFUNC_MAGIC_DEF("appendChild", 1, insert, append_child),
	JS_CFUNC_MAGIC_DEF("replaceChild", 2, insert, replace_child),
	JS_CFUNC_DEF("removeChild", 1, remove_child),
	JS_CFUNC_DEF("cloneNode", 1, clone_node),
	JS_CFUNC_DEF("contains", 1, contains),
	JS_CFUNC_MAGIC_DEF("querySelector", 1, query, query_one),
	JS_CFUNC_MAGIC_DEF("queryAll", 1, query, query_all)
};

static const JSCFunctionListEntry element_functions[] = {
	JS_CGETSET_MAGIC_DEF("tagName", get_info, NULL, node_name),
	JS_CGETSET_MAGIC_DEF("localName", get_info, NULL, node_local_name),
	JS_CGETSET_MAGIC_DEF("namespaceURI", get_info, NULL, node_namespace),
	JS_CFUNC_MAGIC_DEF("getAttribute", 1, attribute, get_attribute),
	JS_CFUNC_MAGIC_DEF("hasAttribute", 1, attribute, has_attribute),
	JS_CFUNC_MAGIC_DEF("removeAttribute", 1, attribute, remove_attribute),
	JS_CFUNC_DEF("setAttribute", 2, set_attribute),
	JS_CFUNC_DEF("listAttributes", 0, attributes),
	JS_CGETSET_MAGIC_DEF("outerText", get_html, NULL, 1),
	JS_CFUNC_MAGIC_DEF("matches", 1, query, query_matches),
	JS_CFUNC_MAGIC_DEF("closest", 1, query, query_closest),
	JS_CFUNC_MAGIC_DEF("getValue", 0, get_state, input_value),
	JS_CFUNC_MAGIC_DEF("getChecked", 0, get_state, input_checked),
	JS_CFUNC_MAGIC_DEF("getSelected", 0, get_state, input_selected),
	JS_CFUNC_MAGIC_DEF("setValue", 1, set_state, input_value),
	JS_CFUNC_MAGIC_DEF("setChecked", 1, set_state, input_checked),
	JS_CFUNC_MAGIC_DEF("setSelected", 1, set_state, input_selected)
};

static const JSCFunctionListEntry document_functions[] = {
	JS_CGETSET_DEF("documentElement", get_document_element, NULL),
	JS_CFUNC_MAGIC_DEF("createElement", 1, create, new_element),
	JS_CFUNC_MAGIC_DEF("createTextNode", 1, create, new_text),
	JS_CFUNC_MAGIC_DEF("createComment", 1, create, new_comment),
	JS_CFUNC_MAGIC_DEF("createDocumentFragment", 0, create, new_fragment),
	JS_CFUNC_MAGIC_DEF("makeCDATA", 1, create, new_cdata),
	JS_CFUNC_MAGIC_DEF("makePI", 2, create, new_pi),
	JS_CFUNC_DEF("makeDoctype", 3, create_doctype),
	JS_CFUNC_MAGIC_DEF("publicOf", 1, doctype_id, 0),
	JS_CFUNC_MAGIC_DEF("systemOf", 1, doctype_id, 1),
	JS_CFUNC_DEF("createElementNS", 2, create_element_ns),
	JS_CFUNC_DEF("getElementById", 1, get_element_by_id)
};


/* Lists of nodes ------------------------------------------------------------*/

/** List which follows changes of the document */
typedef struct {
	/** Makes an array with the nodes, undefined if it never changes */
	JSValue refresh;
	/** Finds a node by its name, or undefined */
	JSValue find;
	JSValue array;
	uint32_t version;
} live_list_t;

static JSClassID list_class;


static void list_finalizer(JSRuntime *rt, JSValueConst v)
{
	live_list_t *l = JS_GetOpaque(v, list_class);

	if (l != NULL) {
		JS_FreeValueRT(rt, l->refresh);
		JS_FreeValueRT(rt, l->find);
		JS_FreeValueRT(rt, l->array);
		free(l);
	}
}


static void list_mark(JSRuntime *rt, JSValueConst v, JS_MarkFunc *mark)
{
	live_list_t *l = JS_GetOpaque(v, list_class);

	if (l != NULL) {
		JS_MarkValue(rt, l->refresh, mark);
		JS_MarkValue(rt, l->find, mark);
		JS_MarkValue(rt, l->array, mark);
	}
}


/** Get the array of a list as it is now, without a reference. */
static JSValueConst list_array(JSContext *ctx, live_list_t *l)
{
	struct jsthread *t = thread_of(ctx);

	if (!JS_IsUndefined(l->refresh) && (l->version != t->version ||
	    JS_IsUndefined(l->array))) {
		JSValue array = JS_Call(ctx, l->refresh, JS_UNDEFINED, 0, NULL);

		if (JS_IsException(array)) {
			JS_FreeValue(ctx, JS_GetException(ctx));
			array = JS_NewArray(ctx);
		}
		JS_FreeValue(ctx, l->array);
		l->array = array;
		l->version = t->version;
	}

	return l->array;
}


static int64_t list_length(JSContext *ctx, live_list_t *l)
{
	int64_t length = 0;

	(void) JS_GetLength(ctx, list_array(ctx, l), &length);

	return length;
}


static int list_get(JSContext *ctx, JSPropertyDescriptor *desc,
		JSValueConst object, JSAtom name)
{
	live_list_t *l = JS_GetOpaque(object, list_class);
	JSValue v, key;
	uint32_t i;

	if (l == NULL) {
		return 0;
	}
	key = JS_AtomToValue(ctx, name);
	if (JS_IsSymbol(key)) {
		JS_FreeValue(ctx, key);
		return 0;
	}
	if (JS_IsNumber(key)) {
		(void) JS_ToUint32(ctx, &i, key);
		JS_FreeValue(ctx, key);
		v = JS_GetPropertyUint32(ctx, list_array(ctx, l), i);
	} else {
		const char *text = JS_ToCString(ctx, key);
		char *end = NULL;

		if (text != NULL && *text >= '0' && *text <= '9') {
			i = strtoul(text, &end, 10);
			if (*end != '\0') {
				end = NULL;
			}
		}
		JS_FreeCString(ctx, text);
		if (end != NULL) {
			v = JS_GetPropertyUint32(ctx, list_array(ctx, l), i);
		} else if (JS_IsUndefined(l->find)) {
			v = JS_UNDEFINED;
		} else {
			/* Own functions of the list are more important */
			JSValue proto = JS_GetPrototype(ctx, object);
			int has = JS_IsObject(proto) ? JS_HasProperty(ctx,
					proto, name) : 0;

			JS_FreeValue(ctx, proto);
			v = has != 0 ? JS_UNDEFINED : JS_Call(ctx, l->find,
					object, 1, (JSValueConst *) &key);
			if (JS_IsException(v)) {
				JS_FreeValue(ctx, JS_GetException(ctx));
				v = JS_UNDEFINED;
			}
		}
		JS_FreeValue(ctx, key);
	}
	if (JS_IsUndefined(v) || JS_IsNull(v)) {
		return 0;
	}
	if (desc != NULL) {
		desc->flags = JS_PROP_CONFIGURABLE | JS_PROP_ENUMERABLE;
		desc->value = v;
		desc->getter = JS_UNDEFINED;
		desc->setter = JS_UNDEFINED;
	} else {
		JS_FreeValue(ctx, v);
	}

	return 1;
}


static int list_names(JSContext *ctx, JSPropertyEnum **names, uint32_t *count,
		JSValueConst object)
{
	live_list_t *l = JS_GetOpaque(object, list_class);
	int64_t length = l == NULL ? 0 : list_length(ctx, l);

	*names = js_malloc(ctx, sizeof(JSPropertyEnum) * (length + 1));
	if (*names == NULL) {
		return -1;
	}
	for (int64_t i = 0; i < length; i++) {
		(*names)[i].atom = JS_NewAtomUInt32(ctx, i);
		(*names)[i].is_enumerable = true;
	}
	*count = length;

	return 0;
}


static JSClassExoticMethods list_methods = {
	.get_own_property = list_get,
	.get_own_property_names = list_names
};

static JSClassDef list_def = {
	"NodeList",
	.finalizer = list_finalizer,
	.gc_mark = list_mark,
	.exotic = &list_methods
};


/** Make a list: prototype, array or function which makes it, find. */
static JSValue make_list(JSContext *ctx, JSValueConst this, int argc,
		JSValueConst *argv)
{
	live_list_t *l = calloc(1, sizeof(live_list_t));
	bool live = JS_IsFunction(ctx, argv[1]);
	JSValue v;

	if (l == NULL) {
		return JS_ThrowOutOfMemory(ctx);
	}
	l->refresh = live ? JS_DupValue(ctx, argv[1]) : JS_UNDEFINED;
	l->array = live ? JS_UNDEFINED : JS_DupValue(ctx, argv[1]);
	l->find = JS_DupValue(ctx, argv[2]);
	v = JS_NewObjectProtoClass(ctx, argv[0], list_class);
	if (JS_IsException(v)) {
		JS_FreeValue(ctx, l->refresh);
		JS_FreeValue(ctx, l->array);
		JS_FreeValue(ctx, l->find);
		free(l);
		return v;
	}
	JS_SetOpaque(v, l);

	return v;
}


/** Get the array of a list, or its length. */
static JSValue read_list(JSContext *ctx, JSValueConst this, int argc,
		JSValueConst *argv, int length)
{
	live_list_t *l = JS_GetOpaque2(ctx, argv[0], list_class);

	if (l == NULL) {
		return JS_EXCEPTION;
	}
	if (length) {
		return JS_NewInt64(ctx, list_length(ctx, l));
	}

	return JS_DupValue(ctx, list_array(ctx, l));
}


/** Tell which node has the focus, for selectors. */
static JSValue set_focus(JSContext *ctx, JSValueConst this, int argc,
		JSValueConst *argv)
{
	thread_of(ctx)->focus = JS_GetOpaque(argv[0], qjs_node_class);

	return JS_UNDEFINED;
}


/** Add properties of nodes, elements or documents to a prototype. */
static JSValue define(JSContext *ctx, JSValueConst this, int argc,
		JSValueConst *argv, int what)
{
	JSAtom inner;

	switch (what) {
	case 0:
		JS_SetPropertyFunctionList(ctx, argv[0], node_functions,
			sizeof(node_functions) / sizeof(node_functions[0]));
		break;
	case 1:
		JS_SetPropertyFunctionList(ctx, argv[0], element_functions,
			sizeof(element_functions) /
			sizeof(element_functions[0]));
		inner = JS_NewAtom(ctx, "innerHTML");
		JS_DefinePropertyGetSet(ctx, argv[0], inner,
			JS_NewCFunction2(ctx, (JSCFunction *) (void *) get_html,
				"innerHTML", 0, JS_CFUNC_getter_magic, 0),
			JS_NewCFunction2(ctx, (JSCFunction *) (void *) set_html,
				"innerHTML", 1, JS_CFUNC_setter, 0),
			JS_PROP_CONFIGURABLE | JS_PROP_ENUMERABLE);
		JS_FreeAtom(ctx, inner);
		break;
	default:
		JS_SetPropertyFunctionList(ctx, argv[0], document_functions,
			sizeof(document_functions) /
			sizeof(document_functions[0]));
		break;
	}

	return JS_UNDEFINED;
}


/* exported function documented in binding.h */
bool qjs_dom_init(struct jsthread *t)
{
	static const char *const names[] = {
		"defineNode", "defineElement", "defineDocument"
	};

	JS_NewClassID(t->rt, &qjs_node_class);
	if (!JS_IsRegisteredClass(t->rt, qjs_node_class) &&
			JS_NewClass(t->rt, qjs_node_class, &node_class) != 0) {
		return false;
	}
	JS_NewClassID(t->rt, &list_class);
	if (!JS_IsRegisteredClass(t->rt, list_class) &&
			JS_NewClass(t->rt, list_class, &list_def) != 0) {
		return false;
	}
	if (!rebuild_table(t)) {
		return false;
	}
	JS_SetPropertyStr(t->ctx, t->ns, "makeList", JS_NewCFunction(t->ctx,
			make_list, "makeList", 3));
	JS_SetPropertyStr(t->ctx, t->ns, "readList", JS_NewCFunctionMagic(
			t->ctx, read_list, "readList", 1,
			JS_CFUNC_generic_magic, 0));
	JS_SetPropertyStr(t->ctx, t->ns, "listLength", JS_NewCFunctionMagic(
			t->ctx, read_list, "listLength", 1,
			JS_CFUNC_generic_magic, 1));
	JS_SetPropertyStr(t->ctx, t->ns, "setFocus", JS_NewCFunction(t->ctx,
			set_focus, "setFocus", 1));
	for (int i = 0; i < 3; i++) {
		JS_SetPropertyStr(t->ctx, t->ns, names[i], JS_NewCFunctionMagic(
			t->ctx, define, names[i], 1,
			JS_CFUNC_generic_magic, i));
	}

	return true;
}


/* exported function documented in binding.h */
void qjs_dom_fini(struct jsthread *t)
{
	qjs_entry_t *nodes = t->nodes;
	size_t size = t->nodes_size;

	t->nodes = NULL;
	t->nodes_size = 0;
	for (size_t i = 0; i < size; i++) {
		if (nodes[i].node != NULL) {
			JS_FreeValue(t->ctx, nodes[i].object);
		}
	}
	free(nodes);
}
