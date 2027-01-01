/*
 * Copyright 2026 Manuele Conti <conti.manuele@gmail.com>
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
 * Round corners, shadows and gradients of boxes
 *
 * Texts from libcss are changed to numbers in pixels here, the application
 * draws them. Everything is drawn as before if it cannot do it.
 */

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "utils/utils.h"
#include "css/utils.h"
#include "utils/errors.h"
#include "netsurf/plotters.h"
#include "netsurf_port.h"

#include "html/box.h"
#include "html/paint.h"
#include "html/private.h"

static const char start[] = "gradient:";

/** What lengths depend on */
struct units {
	/** Size of the font of the element and of the root element */
	float em;
	float rem;
	float scale;
	/** Color of the text */
	uint32_t color;
};

/* documented in paint.h */
bool html_paint_is_gradient(lwc_string *uri)
{
	return uri != NULL && lwc_string_length(uri) >= sizeof(start) - 1 &&
			memcmp(lwc_string_data(uri), start,
			sizeof(start) - 1) == 0;
}

/* documented in paint.h */
const char *html_paint_gradient(const css_computed_style *style)
{
	lwc_string *uri;

	if (port_paint.fill == NULL || css_computed_background_image(style,
			&uri) != CSS_BACKGROUND_IMAGE_IMAGE ||
			!html_paint_is_gradient(uri))
		return NULL;

	return lwc_string_data(uri) + sizeof(start) - 1;
}

static struct units get_units(const css_computed_style *style,
		const css_unit_ctx *u, float scale)
{
	css_color color;
	struct units units = {
		.em = FIXTOFLT(css_unit_len2device_px(style, u, INTTOFIX(1),
				CSS_UNIT_EM)),
		.rem = FIXTOFLT(css_unit_len2device_px(style, u, INTTOFIX(1),
				CSS_UNIT_REM)),
		.scale = scale
	};

	css_computed_color(style, &color);
	units.color = color;

	return units;
}

/** Read a length and move behind it, percents are of a size in pixels */
static float get_length(const char **text, const struct units *u, float all)
{
	char *end;
	float value = strtod(*text, &end);
	char unit = *end;

	*text = unit != '\0' ? end + 1 : end;
	switch (unit) {
	case 'e':
		value *= u->em * u->scale;
		break;
	case 'r':
		value *= u->rem * u->scale;
		break;
	case '%':
		value *= all / 100;
		break;
	default:
		value *= u->scale;
	}
	/* Parts of a sum */
	if (**text == '&') {
		(*text)++;
		value += get_length(text, u, all);
	}

	return value;
}

static uint32_t get_color(const char **text, const struct units *u)
{
	char digits[9] = "";

	if (**text == 'x') {
		(*text)++;
		return u->color;
	}
	for (int i = 0; i < 8 && **text != '\0'; i++)
		digits[i] = *(*text)++;

	return strtoul(digits, NULL, 16);
}

/* documented in paint.h */
bool html_paint_radii(const css_computed_style *style, const css_unit_ctx *u,
		int width, int height, float scale, float radii[8])
{
	struct units units;
	bool found = false;
	float most = 1;

	for (int i = 0; i < 8; i++)
		radii[i] = 0;
	if (port_paint.fill == NULL || style == NULL || width <= 0 ||
			height <= 0)
		return false;

	for (int i = 0; i < 4; i++) {
		lwc_string *value;
		const char *text;

		if (css_computed_corner(style, i, &value) != CSS_PAINT_SET ||
				value == NULL)
			continue;
		if (!found)
			units = get_units(style, u, scale);
		found = true;
		text = lwc_string_data(value);
		radii[2 * i] = get_length(&text, &units, width);
		if (*text == ' ')
			text++;
		radii[2 * i + 1] = get_length(&text, &units, height);
	}
	if (!found)
		return false;

	/* All of them get smaller if they do not fit next to each other */
	most = max(most, (radii[0] + radii[2]) / width);
	most = max(most, (radii[4] + radii[6]) / width);
	most = max(most, (radii[1] + radii[7]) / height);
	most = max(most, (radii[3] + radii[5]) / height);
	for (int i = 0; i < 8; i++)
		radii[i] /= most;

	return true;
}

/** Read a shadow and move to the next one, false if there is none */
static bool next_shadow(const char **text, const struct units *u,
		port_shadow_t *shadow)
{
	const char *t = *text;

	if (t == NULL || *t == '\0')
		return false;
	shadow->inside = *t == 'i';
	t += 2;
	shadow->color = get_color(&t, u);
	t++;
	shadow->x = get_length(&t, u, 0);
	t++;
	shadow->y = get_length(&t, u, 0);
	t++;
	shadow->blur = get_length(&t, u, 0);
	t++;
	shadow->spread = get_length(&t, u, 0);
	*text = *t == ';' ? t + 1 : NULL;

	return true;
}

static const char *get_shadows(const css_computed_style *style)
{
	lwc_string *text;

	if (port_paint.shadow == NULL || style == NULL ||
			css_computed_box_shadow(style, &text) !=
			CSS_PAINT_SET || text == NULL)
		return NULL;

	return lwc_string_data(text);
}

/* documented in paint.h */
int html_paint_shadow_extent(const css_computed_style *style,
		const css_unit_ctx *u, float scale)
{
	const char *text = get_shadows(style);
	port_shadow_t shadow;
	struct units units;
	float extent = 0;

	if (text == NULL)
		return 0;
	units = get_units(style, u, scale);
	while (next_shadow(&text, &units, &shadow)) {
		float far = max(fabsf(shadow.x), fabsf(shadow.y)) +
				shadow.blur + shadow.spread + 1;

		if (!shadow.inside && far > extent)
			extent = far;
	}

	return extent;
}

/* documented in paint.h */
void html_paint_shadows(const css_computed_style *style, const css_unit_ctx *u,
		const struct rect *r, const float radii[8], float scale,
		bool inside, const struct redraw_context *ctx)
{
	const char *text = get_shadows(style);
	port_shadow_t shadows[8];
	struct units units;
	int count = 0;

	if (text == NULL)
		return;
	units = get_units(style, u, scale);
	while (count < 8 && next_shadow(&text, &units, &shadows[count]))
		count++;
	/* The first one is on the top */
	while (count-- > 0) {
		if (shadows[count].inside == inside &&
				shadows[count].color >> 24 != 0)
			port_paint.shadow(ctx, r, radii, &shadows[count]);
	}
}

/** Read colors of a gradient, positions are parts of its length */
static void get_stops(const char *text, const struct units *u, float length,
		port_gradient_t *g)
{
	port_stop_t *stops = g->stops;

	while (*text == ';' && g->count < PORT_STOPS) {
		port_stop_t *stop = &stops[g->count++];

		text++;
		stop->color = get_color(&text, u);
		text++;
		if (*text == '-') {
			stop->position = -1;
			text++;
		} else {
			float position = get_length(&text, u, length);

			stop->position = length > 0 ? max(position / length,
					0) : 0;
		}
	}
	if (g->count == 0)
		return;

	/* Those without a position are in the same distance */
	if (stops[0].position < 0)
		stops[0].position = 0;
	if (stops[g->count - 1].position < 0)
		stops[g->count - 1].position = 1;
	for (int i = 1; i < g->count; i++) {
		int next = i;

		while (stops[next].position < 0)
			next++;
		if (next > i)
			stops[i].position = stops[i - 1].position +
					(stops[next].position -
					stops[i - 1].position) /
					(next - i + 1);
		stops[i].position = max(stops[i].position,
				stops[i - 1].position);
	}
}

/** Change a layer to a gradient for a rectangle */
static void get_gradient(const char *text, const struct units *u,
		const struct rect *r, port_gradient_t *g)
{
	float w = r->x1 - r->x0;
	float h = r->y1 - r->y0;
	const char *stops = strchr(text, ';');
	float length;
	float dx, dy;

	g->count = 0;
	g->radial = *text == 'r';
	if (g->radial) {
		bool circle = text[2] == '1';
		const char *t = text + 4;
		float x = get_length(&t, u, w);
		float y;

		t++;
		y = get_length(&t, u, h);
		g->x0 = r->x0 + x;
		g->y0 = r->y0 + y;
		/* The farthest corner is at the end of it */
		dx = max(max(x, w - x), 1);
		dy = max(max(y, h - y), 1);
		if (circle) {
			length = sqrtf(dx * dx + dy * dy);
			g->x1 = length;
			g->y1 = length;
		} else {
			length = dx * 1.41421f;
			g->x1 = length;
			g->y1 = dy * 1.41421f;
		}
	} else {
		if (*text == 't') {
			char *end;

			dx = strtol(text + 1, &end, 10) * h;
			dy = strtol(end, NULL, 10) * w;
			length = max(sqrtf(dx * dx + dy * dy), 0.001f);
			dx /= length;
			dy /= length;
		} else {
			float angle = strtod(text + 1, NULL) * 0.01745329f;

			dx = sinf(angle);
			dy = -cosf(angle);
		}
		length = fabsf(dx) * w + fabsf(dy) * h;
		g->x0 = r->x0 + (w - dx * length) / 2;
		g->y0 = r->y0 + (h - dy * length) / 2;
		g->x1 = g->x0 + dx * length;
		g->y1 = g->y0 + dy * length;
	}
	if (stops != NULL)
		get_stops(stops, u, length, g);
}

/** Draw a layer of a background
 *
 * A layer with its own size ends by "@", is it there only once, its position
 * and its size.
 */
static void paint_layer(const char *text, const struct units *u,
		const struct rect *r, const float radii[8],
		const struct redraw_context *ctx)
{
	const char *end = strchr(text, '|');
	const char *place = strchr(text, '@');
	const int all[2] = { r->x1 - r->x0, r->y1 - r->y0 };
	float position[2], size[2];
	const char *positions[2];
	struct rect tile = *r;
	port_gradient_t g;
	void *corners = NULL;
	int from[2];
	bool once;

	if (place == NULL || (end != NULL && place > end)) {
		get_gradient(text, u, r, &g);
		if (g.count > 0)
			port_paint.fill(ctx, r, radii, 0, &g);
		return;
	}

	place++;
	once = *place++ == '1';
	for (int i = 0; i < 2; i++) {
		place++;
		positions[i] = place;
		(void) get_length(&place, u, 0);
	}
	for (int i = 0; i < 2; i++) {
		place++;
		if (*place == '-') {
			size[i] = all[i];
			place++;
		} else {
			size[i] = get_length(&place, u, all[i]);
		}
		size[i] = floorf(size[i] + 0.5f);
		if (size[i] < 1)
			return;
		position[i] = get_length(&positions[i], u, all[i] - size[i]);
		from[i] = floorf(position[i] + 0.5f);
		/* The first one starts before the area */
		if (!once && from[i] > 0)
			from[i] -= ceilf(from[i] / size[i]) * size[i];
		if (!once && from[i] + size[i] <= 0)
			from[i] += floorf(-from[i] / size[i]) * size[i];
	}

	/* One covers it */
	if (from[0] <= 0 && from[1] <= 0 && from[0] + size[0] >= all[0] &&
			from[1] + size[1] >= all[1]) {
		tile.x0 = r->x0 + from[0];
		tile.y0 = r->y0 + from[1];
		tile.x1 = tile.x0 + size[0];
		tile.y1 = tile.y0 + size[1];
		get_gradient(text, u, &tile, &g);
		if (g.count > 0)
			port_paint.fill(ctx, r, radii, 0, &g);
		return;
	}

	/* Too many small ones would take a long time */
	if (!once && (all[0] / size[0]) * (all[1] / size[1]) > 4000)
		return;
	if (port_paint.corners_start != NULL)
		corners = port_paint.corners_start(ctx, r, radii);
	for (int y = from[1]; y < all[1]; y += size[1]) {
		for (int x = from[0]; x < all[0]; x += size[0]) {
			static const float flat[8];
			struct rect part;

			tile.x0 = r->x0 + x;
			tile.y0 = r->y0 + y;
			tile.x1 = tile.x0 + size[0];
			tile.y1 = tile.y0 + size[1];
			part.x0 = max(tile.x0, r->x0);
			part.y0 = max(tile.y0, r->y0);
			part.x1 = min(tile.x1, r->x1);
			part.y1 = min(tile.y1, r->y1);
			get_gradient(text, u, &tile, &g);
			if (g.count > 0 && part.x0 < part.x1 &&
					part.y0 < part.y1)
				port_paint.fill(ctx, &part, flat, 0, &g);
			if (once)
				break;
		}
		if (once)
			break;
	}
	if (corners != NULL && port_paint.corners_end != NULL)
		port_paint.corners_end(ctx, corners);
}

/* documented in paint.h */
void html_paint_background(const css_computed_style *style,
		const css_unit_ctx *u, const struct rect *r,
		const float radii[8], float scale, colour color,
		const struct redraw_context *ctx)
{
	const char *text = html_paint_gradient(style);
	const char *layers[8];
	struct units units;
	int count = 0;

	if (color != NS_TRANSPARENT)
		port_paint.fill(ctx, r, radii, color, NULL);
	if (text == NULL)
		return;
	units = get_units(style, u, scale);
	while (text != NULL && count < 8) {
		layers[count++] = text;
		text = strchr(text, '|');
		if (text != NULL)
			text++;
	}
	while (count-- > 0)
		paint_layer(layers[count], &units, r, radii, ctx);
}

/* documented in paint.h */
bool html_paint_borders(const struct box *box, const css_unit_ctx *u,
		const struct rect *r, float scale,
		const struct redraw_context *ctx)
{
	static const int sides[4] = { TOP, RIGHT, BOTTOM, LEFT };
	float radii[8];
	int widths[4];
	uint32_t colors[4];

	if (port_paint.border == NULL || !html_paint_radii(box->style, u,
			r->x1 - r->x0, r->y1 - r->y0, scale, radii))
		return false;
	for (int i = 0; i < 4; i++) {
		const struct box_border *b = &box->border[sides[i]];

		widths[i] = b->width * scale;
		colors[i] = widths[i] > 0 ? b->c : 0;
		if (widths[i] > 0 && b->style != CSS_BORDER_STYLE_SOLID)
			return false;
	}
	port_paint.border(ctx, r, radii, widths, colors);

	return true;
}
