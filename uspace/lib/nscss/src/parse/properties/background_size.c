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

/**
 * Parse background-size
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
css_error css__parse_background_size(css_language *c,
		const parserutils_vector *vector, int32_t *ctx,
		css_style *result)
{
	int32_t orig_ctx = *ctx;
	const css_token *token;
	enum flag_value flag_value;
	css_fixed length[2] = { 0, 0 };
	uint32_t unit[2] = { UNIT_PX, UNIT_PX };
	bool set[2] = { false, false };
	uint16_t value;
	css_error error;
	bool match;
	int i;

	token = parserutils_vector_peek(vector, *ctx);
	if (token == NULL)
		return CSS_INVALID;

	flag_value = get_css_flag_value(c, token);
	if (flag_value != FLAG_VALUE__NONE) {
		parserutils_vector_iterate(vector, ctx);
		return css_stylesheet_style_flag_value(result, flag_value,
				CSS_PROP_BACKGROUND_SIZE);
	}

	if (token->type == CSS_TOKEN_IDENT) {
		const char *s = lwc_string_data(token->idata);
		size_t len = lwc_string_length(token->idata);

		value = BACKGROUND_SIZE_AUTO;
		if (len == 5 && strncasecmp(s, "cover", 5) == 0)
			value = BACKGROUND_SIZE_COVER;
		else if (len == 7 && strncasecmp(s, "contain", 7) == 0)
			value = BACKGROUND_SIZE_CONTAIN;

		if (value != BACKGROUND_SIZE_AUTO) {
			parserutils_vector_iterate(vector, ctx);
			return css__stylesheet_style_appendOPV(result,
					CSS_PROP_BACKGROUND_SIZE, 0, value);
		}
	}

	/* [ <length-percentage> | auto ]{1,2} */
	for (i = 0; i < 2; i++) {
		consumeWhitespace(vector, ctx);
		token = parserutils_vector_peek(vector, *ctx);
		if (token == NULL)
			break;

		if (token->type == CSS_TOKEN_IDENT &&
				lwc_string_caseless_isequal(token->idata,
				c->strings[AUTO], &match) == lwc_error_ok &&
				match) {
			parserutils_vector_iterate(vector, ctx);
			continue;
		}

		error = css__parse_unit_specifier(c, vector, ctx, UNIT_PX,
				&length[i], &unit[i]);
		if (error != CSS_OK) {
			if (i == 1)
				break;
			*ctx = orig_ctx;
			return error;
		}
		if ((unit[i] & UNIT_MASK_BACKGROUND_SIZE) == 0 ||
				length[i] < 0) {
			*ctx = orig_ctx;
			return CSS_INVALID;
		}
		set[i] = true;
	}

	if (set[0] && set[1])
		value = BACKGROUND_SIZE_SET_WH;
	else if (set[0])
		value = BACKGROUND_SIZE_SET_W;
	else if (set[1])
		value = BACKGROUND_SIZE_SET_H;
	else
		value = BACKGROUND_SIZE_AUTO;

	error = css__stylesheet_style_appendOPV(result,
			CSS_PROP_BACKGROUND_SIZE, 0, value);
	for (i = 0; i < 2 && error == CSS_OK; i++) {
		if (set[i]) {
			error = css__stylesheet_style_vappend(result, 2,
					(css_code_t) length[i],
					(css_code_t) unit[i]);
		}
	}

	if (error != CSS_OK)
		*ctx = orig_ctx;

	return error;
}
