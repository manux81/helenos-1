/*
 * This file is part of LibCSS
 * Licensed under the MIT License,
 *		  http://www.opensource.org/licenses/mit-license.php
 * Copyright 2026 Manuele Conti
 */

#include "bytecode/bytecode.h"
#include "bytecode/opcodes.h"
#include "select/propset.h"
#include "select/propget.h"
#include "utils/utils.h"

#include "select/properties/properties.h"
#include "select/properties/helpers.h"

css_error css__cascade_transform(uint32_t opv, css_style *style,
		css_select_state *state)
{
	uint16_t value = CSS_TRANSFORM_INHERIT;
	css_fixed move[2] = { 0, 0 };
	uint32_t unit[2] = { UNIT_PX, UNIT_PX };
	css_fixed scale[2] = { F_1, F_1 };

	if (hasFlagValue(opv) == false) {
		value = getValue(opv);

		for (int i = 0; value == TRANSFORM_SET && i < 2; i++) {
			move[i] = *((css_fixed *) style->bytecode);
			advance_bytecode(style, sizeof(move[i]));
			unit[i] = *((uint32_t *) style->bytecode);
			advance_bytecode(style, sizeof(unit[i]));
		}
		for (int i = 0; value == TRANSFORM_SET && i < 2; i++) {
			scale[i] = *((css_fixed *) style->bytecode);
			advance_bytecode(style, sizeof(scale[i]));
		}
	}

	if (css__outranks_existing(getOpcode(opv), isImportant(opv), state,
			getFlagValue(opv))) {
		return set_transform(state->computed, value,
				move[0], css__to_css_unit(unit[0]),
				move[1], css__to_css_unit(unit[1]),
				scale[0], scale[1]);
	}

	return CSS_OK;
}

css_error css__set_transform_from_hint(const css_hint *hint,
		css_computed_style *style)
{
	return set_transform(style, hint->status,
		hint->data.position.h.value, hint->data.position.h.unit,
		hint->data.position.v.value, hint->data.position.v.unit,
		F_1, F_1);
}

css_error css__initial_transform(css_select_state *state)
{
	return set_transform(state->computed, CSS_TRANSFORM_NONE,
			0, CSS_UNIT_PX, 0, CSS_UNIT_PX, F_1, F_1);
}

css_error css__copy_transform(
		const css_computed_style *from,
		css_computed_style *to)
{
	css_fixed x = 0, y = 0, sx = F_1, sy = F_1;
	css_unit xunit = CSS_UNIT_PX, yunit = CSS_UNIT_PX;
	uint8_t type = get_transform(from, &x, &xunit, &y, &yunit, &sx, &sy);

	if (from == to) {
		return CSS_OK;
	}

	return set_transform(to, type, x, xunit, y, yunit, sx, sy);
}

css_error css__compose_transform(const css_computed_style *parent,
		const css_computed_style *child,
		css_computed_style *result)
{
	css_fixed x = 0, y = 0, sx = F_1, sy = F_1;
	css_unit xunit = CSS_UNIT_PX, yunit = CSS_UNIT_PX;
	uint8_t type = get_transform(child, &x, &xunit, &y, &yunit, &sx, &sy);

	return css__copy_transform(
			type == CSS_TRANSFORM_INHERIT ? parent : child,
			result);
}
