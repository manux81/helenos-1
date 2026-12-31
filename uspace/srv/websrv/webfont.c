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
 * @file Fonts of pages
 *
 * Pages tell which fonts they have, but a font is loaded only when a text
 * needs it. The text is drawn with a font of the system in the meantime.
 */

#include <align.h>
#include <errno.h>
#include <inflate.h>
#include <macros.h>
#include <mem.h>
#include <stdlib.h>
#include <str.h>
#include <toaru/font.h>
#include <vgfx/font.h>
#include "server.h"

#include "content/hlcache.h"
#include "content/llcache.h"
#include "netsurf/browser_window.h"
#include "netsurf_port.h"

enum {
	/** Fonts are not forgotten, so there have to be limits */
	fonts_known = 512,
	fonts_loaded = 32,
	font_size_max = 8 * 1024 * 1024,
	/** Pages wait so long for other fonts before they are changed, ms */
	fonts_delay = 150
};

typedef enum {
	/** It has not been needed yet */
	font_known,
	font_wanted,
	font_loading,
	font_loaded,
	font_failed
} font_state_t;

typedef struct web_font {
	struct web_font *next;
	char *family;
	int weight;
	bool italic;
	nsurl *url;
	font_state_t state;
	llcache_handle *handle;
	vgfx_font_t *font;
} web_font_t;

static web_font_t *fonts;
static unsigned font_count;
static unsigned loaded_count;

static uint32_t get16(const uint8_t *p)
{
	return p[0] << 8 | p[1];
}

static uint32_t get32(const uint8_t *p)
{
	return get16(p) << 16 | get16(p + 2);
}

static void put16(uint8_t *p, uint32_t value)
{
	p[0] = value >> 8;
	p[1] = value;
}

static void put32(uint8_t *p, uint32_t value)
{
	put16(p, value >> 16);
	put16(p + 2, value);
}

/** Expand a font in the format WOFF 1.
 *
 * @param data  File
 * @param size  Its size
 * @param rsize Place to store size of the font
 * @return The font, to be released by free(), or NULL
 */
static uint8_t *expand_woff(const uint8_t *data, size_t size, size_t *rsize)
{
	size_t count, total;
	uint8_t *font;

	if (size < 44)
		return NULL;
	count = get16(data + 12);
	if (count == 0 || count > 64 || 44 + 20 * count > size)
		return NULL;

	total = 12 + 16 * count;
	for (size_t i = 0; i < count; i++) {
		const uint8_t *entry = data + 44 + 20 * i;
		size_t offset = get32(entry + 4);
		size_t packed = get32(entry + 8);
		size_t length = get32(entry + 12);

		if (offset > size || packed > size - offset ||
		    packed > length || length > font_size_max)
			return NULL;
		total += ALIGN_UP(length, 4);
		if (total > font_size_max)
			return NULL;
	}

	font = calloc(1, total);
	if (font == NULL)
		return NULL;
	memcpy(font, data + 4, 4);
	put16(font + 4, count);

	total = 12 + 16 * count;
	for (size_t i = 0; i < count; i++) {
		const uint8_t *entry = data + 44 + 20 * i;
		uint8_t *to = font + 12 + 16 * i;
		uint8_t *from = (uint8_t *) data + get32(entry + 4);
		size_t packed = get32(entry + 8);
		size_t length = get32(entry + 12);

		memcpy(to, entry, 4);
		memcpy(to + 4, entry + 16, 4);
		put32(to + 8, total);
		put32(to + 12, length);
		if (packed == length) {
			memcpy(font + total, from, length);
		} else if (packed < 7 || inflate(from + 2, packed - 2,
		    font + total, length) != EOK) {
			/* The first two bytes are a header of zlib */
			free(font);
			return NULL;
		}
		total += ALIGN_UP(length, 4);
	}
	*rsize = total;
	return font;
}

/** Create a font from a file that was loaded. */
static void open_font(web_font_t *f, const uint8_t *data, size_t size)
{
	uint8_t *copy = NULL;

	f->state = font_failed;
	if (size < 12 || size > font_size_max || loaded_count >= fonts_loaded)
		return;
	trace_begin(port_work_font, nsurl_access(f->url));
	if (memcmp(data, "wOFF", 4) == 0) {
		copy = expand_woff(data, size, &size);
	} else if (get32(data) == 0x00010000 || memcmp(data, "true", 4) == 0) {
		copy = malloc(size);
		if (copy != NULL)
			memcpy(copy, data, size);
	}
	if (copy != NULL && tt_vgfx_font_open_data(copy, size,
	    nsurl_access(f->url), &f->font) == EOK) {
		f->state = font_loaded;
		loaded_count++;
	} else {
		free(copy);
	}
	trace_end();
}

/** Show new fonts in all pages. */
static void update_pages(void *arg)
{
	(void) arg;
	for (struct gui_window *view = views; view != NULL;
	    view = view->next) {
		hlcache_handle *h = view->bw != NULL ?
		    browser_window_get_content(view->bw) : NULL;

		if (h != NULL && content_get_type(h) == CONTENT_HTML)
			port_web_fonts_loaded(hlcache_handle_get_content(h));
	}
}

static nserror font_event(llcache_handle *handle, const llcache_event *event,
    void *arg)
{
	web_font_t *f = arg;
	const uint8_t *data;
	size_t size;

	switch (event->type) {
	case LLCACHE_EVENT_DONE:
		data = llcache_handle_get_source_data(handle, &size);
		open_font(f, data, data != NULL ? size : 0);
		break;
	case LLCACHE_EVENT_ERROR:
		f->state = font_failed;
		break;
	default:
		return NSERROR_OK;
	}
	f->handle = NULL;
	(void) llcache_handle_release(handle);
	if (f->state == font_loaded) {
		(void) engine_schedule(-1, update_pages, NULL);
		(void) engine_schedule(fonts_delay, update_pages, NULL);
	}
	return NSERROR_OK;
}

/** Load fonts which were needed by a layout. */
static void load_fonts(void *arg)
{
	(void) arg;
	for (web_font_t *f = fonts; f != NULL; f = f->next) {
		if (f->state != font_wanted)
			continue;
		f->state = font_loading;
		if (llcache_handle_retrieve(f->url, 0, NULL, NULL, font_event,
		    f, &f->handle) != NSERROR_OK)
			f->state = font_failed;
	}
}

/** A page has a font. */
static void add_font(struct content *c, const char *family, int weight,
    bool italic, nsurl *url)
{
	web_font_t *f;

	(void) c;
	for (f = fonts; f != NULL; f = f->next) {
		if (f->weight == weight && f->italic == italic &&
		    str_casecmp(f->family, family) == 0 &&
		    nsurl_compare(f->url, url, NSURL_COMPLETE))
			return;
	}
	if (font_count >= fonts_known)
		return;
	f = calloc(1, sizeof(web_font_t));
	if (f == NULL)
		return;
	f->family = str_dup(family);
	if (f->family == NULL) {
		free(f);
		return;
	}
	f->weight = weight;
	f->italic = italic;
	f->url = nsurl_ref(url);
	/* The last one is used if there are more of them */
	f->next = fonts;
	fonts = f;
	font_count++;
}

/** How much a font differs from the wanted one, 0 if it is the same. */
static int difference(const web_font_t *f, int weight, bool italic)
{
	int d = abs(f->weight - weight);

	/* Light texts look for lighter fonts first and heavy ones for heavier */
	if (d != 0 && (f->weight > weight) != (weight > 500))
		d += 1000;
	return d + (f->italic != italic ? 5000 : 0);
}

/** Find a font for a text.
 *
 * @param families Names of families from the best one, NULL at the end
 * @param weight   Weight from 100 to 900, changed to that of the font
 * @param italic   Is it wanted, changed to what the font is
 * @return Font or NULL if one of the system has to be used
 */
vgfx_font_t *webfont_find(lwc_string *const *families, int *weight,
    bool *italic)
{
	for (; families != NULL && *families != NULL; families++) {
		web_font_t *best = NULL;
		int best_difference = 0;

		for (web_font_t *f = fonts; f != NULL; f = f->next) {
			int d;

			if (f->state == font_failed || str_casecmp(f->family,
			    lwc_string_data(*families)) != 0)
				continue;
			d = difference(f, *weight, *italic);
			if (best == NULL || d < best_difference) {
				best = f;
				best_difference = d;
			}
		}
		if (best == NULL)
			continue;
		if (best->state == font_known) {
			best->state = font_wanted;
			(void) engine_schedule(0, load_fonts, NULL);
		}
		if (best->state == font_loaded) {
			*weight = best->weight;
			*italic = best->italic;
			return best->font;
		}
	}
	return NULL;
}

void webfont_init(void)
{
	port_web_font = add_font;
}

/** @}
 */
