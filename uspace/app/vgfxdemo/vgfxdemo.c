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

/** @addtogroup vgfxdemo
 * @{
 */
/** @file Demo of vector graphics
 */

#include <errno.h>
#include <fibril.h>
#include <gfx/coord.h>
#include <io/kbd_event.h>
#include <io/keycode.h>
#include <stdbool.h>
#include <stdio.h>
#include <str.h>
#include <ui/ui.h>
#include <ui/wdecor.h>
#include <ui/window.h>
#include <vgfx/canvas.h>
#include <vgfx/context.h>
#include <vgfx/fix.h>
#include "scene.h"

#define NAME "vgfxdemo"

enum {
	/** Time between pictures in microseconds */
	frame_delay = 30000,
	/** Change of time between pictures in degrees */
	time_step = 3
};

typedef struct {
	ui_t *ui;
	ui_window_t *window;
	vgfx_canvas_t *canvas;
	unsigned time;
	bool paused;
} demo_t;

static void wnd_close(ui_window_t *, void *);
static void wnd_kbd(ui_window_t *, void *, kbd_event_t *);
static errno_t wnd_paint(ui_window_t *, void *);
static void wnd_resize(ui_window_t *, void *);

static ui_window_cb_t window_cb = {
	.close = wnd_close,
	.kbd = wnd_kbd,
	.paint = wnd_paint,
	.resize = wnd_resize
};

/** Create canvas of the same size as the inside of the window. */
static errno_t create_canvas(demo_t *demo)
{
	vgfx_canvas_t *canvas;
	vgfx_context_t *ctx;
	gfx_coord2_t dims;
	gfx_rect_t rect;
	vgfx_fix_t sx, sy;
	errno_t rc;

	ui_window_get_app_rect(demo->window, &rect);
	gfx_rect_dims(&rect, &dims);
	rc = vgfx_canvas_create(ui_window_get_gc(demo->window), &rect,
	    vgfx_fix_one, &canvas);
	if (rc != EOK)
		return rc;

	/* The scene is stretched, shapes are computed again in the new size */
	sx = vgfx_fix_sat((int64_t) dims.x * vgfx_fix_one / scene_width);
	sy = vgfx_fix_sat((int64_t) dims.y * vgfx_fix_one / scene_height);
	ctx = vgfx_canvas_context(canvas);
	vgfx_scale(ctx, sx, sy);

	vgfx_canvas_destroy(demo->canvas);
	demo->canvas = canvas;
	return EOK;
}

/** Draw the scene and show it. */
static errno_t draw(demo_t *demo)
{
	errno_t rc = scene_draw(vgfx_canvas_context(demo->canvas),
	    demo->time);

	if (rc != EOK)
		return rc;
	return vgfx_canvas_present(demo->canvas, NULL);
}

static void wnd_close(ui_window_t *window, void *arg)
{
	demo_t *demo = (demo_t *) arg;

	ui_quit(demo->ui);
}

static void wnd_kbd(ui_window_t *window, void *arg, kbd_event_t *event)
{
	demo_t *demo = (demo_t *) arg;

	if (event->type != KEY_PRESS)
		return;

	if (event->key == KC_SPACE)
		demo->paused = !demo->paused;
	else if (event->key == KC_ESCAPE)
		ui_quit(demo->ui);
}

static errno_t wnd_paint(ui_window_t *window, void *arg)
{
	demo_t *demo = (demo_t *) arg;
	errno_t rc = ui_window_def_paint(window);

	if (rc != EOK)
		return rc;
	return draw(demo);
}

static void wnd_resize(ui_window_t *window, void *arg)
{
	demo_t *demo = (demo_t *) arg;

	/* The old size is used if there is not enough memory */
	(void) create_canvas(demo);
	(void) ui_window_paint(window);
}

static errno_t animate(void *arg)
{
	demo_t *demo = (demo_t *) arg;

	while (true) {
		fibril_usleep(frame_delay);
		ui_lock(demo->ui);
		if (!demo->paused) {
			demo->time = (demo->time + time_step) % 360;
			(void) draw(demo);
		}
		ui_unlock(demo->ui);
	}

	return EOK;
}

int main(int argc, char *argv[])
{
	const char *display_spec = UI_ANY_DEFAULT;
	static demo_t demo;
	ui_wnd_params_t params;
	gfx_rect_t rect = { { 0, 0 }, { scene_width, scene_height } };
	gfx_rect_t wrect;
	gfx_coord2_t off;
	fid_t fid;
	errno_t rc;

	if (argc == 3 && str_cmp(argv[1], "-d") == 0) {
		display_spec = argv[2];
	} else if (argc != 1) {
		printf("Syntax: %s [-d <display>]\n", NAME);
		return 1;
	}

	rc = ui_create(display_spec, &demo.ui);
	if (rc != EOK) {
		printf("Error creating UI on display %s.\n", display_spec);
		return 1;
	}

	if (ui_is_textmode(demo.ui)) {
		printf("%s needs graphics.\n", NAME);
		ui_destroy(demo.ui);
		return 1;
	}

	ui_wnd_params_init(&params);
	params.caption = "Vector Graphics";
	params.style |= ui_wds_maximize_btn | ui_wds_resizable;
	ui_wdecor_rect_from_app(demo.ui, params.style, &rect, &wrect);
	off = wrect.p0;
	gfx_rect_rtranslate(&off, &wrect, &params.rect);
	params.min_size.x = 240;
	params.min_size.y = 180;

	rc = ui_window_create(demo.ui, &params, &demo.window);
	if (rc != EOK) {
		printf("Error creating window.\n");
		return 1;
	}

	rc = create_canvas(&demo);
	if (rc != EOK) {
		printf("Error creating canvas.\n");
		return 1;
	}

	ui_window_set_cb(demo.window, &window_cb, &demo);
	rc = ui_window_paint(demo.window);
	if (rc != EOK) {
		printf("Error drawing the scene.\n");
		return 1;
	}

	fid = fibril_create(animate, &demo);
	if (fid == 0) {
		printf("Out of memory.\n");
		return 1;
	}

	fibril_add_ready(fid);
	ui_run(demo.ui);

	/* The other fibril can no longer draw once the lock is held */
	ui_lock(demo.ui);
	vgfx_canvas_destroy(demo.canvas);
	ui_window_destroy(demo.window);
	return 0;
}

/** @}
 */
