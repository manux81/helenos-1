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

/** @addtogroup lua
 * @{
 */
/**
 * @file Style of the system in programs
 *
 * Programs, mainly those written by agents, are made with colors which their
 * author has invented. All windows should look like parts of one system,
 * therefore such colors are replaced by colors of the theme with the same
 * purpose: shades of gray by backgrounds, lines and texts, vivid colors by
 * those with the same meaning.
 */

#include <stddef.h>
#include <string.h>
#include "style.h"

/** Colors which programs know by names */
static const struct {
	const char *name;
	size_t offset;
} color_names[] = {
	{ "face", offsetof(theme_t, face) },
	{ "raised", offsetof(theme_t, raised) },
	{ "paper", offsetof(theme_t, paper) },
	{ "stripe", offsetof(theme_t, stripe) },
	{ "line", offsetof(theme_t, line) },
	{ "border", offsetof(theme_t, border) },
	{ "title", offsetof(theme_t, title) },
	{ "panel", offsetof(theme_t, panel) },
	{ "text", offsetof(theme_t, text) },
	{ "dim", offsetof(theme_t, text_dim) },
	{ "off", offsetof(theme_t, text_off) },
	{ "select", offsetof(theme_t, select) },
	{ "select_text", offsetof(theme_t, select_text) },
	{ "accent", offsetof(theme_t, accent) },
	{ "accent_top", offsetof(theme_t, accent_top) },
	{ "accent_bottom", offsetof(theme_t, accent_bottom) },
	{ "accent_text", offsetof(theme_t, accent_text) },
	{ "button", offsetof(theme_t, button_top) },
	{ "button_bottom", offsetof(theme_t, button_bottom) },
	{ "button_down", offsetof(theme_t, button_down) },
	{ "button_border", offsetof(theme_t, button_border) },
	{ "thumb", offsetof(theme_t, thumb) },
	{ "thumb_held", offsetof(theme_t, thumb_held) },
	{ "good", offsetof(theme_t, good) },
	{ "bad", offsetof(theme_t, bad) },
	{ "info", offsetof(theme_t, info) },
};

#define COLOR_COUNT (sizeof(color_names) / sizeof(color_names[0]))
#define OLD_THEMES 4

/** The theme which programs know */
static theme_t known_theme;

/** Themes which were used before since the program was started */
static theme_t old_themes[OLD_THEMES];
static size_t old_count;

/** Get name of a color or @c NULL after the last one. */
const char *style_name(size_t i)
{
	return i < COLOR_COUNT ? color_names[i].name : NULL;
}

/** Get a color of a theme. */
uint32_t style_value(const theme_t *theme, size_t i)
{
	return *(const uint32_t *) ((const char *) theme +
	    color_names[i].offset);
}

/** Get name of a color of the current theme, @c NULL if it is not there. */
const char *style_find(uint32_t color)
{
	for (size_t i = 0; i < COLOR_COUNT; i++) {
		if (style_value(&theme_current, i) == color)
			return color_names[i].name;
	}
	return NULL;
}

/** Remember the current theme before colors are given to the program. */
void style_remember(void)
{
	size_t place = old_count % OLD_THEMES;

	/* Not only colors belong to appearance of the desktop */
	if (memcmp(&known_theme, &theme_current, sizeof(theme_t)) == 0)
		return;
	if (known_theme.text != 0) {
		for (size_t i = 0; i < old_count; i++) {
			if (memcmp(&old_themes[i], &known_theme,
			    sizeof(theme_t)) == 0)
				place = i;
		}
		old_themes[place] = known_theme;
		if (place == old_count)
			old_count++;
	}
	known_theme = theme_current;
}

/** Replace a color of a previous theme by the same one of the current theme.
 *
 * Programs can remember colors in variables.
 */
uint32_t style_update(uint32_t color)
{
	if (old_count == 0 || color == 0xffffff || style_find(color) != NULL)
		return color;
	for (size_t t = 0; t < old_count; t++) {
		for (size_t i = 0; i < COLOR_COUNT; i++) {
			if (style_value(&old_themes[t], i) == color)
				return style_value(&theme_current, i);
		}
	}
	return color;
}

static int brightness(uint32_t color)
{
	return ((color >> 16 & 0xff) * 77 + (color >> 8 & 0xff) * 150 +
	    (color & 0xff) * 29) >> 8;
}

/** Get hue in degrees or -1 for shades of gray.
 *
 * Very dark and very light colors are also shades, usually of backgrounds.
 */
static int get_hue(uint32_t color)
{
	int r = color >> 16 & 0xff;
	int g = color >> 8 & 0xff;
	int b = color & 0xff;
	int max = r > g ? (r > b ? r : b) : (g > b ? g : b);
	int min = r < g ? (r < b ? r : b) : (g < b ? g : b);
	int chroma = max - min;
	int hue;

	if (chroma < 44 || (max < 110 && chroma < 75) ||
	    (min > 170 && chroma < 75))
		return -1;
	if (max == r)
		hue = 60 * (g - b) / chroma;
	else if (max == g)
		hue = 60 * (b - r) / chroma + 120;
	else
		hue = 60 * (r - g) / chroma + 240;
	return hue < 0 ? hue + 360 : hue;
}

/** Replace a vivid color.
 *
 * Colors without a meaning in the system are kept in small things, they can
 * be lines of a chart. A button or a mark has the accent color.
 */
static uint32_t replace_vivid(uint32_t color, int hue, double w, double h)
{
	if (hue < 16 || hue >= 342)
		return theme_current.bad;
	if (hue < 66)
		return theme_current.accent;
	if (hue < 168)
		return theme_current.good;
	if (hue >= 194 && hue < 252)
		return theme_current.info;
	return w >= 48 && h >= 20 ? theme_current.accent : color;
}

static uint32_t replace_fill(int light, double w, double h,
    style_design_t design)
{
	bool thin = w > 0 && (w <= 2 || h <= 2);
	int step;

	if (thin)
		return theme_current.line;
	if (design == style_unknown) {
		return light > 200 ? theme_current.raised : light < 60 ?
		    theme_current.paper : theme_current.button_top;
	}
	if (design == style_light) {
		return light > 246 ? theme_current.raised : light > 226 ?
		    theme_current.stripe : light > 150 ? theme_current.line :
		    theme_current.thumb;
	}

	/* Dark programs have areas above and below their background */
	step = light - 26;
	return step < -8 ? theme_current.paper : step < 30 ?
	    theme_current.raised : step < 60 ? theme_current.button_top :
	    step < 150 ? theme_current.thumb : theme_current.thumb_held;
}

static uint32_t replace_ink(int light, style_use_t use, style_design_t design)
{
	int contrast;

	if (design == style_unknown)
		contrast = light > 180 || light < 70 ? 200 : 110;
	else
		contrast = design == style_light ? 255 - light : light - 20;
	if (use == style_line) {
		return contrast > 150 ? theme_current.text : contrast > 90 ?
		    theme_current.text_dim : theme_current.line;
	}
	/* Text which cannot be seen on the background is on something else */
	return contrast > 150 || contrast < 30 ? theme_current.text : contrast > 70 ?
	    theme_current.text_dim : theme_current.text_off;
}

/** Replace a color which the author of a program has invented.
 *
 * @param color Color, 0xRRGGBB
 * @param use What is drawn
 * @param size How big it is compared with the window
 * @param w Width of a filled area or zero
 * @param h Height of a filled area or zero
 * @param design What the program looks like, it is changed by its background
 * @return Color of the theme, or the same one if there is no similar one
 */
uint32_t style_replace(uint32_t color, style_use_t use, style_size_t size,
    double w, double h, style_design_t *design)
{
	int light = brightness(color);
	int hue = get_hue(color);

	if (size == style_window) {
		*design = light > 128 ? style_light : style_dark;
		return theme_current.face;
	}
	/* Vivid bars across a window are not used in the system */
	if (hue >= 0) {
		return size == style_wide ? theme_current.title :
		    use == style_text ? replace_vivid(color, hue, 100, 100) :
		    replace_vivid(color, hue, w, h);
	}
	return use == style_fill ?
	    replace_fill(light, w, h, *design) :
	    replace_ink(light, use, *design);
}

/** Get color of a text which can be read.
 *
 * @param color Color of the text with alpha
 * @param back Pixel under the text
 * @param min Lowest difference of brightness, up to 255
 * @return The same color or a dark or light one
 */
uint32_t style_readable(uint32_t color, uint32_t back, int min)
{
	int diff = brightness(color) - brightness(back);

	if ((diff < 0 ? -diff : diff) >= min)
		return color;
	diff = brightness(theme_current.text) - brightness(back);
	if ((diff < 0 ? -diff : diff) >= 110)
		return (color & 0xff000000) | theme_current.text;
	return (color & 0xff000000) |
	    (brightness(back) > 130 ? 0x14100a : 0xfffffe);
}

/** @}
 */
