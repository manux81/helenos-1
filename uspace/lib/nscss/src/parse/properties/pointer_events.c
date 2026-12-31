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
 * Parse pointer-events
 *
 * The values for SVG are the same as auto here.
 *
 * \param c       Parsing context
 * \param vector  Vector of tokens to process
 * \param ctx     Pointer to vector iteration context
 * \param result  Resulting style
 * \return CSS_OK on success,
 *         CSS_NOMEM on memory exhaustion,
 *         CSS_INVALID if the input is not valid
 */
css_error css__parse_pointer_events(css_language *c,
		const parserutils_vector *vector, int32_t *ctx,
		css_style *result)
{
	const css_token *token = parserutils_vector_peek(vector, *ctx);
	enum flag_value flag_value;
	uint16_t value = POINTER_EVENTS_AUTO;
	bool match;

	if (token == NULL || token->type != CSS_TOKEN_IDENT)
		return CSS_INVALID;

	parserutils_vector_iterate(vector, ctx);
	flag_value = get_css_flag_value(c, token);
	if (flag_value != FLAG_VALUE__NONE)
		return css_stylesheet_style_flag_value(result, flag_value,
				CSS_PROP_POINTER_EVENTS);

	if (lwc_string_caseless_isequal(token->idata, c->strings[NONE],
			&match) == lwc_error_ok && match)
		value = POINTER_EVENTS_NONE;

	return css__stylesheet_style_appendOPV(result,
			CSS_PROP_POINTER_EVENTS, 0, value);
}
