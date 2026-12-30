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
 * @file Web pages in other applications
 */

/*
 * Pages are shown by the process /srv/websrv, which is started for every
 * session. Views of one session share cookies and the cache. Pages do not get
 * to the application and when the engine crashes, only the session is lost.
 */

#ifndef _WEBVIEW_H
#define _WEBVIEW_H

#include <errno.h>
#include <ipc/webview.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

struct webview_session;
typedef struct webview_session webview_session_t;
struct webview;
typedef struct webview webview_t;

/** Rectangle in pixels, @c x1 and @c y1 are outside */
typedef struct {
	int x0;
	int y0;
	int x1;
	int y1;
} webview_rect_t;

/** Called from another fibril when something has changed */
typedef void (*webview_changed_t)(void *);

extern errno_t webview_session_open(unsigned, const char *, const char *,
    webview_changed_t, void *, webview_session_t **);
extern void webview_session_close(webview_session_t *);
extern bool webview_session_failed(const webview_session_t *);
extern unsigned webview_session_changes(const webview_session_t *);
extern errno_t webview_session_state(webview_session_t *, char **);

extern errno_t webview_create(webview_session_t *, int, int, webview_t **);
extern errno_t webview_adopt(webview_session_t *, unsigned, webview_t **);
extern void webview_destroy(webview_t *);
extern unsigned webview_id(const webview_t *);
extern errno_t webview_resize(webview_t *, int, int);
extern const uint32_t *webview_pixels(const webview_t *, int *, int *);
extern errno_t webview_draw(webview_t *, webview_rect_t *);
extern errno_t webview_do(webview_t *, webview_action_t, int, int, unsigned,
    const char *);
extern errno_t webview_get(webview_t *, webview_what_t, int, int,
    const char *, char **);

#endif

/** @}
 */
