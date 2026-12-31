/*
 * This file is part of LibCSS.
 * Licensed under the MIT License,
 *		  http://www.opensource.org/licenses/mit-license.php
 * Copyright 2026 Manuele Conti
 */

#include <assert.h>
#include <string.h>

#include "bytecode/bytecode.h"
#include "bytecode/opcodes.h"
#include "parse/properties/properties.h"
#include "parse/properties/utils.h"

/** Most arguments of a transform function, matrix3d() has 16 */
#define MAX_ARGS 16

/** What the functions of a transform do together */
struct transform {
	css_fixed move[2];
	uint32_t unit[2];
	css_fixed scale[2];
};

/** Move further by a length, false if the sum cannot be kept */
static bool add_move(struct transform *t, int i, css_fixed value,
		uint32_t unit)
{
	if (value == 0 && unit != UNIT_CALC_EXPR)
		return true;

	if (unit != UNIT_CALC_EXPR)
		value = FMUL(value, t->scale[i]);
	else if (t->scale[i] != F_1 && t->scale[i] != 0)
		return false;

	if (t->move[i] == 0 && t->unit[i] != UNIT_CALC_EXPR) {
		t->move[i] = value;
		t->unit[i] = unit;
		return true;
	}

	if (t->unit[i] != unit || unit == UNIT_CALC_EXPR)
		return false;

	t->move[i] += value;
	return true;
}

/** Use one function, angles and depth have no effect on the result */
static bool add_function(struct transform *t, const char *name, size_t len,
		const css_fixed *arg, const uint32_t *unit, int count)
{
#define IS(s) (len == sizeof(s) - 1 && strncasecmp(name, s, len) == 0)
	if (IS("translate") && count <= 2)
		return add_move(t, 0, arg[0], unit[0]) &&
				(count < 2 || add_move(t, 1, arg[1], unit[1]));
	if (IS("translate3d") && count == 3)
		return add_move(t, 0, arg[0], unit[0]) &&
				add_move(t, 1, arg[1], unit[1]);
	if (IS("translatex") && count == 1)
		return add_move(t, 0, arg[0], unit[0]);
	if (IS("translatey") && count == 1)
		return add_move(t, 1, arg[0], unit[0]);

	if ((IS("scale") && count <= 2) || (IS("scale3d") && count == 3)) {
		t->scale[0] = FMUL(t->scale[0], arg[0]);
		t->scale[1] = FMUL(t->scale[1], arg[count > 1 ? 1 : 0]);
		return true;
	}
	if (IS("scalex") && count == 1) {
		t->scale[0] = FMUL(t->scale[0], arg[0]);
		return true;
	}
	if (IS("scaley") && count == 1) {
		t->scale[1] = FMUL(t->scale[1], arg[0]);
		return true;
	}

	if ((IS("matrix") && count == 6) || (IS("matrix3d") && count == 16)) {
		int move = count == 6 ? 4 : 12;

		if (!add_move(t, 0, arg[move], UNIT_PX) ||
				!add_move(t, 1, arg[move + 1], UNIT_PX))
			return false;
		t->scale[0] = FMUL(t->scale[0], arg[0]);
		t->scale[1] = FMUL(t->scale[1], arg[count == 6 ? 3 : 5]);
		return true;
	}

	return IS("translatez") || IS("scalez") || IS("perspective") ||
			(len >= 6 && strncasecmp(name, "rotate", 6) == 0) ||
			(len >= 4 && strncasecmp(name, "skew", 4) == 0);
#undef IS
}

/** Parse the arguments of a function up to its closing bracket */
static css_error parse_arguments(css_language *c,
		const parserutils_vector *vector, int32_t *ctx,
		css_fixed *arg, uint32_t *unit, int *count)
{
	const css_token *token;

	for (*count = 0; *count < MAX_ARGS; ) {
		int i = *count;

		consumeWhitespace(vector, ctx);
		token = parserutils_vector_peek(vector, *ctx);
		if (token == NULL)
			return CSS_INVALID;

		if (token->type == CSS_TOKEN_NUMBER) {
			size_t consumed = 0;

			arg[i] = css__number_from_lwc_string(token->idata,
					false, &consumed);
			if (consumed != lwc_string_length(token->idata))
				return CSS_INVALID;
			unit[i] = UNIT_PX;
			parserutils_vector_iterate(vector, ctx);
		} else {
			css_error error = css__parse_unit_specifier(c, vector,
					ctx, UNIT_PX, &arg[i], &unit[i]);

			if (error != CSS_OK)
				return error;
		}
		(*count)++;

		consumeWhitespace(vector, ctx);
		token = parserutils_vector_iterate(vector, ctx);
		if (tokenIsChar(token, ')'))
			return CSS_OK;
		if (!tokenIsChar(token, ','))
			return CSS_INVALID;
	}

	return CSS_INVALID;
}

/**
 * Parse transform
 *
 * Only moves and scales are kept.
 *
 * \param c       Parsing context
 * \param vector  Vector of tokens to process
 * \param ctx     Pointer to vector iteration context
 * \param result  Resulting style
 * \return CSS_OK on success,
 *         CSS_NOMEM on memory exhaustion,
 *         CSS_INVALID if the input is not valid
 *
 * Post condition: \a *ctx is updated with the next token to process
 *                 If the input is invalid, then \a *ctx remains unchanged.
 */
css_error css__parse_transform(css_language *c,
		const parserutils_vector *vector, int32_t *ctx,
		css_style *result)
{
	int32_t orig_ctx = *ctx;
	const css_token *token;
	enum flag_value flag_value;
	struct transform t = {
		.unit = { UNIT_PX, UNIT_PX },
		.scale = { F_1, F_1 }
	};
	css_error error;
	bool match;

	token = parserutils_vector_peek(vector, *ctx);
	if (token == NULL)
		return CSS_INVALID;

	flag_value = get_css_flag_value(c, token);
	if (flag_value != FLAG_VALUE__NONE) {
		parserutils_vector_iterate(vector, ctx);
		return css_stylesheet_style_flag_value(result, flag_value,
				CSS_PROP_TRANSFORM);
	}

	if (token->type == CSS_TOKEN_IDENT &&
			lwc_string_caseless_isequal(token->idata,
			c->strings[NONE], &match) == lwc_error_ok && match) {
		parserutils_vector_iterate(vector, ctx);
		return css__stylesheet_style_appendOPV(result,
				CSS_PROP_TRANSFORM, 0, TRANSFORM_NONE);
	}

	if (token->type != CSS_TOKEN_FUNCTION)
		return CSS_INVALID;

	while (token != NULL && token->type == CSS_TOKEN_FUNCTION) {
		css_fixed arg[MAX_ARGS] = { 0 };
		uint32_t unit[MAX_ARGS] = { 0 };
		lwc_string *name = token->idata;
		int count;

		parserutils_vector_iterate(vector, ctx);
		error = parse_arguments(c, vector, ctx, arg, unit, &count);
		if (error == CSS_OK && !add_function(&t, lwc_string_data(name),
				lwc_string_length(name), arg, unit, count))
			error = CSS_INVALID;
		if (error != CSS_OK) {
			*ctx = orig_ctx;
			return error;
		}

		consumeWhitespace(vector, ctx);
		token = parserutils_vector_peek(vector, *ctx);
	}

	error = css__stylesheet_style_appendOPV(result, CSS_PROP_TRANSFORM, 0,
			TRANSFORM_SET);
	if (error == CSS_OK)
		error = css__stylesheet_style_vappend(result, 6,
				(css_code_t) t.move[0], (css_code_t) t.unit[0],
				(css_code_t) t.move[1], (css_code_t) t.unit[1],
				(css_code_t) t.scale[0],
				(css_code_t) t.scale[1]);
	if (error != CSS_OK)
		*ctx = orig_ctx;

	return error;
}
