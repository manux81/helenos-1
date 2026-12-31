/*
 * This file is part of LibCSS.
 * Licensed under the MIT License,
 *		  http://www.opensource.org/licenses/mit-license.php
 * Copyright 2026 Manuele Conti
 */

/* Values which are texts for painting, see parse/properties/paint.c */

#include "bytecode/bytecode.h"
#include "bytecode/opcodes.h"
#include "select/propset.h"
#include "select/propget.h"
#include "utils/utils.h"

#include "select/properties/properties.h"
#include "select/properties/helpers.h"

css_error css__cascade_box_shadow(uint32_t opv, css_style *style,
		css_select_state *state)
{
	return css__cascade_uri_none(opv, style, state, set_box_shadow);
}

css_error css__set_box_shadow_from_hint(const css_hint *hint,
		css_computed_style *style)
{
	css_error error;

	error = set_box_shadow(style, hint->status, hint->data.string);

	lwc_string_unref(hint->data.string);

	return error;
}

css_error css__initial_box_shadow(css_select_state *state)
{
	return set_box_shadow(state->computed,
			CSS_PAINT_NONE, NULL);
}

css_error css__copy_box_shadow(
		const css_computed_style *from,
		css_computed_style *to)
{
	lwc_string *text;
	uint8_t type = get_box_shadow(from, &text);

	if (from == to) {
		return CSS_OK;
	}

	return set_box_shadow(to, type, text);
}

css_error css__compose_box_shadow(const css_computed_style *parent,
		const css_computed_style *child,
		css_computed_style *result)
{
	lwc_string *text;
	uint8_t type = get_box_shadow(child, &text);

	return css__copy_box_shadow(
			type == CSS_PAINT_INHERIT ? parent : child,
			result);
}

css_error css__cascade_border_top_left_radius(uint32_t opv, css_style *style,
		css_select_state *state)
{
	return css__cascade_uri_none(opv, style, state, set_border_top_left_radius);
}

css_error css__set_border_top_left_radius_from_hint(const css_hint *hint,
		css_computed_style *style)
{
	css_error error;

	error = set_border_top_left_radius(style, hint->status, hint->data.string);

	lwc_string_unref(hint->data.string);

	return error;
}

css_error css__initial_border_top_left_radius(css_select_state *state)
{
	return set_border_top_left_radius(state->computed,
			CSS_PAINT_NONE, NULL);
}

css_error css__copy_border_top_left_radius(
		const css_computed_style *from,
		css_computed_style *to)
{
	lwc_string *text;
	uint8_t type = get_border_top_left_radius(from, &text);

	if (from == to) {
		return CSS_OK;
	}

	return set_border_top_left_radius(to, type, text);
}

css_error css__compose_border_top_left_radius(const css_computed_style *parent,
		const css_computed_style *child,
		css_computed_style *result)
{
	lwc_string *text;
	uint8_t type = get_border_top_left_radius(child, &text);

	return css__copy_border_top_left_radius(
			type == CSS_PAINT_INHERIT ? parent : child,
			result);
}

css_error css__cascade_border_top_right_radius(uint32_t opv, css_style *style,
		css_select_state *state)
{
	return css__cascade_uri_none(opv, style, state, set_border_top_right_radius);
}

css_error css__set_border_top_right_radius_from_hint(const css_hint *hint,
		css_computed_style *style)
{
	css_error error;

	error = set_border_top_right_radius(style, hint->status, hint->data.string);

	lwc_string_unref(hint->data.string);

	return error;
}

css_error css__initial_border_top_right_radius(css_select_state *state)
{
	return set_border_top_right_radius(state->computed,
			CSS_PAINT_NONE, NULL);
}

css_error css__copy_border_top_right_radius(
		const css_computed_style *from,
		css_computed_style *to)
{
	lwc_string *text;
	uint8_t type = get_border_top_right_radius(from, &text);

	if (from == to) {
		return CSS_OK;
	}

	return set_border_top_right_radius(to, type, text);
}

css_error css__compose_border_top_right_radius(const css_computed_style *parent,
		const css_computed_style *child,
		css_computed_style *result)
{
	lwc_string *text;
	uint8_t type = get_border_top_right_radius(child, &text);

	return css__copy_border_top_right_radius(
			type == CSS_PAINT_INHERIT ? parent : child,
			result);
}

css_error css__cascade_border_bottom_right_radius(uint32_t opv, css_style *style,
		css_select_state *state)
{
	return css__cascade_uri_none(opv, style, state, set_border_bottom_right_radius);
}

css_error css__set_border_bottom_right_radius_from_hint(const css_hint *hint,
		css_computed_style *style)
{
	css_error error;

	error = set_border_bottom_right_radius(style, hint->status, hint->data.string);

	lwc_string_unref(hint->data.string);

	return error;
}

css_error css__initial_border_bottom_right_radius(css_select_state *state)
{
	return set_border_bottom_right_radius(state->computed,
			CSS_PAINT_NONE, NULL);
}

css_error css__copy_border_bottom_right_radius(
		const css_computed_style *from,
		css_computed_style *to)
{
	lwc_string *text;
	uint8_t type = get_border_bottom_right_radius(from, &text);

	if (from == to) {
		return CSS_OK;
	}

	return set_border_bottom_right_radius(to, type, text);
}

css_error css__compose_border_bottom_right_radius(const css_computed_style *parent,
		const css_computed_style *child,
		css_computed_style *result)
{
	lwc_string *text;
	uint8_t type = get_border_bottom_right_radius(child, &text);

	return css__copy_border_bottom_right_radius(
			type == CSS_PAINT_INHERIT ? parent : child,
			result);
}

css_error css__cascade_border_bottom_left_radius(uint32_t opv, css_style *style,
		css_select_state *state)
{
	return css__cascade_uri_none(opv, style, state, set_border_bottom_left_radius);
}

css_error css__set_border_bottom_left_radius_from_hint(const css_hint *hint,
		css_computed_style *style)
{
	css_error error;

	error = set_border_bottom_left_radius(style, hint->status, hint->data.string);

	lwc_string_unref(hint->data.string);

	return error;
}

css_error css__initial_border_bottom_left_radius(css_select_state *state)
{
	return set_border_bottom_left_radius(state->computed,
			CSS_PAINT_NONE, NULL);
}

css_error css__copy_border_bottom_left_radius(
		const css_computed_style *from,
		css_computed_style *to)
{
	lwc_string *text;
	uint8_t type = get_border_bottom_left_radius(from, &text);

	if (from == to) {
		return CSS_OK;
	}

	return set_border_bottom_left_radius(to, type, text);
}

css_error css__compose_border_bottom_left_radius(const css_computed_style *parent,
		const css_computed_style *child,
		css_computed_style *result)
{
	lwc_string *text;
	uint8_t type = get_border_bottom_left_radius(child, &text);

	return css__copy_border_bottom_left_radius(
			type == CSS_PAINT_INHERIT ? parent : child,
			result);
}

css_error css__cascade_grid_template_columns(uint32_t opv, css_style *style,
		css_select_state *state)
{
	return css__cascade_uri_none(opv, style, state, set_grid_template_columns);
}

css_error css__set_grid_template_columns_from_hint(const css_hint *hint,
		css_computed_style *style)
{
	css_error error;

	error = set_grid_template_columns(style, hint->status, hint->data.string);

	lwc_string_unref(hint->data.string);

	return error;
}

css_error css__initial_grid_template_columns(css_select_state *state)
{
	return set_grid_template_columns(state->computed,
			CSS_PAINT_NONE, NULL);
}

css_error css__copy_grid_template_columns(
		const css_computed_style *from,
		css_computed_style *to)
{
	lwc_string *text;
	uint8_t type = get_grid_template_columns(from, &text);

	if (from == to) {
		return CSS_OK;
	}

	return set_grid_template_columns(to, type, text);
}

css_error css__compose_grid_template_columns(const css_computed_style *parent,
		const css_computed_style *child,
		css_computed_style *result)
{
	lwc_string *text;
	uint8_t type = get_grid_template_columns(child, &text);

	return css__copy_grid_template_columns(
			type == CSS_PAINT_INHERIT ? parent : child,
			result);
}

css_error css__cascade_grid_template_rows(uint32_t opv, css_style *style,
		css_select_state *state)
{
	return css__cascade_uri_none(opv, style, state, set_grid_template_rows);
}

css_error css__set_grid_template_rows_from_hint(const css_hint *hint,
		css_computed_style *style)
{
	css_error error;

	error = set_grid_template_rows(style, hint->status, hint->data.string);

	lwc_string_unref(hint->data.string);

	return error;
}

css_error css__initial_grid_template_rows(css_select_state *state)
{
	return set_grid_template_rows(state->computed,
			CSS_PAINT_NONE, NULL);
}

css_error css__copy_grid_template_rows(
		const css_computed_style *from,
		css_computed_style *to)
{
	lwc_string *text;
	uint8_t type = get_grid_template_rows(from, &text);

	if (from == to) {
		return CSS_OK;
	}

	return set_grid_template_rows(to, type, text);
}

css_error css__compose_grid_template_rows(const css_computed_style *parent,
		const css_computed_style *child,
		css_computed_style *result)
{
	lwc_string *text;
	uint8_t type = get_grid_template_rows(child, &text);

	return css__copy_grid_template_rows(
			type == CSS_PAINT_INHERIT ? parent : child,
			result);
}

css_error css__cascade_grid_column(uint32_t opv, css_style *style,
		css_select_state *state)
{
	return css__cascade_uri_none(opv, style, state, set_grid_column);
}

css_error css__set_grid_column_from_hint(const css_hint *hint,
		css_computed_style *style)
{
	css_error error;

	error = set_grid_column(style, hint->status, hint->data.string);

	lwc_string_unref(hint->data.string);

	return error;
}

css_error css__initial_grid_column(css_select_state *state)
{
	return set_grid_column(state->computed,
			CSS_PAINT_NONE, NULL);
}

css_error css__copy_grid_column(
		const css_computed_style *from,
		css_computed_style *to)
{
	lwc_string *text;
	uint8_t type = get_grid_column(from, &text);

	if (from == to) {
		return CSS_OK;
	}

	return set_grid_column(to, type, text);
}

css_error css__compose_grid_column(const css_computed_style *parent,
		const css_computed_style *child,
		css_computed_style *result)
{
	lwc_string *text;
	uint8_t type = get_grid_column(child, &text);

	return css__copy_grid_column(
			type == CSS_PAINT_INHERIT ? parent : child,
			result);
}

css_error css__cascade_grid_row(uint32_t opv, css_style *style,
		css_select_state *state)
{
	return css__cascade_uri_none(opv, style, state, set_grid_row);
}

css_error css__set_grid_row_from_hint(const css_hint *hint,
		css_computed_style *style)
{
	css_error error;

	error = set_grid_row(style, hint->status, hint->data.string);

	lwc_string_unref(hint->data.string);

	return error;
}

css_error css__initial_grid_row(css_select_state *state)
{
	return set_grid_row(state->computed,
			CSS_PAINT_NONE, NULL);
}

css_error css__copy_grid_row(
		const css_computed_style *from,
		css_computed_style *to)
{
	lwc_string *text;
	uint8_t type = get_grid_row(from, &text);

	if (from == to) {
		return CSS_OK;
	}

	return set_grid_row(to, type, text);
}

css_error css__compose_grid_row(const css_computed_style *parent,
		const css_computed_style *child,
		css_computed_style *result)
{
	lwc_string *text;
	uint8_t type = get_grid_row(child, &text);

	return css__copy_grid_row(
			type == CSS_PAINT_INHERIT ? parent : child,
			result);
}

css_error css__cascade_justify_items(uint32_t opv, css_style *style,
		css_select_state *state)
{
	return css__cascade_uri_none(opv, style, state, set_justify_items);
}

css_error css__set_justify_items_from_hint(const css_hint *hint,
		css_computed_style *style)
{
	css_error error;

	error = set_justify_items(style, hint->status, hint->data.string);

	lwc_string_unref(hint->data.string);

	return error;
}

css_error css__initial_justify_items(css_select_state *state)
{
	return set_justify_items(state->computed,
			CSS_PAINT_NONE, NULL);
}

css_error css__copy_justify_items(
		const css_computed_style *from,
		css_computed_style *to)
{
	lwc_string *text;
	uint8_t type = get_justify_items(from, &text);

	if (from == to) {
		return CSS_OK;
	}

	return set_justify_items(to, type, text);
}

css_error css__compose_justify_items(const css_computed_style *parent,
		const css_computed_style *child,
		css_computed_style *result)
{
	lwc_string *text;
	uint8_t type = get_justify_items(child, &text);

	return css__copy_justify_items(
			type == CSS_PAINT_INHERIT ? parent : child,
			result);
}

css_error css__cascade_justify_self(uint32_t opv, css_style *style,
		css_select_state *state)
{
	return css__cascade_uri_none(opv, style, state, set_justify_self);
}

css_error css__set_justify_self_from_hint(const css_hint *hint,
		css_computed_style *style)
{
	css_error error;

	error = set_justify_self(style, hint->status, hint->data.string);

	lwc_string_unref(hint->data.string);

	return error;
}

css_error css__initial_justify_self(css_select_state *state)
{
	return set_justify_self(state->computed,
			CSS_PAINT_NONE, NULL);
}

css_error css__copy_justify_self(
		const css_computed_style *from,
		css_computed_style *to)
{
	lwc_string *text;
	uint8_t type = get_justify_self(from, &text);

	if (from == to) {
		return CSS_OK;
	}

	return set_justify_self(to, type, text);
}

css_error css__compose_justify_self(const css_computed_style *parent,
		const css_computed_style *child,
		css_computed_style *result)
{
	lwc_string *text;
	uint8_t type = get_justify_self(child, &text);

	return css__copy_justify_self(
			type == CSS_PAINT_INHERIT ? parent : child,
			result);
}

css_error css__cascade_object_fit(uint32_t opv, css_style *style,
		css_select_state *state)
{
	return css__cascade_uri_none(opv, style, state, set_object_fit);
}

css_error css__set_object_fit_from_hint(const css_hint *hint,
		css_computed_style *style)
{
	css_error error;

	error = set_object_fit(style, hint->status, hint->data.string);

	lwc_string_unref(hint->data.string);

	return error;
}

css_error css__initial_object_fit(css_select_state *state)
{
	return set_object_fit(state->computed,
			CSS_PAINT_NONE, NULL);
}

css_error css__copy_object_fit(
		const css_computed_style *from,
		css_computed_style *to)
{
	lwc_string *text;
	uint8_t type = get_object_fit(from, &text);

	if (from == to) {
		return CSS_OK;
	}

	return set_object_fit(to, type, text);
}

css_error css__compose_object_fit(const css_computed_style *parent,
		const css_computed_style *child,
		css_computed_style *result)
{
	lwc_string *text;
	uint8_t type = get_object_fit(child, &text);

	return css__copy_object_fit(
			type == CSS_PAINT_INHERIT ? parent : child,
			result);
}
