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

/** @addtogroup websrv
 * @{
 */
/**
 * @file Start of NetSurf and its main loop
 */

/*
 * NetSurf can be used only by one fibril at a time, also when it waits for
 * a file. Everybody who calls it has to hold the lock of the engine.
 */

#include <errno.h>
#include <fibril.h>
#include <fibril_synch.h>
#include <ipc/webview.h>
#include <macros.h>
#include <mem.h>
#include <netsurf_port.h>
#include <stdio.h>
#include <stdlib.h>
#include <str.h>
#include <string.h>
#include <time.h>
#include <vfs/vfs.h>
#include "server.h"

#include "content/urldb.h"
#include "netsurf/browser.h"
#include "netsurf/clipboard.h"
#include "netsurf/cookie_db.h"
#include "netsurf/fetch.h"
#include "netsurf/misc.h"
#include "utils/messages.h"
#include "utils/nsoption.h"
#include "utils/nsurl.h"

#define RESOURCES "/usr/share/websrv"

enum {
	max_resource = 1024 * 1024,
	/** Cookies are saved so often if they are used, in milliseconds */
	save_time = 60 * 1000,
	/** Shortest timer of a page in milliseconds */
	min_timer = 40,
	/** The same while the page starts */
	min_start_timer = 4,
	/** So long pages can start, in seconds */
	start_time = 15,
	/** Others can work after a longer job, in microseconds */
	slow_job = 2000
};

/** Function to be called later */
typedef struct job {
	struct job *next;
	void (*func)(void *);
	void *arg;
	usec_t at;
	/** Timer of a page */
	bool script;
} job_t;

setup_t setup;
unsigned engine_changes = 1;
char *engine_clipboard;
unsigned engine_copies;

static FIBRIL_MUTEX_INITIALIZE(lock);
static FIBRIL_CONDVAR_INITIALIZE(wake_cv);
static job_t *jobs;
static bool woken;
/** Timers of pages wait until this time */
static usec_t scripts_at;

static usec_t now(void)
{
	struct timespec ts;

	getuptime(&ts);
	return SEC2USEC(ts.tv_sec) + NSEC2USEC(ts.tv_nsec);
}

void engine_lock(void)
{
	fibril_mutex_lock(&lock);
}

void engine_unlock(void)
{
	fibril_mutex_unlock(&lock);
}

/** Let the main loop look what is new. */
void engine_wake(void)
{
	woken = true;
	fibril_condvar_broadcast(&wake_cv);
}

/** Schedule a call.
 *
 * @param ms Milliseconds, or a negative number to cancel it
 */
nserror engine_schedule(int ms, void (*func)(void *), void *arg)
{
	nserror ret = NSERROR_NOT_FOUND;
	job_t *job;

	for (job_t **link = &jobs; *link != NULL;) {
		if ((*link)->func == func && (*link)->arg == arg) {
			job = *link;
			*link = job->next;
			free(job);
			ret = NSERROR_OK;
		} else {
			link = &(*link)->next;
		}
	}
	if (ms < 0)
		return ret;
	job = calloc(1, sizeof(job_t));
	if (job == NULL)
		return NSERROR_NOMEM;
	job->func = func;
	job->arg = arg;
	job->at = now() + MSEC2USEC(ms);
	job->next = jobs;
	jobs = job;
	engine_wake();
	return NSERROR_OK;
}

/** Is there a page which has just been opened?
 *
 * Applications in pages use many timers to start and nothing can be seen
 * before they end, so they do not have to wait for each other.
 */
static bool is_starting(void)
{
	usec_t t = trace_now();

	for (struct gui_window *view = views; view != NULL; view = view->next) {
		if (view->load.start != 0 && t - view->load.start <
		    SEC2USEC((usec_t) start_time))
			return true;
	}
	return false;
}

/** Schedule a timer of a page.
 *
 * Pages use them for animations. Without limits they would take the whole
 * processor, also when nothing can be seen.
 */
static nserror schedule_script(int ms, void (*func)(void *), void *arg)
{
	nserror ret = engine_schedule(ms < 0 ? ms : max(ms, is_starting() ?
	    min_start_timer : min_timer), func,
	    arg);

	/* The new one is the first */
	if (ms >= 0 && ret == NSERROR_OK)
		jobs->script = true;
	return ret;
}

static usec_t job_time(const job_t *job)
{
	return job->script ? max(job->at, scripts_at) : job->at;
}

/** Call what is due.
 *
 * @return Microseconds to the next call or -1 if there is none
 */
static usec_t run_jobs(void)
{
	/* What they schedule has to wait, others need the lock too */
	const usec_t limit = now();
	usec_t next = -1;

	while (true) {
		job_t **due = NULL;
		job_t *job;
		usec_t start;

		for (job_t **link = &jobs; *link != NULL;
		    link = &(*link)->next) {
			if (job_time(*link) <= limit && (due == NULL ||
			    job_time(*link) < job_time(*due)))
				due = link;
		}
		if (due == NULL)
			break;
		job = *due;
		*due = job->next;
		start = now();
		job->func(job->arg);
		start = now() - start;
		/* Leave the most of the time for others */
		if (job->script)
			scripts_at = now() + (is_starting() ? 0 :
			    min(start * 4, SEC2USEC((usec_t) 3)));
		free(job);
		/* The application should not wait for all of them */
		if (start > slow_job) {
			engine_unlock();
			fibril_yield();
			engine_lock();
		}
	}
	for (job_t *job = jobs; job != NULL; job = job->next) {
		usec_t left = job_time(job) - now();

		if (left < 0)
			left = 0;
		if (next < 0 || left < next)
			next = left;
	}
	return next;
}

static errno_t main_fibril(void *arg)
{
	(void) arg;

	engine_lock();
	while (true) {
		usec_t left = run_jobs();

		if (left != 0 && !woken) {
			(void) fibril_condvar_wait_timeout(&wake_cv, &lock,
			    left < 0 ? SEC2USEC(1) : left);
		} else {
			/* Requests of the client go first */
			engine_unlock();
			fibril_yield();
			engine_lock();
		}
		woken = false;
	}
	return EOK;
}

/** Type of a file by its name. */
static const char *fetch_filetype(const char *path)
{
	static const struct {
		const char *ending;
		const char *type;
	} types[] = {
		{ "html", "text/html" },
		{ "htm", "text/html" },
		{ "xhtml", "application/xhtml+xml" },
		{ "css", "text/css" },
		{ "js", "application/javascript" },
		{ "png", "image/png" },
		{ "jpg", "image/jpeg" },
		{ "jpeg", "image/jpeg" },
		{ "gif", "image/gif" },
		{ "bmp", "image/bmp" },
		{ "tif", "image/tiff" },
		{ "tiff", "image/tiff" },
		{ "txt", "text/plain" },
		{ "md", "text/plain" },
		{ "lua", "text/plain" },
		{ "json", "text/plain" },
		{ "c", "text/plain" },
		{ "h", "text/plain" },
		{ "log", "text/plain" },
		{ "pdf", "application/pdf" }
	};
	const char *ending = str_rchr(path, '.');

	if (ending != NULL) {
		for (size_t i = 0; i < sizeof(types) / sizeof(types[0]); i++) {
			if (str_casecmp(ending + 1, types[i].ending) == 0)
				return types[i].type;
		}
	}
	return "application/octet-stream";
}

static char *fetch_mimetype(const char *path)
{
	return str_dup(fetch_filetype(path));
}

static struct nsurl *fetch_resource_url(const char *path)
{
	(void) path;
	return NULL;
}

/** Read styles which belong to NetSurf. */
static nserror fetch_resource_data(const char *name, const uint8_t **rdata,
    size_t *rsize)
{
	char path[128];
	uint8_t *data;
	FILE *f;

	snprintf(path, sizeof(path), "%s/%s", RESOURCES, name);
	f = fopen(path, "rb");
	if (f == NULL)
		return NSERROR_NOT_FOUND;
	data = malloc(max_resource);
	*rsize = data != NULL ? fread(data, 1, max_resource, f) : 0;
	fclose(f);
	if (*rsize == 0) {
		free(data);
		return NSERROR_NOT_FOUND;
	}
	*rdata = data;
	return NSERROR_OK;
}

static nserror fetch_resource_release(const uint8_t *data)
{
	free((void *) data);
	return NSERROR_OK;
}

static struct gui_fetch_table fetch_table = {
	.filetype = fetch_filetype,
	.get_resource_url = fetch_resource_url,
	.get_resource_data = fetch_resource_data,
	.release_resource_data = fetch_resource_release,
	.mimetype = fetch_mimetype
};

/** Copy a text with its ends of lines, str_dup() would replace them. */
static char *copy_text(const char *text)
{
	size_t size = str_size(text) + 1;
	char *copy = malloc(size);

	if (copy != NULL)
		memcpy(copy, text, size);
	return copy;
}

/** Pages never see the clipboard of the system. The client puts a text here
 * when the user pastes it and takes what the user has copied.
 */
void engine_set_clipboard(const char *text)
{
	free(engine_clipboard);
	engine_clipboard = copy_text(text);
}

static void clipboard_get(char **buffer, size_t *length)
{
	*buffer = copy_text(engine_clipboard != NULL ? engine_clipboard : "");
	*length = *buffer != NULL ? str_size(*buffer) : 0;
}

static void clipboard_set(const char *buffer, size_t length,
    nsclipboard_styles styles[], int nstyles)
{
	(void) styles;
	(void) nstyles;
	free(engine_clipboard);
	engine_clipboard = malloc(length + 1);
	if (engine_clipboard == NULL)
		return;
	memcpy(engine_clipboard, buffer, length);
	engine_clipboard[length] = '\0';
	engine_copies++;
	engine_changed();
}

static struct gui_clipboard_table clipboard_table = {
	.get = clipboard_get,
	.set = clipboard_set
};

static void misc_quit(void)
{
}

/** Addresses for other programs, for example mailto: */
static nserror misc_launch(struct nsurl *url)
{
	(void) url;
	return NSERROR_NO_FETCH_HANDLER;
}

static nserror misc_cookies(const char *term)
{
	(void) term;
	return NSERROR_NOT_IMPLEMENTED;
}

static struct gui_misc_table misc_table = {
	.schedule = engine_schedule,
	.quit = misc_quit,
	.launch_url = misc_launch,
	.present_cookies = misc_cookies
};

static nserror set_options(struct nsoption_s *defaults)
{
	(void) defaults;
	return NSERROR_OK;
}

static char *cookie_file(void)
{
	char *path;

	if (setup.profile == NULL || asprintf(&path, "%s/cookies.txt",
	    setup.profile) < 0)
		return NULL;
	return path;
}

static void save_cookies(void *arg)
{
	char *path = cookie_file();

	(void) arg;
	if (path == NULL)
		return;
	(void) urldb_save_cookies(path);
	free(path);
	(void) engine_schedule(save_time, save_cookies, NULL);
}

errno_t engine_start(void)
{
	static struct netsurf_table table = {
		.misc = &misc_table,
		.window = &view_table,
		.download = &download_table,
		.clipboard = &clipboard_table,
		.fetch = &fetch_table,
		.bitmap = &picture_table,
		.layout = &font_table,
		.search = &search_table
	};
	char *path;
	fid_t fibril;

	port_file_fetcher = file_register;
	port_script_timer = schedule_script;
	trace_init();
	cache_init();
	plot_init();
	webfont_init();
	if (netsurf_register(&table) != NSERROR_OK)
		return EINVAL;
	if (nsoption_init(set_options, &nsoptions, &nsoptions_default) !=
	    NSERROR_OK)
		return ENOMEM;
	nsoption_set_bool(enable_javascript,
	    (setup.flags & WEBVIEW_SCRIPTS) != 0);
	nsoption_set_bool(disable_popups,
	    (setup.flags & WEBVIEW_POPUPS) == 0);
	nsoption_set_bool(target_blank, (setup.flags & WEBVIEW_POPUPS) != 0);
	nsoption_set_bool(prefer_dark_mode,
	    (setup.flags & WEBVIEW_DARK) != 0);
	nsoption_set_bool(foreground_new, true);
	nsoption_set_int(memory_cache_size, 24 * 1024 * 1024);
	nsoption_set_int(max_fetchers, 8);
	/* Each connection costs a lot, they are used again */
	nsoption_set_int(max_fetchers_per_host, 3);
	/* Do not compute the layout again after every picture */
	nsoption_set_uint(min_reflow_period, 100);
	/* 16 pixels like in other browsers */
	nsoption_set_int(font_size, 120);

	(void) messages_add_from_file(RESOURCES "/Messages");
	if (netsurf_init(NULL) != NSERROR_OK)
		return ENOMEM;
	(void) browser_set_dpi(96);
	if (picture_init() != NSERROR_OK || http_register() != NSERROR_OK)
		return ENOMEM;
	path = cookie_file();
	if (path != NULL) {
		(void) urldb_load_cookies(path);
		free(path);
		(void) engine_schedule(save_time, save_cookies, NULL);
	}

	fibril = fibril_create(main_fibril, NULL);
	if (fibril == 0)
		return ENOMEM;
	fibril_add_ready(fibril);
	return EOK;
}

/** Save everything before the process ends. */
void engine_stop(void)
{
	engine_lock();
	save_cookies(NULL);
}

/** @}
 */
