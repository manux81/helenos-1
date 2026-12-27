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

/** @addtogroup libdoc
 * @{
 */
/**
 * @file Charts
 */

#include <errno.h>
#include <stdio.h>
#include <vgfx/context.h>
#include <vgfx/fix.h>
#include <vgfx/path.h>
#include <vgfx/stroke.h>
#include "../private/doc.h"

/** Used for all operations of a chart, the first error stops it */
typedef struct {
	vgfx_context_t *ctx;
	vgfx_path_t *path;
	errno_t rc;
} pen_t;

static const vgfx_color_t palette[] = {
	0xff1f5f99, 0xffe08a1e, 0xff3a8f5c, 0xffb8443c, 0xff7a5aa6, 0xff4aa3b8,
	0xff9a7b2f, 0xff6a727c
};

enum {
	palette_size = sizeof(palette) / sizeof(palette[0]),
	label_size = 8 * vgfx_fix_one,
	ticks_max = 12
};

static vgfx_fix_t fix(double v)
{
	return v * vgfx_fix_one;
}

static void text(pen_t *pen, const char *str, doc_font_t font, vgfx_fix_t size,
    vgfx_color_t color, vgfx_fix_t x, vgfx_fix_t y, vgfx_fix_t width,
    doc_align_t align)
{
	if (pen->rc == EOK) {
		pen->rc = text_simple(pen->ctx, str, font, size, color, x, y,
		    width, align, NULL);
	}
}

static vgfx_fix_t text_width(pen_t *pen, const char *str)
{
	vgfx_fix_t width = 0;

	if (pen->rc == EOK) {
		pen->rc = text_simple(NULL, str, doc_font_sans, label_size, 0,
		    0, 0, 0, doc_left, &width);
	}
	return width;
}

static void rect(pen_t *pen, vgfx_fix_t x, vgfx_fix_t y, vgfx_fix_t w,
    vgfx_fix_t h, vgfx_color_t color)
{
	if (pen->rc != EOK || w <= 0 || h <= 0)
		return;
	vgfx_path_clear(pen->path);
	pen->rc = vgfx_path_rect(pen->path, x, y, w, h);
	vgfx_set_fill_color(pen->ctx, color);
	if (pen->rc == EOK)
		pen->rc = vgfx_fill(pen->ctx, pen->path, vgfx_fill_nonzero);
}

static void stroke(pen_t *pen, vgfx_fix_t width, vgfx_color_t color)
{
	vgfx_stroke_style_t style;

	vgfx_stroke_style_init(&style);
	style.width = width;
	style.join = vgfx_join_round;
	if (pen->rc == EOK)
		pen->rc = vgfx_set_stroke_style(pen->ctx, &style);
	vgfx_set_stroke_color(pen->ctx, color);
	if (pen->rc == EOK)
		pen->rc = vgfx_stroke(pen->ctx, pen->path);
}

static vgfx_color_t series_color(const doc_chart_t *chart, size_t i)
{
	return chart->series[i].color != 0 ? chart->series[i].color :
	    palette[i % palette_size];
}

/** Get distance of lines so that there are not too many of them. */
static double tick_step(double range)
{
	double step = 1;

	while (range / step > 6)
		step *= 10;
	while (range / step < 0.6)
		step /= 10;
	/* The range has at most six steps, make it at least four */
	if (range / step <= 1.5)
		step /= 5;
	else if (range / step <= 3)
		step /= 2;
	return step;
}

static void format_value(double v, double step, char *buf, size_t size)
{
	int digits = 0;

	if (v < step / 1000 && v > -step / 1000)
		v = 0;
	if (step >= 1e6 || v >= 1e7 || v <= -1e7) {
		(void) snprintf(buf, size, "%.*fM", step < 1e6 ? 1 : 0,
		    v / 1e6);
		return;
	}
	while (step < 0.999 && digits < 6) {
		step *= 10;
		++digits;
	}
	(void) snprintf(buf, size, "%.*f", digits, v);
}

/** Draw names of colors in one line.
 *
 * @param get Function that gets name and color of an item
 */
static void legend(pen_t *pen, const doc_chart_t *chart, vgfx_fix_t x,
    vgfx_fix_t y, vgfx_fix_t width)
{
	int64_t total = 0;

	for (size_t i = 0; i < chart->nseries; i++) {
		if (chart->series[i].name != NULL)
			total += text_width(pen, chart->series[i].name) +
			    VGFX_FIX(26);
	}
	if (total == 0)
		return;
	if (total < width)
		x += (width - total) / 2;

	for (size_t i = 0; i < chart->nseries; i++) {
		const char *name = chart->series[i].name;

		if (name == NULL)
			continue;
		rect(pen, x, y - VGFX_FIX(7), VGFX_FIX(8), VGFX_FIX(8),
		    series_color(chart, i));
		text(pen, name, doc_font_sans, label_size, DOC_INK,
		    x + VGFX_FIX(12), y, 0, doc_left);
		x = vgfx_fix_sat((int64_t) x + text_width(pen, name) +
		    VGFX_FIX(26));
	}
}

static void draw_axes(pen_t *pen, const doc_chart_t *chart, vgfx_fix_t x,
    vgfx_fix_t y, vgfx_fix_t w, vgfx_fix_t h)
{
	double min = 0;
	double max = 0;
	double step, slot;
	vgfx_fix_t margin = 0;
	vgfx_fix_t zero;
	char buf[40];
	int first, last;
	size_t skip = 1;

	for (size_t s = 0; s < chart->nseries; s++) {
		for (size_t i = 0; i < chart->count; i++) {
			double v = chart->series[s].values[i];

			min = v < min ? v : min;
			max = v > max ? v : max;
		}
	}
	if (max - min < 1e-9)
		max = min + 1;

	step = tick_step(max - min);
	last = 0;
	while (last * step < max - step / 1000 && last < 2 * ticks_max)
		++last;
	first = 0;
	while (first * step > min + step / 1000 && first > -2 * ticks_max)
		--first;
	min = first * step;
	max = last * step;

	for (int i = first; i <= last; i++) {
		vgfx_fix_t tw;

		format_value(i * step, step, buf, sizeof(buf));
		tw = text_width(pen, buf);
		margin = tw > margin ? tw : margin;
	}
	margin += VGFX_FIX(6);
	x += margin;
	w -= margin;
	h -= VGFX_FIX(14);
	if (w <= VGFX_FIX(20) || h <= VGFX_FIX(20) || pen->rc != EOK)
		return;

	for (int i = first; i <= last; i++) {
		vgfx_fix_t ly = y + h - fix((i * step - min) / (max - min) *
		    ((double) h / vgfx_fix_one));

		rect(pen, x, ly - VGFX_FRAC(1, 4), w, VGFX_FRAC(1, 2),
		    i == 0 ? DOC_DIM : DOC_LINE);
		format_value(i * step, step, buf, sizeof(buf));
		text(pen, buf, doc_font_sans, label_size, DOC_DIM, x - margin,
		    ly + VGFX_FIX(3), margin - VGFX_FIX(5), doc_right);
	}

	slot = (double) w / vgfx_fix_one / chart->count;
	zero = y + h - fix(-min / (max - min) * ((double) h / vgfx_fix_one));

	/* Leave out names which would be over each other */
	for (size_t i = 0; chart->labels != NULL && i < chart->count; i++) {
		double lw = (double) text_width(pen, chart->labels[i]) /
		    vgfx_fix_one + 5;

		while (lw > slot * skip && skip < chart->count)
			++skip;
	}
	for (size_t i = 0; chart->labels != NULL && i < chart->count;
	    i += skip) {
		text(pen, chart->labels[i], doc_font_sans, label_size, DOC_INK,
		    x + fix(slot * i), y + h + VGFX_FIX(11), fix(slot),
		    doc_center);
	}

	for (size_t s = 0; s < chart->nseries; s++) {
		vgfx_color_t color = series_color(chart, s);
		const double *values = chart->series[s].values;
		double bar = slot * 0.7 / chart->nseries;

		vgfx_path_clear(pen->path);
		for (size_t i = 0; i < chart->count && pen->rc == EOK; i++) {
			vgfx_fix_t vy = y + h - fix((values[i] - min) /
			    (max - min) * ((double) h / vgfx_fix_one));
			vgfx_fix_t vx = x + fix(slot * (i + 0.5));

			if (chart->kind == doc_chart_bar) {
				rect(pen, x + fix(slot * (i + 0.15) + bar * s),
				    vy < zero ? vy : zero, fix(bar * 0.94),
				    vy < zero ? zero - vy : vy - zero, color);
			} else if (i == 0) {
				pen->rc = vgfx_path_move_to(pen->path, vx, vy);
			} else {
				pen->rc = vgfx_path_line_to(pen->path, vx, vy);
			}
		}
		if (chart->kind != doc_chart_line)
			continue;

		if (chart->count > 1)
			stroke(pen, VGFX_FRAC(3, 2), color);
		/* Points are useful only if they are not next to each other */
		if (slot < 8)
			continue;
		vgfx_path_clear(pen->path);
		for (size_t i = 0; i < chart->count && pen->rc == EOK; i++) {
			pen->rc = vgfx_path_ellipse(pen->path,
			    x + fix(slot * (i + 0.5)), y + h - fix((values[i] -
			    min) / (max - min) * ((double) h / vgfx_fix_one)),
			    VGFX_FRAC(5, 2), VGFX_FRAC(5, 2));
		}
		vgfx_set_fill_color(pen->ctx, color);
		if (pen->rc == EOK)
			pen->rc = vgfx_fill(pen->ctx, pen->path,
			    vgfx_fill_nonzero);
	}
}

/** Draw the first series as parts of a circle with a list of values. */
static void draw_pie(pen_t *pen, const doc_chart_t *chart, vgfx_fix_t x,
    vgfx_fix_t y, vgfx_fix_t w, vgfx_fix_t h)
{
	const double *values = chart->series[0].values;
	vgfx_fix_t r = (h < w / 2 ? h : w / 2) / 2;
	vgfx_fix_t cx = x + w / 4;
	vgfx_fix_t cy = y + h / 2;
	vgfx_fix_t row = VGFX_FIX(14);
	double total = 0;
	double angle = -90;

	for (size_t i = 0; i < chart->count; i++)
		total += values[i];
	if (total <= 0 || r <= 0)
		return;
	if ((int64_t) row * (int64_t) chart->count > h)
		row = h / (int) chart->count;

	for (size_t i = 0; i < chart->count && pen->rc == EOK; i++) {
		vgfx_color_t color = palette[i % palette_size];
		double part = values[i] / total;
		int steps = part * 120 + 1;
		vgfx_fix_t ly = cy - (int64_t) row * (int64_t) chart->count / 2 +
		    row * i + row * 3 / 4;
		char buf[24];

		vgfx_path_clear(pen->path);
		pen->rc = vgfx_path_move_to(pen->path, cx, cy);
		for (int j = 0; j <= steps && pen->rc == EOK; j++) {
			double a = angle + part * 360 * j / steps;
			vgfx_fix_t sin, cos;

			vgfx_sincos(fix(a), &sin, &cos);
			pen->rc = vgfx_path_line_to(pen->path,
			    cx + vgfx_fix_mul(r, cos),
			    cy + vgfx_fix_mul(r, sin));
		}
		angle += part * 360;
		if (pen->rc == EOK)
			pen->rc = vgfx_path_close(pen->path);
		vgfx_set_fill_color(pen->ctx, color);
		if (pen->rc == EOK)
			pen->rc = vgfx_fill(pen->ctx, pen->path,
			    vgfx_fill_nonzero);
		stroke(pen, VGFX_FIX(1), 0xffffffff);

		if (row < VGFX_FIX(9))
			continue;
		rect(pen, x + w / 2 + VGFX_FIX(16), ly - VGFX_FIX(7),
		    VGFX_FIX(8), VGFX_FIX(8), color);
		(void) snprintf(buf, sizeof(buf), "%.1f%%", part * 100);
		text(pen, buf, doc_font_bold, label_size, DOC_INK,
		    x + w / 2 + VGFX_FIX(28), ly, VGFX_FIX(34), doc_right);
		if (chart->labels != NULL) {
			text(pen, chart->labels[i], doc_font_sans, label_size,
			    DOC_INK, x + w / 2 + VGFX_FIX(70), ly, 0, doc_left);
		}
	}
}

/** Draw chart.
 *
 * @param ctx Graphics context
 * @param chart Chart
 * @param x Left end
 * @param y Top
 * @param w Width
 * @param h Height including title and legend
 */
errno_t chart_draw(vgfx_context_t *ctx, const doc_chart_t *chart, vgfx_fix_t x,
    vgfx_fix_t y, vgfx_fix_t w, vgfx_fix_t h)
{
	pen_t pen = { .ctx = ctx };
	vgfx_fix_t top = VGFX_FIX(6);
	vgfx_fix_t bottom = 0;

	pen.rc = vgfx_path_create(&pen.path);
	if (pen.rc != EOK)
		return pen.rc;

	if (chart->title != NULL && chart->title[0] != '\0') {
		text(&pen, chart->title, doc_font_bold, VGFX_FIX(10), DOC_INK,
		    x, y + VGFX_FIX(10), w, doc_left);
		top = VGFX_FIX(24);
	}
	for (size_t i = 0; chart->kind != doc_chart_pie &&
	    i < chart->nseries; i++) {
		if (chart->series[i].name != NULL)
			bottom = VGFX_FIX(16);
	}
	if (bottom != 0)
		legend(&pen, chart, x, y + h - VGFX_FIX(2), w);

	if (h > top + bottom) {
		if (chart->kind == doc_chart_pie)
			draw_pie(&pen, chart, x, y + top, w, h - top - bottom);
		else
			draw_axes(&pen, chart, x, y + top, w,
			    h - top - bottom);
	}
	vgfx_path_destroy(pen.path);
	return pen.rc;
}

/** @}
 */
