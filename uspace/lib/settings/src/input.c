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

/** @addtogroup libsettings
 * @{
 */
/**
 * @file Keyboards and mice, the input server keeps their configuration
 */

#include <deskcfg.h>
#include <errno.h>
#include <io/input.h>
#include <stdio.h>
#include <stdlib.h>
#include <str.h>
#include "../private/settings.h"

static errno_t layout_choices(setting_choice_t **list, size_t *count)
{
	size_t n = 0;

	while (input_layout_name(n) != NULL)
		n++;
	*list = calloc(n, sizeof(setting_choice_t));
	if (*list == NULL)
		return ENOMEM;
	for (size_t i = 0; i < n; i++) {
		str_cpy((*list)[i].value, sizeof((*list)[i].value),
		    input_layout_name(i));
		str_cpy((*list)[i].name, sizeof((*list)[i].name),
		    input_layout_name(i));
	}
	*count = n;
	return EOK;
}

static errno_t get_layout(setting_value_t *value)
{
	input_config_t config;
	errno_t rc = input_get_config(&config);

	if (rc == EOK && input_layout_name(config.layout) != NULL) {
		str_cpy(value->text, sizeof(value->text),
		    input_layout_name(config.layout));
	}
	return rc;
}

static errno_t set_layout(const setting_value_t *value)
{
	const char *name;
	errno_t rc;

	for (unsigned i = 0; (name = input_layout_name(i)) != NULL; i++) {
		if (str_cmp(name, value->text) == 0) {
			rc = input_set_layout(i);
			return rc == EOK ? deskcfg_save_value("keyboard.layout",
			    name) : rc;
		}
	}
	return EINVAL;
}

static errno_t get_speed(setting_value_t *value)
{
	input_config_t config;
	errno_t rc = input_get_config(&config);

	if (rc == EOK)
		value->number = config.speed;
	return rc;
}

static errno_t set_speed(const setting_value_t *value)
{
	input_config_t config;
	char text[16];
	errno_t rc = input_get_config(&config);

	if (rc != EOK)
		return rc;
	config.speed = value->number;
	rc = input_set_mouse(&config);
	if (rc != EOK)
		return rc;
	(void) snprintf(text, sizeof(text), "%ld", value->number);
	return deskcfg_save_value("mouse.speed", text);
}

static errno_t get_left_handed(setting_value_t *value)
{
	input_config_t config;
	errno_t rc = input_get_config(&config);

	if (rc == EOK)
		value->number = config.left_handed;
	return rc;
}

static errno_t set_left_handed(const setting_value_t *value)
{
	input_config_t config;
	errno_t rc = input_get_config(&config);

	if (rc != EOK)
		return rc;
	config.left_handed = value->number != 0;
	rc = input_set_mouse(&config);
	return rc == EOK ? deskcfg_save_value("mouse.left_handed",
	    config.left_handed ? "true" : "false") : rc;
}

static errno_t get_natural(setting_value_t *value)
{
	input_config_t config;
	errno_t rc = input_get_config(&config);

	if (rc == EOK)
		value->number = config.natural_scroll;
	return rc;
}

static errno_t set_natural(const setting_value_t *value)
{
	input_config_t config;
	errno_t rc = input_get_config(&config);

	if (rc != EOK)
		return rc;
	config.natural_scroll = value->number != 0;
	rc = input_set_mouse(&config);
	return rc == EOK ? deskcfg_save_value("mouse.natural_scroll",
	    config.natural_scroll ? "true" : "false") : rc;
}

const setting_t settings_input[] = {
	{
		.key = "keyboard.layout",
		.name = "Layout",
		.text = "The same for all keyboards",
		.type = setting_choice,
		.choices = layout_choices,
		.get = get_layout,
		.set = set_layout,
		.restore = true
	},
	{
		.key = "mouse.speed",
		.name = "Pointer speed",
		.text = "It does not change tablets, they give exact positions",
		.type = setting_int,
		.min = 20,
		.max = 300,
		.unit = "%",
		.get = get_speed,
		.set = set_speed,
		.restore = true
	},
	{
		.key = "mouse.left_handed",
		.name = "Left-handed mouse",
		.text = "Swap the left and the right button",
		.type = setting_bool,
		.get = get_left_handed,
		.set = set_left_handed,
		.restore = true
	},
	{
		.key = "mouse.natural_scroll",
		.name = "Natural scrolling",
		.text = "The wheel moves the content, not the view",
		.type = setting_bool,
		.get = get_natural,
		.set = set_natural,
		.restore = true
	},
	{ .key = NULL }
};

/** @}
 */
