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
 * Interface between parts of the binding of QuickJS.
 *
 * The parts which know only the DOM do not use anything else of NetSurf, they
 * can be tried without it.
 */

#ifndef NETSURF_JAVASCRIPT_QUICKJS_BINDING_H
#define NETSURF_JAVASCRIPT_QUICKJS_BINDING_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <dom/dom.h>
#include <libcss/libcss.h>
#include <quickjs.h>

#include "javascript/js.h"

/** What a request of a script gets, it can be called more times */
typedef struct {
	/** HTTP status, zero if there was no answer */
	int status;
	/** Address after redirects */
	const char *url;
	/** Lines with headers */
	const char *headers;
	const uint8_t *data;
	size_t size;
	/** Message if it has failed */
	const char *error;
} qjs_answer_t;

typedef void (*qjs_answer_cb_t)(void *, const qjs_answer_t *);

/** What happens to a socket: see port_socket_event_t */
typedef void (*qjs_socket_cb_t)(void *, int, int, const uint8_t *, size_t);

/** Rectangle in the page */
typedef struct {
	int x;
	int y;
	int width;
	int height;
	/** Without borders */
	int client_width;
	int client_height;
	/** With what does not fit */
	int scroll_width;
	int scroll_height;
} qjs_rect_t;

/** What the page has to provide */
typedef struct {
	/** Call a function after some milliseconds, negative time cancels it. */
	void (*schedule)(int, void (*)(void *), void *);
	/** Show a message, the letter is l, i, w or e. */
	void (*log)(void *, char, const char *, size_t);
	/** Address of the document or its base, valid until it changes */
	const char *(*url)(void *, bool);
	/** Load another page, or replace this one. */
	void (*navigate)(void *, const char *, bool);
	/** Go in the history by a number of pages. */
	void (*history)(void *, int);
	/** The caller frees the text. */
	char *(*get_cookie)(void *);
	void (*set_cookie)(void *, const char *);
	/** Start a request: method, address, headers, body, body size.
	 *
	 * The last number says when cookies are sent: never, only to the
	 * same site, or always. Returns something for cancel(), NULL if it
	 * was refused.
	 */
	void *(*request)(void *, const char *, const char *, const char *,
			const uint8_t *, size_t, int, qjs_answer_cb_t, void *);
	void (*cancel)(void *);
	/** Where is a node? False if it is not shown. */
	bool (*rect)(void *, struct dom_node *, qjs_rect_t *);
	/** Get what is shown at a point of the page, or NULL */
	struct dom_node *(*at)(void *, int, int);
	/** A property of the computed style as a text which the caller frees */
	char *(*style)(void *, struct dom_node *, const char *);
	/** Width and height of the view, and how far it is scrolled */
	void (*view)(void *, int[4]);
	void (*scroll)(void *, int, int);
	void (*focus)(void *, struct dom_node *);
	void (*submit)(void *, struct dom_node *);
	/** Show another address or title. */
	void (*show_url)(void *, const char *);
	void (*set_title)(void *, const char *);
	/** Add a text to the page which is being read, false if it is done. */
	bool (*write)(void *, const char *, size_t);
	/** Name of the browser for sites */
	const char *(*agent)(void);
	bool (*random)(uint8_t *, size_t);
	/** Nanoseconds since 1970 if the argument is true, or since any time */
	int64_t (*clock)(bool);
	/** Difference to UTC in minutes, positive west of it */
	int (*timezone)(int64_t);
	/** The value of a control was changed, nothing else in the page. */
	void (*value_changing)(void *, bool);
	/** A checkbox, radio button or option was changed. */
	void (*state_changed)(void *, struct dom_node *);
	/** The page can be freed now, it had to wait for a script. */
	void (*destroyed)(struct jsthread *);
	/** Open a socket: address with http or https, protocols. */
	void *(*socket)(void *, const char *, const char *, qjs_socket_cb_t,
			void *);
	bool (*socket_send)(void *, bool, const uint8_t *, size_t);
	void (*socket_close)(void *, int, const char *);
	/** Close it at once and do not call the function any more. */
	void (*socket_drop)(void *);
} qjs_host_t;

/** Entry of the table of nodes which have an object */
typedef struct {
	struct dom_node *node;
	JSValue object;
} qjs_entry_t;

/** Page with scripts */
struct jsthread {
	JSRuntime *rt;
	JSContext *ctx;
	const qjs_host_t *host;
	void *page;
	struct dom_document *doc;

	/** Object with functions which web.js and this code share */
	JSValue ns;
	JSValue protos;
	JSValue tags;

	/** Objects of nodes, the size is a power of 2 */
	qjs_entry_t *nodes;
	size_t nodes_size;
	size_t nodes_count;
	size_t nodes_limit;

	/** Changes when the document could have changed */
	uint32_t version;
	/** Node with the focus of keys, without a reference */
	struct dom_node *focus;

	/** Observers want to know about changes */
	bool watching;
	/** Name of the script which runs, NULL in functions called later */
	const char *script;

	struct qjs_timer *timers;
	struct qjs_request *requests;
	struct qjs_request *sockets;
	struct qjs_module *modules;
	unsigned next_id;

	/** Types of events which somebody waits for */
	char **types;
	size_t types_count;

	/** The one which was interrupted by this one */
	struct jsthread *below;
	/** When the script which runs has started, in milliseconds */
	uint64_t started;
	unsigned in_use;
	bool closed;
	bool pending_destroy;
};

/* dom.c */
extern JSClassID qjs_node_class;
bool qjs_dom_init(struct jsthread *);
void qjs_dom_fini(struct jsthread *);
JSValue qjs_wrap(JSContext *, struct dom_node *);
struct dom_node *qjs_node(JSContext *, JSValueConst);

/* select.c */
JSValue qjs_query(JSContext *, struct dom_node *, const char *, bool);
JSValue qjs_matches(JSContext *, struct dom_node *, const char *, bool);
void qjs_select_fini(void);

/* markup.c */
bool qjs_set_html(struct dom_node *, const char *, size_t);
JSValue qjs_get_html(JSContext *, struct dom_node *, bool);

/* style.c */
struct html_content;
struct box;
/**
 * Write a value of a computed style, the caller frees it.
 *
 * The box is NULL if the element is not shown. NULL is returned for properties
 * which the engine does not know.
 */
char *js_style_text(struct html_content *, const css_computed_style *,
		struct box *, bool, const char *);

/* runtime.c */
void qjs_runtime_fini(void);
/** Start scripts of a page. The last arguments are the text of web.js. */
bool qjs_open(struct jsthread *, const qjs_host_t *, void *,
		struct dom_document *, const char *, size_t);
/** Stop everything which runs later. */
void qjs_stop(struct jsthread *);
void qjs_close(struct jsthread *);
/** These two have to be around everything which can run a script. */
void qjs_enter(struct jsthread *);
void qjs_leave(struct jsthread *);
bool qjs_is_running(void);
bool qjs_run(struct jsthread *, const char *, size_t, const char *);
void qjs_run_module(struct jsthread *, const char *, size_t, const char *,
		struct dom_node *);
/** Does somebody wait for events of a type? */
bool qjs_listens(struct jsthread *, const char *);
/** Send an event, false if its default action was prevented. */
bool qjs_fire(struct jsthread *, struct dom_node *, const char *,
		const js_event *);
/** Call a function of web.js with a node. */
void qjs_notify(struct jsthread *, const char *, struct dom_node *);
/** Ask a function of web.js with a number. */
bool qjs_ask(struct jsthread *, const char *, int);
/** Go to another place in the page, false if it is another one. */
bool qjs_follow(struct jsthread *, const char *);
/** Get a node from a function of web.js, with a reference. */
struct dom_node *qjs_find(struct jsthread *, const char *);
/** Somebody waits for a type of events. */
void qjs_listen(struct jsthread *, const char *);

#endif
