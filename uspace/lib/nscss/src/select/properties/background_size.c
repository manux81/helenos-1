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

css_error css__cascade_background_size(uint32_t opv, css_style *style,
		css_select_state *state)
{
	uint16_t value = CSS_BACKGROUND_SIZE_INHERIT;
	css_fixed length[2] = { 0, 0 };
	uint32_t unit[2] = { UNIT_PX, UNIT_PX };

	if (hasFlagValue(opv) == false) {
		value = getValue(opv);

		for (int i = 0; i < 2; i++) {
			if (value != BACKGROUND_SIZE_SET_WH &&
					value != BACKGROUND_SIZE_SET_W + i)
				continue;
			length[i] = *((css_fixed *) style->bytecode);
			advance_bytecode(style, sizeof(length[i]));
			unit[i] = *((uint32_t *) style->bytecode);
			advance_bytecode(style, sizeof(unit[i]));
		}
	}

	if (css__outranks_existing(getOpcode(opv), isImportant(opv), state,
			getFlagValue(opv))) {
		return set_background_size(state->computed, value,
				length[0], css__to_css_unit(unit[0]),
				length[1], css__to_css_unit(unit[1]));
	}

	return CSS_OK;
}

css_error css__set_background_size_from_hint(const css_hint *hint,
		css_computed_style *style)
{
	return set_background_size(style, hint->status,
		hint->data.position.h.value, hint->data.position.h.unit,
		hint->data.position.v.value, hint->data.position.v.unit);
}

css_error css__initial_background_size(css_select_state *state)
{
	return set_background_size(state->computed, CSS_BACKGROUND_SIZE_AUTO,
			0, CSS_UNIT_PX, 0, CSS_UNIT_PX);
}

css_error css__copy_background_size(
		const css_computed_style *from,
		css_computed_style *to)
{
	css_fixed w = 0, h = 0;
	css_unit wunit = CSS_UNIT_PX, hunit = CSS_UNIT_PX;
	uint8_t type = get_background_size(from, &w, &wunit, &h, &hunit);

	if (from == to) {
		return CSS_OK;
	}

	return set_background_size(to, type, w, wunit, h, hunit);
}

css_error css__compose_background_size(const css_computed_style *parent,
		const css_computed_style *child,
		css_computed_style *result)
{
	css_fixed w = 0, h = 0;
	css_unit wunit = CSS_UNIT_PX, hunit = CSS_UNIT_PX;
	uint8_t type = get_background_size(child, &w, &wunit, &h, &hunit);

	return css__copy_background_size(
			type == CSS_BACKGROUND_SIZE_INHERIT ? parent : child,
			result);
}
