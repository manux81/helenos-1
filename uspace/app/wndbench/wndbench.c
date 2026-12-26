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

/** @addtogroup wndbench
 * @{
 */
/** @file Measure how long it takes to show, repaint and resize a window
 *
 * All requests to the display server are synchronous, so that the times
 * include compositing.
 */

#include <errno.h>
#include <fibril.h>
#include <gfx/color.h>
#include <gfx/coord.h>
#include <gfx/render.h>
#include <inttypes.h>
#include <stdbool.h>
#include <stdio.h>
#include <time.h>
#include <ui/fixed.h>
#include <ui/pbutton.h>
#include <ui/ui.h>
#include <ui/wdecor.h>
#include <ui/window.h>

#define NAME "wndbench"

enum {
	rounds = 20,
	max_buttons = 24
};

typedef struct {
	const char *name;
	nsec_t t[rounds];
	unsigned n;
} series_t;

static series_t s_create = { .name = "create" };
static series_t s_first = { .name = "first frame" };
static series_t s_repaint = { .name = "repaint" };
static series_t s_present = { .name = "present" };
static series_t s_resize = { .name = "resize" };
static series_t s_destroy = { .name = "destroy" };

static ui_pbutton_t *buttons[max_buttons];

static nsec_t now(void)
{
	struct timespec ts;

	getuptime(&ts);
	return SEC2NSEC(ts.tv_sec) + ts.tv_nsec;
}

static void add(series_t *s, nsec_t start)
{
	if (s->n < rounds)
		s->t[s->n++] = now() - start;
}

static void report(series_t *s)
{
	nsec_t sum = 0;
	nsec_t top = 0;

	if (s->n == 0)
		return;

	/* The clock may have low resolution, but it averages out */
	for (unsigned i = 0; i < s->n; i++) {
		sum += s->t[i];
		if (s->t[i] > top)
			top = s->t[i];
	}

	printf("%-12s average %6lld us  max %6lld us\n", s->name,
	    (long long) NSEC2USEC(sum / s->n), (long long) NSEC2USEC(top));
	s->n = 0;
}

/** Create window with buttons. */
static errno_t open_window(ui_t *ui, gfx_coord_t w, gfx_coord_t h,
    ui_window_t **rwindow)
{
	ui_wnd_params_t params;
	ui_fixed_t *fixed;
	gfx_rect_t rect;
	errno_t rc;

	ui_wnd_params_init(&params);
	params.caption = "Benchmark";
	params.style |= ui_wds_maximize_btn | ui_wds_resizable;
	params.rect.p1.x = w;
	params.rect.p1.y = h;
	params.min_size.x = 100;
	params.min_size.y = 100;
	rc = ui_window_create(ui, &params, rwindow);
	if (rc != EOK)
		return rc;

	rc = ui_fixed_create(&fixed);
	if (rc != EOK)
		return rc;

	for (int i = 0; i < max_buttons; i++) {
		rc = ui_pbutton_create(ui_window_get_res(*rwindow), "Button",
		    &buttons[i]);
		if (rc != EOK)
			return rc;
		rect.p0.x = 10 + (i % 4) * 70;
		rect.p0.y = 40 + (i / 4) * 34;
		rect.p1.x = rect.p0.x + 64;
		rect.p1.y = rect.p0.y + 28;
		ui_pbutton_set_rect(buttons[i], &rect);
		rc = ui_fixed_add(fixed, ui_pbutton_ctl(buttons[i]));
		if (rc != EOK)
			return rc;
	}

	ui_window_add(*rwindow, ui_fixed_ctl(fixed));
	return EOK;
}

static errno_t measure(ui_t *ui, gfx_coord_t w, gfx_coord_t h)
{
	ui_window_t *window;
	gfx_rect_t rect = { { 0, 0 }, { w, h } };
	gfx_rect_t small = { { 0, 0 }, { w - 40, h - 40 } };
	gfx_color_t *color;
	nsec_t t;
	errno_t rc;

	rc = gfx_color_new_rgb_i16(0xffff, 0xffff, 0xffff, &color);
	if (rc != EOK)
		return rc;

	for (int i = 0; i < rounds; i++) {
		gfx_context_t *gc;

		ui_lock(ui);
		t = now();
		rc = open_window(ui, w, h, &window);
		if (rc != EOK)
			goto error;
		add(&s_create, t);
		rc = ui_window_paint(window);
		if (rc != EOK)
			goto error;
		add(&s_first, t);

		t = now();
		(void) ui_window_paint(window);
		add(&s_repaint, t);

		/* Only transfer to the screen, drawing takes almost no time */
		gc = ui_window_get_gc(window);
		t = now();
		(void) gfx_set_color(gc, color);
		(void) gfx_fill_rect(gc, &rect);
		(void) gfx_update(gc);
		add(&s_present, t);

		t = now();
		(void) ui_window_resize(window, (i & 1) != 0 ? &rect : &small);
		(void) ui_window_paint(window);
		add(&s_resize, t);
		ui_unlock(ui);

		/* Process events */
		fibril_usleep(20000);

		ui_lock(ui);
		t = now();
		ui_window_destroy(window);
		add(&s_destroy, t);
		ui_unlock(ui);
	}

	gfx_color_delete(color);
	printf("Window %d x %d, %d times\n", (int) w, (int) h, rounds);
	report(&s_create);
	report(&s_first);
	report(&s_repaint);
	report(&s_present);
	report(&s_resize);
	report(&s_destroy);
	return EOK;
error:
	ui_unlock(ui);
	return rc;
}

int main(int argc, char *argv[])
{
	ui_t *ui;
	errno_t rc;

	rc = ui_create(argc > 1 ? argv[1] : UI_ANY_DEFAULT, &ui);
	if (rc != EOK) {
		printf("Error creating UI.\n");
		return 1;
	}

	rc = measure(ui, 300, 260);
	if (rc == EOK)
		rc = measure(ui, 700, 500);
	if (rc != EOK)
		printf("Error creating window.\n");

	ui_destroy(ui);
	return rc == EOK ? 0 : 1;
}

/** @}
 */
