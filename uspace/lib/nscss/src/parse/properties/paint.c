/*
 * This file is part of LibCSS.
 * Licensed under the MIT License,
 *		  http://www.opensource.org/licenses/mit-license.php
 * Copyright 2026 Manuele Conti
 */

#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "bytecode/bytecode.h"
#include "bytecode/opcodes.h"
#include "parse/properties/properties.h"
#include "parse/properties/utils.h"

/*
 * Shadows, corners and gradients are only needed for painting. They are kept
 * as short texts, where colors and units are already understood. The texts are
 * described in computed.h.
 */

/** A text which is being made */
struct text {
	char data[1024];
	size_t size;
	bool failed;
};

static void add(struct text *t, const char *format, ...)
{
	va_list args;
	int n;

	va_start(args, format);
	n = vsnprintf(t->data + t->size, sizeof(t->data) - t->size, format,
			args);
	va_end(args);
	if (n < 0 || t->size + n >= sizeof(t->data)) {
		t->failed = true;
	} else {
		t->size += n;
	}
}

/** Add a number with 2 decimal digits */
static void add_number(struct text *t, css_fixed value)
{
	int n = value < 0 ? -value : value;

	n = (int) (((int64_t) n * 100 + (1 << 9)) >> 10);
	add(t, "%s%d.%02d", value < 0 ? "-" : "", n / 100, n % 100);
}

/** Add a length with the letter of its unit, false if it is not possible */
static bool add_length(struct text *t, css_fixed value, uint32_t unit)
{
	char letter = 'p';

	switch (unit) {
	case UNIT_PX:
		break;
	case UNIT_EM:
		letter = 'e';
		break;
	case UNIT_REM:
		letter = 'r';
		break;
	case UNIT_PCT:
		letter = '%';
		break;
	case UNIT_PT:
		value = FDIV(FMUL(value, INTTOFIX(4)), INTTOFIX(3));
		break;
	case UNIT_IN:
		value = FMUL(value, INTTOFIX(96));
		break;
	case UNIT_CM:
		value = FMUL(value, FLTTOFIX(37.795));
		break;
	case UNIT_MM:
		value = FMUL(value, FLTTOFIX(3.7795));
		break;
	default:
		return false;
	}
	add_number(t, value);
	add(t, "%c", letter);

	return true;
}

/* Is the token this word? */
bool css__ident_is(const css_token *token, const char *word)
{
	return token != NULL && token->type == CSS_TOKEN_IDENT &&
			lwc_string_length(token->idata) == strlen(word) &&
			strncasecmp(lwc_string_data(token->idata), word,
			strlen(word)) == 0;
}

/** Read a color and add it, the position stays if it is not a color */
static bool add_color(css_language *c, const parserutils_vector *vector,
		int32_t *ctx, struct text *t)
{
	const css_token *token = parserutils_vector_peek(vector, *ctx);
	int32_t pos = *ctx;
	uint16_t value;
	uint32_t color;

	/* Numbers could be taken for colors by the quirks mode */
	if (token == NULL || (token->type != CSS_TOKEN_IDENT &&
			token->type != CSS_TOKEN_HASH &&
			token->type != CSS_TOKEN_FUNCTION) ||
			css__parse_colour_specifier(c, vector, &pos, &value,
			&color) != CSS_OK || pos <= *ctx) {
		return false;
	}
	*ctx = pos;
	if (value == COLOR_CURRENT_COLOR) {
		add(t, "x");
	} else {
		add(t, "%08x", value == COLOR_TRANSPARENT ? 0 :
				(unsigned int) color);
	}

	return true;
}

/** Add a property with the text, or none if it is empty */
static css_error finish(css_language *c, css_style *result, uint32_t prop,
		const struct text *t)
{
	lwc_string *string;
	uint32_t number;
	css_error error;

	if (t->failed) {
		return CSS_INVALID;
	}
	if (t->size == 0) {
		return css__stylesheet_style_appendOPV(result, prop, 0,
				PAINT_NONE);
	}
	if (lwc_intern_string(t->data, t->size, &string) != lwc_error_ok) {
		return CSS_NOMEM;
	}
	error = css__stylesheet_string_add(c->sheet, string, &number);
	if (error == CSS_OK) {
		error = css__stylesheet_style_appendOPV(result, prop, 0,
				PAINT_TEXT);
	}
	if (error == CSS_OK) {
		error = css__stylesheet_style_append(result, number);
	}

	return error;
}

/** Handle inherit and the like, true if it is one of them */
static bool parse_flag(css_language *c, const parserutils_vector *vector,
		int32_t *ctx, css_style *result, const uint32_t *props,
		int count, css_error *error)
{
	enum flag_value flag_value = get_css_flag_value(c,
			parserutils_vector_peek(vector, *ctx));

	*error = CSS_OK;
	if (flag_value == FLAG_VALUE__NONE) {
		return false;
	}
	parserutils_vector_iterate(vector, ctx);
	for (int i = 0; i < count && *error == CSS_OK; i++) {
		*error = css_stylesheet_style_flag_value(result, flag_value,
				props[i]);
	}

	return true;
}

/** Read one shadow: a color, lengths and inset in any order */
static bool parse_shadow(css_language *c, const parserutils_vector *vector,
		int32_t *ctx, struct text *t)
{
	struct text lengths = { .size = 0 };
	struct text color = { .size = 0 };
	const css_token *token;
	bool inset = false;
	int count = 0;

	while (true) {
		consumeWhitespace(vector, ctx);
		token = parserutils_vector_peek(vector, *ctx);
		if (token == NULL || tokenIsChar(token, ',') ||
				tokenIsChar(token, '!')) {
			break;
		}
		if (css__ident_is(token, "inset")) {
			inset = true;
			parserutils_vector_iterate(vector, ctx);
		} else if (color.size != 0 ||
				!add_color(c, vector, ctx, &color)) {
			css_fixed value;
			uint32_t unit;

			if (count == 4 || css__parse_unit_specifier(c, vector,
					ctx, UNIT_PX, &value, &unit) !=
					CSS_OK) {
				return false;
			}
			add(&lengths, " ");
			if (!add_length(&lengths, value, unit)) {
				return false;
			}
			count++;
		}
	}
	if (count < 2) {
		return false;
	}
	for (; count < 4; count++) {
		add(&lengths, " 0p");
	}
	add(t, "%s%s %s%s", t->size > 0 ? ";" : "", inset ? "i" : "o",
			color.size > 0 ? color.data : "x", lengths.data);

	return true;
}

/**
 * Parse box-shadow
 */
css_error css__parse_box_shadow(css_language *c,
		const parserutils_vector *vector, int32_t *ctx,
		css_style *result)
{
	static const uint32_t prop = CSS_PROP_BOX_SHADOW;
	const css_token *token = parserutils_vector_peek(vector, *ctx);
	struct text t = { .size = 0 };
	int32_t orig_ctx = *ctx;
	css_error error;

	if (token == NULL) {
		return CSS_INVALID;
	}
	if (parse_flag(c, vector, ctx, result, &prop, 1, &error)) {
		return error;
	}
	if (css__ident_is(token, "none")) {
		parserutils_vector_iterate(vector, ctx);
		return finish(c, result, prop, &t);
	}
	while (true) {
		if (!parse_shadow(c, vector, ctx, &t)) {
			*ctx = orig_ctx;
			return CSS_INVALID;
		}
		token = parserutils_vector_peek(vector, *ctx);
		if (token == NULL || !tokenIsChar(token, ',')) {
			break;
		}
		parserutils_vector_iterate(vector, ctx);
	}
	error = finish(c, result, prop, &t);
	if (error != CSS_OK) {
		*ctx = orig_ctx;
	}

	return error;
}

/** Read 2 or 4 radii, missing ones are filled in. False if there are none */
static bool parse_radii(css_language *c, const parserutils_vector *vector,
		int32_t *ctx, int most, css_fixed *value, uint32_t *unit)
{
	int count = 0;

	while (count < most) {
		consumeWhitespace(vector, ctx);
		if (css__parse_unit_specifier(c, vector, ctx, UNIT_PX,
				&value[count], &unit[count]) != CSS_OK) {
			break;
		}
		if (value[count] < 0) {
			return false;
		}
		count++;
	}
	if (count == 0) {
		return false;
	}
	for (int i = count; i < most; i++) {
		/* 1 is as 0, 2 is as 0 and 3 is as 1 */
		int from = i == 3 ? 1 : 0;

		value[i] = value[from];
		unit[i] = unit[from];
	}

	return true;
}

static css_error add_corner(css_language *c, css_style *result, uint32_t prop,
		css_fixed x, uint32_t xunit, css_fixed y, uint32_t yunit)
{
	struct text t = { .size = 0 };

	if (x != 0 && y != 0) {
		if (!add_length(&t, x, xunit)) {
			return CSS_INVALID;
		}
		add(&t, " ");
		if (!add_length(&t, y, yunit)) {
			return CSS_INVALID;
		}
	}

	return finish(c, result, prop, &t);
}

/**
 * Parse border-radius
 */
css_error css__parse_border_radius(css_language *c,
		const parserutils_vector *vector, int32_t *ctx,
		css_style *result)
{
	static const uint32_t corners[4] = {
		CSS_PROP_BORDER_TOP_LEFT_RADIUS,
		CSS_PROP_BORDER_TOP_RIGHT_RADIUS,
		CSS_PROP_BORDER_BOTTOM_RIGHT_RADIUS,
		CSS_PROP_BORDER_BOTTOM_LEFT_RADIUS
	};
	const css_token *token = parserutils_vector_peek(vector, *ctx);
	int32_t orig_ctx = *ctx;
	css_error error;
	css_fixed x[4], y[4];
	uint32_t xunit[4], yunit[4];

	if (token == NULL) {
		return CSS_INVALID;
	}
	if (parse_flag(c, vector, ctx, result, corners, 4, &error)) {
		return error;
	}
	if (!parse_radii(c, vector, ctx, 4, x, xunit)) {
		*ctx = orig_ctx;
		return CSS_INVALID;
	}
	memcpy(y, x, sizeof(y));
	memcpy(yunit, xunit, sizeof(yunit));
	consumeWhitespace(vector, ctx);
	token = parserutils_vector_peek(vector, *ctx);
	if (token != NULL && tokenIsChar(token, '/')) {
		parserutils_vector_iterate(vector, ctx);
		if (!parse_radii(c, vector, ctx, 4, y, yunit)) {
			*ctx = orig_ctx;
			return CSS_INVALID;
		}
	}
	for (int i = 0; i < 4 && error == CSS_OK; i++) {
		error = add_corner(c, result, corners[i], x[i], xunit[i], y[i],
				yunit[i]);
	}
	if (error != CSS_OK) {
		*ctx = orig_ctx;
	}

	return error;
}

static css_error parse_corner(css_language *c,
		const parserutils_vector *vector, int32_t *ctx,
		css_style *result, uint32_t prop)
{
	int32_t orig_ctx = *ctx;
	css_error error;
	css_fixed value[2];
	uint32_t unit[2];

	if (parserutils_vector_peek(vector, *ctx) == NULL) {
		return CSS_INVALID;
	}
	if (parse_flag(c, vector, ctx, result, &prop, 1, &error)) {
		return error;
	}
	error = parse_radii(c, vector, ctx, 2, value, unit) ?
			add_corner(c, result, prop, value[0], unit[0],
			value[1], unit[1]) : CSS_INVALID;
	if (error != CSS_OK) {
		*ctx = orig_ctx;
	}

	return error;
}

/** Parse the radius of one corner */
#define CORNER(name, prop)						\
css_error css__parse_##name(css_language *c,				\
		const parserutils_vector *vector, int32_t *ctx,		\
		css_style *result)					\
{									\
	return parse_corner(c, vector, ctx, result, prop);		\
}

CORNER(border_top_left_radius, CSS_PROP_BORDER_TOP_LEFT_RADIUS)
CORNER(border_top_right_radius, CSS_PROP_BORDER_TOP_RIGHT_RADIUS)
CORNER(border_bottom_right_radius, CSS_PROP_BORDER_BOTTOM_RIGHT_RADIUS)
CORNER(border_bottom_left_radius, CSS_PROP_BORDER_BOTTOM_LEFT_RADIUS)

/** Move behind the bracket which closes a function */
static void skip_function(const parserutils_vector *vector, int32_t *ctx)
{
	const css_token *token;
	int depth = 1;

	while (depth > 0 && (token = parserutils_vector_iterate(vector,
			ctx)) != NULL) {
		if (token->type == CSS_TOKEN_FUNCTION ||
				tokenIsChar(token, '(')) {
			depth++;
		} else if (tokenIsChar(token, ')')) {
			depth--;
		}
	}
}

/** Is it the end of an argument? */
static bool argument_ends(const css_token *token)
{
	return token == NULL || tokenIsChar(token, ',') ||
			tokenIsChar(token, ')');
}

/** Read a position like "20% top" to 2 lengths */
static void parse_center(css_language *c, const parserutils_vector *vector,
		int32_t *ctx, css_fixed *value, uint32_t *unit)
{
	int axis = 0;

	while (true) {
		const css_token *token;
		css_fixed v;
		uint32_t u;

		consumeWhitespace(vector, ctx);
		token = parserutils_vector_peek(vector, *ctx);
		if (argument_ends(token)) {
			break;
		}
		if (token->type == CSS_TOKEN_IDENT) {
			int y = css__ident_is(token, "top") ||
					css__ident_is(token, "bottom") ? 1 : 0;
			bool end = css__ident_is(token, "right") ||
					css__ident_is(token, "bottom");

			if (!css__ident_is(token, "center")) {
				value[y] = end ? INTTOFIX(100) : 0;
				unit[y] = UNIT_PCT;
			}
			parserutils_vector_iterate(vector, ctx);
			axis++;
		} else if (css__parse_unit_specifier(c, vector, ctx, UNIT_PX,
				&v, &u) == CSS_OK) {
			if (axis < 2) {
				value[axis] = v;
				unit[axis] = u;
			}
			axis++;
		} else {
			parserutils_vector_iterate(vector, ctx);
		}
	}
}

/** Read the first argument of a radial gradient, its size is ignored */
static bool parse_radial(css_language *c, const parserutils_vector *vector,
		int32_t *ctx, struct text *t)
{
	css_fixed value[2] = { INTTOFIX(50), INTTOFIX(50) };
	uint32_t unit[2] = { UNIT_PCT, UNIT_PCT };
	struct text ignored = { .size = 0 };
	const css_token *token;
	int32_t pos = *ctx;
	bool circle = false;
	bool shape = !add_color(c, vector, &pos, &ignored);

	while (shape) {
		consumeWhitespace(vector, ctx);
		token = parserutils_vector_peek(vector, *ctx);
		if (argument_ends(token)) {
			break;
		}
		circle = circle || css__ident_is(token, "circle");
		pos = css__ident_is(token, "at");
		parserutils_vector_iterate(vector, ctx);
		if (pos != 0) {
			parse_center(c, vector, ctx, value, unit);
		}
	}
	add(t, "r %d ", circle ? 1 : 0);
	if (!add_length(t, value[0], unit[0])) {
		return false;
	}
	add(t, " ");
	if (!add_length(t, value[1], unit[1])) {
		return false;
	}
	if (shape) {
		token = parserutils_vector_iterate(vector, ctx);
		return token != NULL && tokenIsChar(token, ',');
	}

	return true;
}

/** Read the direction of a linear gradient */
static bool parse_direction(css_language *c, const parserutils_vector *vector,
		int32_t *ctx, struct text *t)
{
	const css_token *token = parserutils_vector_peek(vector, *ctx);
	css_fixed value;
	uint32_t unit;

	if (token == NULL) {
		return false;
	}
	if (css__ident_is(token, "to")) {
		int x = 0, y = 0;

		parserutils_vector_iterate(vector, ctx);
		while (true) {
			consumeWhitespace(vector, ctx);
			token = parserutils_vector_peek(vector, *ctx);
			if (argument_ends(token)) {
				break;
			}
			x += css__ident_is(token, "right") - css__ident_is(token, "left");
			y += css__ident_is(token, "bottom") - css__ident_is(token, "top");
			parserutils_vector_iterate(vector, ctx);
		}
		if (x != 0 && y != 0) {
			add(t, "t %d %d", x, y);
		} else {
			add(t, "l %d", x > 0 ? 90 : x < 0 ? 270 : y < 0 ? 0 :
					180);
		}
	} else if (token->type == CSS_TOKEN_DIMENSION &&
			css__parse_unit_specifier(c, vector, ctx, UNIT_DEG,
			&value, &unit) == CSS_OK &&
			(unit & UNIT_ANGLE) != 0) {
		if (unit == UNIT_RAD) {
			value = FMUL(value, FLTTOFIX(57.2958));
		} else if (unit == UNIT_GRAD) {
			value = FMUL(value, FLTTOFIX(0.9));
		} else if (unit == UNIT_TURN) {
			value = FMUL(value, INTTOFIX(360));
		}
		add(t, "l ");
		add_number(t, value);
	} else {
		add(t, "l 180");
		return true;
	}

	consumeWhitespace(vector, ctx);
	token = parserutils_vector_iterate(vector, ctx);

	return token != NULL && tokenIsChar(token, ',');
}

/** Read colors of a gradient up to its closing bracket */
static bool parse_stops(css_language *c, const parserutils_vector *vector,
		int32_t *ctx, struct text *t)
{
	while (true) {
		struct text color = { .size = 0 };
		const css_token *token;
		css_fixed value;
		uint32_t unit;
		bool placed = false;

		consumeWhitespace(vector, ctx);
		if (add_color(c, vector, ctx, &color)) {
			while (true) {
				consumeWhitespace(vector, ctx);
				token = parserutils_vector_peek(vector, *ctx);
				if (argument_ends(token)) {
					break;
				}
				if (css__parse_unit_specifier(c, vector, ctx,
						UNIT_PX, &value, &unit) !=
						CSS_OK) {
					return false;
				}
				add(t, ";%s ", color.data);
				if (!add_length(t, value, unit)) {
					return false;
				}
				placed = true;
			}
			if (!placed) {
				add(t, ";%s -", color.data);
			}
		} else if (css__parse_unit_specifier(c, vector, ctx, UNIT_PX,
				&value, &unit) != CSS_OK) {
			/* Hints where the middle of a change is are ignored */
			return false;
		}
		consumeWhitespace(vector, ctx);
		token = parserutils_vector_iterate(vector, ctx);
		if (token == NULL || !argument_ends(token)) {
			return false;
		}
		if (tokenIsChar(token, ')')) {
			return true;
		}
	}
}

/** Read one gradient behind the name of its function */
static void parse_gradient(css_language *c, const parserutils_vector *vector,
		int32_t ctx, const char *name, size_t size, struct text *layer)
{
	bool ok = false;

	/* It can start by "repeating-", which is ignored, but not by "conic" */
	consumeWhitespace(vector, &ctx);
	if (size >= 15 && strncasecmp(name + size - 15, "linear", 6) == 0) {
		ok = parse_direction(c, vector, &ctx, layer);
	} else if (size >= 15 && strncasecmp(name + size - 15, "radial", 6) ==
			0) {
		ok = parse_radial(c, vector, &ctx, layer);
	}
	if (!ok || !parse_stops(c, vector, &ctx, layer)) {
		layer->size = 0;
	}
}

/** Place and size of one layer of a background */
struct place {
	struct text position[2];
	struct text size[2];
	int positions;
	int sizes;
	bool after_slash;
	bool once;
};

/** Add a length or a sum of lengths in calc()
 *
 * \return false if it is something else, nothing is read then
 */
static bool add_sum(css_language *c, const parserutils_vector *vector,
		int32_t *ctx, struct text *t)
{
	const css_token *token = parserutils_vector_peek(vector, *ctx);
	int32_t pos = *ctx;
	struct text sum = { .size = 0 };
	css_fixed value;
	uint32_t unit;
	bool minus = false;

	if (token == NULL) {
		return false;
	}
	if (!css__is_calc(token)) {
		if (css__parse_unit_specifier(c, vector, &pos, UNIT_PX,
				&value, &unit) != CSS_OK ||
				!add_length(&sum, value, unit)) {
			return false;
		}
		*ctx = pos;
		add(t, "%s", sum.data);
		return true;
	}

	parserutils_vector_iterate(vector, &pos);
	while (true) {
		consumeWhitespace(vector, &pos);
		if (css__parse_unit_specifier(c, vector, &pos, UNIT_PX,
				&value, &unit) != CSS_OK) {
			return false;
		}
		if (sum.size > 0) {
			add(&sum, "&");
		}
		if (!add_length(&sum, minus ? -value : value, unit)) {
			return false;
		}
		consumeWhitespace(vector, &pos);
		token = parserutils_vector_iterate(vector, &pos);
		if (token != NULL && tokenIsChar(token, ')')) {
			break;
		}
		if (token == NULL || (!tokenIsChar(token, '+') &&
				!tokenIsChar(token, '-'))) {
			return false;
		}
		minus = tokenIsChar(token, '-');
	}
	*ctx = pos;
	add(t, "%s", sum.data);

	return true;
}

/** Read a part of the place of a layer, false if it is something else */
static bool parse_layer_place(css_language *c,
		const parserutils_vector *vector, int32_t *ctx, struct place *place)
{
	const css_token *token = parserutils_vector_peek(vector, *ctx);
	struct text length = { .size = 0 };

	if (tokenIsChar(token, '/')) {
		place->after_slash = true;
		parserutils_vector_iterate(vector, ctx);
		return true;
	}
	if (css__ident_is(token, "no-repeat")) {
		place->once = true;
	} else if (css__ident_is(token, "auto") && place->sizes < 2) {
		place->sizes++;
	} else if (css__ident_is(token, "left") ||
			css__ident_is(token, "right")) {
		place->position[0].size = 0;
		add(&place->position[0], "%d%%",
				css__ident_is(token, "right") ? 100 : 0);
		place->positions = 1;
	} else if (css__ident_is(token, "top") ||
			css__ident_is(token, "bottom")) {
		place->position[1].size = 0;
		add(&place->position[1], "%d%%",
				css__ident_is(token, "bottom") ? 100 : 0);
	} else if (css__ident_is(token, "center")) {
		place->positions++;
	} else if (add_sum(c, vector, ctx, &length)) {
		struct text *t = place->after_slash ? place->size :
				place->position;
		int *count = place->after_slash ? &place->sizes :
				&place->positions;

		if (*count < 2) {
			t[*count].size = 0;
			add(&t[(*count)++], "%s", length.data);
		}
		return true;
	} else {
		return false;
	}
	parserutils_vector_iterate(vector, ctx);

	return true;
}

/** Add what was read by parse_layer_place() to a layer */
static void add_layer_place(const struct place *place, struct text *t)
{
	if (place->sizes == 0) {
		return;
	}
	add(t, "@%s", place->once ? "1" : "0");
	for (int i = 0; i < 2; i++) {
		/* What is not given is in the middle, if the other one is */
		add(t, " %s", place->position[i].size > 0 ?
				place->position[i].data :
				place->positions > 0 ? "50%" : "0%");
	}
	for (int i = 0; i < 2; i++) {
		add(t, " %s", place->size[i].size > 0 ?
				place->size[i].data : "-");
	}
}

/**
 * Read a background with gradients.
 *
 *
 * \param c            Parsing context
 * \param vector       Vector of tokens to process
 * \param ctx          Position, moved behind the background
 * \param image        Style for the property background-image
 * \param color_value  Kind of the color under gradients
 * \param color        The color
 * \return false if there is no gradient, or there is a picture too
 */
bool css__parse_gradients(css_language *c, const parserutils_vector *vector,
		int32_t *ctx, css_style *image, uint16_t *color_value,
		uint32_t *color)
{
	static const char start[] = "gradient:";
	struct text all = { .size = 0 };
	struct text layer = { .size = 0 };
	lwc_string *string;
	uint32_t number;
	int32_t pos = *ctx;
	bool found = false;
	struct place place = { .positions = 0 };

	*color_value = BACKGROUND_COLOR_TRANSPARENT;
	*color = 0;
	add(&all, "%s", start);
	while (true) {
		const css_token *token;
		int32_t after;
		uint16_t value;
		uint32_t v;

		consumeWhitespace(vector, &pos);
		token = parserutils_vector_peek(vector, pos);
		if (token == NULL || tokenIsChar(token, ',') ||
				tokenIsChar(token, '!') ||
				tokenIsChar(token, ';')) {
			if (layer.size > 0 && !layer.failed) {
				add_layer_place(&place, &layer);
			}
			if (layer.size > 0 && !layer.failed) {
				add(&all, "%s%s", all.size >= sizeof(start) ?
						"|" : "", layer.data);
			}
			layer.size = 0;
			layer.failed = false;
			place = (struct place) { .positions = 0 };
			if (token == NULL || !tokenIsChar(token, ',')) {
				break;
			}
			parserutils_vector_iterate(vector, &pos);
			continue;
		}
		if (token->type == CSS_TOKEN_URI) {
			return false;
		}
		if (token->type == CSS_TOKEN_FUNCTION) {
			const char *name = lwc_string_data(token->idata);
			size_t size = lwc_string_length(token->idata);

			if (size >= 8 && strncasecmp(name + size - 8,
					"gradient", 8) == 0) {
				found = true;
				parserutils_vector_iterate(vector, &pos);
				parse_gradient(c, vector, pos, name, size,
						&layer);
				skip_function(vector, &pos);
				continue;
			}
		}
		if (parse_layer_place(c, vector, &pos, &place)) {
			continue;
		}
		after = pos;
		if ((token->type == CSS_TOKEN_IDENT ||
				token->type == CSS_TOKEN_HASH ||
				token->type == CSS_TOKEN_FUNCTION) &&
				css__parse_colour_specifier(c, vector, &after,
				&value, &v) == CSS_OK && after > pos) {
			if (value == COLOR_SET) {
				*color_value = BACKGROUND_COLOR_SET;
				*color = v;
			}
			pos = after;
			continue;
		}
		parserutils_vector_iterate(vector, &pos);
	}
	if (!found) {
		return false;
	}

	if (all.failed || all.size < sizeof(start)) {
		if (css__stylesheet_style_appendOPV(image,
				CSS_PROP_BACKGROUND_IMAGE, 0,
				BACKGROUND_IMAGE_NONE) != CSS_OK) {
			return false;
		}
	} else if (lwc_intern_string(all.data, all.size, &string) !=
			lwc_error_ok || css__stylesheet_string_add(c->sheet,
			string, &number) != CSS_OK ||
			css__stylesheet_style_appendOPV(image,
			CSS_PROP_BACKGROUND_IMAGE, 0,
			BACKGROUND_IMAGE_URI) != CSS_OK ||
			css__stylesheet_style_append(image, number) != CSS_OK) {
		return false;
	}
	*ctx = pos;

	return true;
}

/**
 * Parse background-image, which can be also a gradient
 */
css_error css__parse_background_image_or_gradient(css_language *c,
		const parserutils_vector *vector, int32_t *ctx,
		css_style *result)
{
	uint16_t value;
	uint32_t color;

	if (css__parse_gradients(c, vector, ctx, result, &value, &color)) {
		return CSS_OK;
	}

	return css__parse_background_image(c, vector, ctx, result);
}

/** Add a value of fr, false if the token is something else */
static bool add_fraction(const css_token *token, struct text *t)
{
	size_t consumed = 0;
	css_fixed value;

	if (token == NULL || token->type != CSS_TOKEN_DIMENSION) {
		return false;
	}
	value = css__number_from_lwc_string(token->idata, false, &consumed);
	if (lwc_string_length(token->idata) != consumed + 2 ||
			strncasecmp(lwc_string_data(token->idata) + consumed,
			"fr", 2) != 0) {
		return false;
	}
	add_number(t, value);
	add(t, "f");

	return true;
}

static bool is_function(const css_token *token, const char *name)
{
	return token != NULL && token->type == CSS_TOKEN_FUNCTION &&
			lwc_string_length(token->idata) == strlen(name) &&
			strncasecmp(lwc_string_data(token->idata), name,
			strlen(name)) == 0;
}

/** Read the size of a track */
static bool parse_size(css_language *c, const parserutils_vector *vector,
		int32_t *ctx, struct text *t)
{
	const css_token *token;
	css_fixed value;
	uint32_t unit;

	consumeWhitespace(vector, ctx);
	token = parserutils_vector_peek(vector, *ctx);
	if (token == NULL) {
		return false;
	}
	if (token->type == CSS_TOKEN_IDENT) {
		add(t, "%s", css__ident_is(token, "min-content") ? "m" :
				css__ident_is(token, "max-content") ? "M" :
				"a");
		parserutils_vector_iterate(vector, ctx);
		return true;
	}
	if (add_fraction(token, t)) {
		parserutils_vector_iterate(vector, ctx);
		return true;
	}
	if (is_function(token, "min")) {
		/* It is usually min(100%, 200px), tracks are never larger
		 * than the grid */
		parserutils_vector_iterate(vector, ctx);
		while (true) {
			consumeWhitespace(vector, ctx);
			if (css__parse_unit_specifier(c, vector, ctx, UNIT_PX,
					&value, &unit) != CSS_OK) {
				return false;
			}
			if (unit != UNIT_PCT || value != INTTOFIX(100)) {
				if (!add_length(t, value, unit)) {
					return false;
				}
				break;
			}
			consumeWhitespace(vector, ctx);
			token = parserutils_vector_iterate(vector, ctx);
			if (token == NULL || !tokenIsChar(token, ',')) {
				return false;
			}
		}
		skip_function(vector, ctx);
		return true;
	}

	return css__parse_unit_specifier(c, vector, ctx, UNIT_PX, &value,
			&unit) == CSS_OK && add_length(t, value, unit);
}

/** Read tracks up to the end or to a closing bracket */
static bool parse_tracks(css_language *c, const parserutils_vector *vector,
		int32_t *ctx, struct text *t, bool inside)
{
	while (true) {
		const css_token *token;
		struct text size = { .size = 0 };

		consumeWhitespace(vector, ctx);
		token = parserutils_vector_peek(vector, *ctx);
		if (token == NULL || tokenIsChar(token, '!') ||
				tokenIsChar(token, ')') ||
				tokenIsChar(token, '/')) {
			return inside == (token != NULL &&
					tokenIsChar(token, ')'));
		}
		if (tokenIsChar(token, '[')) {
			/* Names of lines are ignored */
			while (token != NULL && !tokenIsChar(token, ']')) {
				token = parserutils_vector_iterate(vector,
						ctx);
			}
			continue;
		}
		if (is_function(token, "repeat")) {
			struct text part = { .size = 0 };
			css_fixed count = 0;
			char mode = '\0';

			parserutils_vector_iterate(vector, ctx);
			consumeWhitespace(vector, ctx);
			token = parserutils_vector_iterate(vector, ctx);
			if (css__ident_is(token, "auto-fill")) {
				mode = 'F';
			} else if (css__ident_is(token, "auto-fit")) {
				mode = 'f';
			} else if (token != NULL &&
					token->type == CSS_TOKEN_NUMBER) {
				size_t consumed;

				count = css__number_from_lwc_string(
						token->idata, true, &consumed);
			} else {
				return false;
			}
			consumeWhitespace(vector, ctx);
			token = parserutils_vector_iterate(vector, ctx);
			if (token == NULL || !tokenIsChar(token, ',') ||
					!parse_tracks(c, vector, ctx, &part,
					true)) {
				return false;
			}
			parserutils_vector_iterate(vector, ctx);
			if (mode != '\0') {
				add(t, "%c %s. ", mode, part.data);
			}
			for (int i = 0; i < FIXTOINT(count) && i < 64; i++) {
				add(t, "%s", part.data);
			}
			continue;
		}
		if (is_function(token, "minmax")) {
			parserutils_vector_iterate(vector, ctx);
			if (!parse_size(c, vector, ctx, t)) {
				return false;
			}
			consumeWhitespace(vector, ctx);
			token = parserutils_vector_iterate(vector, ctx);
			if (token == NULL || !tokenIsChar(token, ',')) {
				return false;
			}
			add(t, "/");
			if (!parse_size(c, vector, ctx, t)) {
				return false;
			}
			add(t, " ");
			skip_function(vector, ctx);
			continue;
		}
		if (is_function(token, "fit-content")) {
			parserutils_vector_iterate(vector, ctx);
			skip_function(vector, ctx);
			add(t, "a/a ");
			continue;
		}
		if (!parse_size(c, vector, ctx, &size)) {
			return false;
		}
		add(t, "%s/%s ", size.data[size.size - 1] == 'f' ? "a" :
				size.data, size.data);
	}
}

static css_error parse_template(css_language *c,
		const parserutils_vector *vector, int32_t *ctx,
		css_style *result, uint32_t prop)
{
	const css_token *token = parserutils_vector_peek(vector, *ctx);
	struct text t = { .size = 0 };
	int32_t orig_ctx = *ctx;
	css_error error;

	if (token == NULL) {
		return CSS_INVALID;
	}
	if (parse_flag(c, vector, ctx, result, &prop, 1, &error)) {
		return error;
	}
	if (css__ident_is(token, "none")) {
		parserutils_vector_iterate(vector, ctx);
	} else if (!parse_tracks(c, vector, ctx, &t, false)) {
		*ctx = orig_ctx;
		return CSS_INVALID;
	}

	return finish(c, result, prop, &t);
}

/** Read one line of a position */
static bool parse_line(const parserutils_vector *vector, int32_t *ctx,
		struct text *t)
{
	const css_token *token;
	bool span = false;

	consumeWhitespace(vector, ctx);
	token = parserutils_vector_iterate(vector, ctx);
	if (css__ident_is(token, "span")) {
		span = true;
		consumeWhitespace(vector, ctx);
		token = parserutils_vector_iterate(vector, ctx);
	}
	if (token != NULL && token->type == CSS_TOKEN_NUMBER) {
		size_t consumed;

		add(t, "%s%d", span ? "s" : "", FIXTOINT(
				css__number_from_lwc_string(token->idata, true,
				&consumed)));
		return true;
	}
	add(t, "a");

	/* Names of lines are not known */
	return !span && token != NULL && token->type == CSS_TOKEN_IDENT;
}

static css_error parse_position(css_language *c,
		const parserutils_vector *vector, int32_t *ctx,
		css_style *result, uint32_t prop)
{
	struct text start = { .size = 0 };
	struct text end = { .size = 0 };
	const css_token *token;
	int32_t orig_ctx = *ctx;
	css_error error;

	if (parserutils_vector_peek(vector, *ctx) == NULL) {
		return CSS_INVALID;
	}
	if (parse_flag(c, vector, ctx, result, &prop, 1, &error)) {
		return error;
	}
	if (!parse_line(vector, ctx, &start)) {
		*ctx = orig_ctx;
		return CSS_INVALID;
	}
	consumeWhitespace(vector, ctx);
	token = parserutils_vector_peek(vector, *ctx);
	if (token != NULL && tokenIsChar(token, '/')) {
		parserutils_vector_iterate(vector, ctx);
		if (!parse_line(vector, ctx, &end)) {
			*ctx = orig_ctx;
			return CSS_INVALID;
		}
	} else {
		add(&end, "a");
	}
	add(&start, " %s", end.data);

	return finish(c, result, prop, &start);
}

/** Get a letter for a value of justify, 0 if it is not known */
static char justify_letter(const css_token *token)
{
	if (css__ident_is(token, "center")) {
		return 'c';
	}
	if (css__ident_is(token, "start") || css__ident_is(token, "left") ||
			css__ident_is(token, "flex-start") ||
			css__ident_is(token, "self-start") ||
			css__ident_is(token, "baseline")) {
		return 's';
	}
	if (css__ident_is(token, "end") || css__ident_is(token, "right") ||
			css__ident_is(token, "flex-end") ||
			css__ident_is(token, "self-end")) {
		return 'e';
	}
	if (css__ident_is(token, "stretch") || css__ident_is(token, "normal") ||
			css__ident_is(token, "auto") ||
			css__ident_is(token, "space-between") ||
			css__ident_is(token, "space-around") ||
			css__ident_is(token, "space-evenly")) {
		return 't';
	}

	return '\0';
}

/** Add justify, a text is not needed for the initial value */
static css_error add_justify(css_language *c, css_style *result, uint32_t prop,
		char letter)
{
	struct text t = { .size = 0 };

	/* A stretched item can be in a grid with others in the center */
	if (letter != 't' || prop == CSS_PROP_JUSTIFY_SELF) {
		add(&t, "%c", letter);
	}

	return finish(c, result, prop, &t);
}

static css_error parse_justify(css_language *c,
		const parserutils_vector *vector, int32_t *ctx,
		css_style *result, uint32_t prop)
{
	const css_token *token = parserutils_vector_peek(vector, *ctx);
	css_error error;

	if (token == NULL) {
		return CSS_INVALID;
	}
	if (parse_flag(c, vector, ctx, result, &prop, 1, &error)) {
		return error;
	}
	if (justify_letter(token) == '\0') {
		return CSS_INVALID;
	}
	parserutils_vector_iterate(vector, ctx);
	if (prop == CSS_PROP_JUSTIFY_SELF && css__ident_is(token, "auto")) {
		return css__stylesheet_style_appendOPV(result, prop, 0,
				PAINT_NONE);
	}

	return add_justify(c, result, prop, justify_letter(token));
}

typedef css_error (*parse_fn)(css_language *, const parserutils_vector *,
		int32_t *, css_style *);

/** Parse a value for align followed by one for justify, or one for both */
static css_error parse_place(css_language *c,
		const parserutils_vector *vector, int32_t *ctx,
		css_style *result, parse_fn align, parse_fn justify)
{
	int32_t orig_ctx = *ctx;
	int32_t second;
	css_error error = align(c, vector, ctx, result);

	if (error != CSS_OK) {
		return error;
	}
	consumeWhitespace(vector, ctx);
	second = *ctx;
	if (justify(c, vector, ctx, result) == CSS_OK) {
		return CSS_OK;
	}
	/* The same value again */
	*ctx = orig_ctx;
	error = justify(c, vector, ctx, result);
	*ctx = second;

	return error == CSS_NOMEM ? error : CSS_OK;
}

/**
 * Parse object-fit
 */
css_error css__parse_object_fit(css_language *c,
		const parserutils_vector *vector, int32_t *ctx,
		css_style *result)
{
	static const char *const words[] = {
		"contain", "cover", "none", "scale-down"
	};
	static const uint32_t prop = CSS_PROP_OBJECT_FIT;
	const css_token *token = parserutils_vector_peek(vector, *ctx);
	struct text t = { .size = 0 };
	css_error error;

	if (token == NULL) {
		return CSS_INVALID;
	}
	if (parse_flag(c, vector, ctx, result, &prop, 1, &error)) {
		return error;
	}
	for (size_t i = 0; i < sizeof(words) / sizeof(words[0]); i++) {
		if (css__ident_is(token, words[i])) {
			add(&t, "%s", words[i]);
		}
	}
	if (t.size == 0 && !css__ident_is(token, "fill")) {
		return CSS_INVALID;
	}
	parserutils_vector_iterate(vector, ctx);

	return finish(c, result, prop, &t);
}

/** Define a function which parses a property by another one */
#define PARSE(name, call)						\
css_error css__parse_##name(css_language *c,				\
		const parserutils_vector *vector, int32_t *ctx,		\
		css_style *result)					\
{									\
	return call;							\
}

PARSE(grid_template_columns, parse_template(c, vector, ctx, result,
		CSS_PROP_GRID_TEMPLATE_COLUMNS))
PARSE(grid_template_rows, parse_template(c, vector, ctx, result,
		CSS_PROP_GRID_TEMPLATE_ROWS))
PARSE(grid_column, parse_position(c, vector, ctx, result,
		CSS_PROP_GRID_COLUMN))
PARSE(grid_row, parse_position(c, vector, ctx, result, CSS_PROP_GRID_ROW))
PARSE(justify_items, parse_justify(c, vector, ctx, result,
		CSS_PROP_JUSTIFY_ITEMS))
PARSE(justify_self, parse_justify(c, vector, ctx, result,
		CSS_PROP_JUSTIFY_SELF))
PARSE(place_items, parse_place(c, vector, ctx, result, css__parse_align_items,
		css__parse_justify_items))
PARSE(place_self, parse_place(c, vector, ctx, result, css__parse_align_self,
		css__parse_justify_self))
PARSE(place_content, parse_place(c, vector, ctx, result,
		css__parse_align_content, css__parse_justify_content))
