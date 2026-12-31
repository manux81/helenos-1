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

/** @addtogroup libwebview
 * @{
 */
/**
 * @file Protocol between applications and the web engine
 */

/*
 * The engine runs in a process of its own, one for every session. Requests
 * with a text send it before by WEBVIEW_INPUT, long answers are read after
 * them by WEBVIEW_RESULT.
 */

#ifndef _IPC_WEBVIEW_H
#define _IPC_WEBVIEW_H

#include <ipc/common.h>

#define SERVICE_NAME_WEBVIEW "web/"

enum {
	webview_max_input = 16 * 1024 * 1024,
	webview_max_side = 8192
};

/** What a session can do, everything else is refused */
typedef enum {
	/** Connect to servers */
	WEBVIEW_NETWORK = 1,
	/** Read files of the user by addresses file: */
	WEBVIEW_FILES = 2,
	/** Run scripts of pages */
	WEBVIEW_SCRIPTS = 4,
	/** The client can run its own scripts in pages */
	WEBVIEW_EVALUATE = 8,
	/** Pages can open more views, the client has to show them */
	WEBVIEW_POPUPS = 16,
	/** Prefer dark pages if they have such style */
	WEBVIEW_DARK = 32,
	/** Do not load scripts which only watch the user */
	WEBVIEW_BLOCK_TRACKERS = 64
} webview_flags_t;

typedef enum {
	/** Add data to the input: position, total size */
	WEBVIEW_INPUT = IPC_FIRST_USER_METHOD,
	/** Read a part of the result: position */
	WEBVIEW_RESULT,
	/** The first request: flags. Input: directory with data and one for
	 * downloads, both end by zero and can be empty.
	 */
	WEBVIEW_SETUP,
	/** Create view: width, height. Returns its number. */
	WEBVIEW_CREATE,
	/** Close view: view */
	WEBVIEW_CLOSE,
	/** Set size and share memory for pixels: view, width, height */
	WEBVIEW_SHARE,
	/** Draw what has changed: view. Returns the rectangle. */
	WEBVIEW_DRAW,
	/** Do something: view, webview_action_t, x, y. Input: text. */
	WEBVIEW_ACTION,
	/** Get text: view, webview_what_t, x, y. Input: text. Returns size. */
	WEBVIEW_GET,
	/** Answered when something has changed: number of the last change.
	 * Returns the new number.
	 */
	WEBVIEW_WAIT
} webview_request_t;

/** What a view can do. Positions are relative to the view. */
typedef enum {
	/** Go to the address in the text */
	webview_navigate,
	/** Show HTML from the text */
	webview_load,
	/** x: do not use the cache */
	webview_reload,
	webview_stop,
	webview_back,
	webview_forward,
	/** Move the page by (x, y) */
	webview_scroll,
	/** Move to the position (x, y) of the page */
	webview_scroll_to,
	/** x: size in percent */
	webview_zoom,
	/** Button 1 to 3 in the flags is pressed at (x, y) */
	webview_mouse_down,
	webview_mouse_up,
	webview_mouse_move,
	webview_mouse_leave,
	/** Wheel at (x, y), flags: 0 up, 1 down, 2 left, 3 right */
	webview_wheel,
	/** x: webview_key_t */
	webview_press,
	/** Write the text */
	webview_write,
	/** Put the text to the page like from the clipboard */
	webview_paste,
	/** Find the text. x: 1 backwards, y: 1 match case */
	webview_find,
	/** x: number of the option in the list which is open, from 0 */
	webview_choose,
	/** Give the file with this path to the page, empty for none */
	webview_choose_file,
	/** x: number from the list of elements */
	webview_click,
	/** x: number from the list of elements, write the text there */
	webview_fill,
	/** Save PDF to the path */
	webview_export,
	/** x: number of the download */
	webview_cancel_download
} webview_action_t;

/** Keys which do not write */
typedef enum {
	webview_key_enter = 1,
	webview_key_tab,
	webview_key_back_tab,
	webview_key_escape,
	webview_key_backspace,
	webview_key_delete,
	webview_key_left,
	webview_key_right,
	webview_key_up,
	webview_key_down,
	webview_key_home,
	webview_key_end,
	webview_key_page_up,
	webview_key_page_down,
	webview_key_word_left,
	webview_key_word_right,
	webview_key_top,
	webview_key_bottom,
	webview_key_select_all,
	webview_key_copy,
	webview_key_cut,
	webview_key_undo,
	webview_key_redo
} webview_key_t;

/** What can be read, everything is text in JSON unless it says something else */
typedef enum {
	/** Address, title, position and so on of a view */
	webview_get_state,
	/** Views and downloads of the session, the view is zero */
	webview_get_session,
	/** Plain text of the page */
	webview_get_text,
	/** Headings, texts, links, buttons, fields and pictures */
	webview_get_tree,
	/** Only those which can be used */
	webview_get_elements,
	/** Plain text, HTML of the page as it is now */
	webview_get_dom,
	/** Plain text, HTML as it has come */
	webview_get_source,
	/** Messages of scripts */
	webview_get_console,
	/** Plain text that is selected */
	webview_get_selection,
	/** Plain text that was copied */
	webview_get_clipboard,
	/** What is at (x, y): link, picture, field */
	webview_get_context,
	/** Plain text, value of the script in the input */
	webview_get_value,
	/** Requests since the page has started to load, times are in
	 * microseconds from then. Other views of the session are included.
	 */
	webview_get_network,
	/** Work of the engine since then, in the same way */
	webview_get_performance
} webview_what_t;

#endif

/** @}
 */
