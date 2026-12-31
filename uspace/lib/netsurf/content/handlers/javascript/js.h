/*
 * Copyright 2012 Vincent Sanders <vince@netsurf-browser.org>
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

/** \file
 * Interface to javascript engine functions.
 */

#ifndef NETSURF_JAVASCRIPT_JS_H_
#define NETSURF_JAVASCRIPT_JS_H_

#include "utils/errors.h"

struct dom_document;
struct dom_node;
struct dom_element;
struct dom_string;

/**
 * JavaScript interpreter heap
 *
 * In order to try and be moderately performant, we create a heap
 * per browser window.  This heap is shared by all browsing contexts
 * we end up creating in that window.
 */
typedef struct jsheap jsheap;

/**
 * JavaScript interpreter thread
 *
 * When we create a browsing context itself (window+content) we have
 * to create a JS thread to attach to the browsing context.
 *
 * JS threads are associated with heaps and will be destroyed when
 * the heap is destroyed.  They can be shut down manually though
 * and should be for object lifetime safety reasons.
 */
typedef struct jsthread jsthread;

/**
 * Initialise javascript interpreter
 */
void js_initialise(void);

/**
 * finalise javascript interpreter
 */
void js_finalise(void);

/**
 * Create a new javascript heap.
 *
 * There is usually one heap per browser window.
 *
 * \param timeout elapsed wallclock time (in seconds) before \a callback is called
 * \param heap Updated to the created JS heap
 * \return NSERROR_OK on success, appropriate error otherwise.
 */
nserror js_newheap(int timeout, jsheap **heap);

/**
 * Destroy a previously created heap.
 *
 * \param heap The heap to destroy
 */
void js_destroyheap(jsheap *heap);

/**
 * Create a new javascript thread
 *
 * This is called once for a page with javascript script tags on
 * it. It constructs a fresh global window object and prepares the JS
 * browsing context.  It's important that threads are shut down cleanly
 * when the browsing context is going to be cleaned up.
 *
 * \param heap The heap to create the thread within
 * \param win_priv The value to give to the Window constructor as the window
 * \param doc_priv The value to give to the Document constructor as the document
 * \param thread Updated to the created thread
 * \return NSERROR_OK on success, appropriate error otherwise
 */
nserror js_newthread(jsheap *heap, void *win_priv, void *doc_priv, jsthread **thread);

/**
 * Close a javascript thread
 *
 * This should be called when the HTML content which owns the thread is
 * being closed.  This is a separate process from destroying the thread
 * and merely disconnects any callbacks and thus hopefully stops
 * additional JS things from triggering.  If any code runs and attempts to
 * register callbacks after closedown, they will fail.
 *
 * \param thread The thread to close down
 * \return NSERROR_OK on success, appropriate error otherwise
 */
nserror js_closethread(jsthread *thread);

/**
 * Destroy a javascript thread
 *
 * This should be called when the browsing context is done with the thread.
 *
 * This will be called when the HTML content associated with the browsing
 * context is being destroyed.  The thread should have already been closed
 * down during the HTML content close.
 *
 * \param thread The thread to be destroyed
 */
void js_destroythread(jsthread *thread);

/**
 * execute some javascript in a context
 */
bool js_exec(jsthread *thread, const uint8_t *txt, size_t txtlen, const char *name);

/**
 * Run a module after the document was read.
 *
 * \param thread  Thread of the page
 * \param txt     Source, or NULL if it has to be loaded
 * \param txtlen  Size of the source
 * \param url     Address of the module, or NULL if it is in the page
 * \param node    Element which has asked for it
 */
void js_exec_module(jsthread *thread, const uint8_t *txt, size_t txtlen, const char *url, struct dom_node *node);

/** Properties of an event from the user */
typedef struct js_event {
	/** Position in the window */
	int x;
	int y;
	/** Number of the button, and a mask with all which are pressed */
	int button;
	int buttons;
	/** Number of clicks */
	int count;
	bool ctrl;
	bool shift;
	bool alt;
	/** Name of the key as in web standards */
	const char *key;
} js_event;

/**
 * Send an event to scripts now.
 *
 * Boxes of the page can be other ones after this.
 *
 * \param thread  Thread of the page, nothing is done if it is NULL
 * \param node    Where the event happens
 * \param type    Name of the event
 * \param event   Properties or NULL
 * \return false if what the browser does has to be prevented
 */
bool js_send_event(jsthread *thread, struct dom_node *node, const char *type, const js_event *event);

/**
 * Send an event to scripts later, it can not prevent anything.
 *
 * More events of the same type which wait for one node are only one.
 */
void js_post_event(jsthread *thread, struct dom_node *node, const char *type, const js_event *event);

/** Call a function of web.js with a node, now or later. */
void js_notify(jsthread *thread, const char *what, struct dom_node *node);
void js_post_notify(jsthread *thread, struct dom_node *node, const char *what);

/** Ask a function of web.js with a number. */
bool js_ask(jsthread *thread, const char *what, int number);

/**
 * Go to another place in the page.
 *
 * \param thread  Thread of the page or NULL
 * \param url     Address of a link
 * \return false if it is another page
 */
bool js_follow(jsthread *thread, const char *url);

/**
 * Get the element which gets keys.
 *
 * \return Node with a reference, or NULL
 */
struct dom_node *js_key_target(jsthread *thread);

/**
 * Handle a new element being created.
 *
 * This is called once an element is inserted into the document. Attributes
 * such as onclick are looked for in it.
 */
void js_handle_new_element(jsthread *thread, struct dom_element *node);

/**
 * Is a script running now?
 *
 * \return true if a change of a document can come from a script
 */
bool js_is_running(void);

#endif /* NETSURF_JAVASCRIPT_JS_H_ */
