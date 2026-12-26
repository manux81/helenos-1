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
/** @file Scene of the vector graphics demo
 */

#include <errno.h>
#include <vgfx/context.h>
#include <vgfx/fix.h>
#include <vgfx/path.h>
#include <vgfx/stroke.h>
#include "scene.h"

/*
 * The scene does not know anything about the output. It can be drawn using
 * any graphics context.
 */

enum {
	/** Size of the picture on the ball in pixels */
	ball_size = 128
};

/** State shared by the parts of the scene */
typedef struct {
	vgfx_context_t *ctx;
	vgfx_path_t *path;
	/** Time in degrees */
	unsigned time;
} scene_t;

/** Fixed point number from hundredths */
static vgfx_fix_t cent(int v)
{
	return (vgfx_fix_t) ((int64_t) v * vgfx_fix_one / 100);
}

/** Get sine of time multiplied by an integer. */
static vgfx_fix_t wave(unsigned angle, int size)
{
	vgfx_fix_t s, c;

	vgfx_sincos(VGFX_FIX((int) (angle % 360)), &s, &c);
	return s * size;
}

static errno_t draw_background(scene_t *s)
{
	vgfx_paint_t paint;
	errno_t rc;

	vgfx_paint_linear_init(&paint, 0, 0, VGFX_FIX(scene_width),
	    VGFX_FIX(scene_height));
	(void) vgfx_paint_add_stop(&paint, 0, 0xff10204a);
	(void) vgfx_paint_add_stop(&paint, cent(60), 0xff5a4a90);
	(void) vgfx_paint_add_stop(&paint, vgfx_fix_one, 0xfff0905a);

	vgfx_path_clear(s->path);
	rc = vgfx_path_rect(s->path, 0, 0, VGFX_FIX(scene_width),
	    VGFX_FIX(scene_height));
	if (rc != EOK)
		return rc;
	rc = vgfx_set_fill_paint(s->ctx, &paint);
	if (rc != EOK)
		return rc;
	return vgfx_fill(s->ctx, s->path, vgfx_fill_nonzero);
}

/** Star that rotates around its center */
static errno_t draw_star(scene_t *s, int x, int y, int angle,
    vgfx_fill_rule_t rule)
{
	vgfx_point_t p[5];
	errno_t rc;

	for (int i = 0; i < 5; i++) {
		vgfx_fix_t sn, cs;

		vgfx_sincos(VGFX_FIX(i * 144 - 90), &sn, &cs);
		p[i].x = cs * 62;
		p[i].y = sn * 62;
	}

	vgfx_path_clear(s->path);
	rc = vgfx_path_polygon(s->path, p, 5);
	if (rc != EOK)
		return rc;

	rc = vgfx_save(s->ctx);
	if (rc != EOK)
		return rc;

	vgfx_translate(s->ctx, VGFX_FIX(x), VGFX_FIX(y));
	vgfx_rotate(s->ctx, VGFX_FIX(angle));
	vgfx_set_fill_color(s->ctx, 0xffffd040);
	vgfx_set_stroke_color(s->ctx, 0xff503000);
	(void) vgfx_set_line_width(s->ctx, VGFX_FIX(2));
	rc = vgfx_fill(s->ctx, s->path, rule);
	if (rc == EOK)
		rc = vgfx_stroke(s->ctx, s->path);

	(void) vgfx_restore(s->ctx);
	return rc;
}

/** Transparent circles */
static errno_t draw_circles(scene_t *s)
{
	static const vgfx_color_t colors[3] = {
		0xa0ff3838, 0xa030e050, 0xa03878ff
	};
	errno_t rc;

	for (int i = 0; i < 3; i++) {
		unsigned angle = s->time + i * 120;

		vgfx_path_clear(s->path);
		rc = vgfx_path_ellipse(s->path,
		    VGFX_FIX(120) + wave(angle, 34),
		    VGFX_FIX(110) + wave(angle + 90, 34), VGFX_FIX(56),
		    VGFX_FIX(56));
		if (rc != EOK)
			return rc;
		vgfx_set_fill_color(s->ctx, colors[i]);
		rc = vgfx_fill(s->ctx, s->path, vgfx_fill_nonzero);
		if (rc != EOK)
			return rc;
	}

	return EOK;
}

/** All kinds of corners and ends of lines */
static errno_t draw_strokes(scene_t *s)
{
	static const vgfx_cap_t caps[3] = {
		vgfx_cap_butt, vgfx_cap_round, vgfx_cap_square
	};
	static const vgfx_join_t joins[3] = {
		vgfx_join_miter, vgfx_join_round, vgfx_join_bevel
	};
	vgfx_stroke_style_t style;
	errno_t rc;

	vgfx_set_stroke_color(s->ctx, 0xd0ffffff);
	for (int i = 0; i < 3; i++) {
		int x = 40 + i * 110;

		vgfx_stroke_style_init(&style);
		style.width = VGFX_FIX(16);
		style.cap = caps[i];
		style.join = joins[i];
		rc = vgfx_set_stroke_style(s->ctx, &style);
		if (rc != EOK)
			return rc;

		vgfx_path_clear(s->path);
		rc = vgfx_path_move_to(s->path, VGFX_FIX(x), VGFX_FIX(290));
		if (rc == EOK) {
			rc = vgfx_path_line_to(s->path, VGFX_FIX(x + 35),
			    VGFX_FIX(220));
		}
		if (rc == EOK) {
			rc = vgfx_path_line_to(s->path, VGFX_FIX(x + 70),
			    VGFX_FIX(290));
		}
		if (rc == EOK)
			rc = vgfx_stroke(s->ctx, s->path);
		if (rc != EOK)
			return rc;
	}

	return EOK;
}

/** Dashed curve whose dashes move */
static errno_t draw_curve(scene_t *s)
{
	vgfx_stroke_style_t style;
	vgfx_fix_t bend = wave(s->time * 2, 70);
	errno_t rc;

	vgfx_path_clear(s->path);
	rc = vgfx_path_move_to(s->path, VGFX_FIX(30), VGFX_FIX(380));
	if (rc != EOK)
		return rc;
	rc = vgfx_path_curve_to(s->path, VGFX_FIX(150), VGFX_FIX(370) - bend,
	    VGFX_FIX(280), VGFX_FIX(380) + bend, VGFX_FIX(400), VGFX_FIX(370));
	if (rc != EOK)
		return rc;

	vgfx_stroke_style_init(&style);
	style.width = VGFX_FIX(5);
	style.cap = vgfx_cap_round;
	style.ndash = 2;
	style.dash[0] = VGFX_FIX(16);
	style.dash[1] = VGFX_FIX(12);
	style.dash_phase = VGFX_FIX((int) (359 - s->time) % 28);
	rc = vgfx_set_stroke_style(s->ctx, &style);
	if (rc != EOK)
		return rc;

	vgfx_set_stroke_color(s->ctx, 0xff80ffe0);
	return vgfx_stroke(s->ctx, s->path);
}

/** Rotated picture limited by an ellipse and lit by a radial gradient */
static errno_t draw_ball(scene_t *s)
{
	static uint32_t pixels[ball_size * ball_size];
	const vgfx_image_t image = {
		pixels, ball_size, ball_size, ball_size
	};
	vgfx_paint_t paint;
	errno_t rc;

	for (int y = 0; y < ball_size; y++) {
		for (int x = 0; x < ball_size; x++) {
			pixels[y * ball_size + x] = ((x ^ y) & 16) != 0 ?
			    0xffffffff : 0xffd03030;
		}
	}

	rc = vgfx_save(s->ctx);
	if (rc != EOK)
		return rc;

	vgfx_translate(s->ctx, VGFX_FIX(515), VGFX_FIX(310));
	vgfx_path_clear(s->path);
	rc = vgfx_path_ellipse(s->path, 0, 0, VGFX_FIX(90), VGFX_FIX(90));
	if (rc == EOK)
		rc = vgfx_clip(s->ctx, s->path, vgfx_fill_nonzero);
	if (rc != EOK)
		goto finish;

	rc = vgfx_save(s->ctx);
	if (rc != EOK)
		goto finish;
	vgfx_rotate(s->ctx, VGFX_FIX((int) s->time));
	rc = vgfx_draw_image(s->ctx, &image, VGFX_FIX(-130), VGFX_FIX(-130),
	    VGFX_FIX(260), VGFX_FIX(260));
	(void) vgfx_restore(s->ctx);
	if (rc != EOK)
		goto finish;

	vgfx_paint_radial_init(&paint, VGFX_FIX(-30), VGFX_FIX(-35),
	    VGFX_FIX(130));
	(void) vgfx_paint_add_stop(&paint, 0, 0xb0ffffff);
	(void) vgfx_paint_add_stop(&paint, cent(35), 0x10ffffff);
	(void) vgfx_paint_add_stop(&paint, vgfx_fix_one, 0xd0000018);
	rc = vgfx_set_fill_paint(s->ctx, &paint);
	if (rc == EOK)
		rc = vgfx_fill(s->ctx, s->path, vgfx_fill_nonzero);
finish:
	(void) vgfx_restore(s->ctx);
	return rc;
}

/** Draw the scene.
 *
 * @param ctx Graphics context
 * @param time Position in the animation in degrees, less than 360
 * @return EOK on success or an error code
 */
errno_t scene_draw(vgfx_context_t *ctx, unsigned time)
{
	scene_t s = { .ctx = ctx, .time = time };
	errno_t rc;

	rc = vgfx_path_create(&s.path);
	if (rc != EOK)
		return rc;

	rc = vgfx_save(ctx);
	if (rc != EOK) {
		vgfx_path_destroy(s.path);
		return rc;
	}

	rc = draw_background(&s);
	if (rc == EOK)
		rc = draw_circles(&s);
	if (rc == EOK)
		rc = draw_star(&s, 330, 110, time, vgfx_fill_nonzero);
	if (rc == EOK) {
		rc = draw_star(&s, 510, 110, 360 - (int) time,
		    vgfx_fill_even_odd);
	}
	if (rc == EOK)
		rc = draw_strokes(&s);
	if (rc == EOK)
		rc = draw_curve(&s);
	if (rc == EOK)
		rc = draw_ball(&s);

	(void) vgfx_restore(ctx);
	vgfx_path_destroy(s.path);
	return rc;
}

/** @}
 */
