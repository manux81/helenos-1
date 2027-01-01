/*
 * This file is part of LibCSS
 * Licensed under the MIT License,
 *		  http://www.opensource.org/licenses/mit-license.php
 * Copyright 2026 Manuele Conti
 */

/** \file Custom properties and var() */

#ifndef css_select_variables_h_
#define css_select_variables_h_

#include <stdbool.h>
#include <stdint.h>

#include <libwapcaplet/libwapcaplet.h>

#include "stylesheet.h"

/** Custom properties of a node, those of its ancestors follow */
typedef struct css_variables css_variables;

/** Custom properties declared for a node, not computed yet */
typedef struct css_variable_list css_variable_list;

/** Styles which were parsed after the variables had been replaced */
typedef struct css_variable_cache css_variable_cache;

css_variables *css__variables_ref(css_variables *variables);
void css__variables_unref(css_variables *variables);

/**
 * Add declarations of custom properties from a rule.
 *
 * Rules have to be added in the order of the sheets.
 *
 * \param list         Updated list, it is created if it is NULL
 * \param style        Declarations, see css_rule_selector
 * \param specificity  Specificity of the rule
 * \return CSS_OK on success, CSS_NOMEM otherwise
 */
css_error css__variables_declare(css_variable_list **list,
		const css_style *style, uint32_t specificity);

/**
 * Compute custom properties of a node
 *
 * \param list    Declared properties or NULL, it is destroyed
 * \param parent  Inherited ones or NULL
 * \param result  Filled with a reference, which can be NULL
 * \return CSS_OK on success, CSS_NOMEM otherwise
 */
css_error css__variables_compute(css_variable_list *list,
		css_variables *parent, css_variables **result);

/**
 * Get the value of a custom property
 *
 * \return its value without a reference, NULL if it has none
 */
lwc_string *css__variables_get(const css_variables *variables,
		const char *name, size_t size);

void css__variable_list_destroy(css_variable_list *list);

/**
 * Get bytecode for a declaration with var()
 *
 * \param cache      Styles that were parsed before, created if it is NULL
 * \param sheet      Sheet with the declaration
 * \param property   Name of the property
 * \param value      Value as text
 * \param important  Is it !important?
 * \param variables  Custom properties of the node or NULL
 * \param style      Filled with style owned by the cache or NULL
 * \return CSS_OK on success, CSS_NOMEM otherwise
 */
css_error css__variables_style(css_variable_cache **cache,
		const css_stylesheet *sheet, lwc_string *property,
		lwc_string *value, bool important,
		const css_variables *variables, const css_style **style);

void css__variable_cache_destroy(css_variable_cache *cache);

#endif
