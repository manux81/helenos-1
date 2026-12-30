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

/** @addtogroup libimagefx
 * @{
 */
/**
 * @file Descriptions of filters and their parameters
 *
 * Everything that agents, programs and Image Lab know about filters is from
 * these tables.
 */

#include <json.h>
#include <macros.h>
#include <math.h>
#include <mem.h>
#include <stdlib.h>
#include <str.h>
#include "../private/imagefx.h"

#define NUMBER(id, text, def, min, max, unit) \
	{ id, text, ifx_float, def, min, max, unit }
#define INTEGER(id, text, def, min, max, unit) \
	{ id, text, ifx_int, def, min, max, unit }
#define SWITCH(id, text, def) \
	{ id, text, ifx_bool, def, 0, 1 }
#define CHOICE(id, text, def, choices) \
	{ id, text, ifx_choice, def, 0, 0, NULL, choices }
#define COLOR(id, text, def) \
	{ id, text, ifx_color, def, 0, 0xffffff }
#define POINTS(id, text, list) \
	{ id, text, ifx_points, 0, 0, 1, NULL, NULL, list, ARRAY_SIZE(list) }
#define NUMBERS(id, text, min, max, list) \
	{ id, text, ifx_numbers, 0, min, max, NULL, NULL, list, \
	    ARRAY_SIZE(list) }
#define PICTURE(id, text) \
	{ id, text, ifx_picture }

#define FILTER(id, name, category, params, ops, text) \
	{ id, name, text, category, params, ARRAY_SIZE(params), &ops }
#define SIMPLE(id, name, category, ops, text) \
	{ id, name, text, category, NULL, 0, &ops }

static const double line_points[] = { 0, 0, 1, 1 };
static const double corner_points[] = { 0, 0, 1, 0, 1, 1, 0, 1 };
static const double unit_matrix[] = {
	1, 0, 0, 0, 0,
	0, 1, 0, 0, 0,
	0, 0, 1, 0, 0,
	0, 0, 0, 1, 0
};

static const ifx_param_t p_brightness[] = {
	NUMBER("value", "What is added to all colors", 0, -1, 1, NULL)
};

static const ifx_param_t p_contrast[] = {
	NUMBER("value", "1 changes nothing, 0 is gray", 1, 0, 4, NULL)
};

static const ifx_param_t p_saturation[] = {
	NUMBER("value", "1 changes nothing, 0 is gray", 1, 0, 4, NULL)
};

static const ifx_param_t p_exposure[] = {
	NUMBER("value", "Each stop doubles the light", 0, -8, 8, "EV")
};

static const ifx_param_t p_gamma[] = {
	NUMBER("value", "1 changes nothing, more is lighter", 1, 0.1, 10, NULL)
};

static const ifx_param_t p_temperature[] = {
	NUMBER("temperature", "Less than 0 is cold, more is warm", 0, -1, 1,
	    NULL),
	NUMBER("tint", "Less than 0 is green, more is magenta", 0, -1, 1, NULL)
};

static const ifx_param_t p_hue[] = {
	NUMBER("angle", "Rotation of all hues", 0, -180, 180, "deg")
};

static const ifx_param_t p_grayscale[] = {
	NUMBER("amount", "1 is without colors", 1, 0, 1, NULL)
};

static const ifx_param_t p_sepia[] = {
	NUMBER("amount", "Strength", 1, 0, 1, NULL)
};

static const ifx_param_t p_invert[] = {
	NUMBER("amount", "Strength", 1, 0, 1, NULL)
};

static const ifx_param_t p_white[] = {
	COLOR("color", "Color in the picture which should be neutral",
	    0xffffff),
	NUMBER("strength", "Strength", 1, 0, 1, NULL)
};

static const ifx_param_t p_levels[] = {
	NUMBER("black", "Input which becomes black", 0, 0, 1, NULL),
	NUMBER("white", "Input which becomes white", 1, 0, 1, NULL),
	NUMBER("gamma", "Middle tones, more is lighter", 1, 0.1, 10, NULL),
	NUMBER("out_black", "The darkest output", 0, 0, 1, NULL),
	NUMBER("out_white", "The lightest output", 1, 0, 1, NULL)
};

static const ifx_param_t p_curves[] = {
	POINTS("curve", "Curve of all colors, x is input, y is output",
	    line_points),
	POINTS("red", "Curve of red", line_points),
	POINTS("green", "Curve of green", line_points),
	POINTS("blue", "Curve of blue", line_points)
};

static const ifx_param_t p_matrix[] = {
	NUMBERS("matrix", "Rows for red, green, blue and alpha. Each has "
	    "factors of red, green, blue, alpha and what is added.", -10, 10,
	    unit_matrix)
};

static const ifx_param_t p_gaussian[] = {
	NUMBER("radius", "Standard deviation", 5, 0, 100, "px")
};

static const ifx_param_t p_box[] = {
	NUMBER("radius", "Pixels on each side", 5, 0, 100, "px")
};

static const ifx_param_t p_motion[] = {
	NUMBER("distance", "Length of the movement", 20, 0, 200, "px"),
	NUMBER("angle", "Direction", 0, -180, 180, "deg")
};

static const ifx_param_t p_sharpen[] = {
	NUMBER("amount", "Strength", 0.5, 0, 5, NULL)
};

static const ifx_param_t p_unsharp[] = {
	NUMBER("radius", "Size of details", 2, 0, 50, "px"),
	NUMBER("amount", "Strength", 0.8, 0, 5, NULL),
	NUMBER("threshold", "Smaller differences stay as they are", 0, 0, 1,
	    NULL)
};

static const ifx_param_t p_crop[] = {
	INTEGER("x", "Left side", 0, 0, ifx_max_side, "px"),
	INTEGER("y", "Top side", 0, 0, ifx_max_side, "px"),
	INTEGER("width", "0 is up to the right side", 0, 0, ifx_max_side,
	    "px"),
	INTEGER("height", "0 is up to the bottom", 0, 0, ifx_max_side, "px")
};

static const ifx_param_t p_resize[] = {
	INTEGER("width", "0 follows the height", 0, 0, ifx_max_side, "px"),
	INTEGER("height", "0 follows the width", 0, 0, ifx_max_side, "px")
};

static const ifx_param_t p_rotate[] = {
	NUMBER("angle", "Clockwise", 0, -360, 360, "deg"),
	SWITCH("expand", "Make the picture larger, so that corners are not "
	    "lost", 1)
};

static const ifx_param_t p_affine[] = {
	NUMBER("a", "x to x", 1, -100, 100, NULL),
	NUMBER("b", "x to y", 0, -100, 100, NULL),
	NUMBER("c", "y to x", 0, -100, 100, NULL),
	NUMBER("d", "y to y", 1, -100, 100, NULL),
	NUMBER("x", "Movement to the right", 0, -ifx_max_side, ifx_max_side,
	    "px"),
	NUMBER("y", "Movement down", 0, -ifx_max_side, ifx_max_side, "px")
};

static const ifx_param_t p_perspective[] = {
	POINTS("corners", "Four points in the picture which become corners: "
	    "top left, top right, bottom right, bottom left. From 0 to 1.",
	    corner_points),
	INTEGER("width", "0 is by the points", 0, 0, ifx_max_side, "px"),
	INTEGER("height", "0 is by the points", 0, 0, ifx_max_side, "px")
};

static const ifx_param_t p_blend[] = {
	PICTURE("image", "Picture which is put over this one"),
	NUMBER("opacity", "Strength", 1, 0, 1, NULL),
	NUMBER("x", "Left side of the other picture", 0, -ifx_max_side,
	    ifx_max_side, "px"),
	NUMBER("y", "Its top side", 0, -ifx_max_side, ifx_max_side, "px"),
	CHOICE("fit", "Size of the other picture", 0, "none,stretch")
};

static const ifx_param_t p_mask[] = {
	PICTURE("image", "White parts of it stay, black ones disappear"),
	SWITCH("invert", "The other way", 0),
	CHOICE("fit", "Size of the mask", 1, "none,stretch")
};

static const ifx_param_t p_edges[] = {
	NUMBER("amount", "Strength", 1, 0, 10, NULL)
};

static const ifx_param_t p_emboss[] = {
	NUMBER("amount", "Strength", 1, 0, 10, NULL),
	NUMBER("angle", "Direction of light", 45, -180, 180, "deg")
};

static const ifx_param_t p_pixelate[] = {
	NUMBER("size", "Size of squares", 10, 1, 500, "px")
};

static const ifx_param_t p_vignette[] = {
	NUMBER("intensity", "How dark corners are, less than 0 is light", 0.5,
	    -1, 1, NULL),
	NUMBER("radius", "Where it starts, 1 is in corners", 0.4, 0, 1, NULL),
	NUMBER("softness", "Width of the transition", 0.6, 0.01, 1, NULL)
};

static const ifx_param_t p_shadow[] = {
	NUMBER("x", "Movement to the right", 6, -200, 200, "px"),
	NUMBER("y", "Movement down", 6, -200, 200, "px"),
	NUMBER("radius", "Softness", 8, 0, 100, "px"),
	NUMBER("opacity", "Strength", 0.5, 0, 1, NULL),
	COLOR("color", "Color of the shadow", 0x000000)
};

static const ifx_param_t p_threshold[] = {
	NUMBER("level", "Lighter becomes white, darker black", 0.5, 0, 1,
	    NULL)
};

static const ifx_param_t p_posterize[] = {
	INTEGER("levels", "Values of each color", 5, 2, 64, NULL)
};

static const ifx_param_t p_denoise[] = {
	NUMBER("strength", "Differences which are noise", 0.3, 0, 1, NULL),
	INTEGER("radius", "Area for the average", 2, 1, 6, "px")
};

static const ifx_param_t p_equalize[] = {
	NUMBER("amount", "Strength", 1, 0, 1, NULL)
};

static const ifx_param_t p_chroma[] = {
	COLOR("color", "Color which becomes transparent", 0x00ff00),
	NUMBER("tolerance", "How different colors disappear too", 0.2, 0, 1,
	    NULL),
	NUMBER("softness", "Width of the transition", 0.1, 0, 1, NULL),
	NUMBER("spill", "Removes the color reflected on the rest", 0.5, 0, 1,
	    NULL)
};

static const ifx_filter_t filters[] = {
	FILTER("brightness", "Brightness", "color", p_brightness,
	    ifx_brightness_ops, "Makes everything lighter or darker."),
	FILTER("contrast", "Contrast", "color", p_contrast, ifx_contrast_ops,
	    "Changes differences between light and dark."),
	FILTER("saturation", "Saturation", "color", p_saturation,
	    ifx_saturation_ops, "Changes intensity of colors."),
	FILTER("exposure", "Exposure", "color", p_exposure, ifx_exposure_ops,
	    "Changes the amount of light like a camera."),
	FILTER("gamma", "Gamma", "color", p_gamma, ifx_gamma_ops,
	    "Changes middle tones, black and white stay."),
	FILTER("temperature", "Temperature and Tint", "color", p_temperature,
	    ifx_temperature_ops, "Makes colors warmer or colder."),
	FILTER("hue_rotation", "Hue Rotation", "color", p_hue, ifx_hue_ops,
	    "Moves all colors around the color wheel."),
	FILTER("grayscale", "Grayscale", "color", p_grayscale,
	    ifx_grayscale_ops, "Removes colors."),
	FILTER("sepia", "Sepia", "color", p_sepia, ifx_sepia_ops,
	    "Brown colors of old photos."),
	FILTER("invert", "Invert", "color", p_invert, ifx_invert_ops,
	    "Negative."),
	FILTER("white_balance", "White Balance", "color", p_white,
	    ifx_white_ops, "Makes a chosen color neutral and changes the "
	    "others in the same way."),
	FILTER("levels", "Levels", "color", p_levels, ifx_levels_ops,
	    "Stretches tones between a black and a white point."),
	FILTER("curves", "Curves", "color", p_curves, ifx_curves_ops,
	    "Changes tones by smooth curves through points."),
	FILTER("color_matrix", "Color Matrix", "color", p_matrix,
	    ifx_matrix_ops, "Mixes channels by a matrix 4 x 5."),
	FILTER("gaussian_blur", "Gaussian Blur", "blur", p_gaussian,
	    ifx_gaussian_ops, "Smooth blur."),
	FILTER("box_blur", "Box Blur", "blur", p_box, ifx_box_ops,
	    "Average of a square, faster than the smooth blur."),
	FILTER("motion_blur", "Motion Blur", "blur", p_motion, ifx_motion_ops,
	    "Blur of a moving camera."),
	FILTER("sharpen", "Sharpen", "blur", p_sharpen, ifx_sharpen_ops,
	    "Makes the smallest details stronger."),
	FILTER("unsharp_mask", "Unsharp Mask", "blur", p_unsharp,
	    ifx_unsharp_ops, "Sharpening of details of a chosen size."),
	FILTER("crop", "Crop", "geometry", p_crop, ifx_crop_ops,
	    "Keeps only a rectangle."),
	FILTER("resize", "Resize", "geometry", p_resize, ifx_resize_ops,
	    "Changes the size in pixels."),
	FILTER("rotate", "Rotation", "geometry", p_rotate, ifx_rotate_ops,
	    "Rotates by any angle. New corners are transparent."),
	SIMPLE("flip_horizontal", "Flip Horizontal", "geometry",
	    ifx_flip_h_ops, "Swaps left and right."),
	SIMPLE("flip_vertical", "Flip Vertical", "geometry", ifx_flip_v_ops,
	    "Swaps top and bottom."),
	FILTER("affine", "Affine Transformation", "geometry", p_affine,
	    ifx_affine_ops, "Moves, scales and slants: new x = a x + c y + "
	    "move, new y = b x + d y + move."),
	FILTER("perspective", "Perspective Correction", "geometry",
	    p_perspective, ifx_perspective_ops, "Makes a rectangle from "
	    "something photographed from a side."),
	FILTER("blend", "Alpha Blending", "composite", p_blend, ifx_blend_ops,
	    "Puts another picture over this one."),
	FILTER("mask", "Image Mask", "composite", p_mask, ifx_mask_ops,
	    "Makes parts transparent by lightness of another picture."),
	FILTER("multiply", "Multiply", "composite", p_blend, ifx_multiply_ops,
	    "Multiplies colors, the result is darker."),
	FILTER("screen", "Screen", "composite", p_blend, ifx_screen_ops,
	    "Opposite of multiply, the result is lighter."),
	FILTER("overlay", "Overlay", "composite", p_blend, ifx_overlay_ops,
	    "Multiply in dark parts, screen in light ones."),
	FILTER("darken", "Darken", "composite", p_blend, ifx_darken_ops,
	    "The darker one of both colors."),
	FILTER("lighten", "Lighten", "composite", p_blend, ifx_lighten_ops,
	    "The lighter one of both colors."),
	FILTER("difference", "Difference", "composite", p_blend,
	    ifx_difference_ops, "Shows where pictures are different."),
	FILTER("edge_detection", "Edge Detection", "effect", p_edges,
	    ifx_edges_ops, "Shows outlines."),
	FILTER("emboss", "Emboss", "effect", p_emboss, ifx_emboss_ops,
	    "Looks like a relief lit from a side."),
	FILTER("pixelate", "Pixelation", "effect", p_pixelate,
	    ifx_pixelate_ops, "Large squares, for example to hide a face."),
	FILTER("vignette", "Vignette", "effect", p_vignette, ifx_vignette_ops,
	    "Darker corners."),
	FILTER("drop_shadow", "Drop Shadow", "effect", p_shadow,
	    ifx_shadow_ops, "Shadow below the picture, which becomes larger."),
	FILTER("threshold", "Color Threshold", "effect", p_threshold,
	    ifx_threshold_ops, "Only black and white."),
	FILTER("posterize", "Posterization", "effect", p_posterize,
	    ifx_posterize_ops, "Few values of each color."),
	FILTER("noise_reduction", "Noise Reduction", "effect", p_denoise,
	    ifx_denoise_ops, "Smooths areas and keeps edges."),
	FILTER("histogram_equalization", "Histogram Equalization", "effect",
	    p_equalize, ifx_equalize_ops, "Uses the whole range of tones."),
	FILTER("chroma_key", "Chroma Key", "effect", p_chroma, ifx_chroma_ops,
	    "Makes a colored background transparent.")
};

/** Get a filter by its position or @c NULL after the last one. */
const ifx_filter_t *ifx_filter_get(size_t index)
{
	return index < ARRAY_SIZE(filters) ? &filters[index] : NULL;
}

const ifx_filter_t *ifx_filter_find(const char *id)
{
	for (size_t i = 0; i < ARRAY_SIZE(filters); i++) {
		if (str_cmp(filters[i].id, id) == 0)
			return &filters[i];
	}
	return NULL;
}

/** Find a parameter, returns -1 if there is no such one. */
int ifx_param_find(const ifx_filter_t *filter, const char *name)
{
	for (size_t i = 0; i < filter->nparams; i++) {
		if (str_cmp(filter->params[i].name, name) == 0)
			return i;
	}
	return -1;
}

static void add_list(strbuf_t *sb, const double *list, size_t count)
{
	strbuf_add(sb, "[");
	for (size_t i = 0; i < count; i++)
		strbuf_printf(sb, "%s%g", i > 0 ? "," : "", list[i]);
	strbuf_add(sb, "]");
}

/** Write names from a text separated by commas as an array. */
static void add_choices(strbuf_t *sb, const char *choices, int only)
{
	char *copy = str_dup(choices);
	char *next = copy;
	char *name;
	int i = 0;

	if (copy == NULL) {
		sb->failed = true;
		return;
	}
	if (only < 0)
		strbuf_add(sb, "[");
	while ((name = str_tok(next, ",", &next)) != NULL) {
		if (only < 0 && i > 0)
			strbuf_add(sb, ",");
		if (only < 0 || only == i)
			strbuf_json(sb, name);
		i++;
	}
	if (only < 0)
		strbuf_add(sb, "]");
	free(copy);
}

static const char *const type_names[] = {
	[ifx_float] = "float",
	[ifx_int] = "int",
	[ifx_bool] = "bool",
	[ifx_choice] = "choice",
	[ifx_color] = "color",
	[ifx_points] = "points",
	[ifx_numbers] = "numbers",
	[ifx_picture] = "image"
};

static void describe_param(strbuf_t *sb, const ifx_param_t *param)
{
	strbuf_add(sb, "{\"name\":");
	strbuf_json(sb, param->name);
	strbuf_add(sb, ",\"description\":");
	strbuf_json(sb, param->text);
	strbuf_printf(sb, ",\"type\":\"%s\"", type_names[param->type]);
	switch (param->type) {
	case ifx_float:
	case ifx_int:
		strbuf_printf(sb, ",\"default\":%g,\"min\":%g,\"max\":%g",
		    param->def, param->min, param->max);
		break;
	case ifx_bool:
		strbuf_printf(sb, ",\"default\":%s", param->def != 0 ?
		    "true" : "false");
		break;
	case ifx_choice:
		strbuf_add(sb, ",\"choices\":");
		add_choices(sb, param->choices, -1);
		strbuf_add(sb, ",\"default\":");
		add_choices(sb, param->choices, param->def);
		break;
	case ifx_color:
		strbuf_printf(sb, ",\"default\":\"#%06x\"",
		    (unsigned) param->def);
		break;
	case ifx_points:
	case ifx_numbers:
		strbuf_printf(sb, ",\"min\":%g,\"max\":%g,\"default\":",
		    param->min, param->max);
		add_list(sb, param->list, param->count);
		break;
	case ifx_picture:
		strbuf_add(sb, ",\"required\":true");
		break;
	}
	if (param->unit != NULL)
		strbuf_printf(sb, ",\"unit\":\"%s\"", param->unit);
	strbuf_add(sb, "}");
}

/** Describe filters for programs and agents.
 *
 * @param what ID of a filter, a category or @c NULL for all of them
 * @return New string with an array in JSON or @c NULL
 */
char *ifx_describe(const char *what)
{
	strbuf_t sb = { 0 };
	bool first = true;

	strbuf_add(&sb, "[");
	for (size_t i = 0; i < ARRAY_SIZE(filters); i++) {
		const ifx_filter_t *f = &filters[i];

		if (what != NULL && str_cmp(what, f->id) != 0 &&
		    str_cmp(what, f->category) != 0)
			continue;
		strbuf_add(&sb, first ? "{\"id\":" : ",\n{\"id\":");
		first = false;
		strbuf_json(&sb, f->id);
		strbuf_add(&sb, ",\"name\":");
		strbuf_json(&sb, f->name);
		strbuf_add(&sb, ",\"description\":");
		strbuf_json(&sb, f->text);
		strbuf_add(&sb, ",\"category\":");
		strbuf_json(&sb, f->category);
		strbuf_add(&sb, ",\"input\":\"image\",\"output\":\"image\","
		    "\"parameters\":[");
		for (size_t j = 0; j < f->nparams; j++) {
			if (j > 0)
				strbuf_add(&sb, ",");
			describe_param(&sb, &f->params[j]);
		}
		strbuf_add(&sb, "]}");
	}
	strbuf_add(&sb, "]");
	if (sb.failed) {
		strbuf_free(&sb);
		return NULL;
	}
	return sb.str;
}

/** Create parameters with default values. */
errno_t ifx_params_create(const ifx_filter_t *filter, ifx_params_t **rparams)
{
	ifx_params_t *params = calloc(1, sizeof(ifx_params_t) +
	    filter->nparams * sizeof(ifx_value_t));

	if (params == NULL)
		return ENOMEM;
	atomic_store(&params->refs, 1);
	params->filter = filter;
	for (size_t i = 0; i < filter->nparams; i++) {
		const ifx_param_t *param = &filter->params[i];
		ifx_value_t *value = &params->values[i];

		if (param->list != NULL) {
			value->count = param->count;
			memcpy(value->list, param->list, param->count *
			    sizeof(double));
		} else if (param->type != ifx_picture) {
			value->count = 1;
			value->list[0] = param->def;
		}
	}
	*rparams = params;
	return EOK;
}

errno_t ifx_params_copy(const ifx_params_t *params, ifx_params_t **rcopy)
{
	size_t size = params->filter->nparams * sizeof(ifx_value_t);
	ifx_params_t *copy;
	errno_t rc = ifx_params_create(params->filter, &copy);

	if (rc != EOK)
		return rc;
	memcpy(copy->values, params->values, size);
	for (size_t i = 0; i < params->filter->nparams; i++) {
		if (copy->values[i].image != NULL)
			(void) ifx_image_ref(copy->values[i].image);
	}
	*rcopy = copy;
	return EOK;
}

ifx_params_t *ifx_params_ref(ifx_params_t *params)
{
	atomic_fetch_add(&params->refs, 1);
	return params;
}

void ifx_params_unref(ifx_params_t *params)
{
	if (params == NULL || atomic_fetch_sub(&params->refs, 1) > 1)
		return;
	for (size_t i = 0; i < params->filter->nparams; i++)
		ifx_image_unref(params->values[i].image);
	free(params);
}

const ifx_filter_t *ifx_params_filter(const ifx_params_t *params)
{
	return params->filter;
}

const ifx_value_t *ifx_params_get(const ifx_params_t *params, size_t index)
{
	return &params->values[index];
}

/** Set a parameter.
 *
 * It must not be called when the parameters are used by a picture or by a
 * pipeline, make a copy first.
 *
 * @param params Parameters
 * @param index Its position
 * @param list Values
 * @param count Their number
 * @return EOK on success, EINVAL if it is not a number of the right type or
 *         ERANGE if it is out of the range
 */
errno_t ifx_params_set(ifx_params_t *params, size_t index, const double *list,
    size_t count)
{
	const ifx_param_t *param = &params->filter->params[index];
	ifx_value_t *value = &params->values[index];
	double max = param->max;

	if (param->type == ifx_picture || count > ifx_max_list)
		return EINVAL;
	if (param->type == ifx_points) {
		bool corners = param->list == corner_points;

		if (count % 2 != 0 || count < 4 || (corners && count != 8))
			return EINVAL;
		for (size_t i = 2; i < count && !corners; i += 2) {
			if (list[i] <= list[i - 2])
				return EINVAL;
		}
	} else if (count != (param->list != NULL ? param->count : 1)) {
		return EINVAL;
	}
	if (param->type == ifx_choice) {
		max = 0;
		for (const char *c = param->choices; *c != '\0'; c++)
			max += *c == ',';
	}
	for (size_t i = 0; i < count; i++) {
		/* It is not true also for what is not a number */
		if (!(list[i] >= param->min && list[i] <= max))
			return ERANGE;
	}
	value->count = count;
	memcpy(value->list, list, count * sizeof(double));
	if (param->type != ifx_float && param->list == NULL)
		value->list[0] = floor(value->list[0] + 0.5);
	return EOK;
}

/** Set a parameter with choices by a name. */
errno_t ifx_params_set_choice(ifx_params_t *params, size_t index,
    const char *name)
{
	const ifx_param_t *param = &params->filter->params[index];
	char *copy, *next, *choice;
	double i = 0;

	if (param->type != ifx_choice)
		return EINVAL;
	copy = str_dup(param->choices);
	if (copy == NULL)
		return ENOMEM;
	next = copy;
	while ((choice = str_tok(next, ",", &next)) != NULL &&
	    str_cmp(choice, name) != 0)
		i++;
	free(copy);
	return choice != NULL ? ifx_params_set(params, index, &i, 1) : ERANGE;
}

/** Set a parameter which is another picture. */
errno_t ifx_params_set_image(ifx_params_t *params, size_t index,
    ifx_image_t *image)
{
	ifx_value_t *value = &params->values[index];

	if (params->filter->params[index].type != ifx_picture)
		return EINVAL;
	(void) ifx_image_ref(image);
	ifx_image_unref(value->image);
	value->image = image;
	return EOK;
}

/** Apply a filter with numbers as its first parameters. */
errno_t ifx_apply(ifx_image_t *image, const char *id, const double *values,
    size_t count, ifx_image_t **rimage)
{
	ifx_params_t *params;
	errno_t rc = ifx_params_create(ifx_filter_find(id), &params);

	if (rc != EOK)
		return rc;
	for (size_t i = 0; i < count && rc == EOK; i++)
		rc = ifx_params_set(params, i, &values[i], 1);
	if (rc == EOK)
		rc = ifx_image_apply(image, params, rimage);
	ifx_params_unref(params);
	return rc;
}

/** @}
 */
