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
 * @file Lists of filters which can be edited
 *
 * Each change makes new list and the old one is kept, therefore undo is only
 * going back. Lists share parameters.
 */

#include <json.h>
#include <macros.h>
#include <mem.h>
#include <stdio.h>
#include <stdlib.h>
#include <str.h>
#include <str_error.h>
#include "../private/imagefx.h"

enum {
	max_filters = 100,
	max_history = 100
};

typedef struct {
	ifx_params_t *params;
	bool enabled;
} entry_t;

/** One state of the list */
typedef struct {
	size_t count;
	entry_t entries[max_filters];
} state_t;

struct ifx_pipeline {
	/** Old states, the current one and those which can be redone */
	state_t *history[max_history];
	int count;
	int current;
	/** Filter and parameter of the last change or -1 */
	int filter;
	int param;
};

static state_t *now(const ifx_pipeline_t *pipeline)
{
	return pipeline->history[pipeline->current];
}

static void state_free(state_t *state)
{
	for (size_t i = 0; i < state->count; i++)
		ifx_params_unref(state->entries[i].params);
	free(state);
}

static state_t *state_copy(const state_t *state)
{
	state_t *copy = malloc(sizeof(state_t));

	if (copy == NULL)
		return NULL;
	*copy = *state;
	for (size_t i = 0; i < copy->count; i++)
		(void) ifx_params_ref(copy->entries[i].params);
	return copy;
}

/** Start new state which is a copy of the current one. */
static state_t *change(ifx_pipeline_t *pipeline)
{
	state_t *state = state_copy(now(pipeline));

	if (state == NULL)
		return NULL;
	while (pipeline->count > pipeline->current + 1)
		state_free(pipeline->history[--pipeline->count]);
	if (pipeline->count == max_history) {
		state_free(pipeline->history[0]);
		pipeline->count--;
		memmove(pipeline->history, pipeline->history + 1,
		    pipeline->count * sizeof(state_t *));
	}
	pipeline->current = pipeline->count;
	pipeline->history[pipeline->count++] = state;
	ifx_pipeline_commit(pipeline);
	return state;
}

errno_t ifx_pipeline_create(ifx_pipeline_t **rpipeline)
{
	ifx_pipeline_t *pipeline = calloc(1, sizeof(ifx_pipeline_t));

	if (pipeline == NULL)
		return ENOMEM;
	pipeline->history[0] = calloc(1, sizeof(state_t));
	if (pipeline->history[0] == NULL) {
		free(pipeline);
		return ENOMEM;
	}
	pipeline->count = 1;
	ifx_pipeline_commit(pipeline);
	*rpipeline = pipeline;
	return EOK;
}

void ifx_pipeline_destroy(ifx_pipeline_t *pipeline)
{
	if (pipeline == NULL)
		return;
	for (int i = 0; i < pipeline->count; i++)
		state_free(pipeline->history[i]);
	free(pipeline);
}

size_t ifx_pipeline_count(const ifx_pipeline_t *pipeline)
{
	return now(pipeline)->count;
}

/** Get a filter of the list.
 *
 * @param pipeline List
 * @param index Position
 * @param enabled Place to store whether it is used or @c NULL
 * @return Parameters, they can be changed only by ifx_pipeline_replace()
 */
const ifx_params_t *ifx_pipeline_get(const ifx_pipeline_t *pipeline,
    size_t index, bool *enabled)
{
	const state_t *state = now(pipeline);

	if (index >= state->count)
		return NULL;
	if (enabled != NULL)
		*enabled = state->entries[index].enabled;
	return state->entries[index].params;
}

/** Add a filter before the one at a position or to the end. */
errno_t ifx_pipeline_add(ifx_pipeline_t *pipeline, ifx_params_t *params,
    size_t index)
{
	state_t *state;

	if (ifx_pipeline_count(pipeline) == max_filters)
		return ELIMIT;
	state = change(pipeline);
	if (state == NULL)
		return ENOMEM;
	index = min(index, state->count);
	memmove(&state->entries[index + 1], &state->entries[index],
	    (state->count - index) * sizeof(entry_t));
	state->entries[index].params = ifx_params_ref(params);
	state->entries[index].enabled = true;
	state->count++;
	return EOK;
}

errno_t ifx_pipeline_remove(ifx_pipeline_t *pipeline, size_t index)
{
	state_t *state;

	if (index >= ifx_pipeline_count(pipeline))
		return ENOENT;
	state = change(pipeline);
	if (state == NULL)
		return ENOMEM;
	ifx_params_unref(state->entries[index].params);
	state->count--;
	memmove(&state->entries[index], &state->entries[index + 1],
	    (state->count - index) * sizeof(entry_t));
	return EOK;
}

/** Move a filter to another position. */
errno_t ifx_pipeline_move(ifx_pipeline_t *pipeline, size_t from, size_t to)
{
	state_t *state;
	entry_t entry;

	if (from >= ifx_pipeline_count(pipeline) ||
	    to >= ifx_pipeline_count(pipeline))
		return ENOENT;
	if (from == to)
		return EOK;
	state = change(pipeline);
	if (state == NULL)
		return ENOMEM;
	entry = state->entries[from];
	if (from < to) {
		memmove(&state->entries[from], &state->entries[from + 1],
		    (to - from) * sizeof(entry_t));
	} else {
		memmove(&state->entries[to + 1], &state->entries[to],
		    (from - to) * sizeof(entry_t));
	}
	state->entries[to] = entry;
	return EOK;
}

/** Use a filter or leave it out. */
errno_t ifx_pipeline_enable(ifx_pipeline_t *pipeline, size_t index,
    bool enabled)
{
	state_t *state;

	if (index >= ifx_pipeline_count(pipeline))
		return ENOENT;
	if (now(pipeline)->entries[index].enabled == enabled)
		return EOK;
	state = change(pipeline);
	if (state == NULL)
		return ENOMEM;
	state->entries[index].enabled = enabled;
	return EOK;
}

/** Change parameters of a filter.
 *
 * Changes of the same parameter which follow each other, for example by
 * a slider, are one step for undo until ifx_pipeline_commit().
 *
 * @param pipeline List
 * @param index Position of the filter
 * @param params New parameters
 * @param param Parameter which is different
 */
errno_t ifx_pipeline_replace(ifx_pipeline_t *pipeline, size_t index,
    ifx_params_t *params, size_t param)
{
	state_t *state = now(pipeline);

	if (index >= state->count)
		return ENOENT;
	if (pipeline->filter != (int) index ||
	    pipeline->param != (int) param)
		state = change(pipeline);
	if (state == NULL)
		return ENOMEM;
	(void) ifx_params_ref(params);
	ifx_params_unref(state->entries[index].params);
	state->entries[index].params = params;
	pipeline->filter = index;
	pipeline->param = param;
	return EOK;
}

/** The next change will be another step for undo. */
void ifx_pipeline_commit(ifx_pipeline_t *pipeline)
{
	pipeline->filter = -1;
	pipeline->param = -1;
}

/** Return the last change or do it again. */
bool ifx_pipeline_undo(ifx_pipeline_t *pipeline, bool redo)
{
	if (!ifx_pipeline_can_undo(pipeline, redo))
		return false;
	pipeline->current += redo ? 1 : -1;
	ifx_pipeline_commit(pipeline);
	return true;
}

bool ifx_pipeline_can_undo(const ifx_pipeline_t *pipeline, bool redo)
{
	return redo ? pipeline->current + 1 < pipeline->count :
	    pipeline->current > 0;
}

/** Apply filters to a picture.
 *
 * @param pipeline List
 * @param image Picture
 * @param count How many filters should be used, @c SIZE_MAX for all
 * @param rimage Place to store new picture
 */
errno_t ifx_pipeline_apply(const ifx_pipeline_t *pipeline, ifx_image_t *image,
    size_t count, ifx_image_t **rimage)
{
	const state_t *state = now(pipeline);

	(void) ifx_image_ref(image);
	for (size_t i = 0; i < min(count, state->count); i++) {
		ifx_image_t *next;
		errno_t rc;

		if (!state->entries[i].enabled)
			continue;
		rc = ifx_image_apply(image, state->entries[i].params, &next);
		ifx_image_unref(image);
		if (rc != EOK)
			return rc;
		image = next;
	}
	*rimage = image;
	return EOK;
}

/*
 * Text
 */

static void format_value(strbuf_t *sb, const ifx_param_t *param,
    const ifx_value_t *value)
{
	switch (param->type) {
	case ifx_bool:
		strbuf_add(sb, value->list[0] != 0 ? "true" : "false");
		break;
	case ifx_color:
		strbuf_printf(sb, "\"#%06x\"", (unsigned) value->list[0]);
		break;
	case ifx_points:
	case ifx_numbers:
		strbuf_add(sb, "[");
		for (size_t i = 0; i < value->count; i++) {
			strbuf_printf(sb, "%s%.9g", i > 0 ? "," : "",
			    value->list[i]);
		}
		strbuf_add(sb, "]");
		break;
	case ifx_picture:
		strbuf_json(sb, ifx_image_path(value->image));
		break;
	default:
		strbuf_printf(sb, "%.9g", value->list[0]);
	}
}

/** Write a list as JSON.
 *
 * @param pipeline List
 * @param rtext Place to store new string
 * @return EOK on success, ENOENT if it uses a picture without a file or ENOMEM
 */
errno_t ifx_pipeline_format(const ifx_pipeline_t *pipeline, char **rtext)
{
	const state_t *state = now(pipeline);
	strbuf_t sb = { 0 };

	strbuf_add(&sb, "[");
	for (size_t i = 0; i < state->count; i++) {
		const ifx_params_t *params = state->entries[i].params;
		const ifx_filter_t *filter = params->filter;

		strbuf_add(&sb, i > 0 ? ",\n{\"id\":" : "{\"id\":");
		strbuf_json(&sb, filter->id);
		strbuf_printf(&sb, ",\"enabled\":%s,\"parameters\":{",
		    state->entries[i].enabled ? "true" : "false");
		for (size_t j = 0; j < filter->nparams; j++) {
			const ifx_value_t *value = &params->values[j];

			if (filter->params[j].type == ifx_picture &&
			    (value->image == NULL ||
			    ifx_image_path(value->image) == NULL)) {
				strbuf_free(&sb);
				return ENOENT;
			}
			if (j > 0)
				strbuf_add(&sb, ",");
			strbuf_json(&sb, filter->params[j].name);
			strbuf_add(&sb, ":");
			format_value(&sb, &filter->params[j], value);
		}
		strbuf_add(&sb, "}}");
	}
	strbuf_add(&sb, "]\n");
	if (sb.failed) {
		strbuf_free(&sb);
		return ENOMEM;
	}
	*rtext = sb.str;
	return EOK;
}

/** Set a parameter from JSON. */
static errno_t parse_value(ifx_params_t *params, size_t index,
    const json_t *json)
{
	const ifx_param_t *param = &params->filter->params[index];
	double list[ifx_max_list];
	ifx_image_t *image;
	size_t count = 0;
	char *end;
	errno_t rc;

	switch (json->type) {
	case json_bool:
		list[0] = str_cmp(json->str, "true") == 0;
		return param->type == ifx_bool ? ifx_params_set(params, index,
		    list, 1) : EINVAL;
	case json_number:
		list[0] = json_double(json);
		return ifx_params_set(params, index, list, 1);
	case json_string:
		if (param->type == ifx_choice)
			return ifx_params_set_choice(params, index, json->str);
		if (param->type == ifx_picture) {
			rc = ifx_image_open(json->str, &image);
			if (rc != EOK)
				return rc;
			rc = ifx_params_set_image(params, index, image);
			ifx_image_unref(image);
			return rc;
		}
		if (param->type != ifx_color || json->str[0] != '#' ||
		    str_size(json->str) != 7)
			return EINVAL;
		list[0] = strtoul(json->str + 1, &end, 16);
		return *end == '\0' ? ifx_params_set(params, index, list, 1) :
		    EINVAL;
	case json_array:
		for (const json_t *item = json->child; item != NULL;
		    item = item->next) {
			if (item->type != json_number || count == ifx_max_list)
				return EINVAL;
			list[count++] = json_double(item);
		}
		return ifx_params_set(params, index, list, count);
	default:
		return EINVAL;
	}
}

static void explain(char **problem, const char *format, const char *filter,
    const char *param, errno_t rc)
{
	if (asprintf(problem, format, filter, param, rc == ERANGE ?
	    "it is out of the range" : rc == EINVAL ? "it has a wrong type" :
	    str_error(rc)) < 0)
		*problem = NULL;
}

/** Read one filter. */
static errno_t parse_filter(state_t *state, const json_t *json, char **problem)
{
	const char *id = json_str(json, "id");
	const ifx_filter_t *filter = ifx_filter_find(id);
	const json_t *values = json_get(json, "parameters");
	ifx_params_t *params;
	errno_t rc;

	if (state->count == max_filters)
		return ELIMIT;
	if (filter == NULL) {
		explain(problem, "There is no filter \"%s\".", id, "", EOK);
		return ENOENT;
	}
	rc = ifx_params_create(filter, &params);
	if (rc != EOK)
		return rc;
	values = values != NULL ? values->child : NULL;
	for (; values != NULL && rc == EOK; values = values->next) {
		int index = ifx_param_find(filter, values->name);

		if (index < 0) {
			explain(problem, "Filter %s does not have a parameter "
			    "%s.", id, values->name, EOK);
			rc = ENOENT;
			break;
		}
		rc = parse_value(params, index, values);
		if (rc != EOK) {
			explain(problem, "Filter %s, parameter %s: %s.", id,
			    values->name, rc);
		}
	}
	for (size_t i = 0; i < filter->nparams && rc == EOK; i++) {
		if (filter->params[i].type == ifx_picture &&
		    params->values[i].image == NULL) {
			explain(problem, "Filter %s needs a path in parameter "
			    "%s.", id, filter->params[i].name, EOK);
			rc = EINVAL;
		}
	}
	if (rc != EOK) {
		ifx_params_unref(params);
		return rc;
	}
	state->entries[state->count].enabled = json_get(json, "enabled") ==
	    NULL || json_true(json, "enabled");
	state->entries[state->count++].params = params;
	return EOK;
}

/** Replace a list by another one from JSON, it is one step for undo.
 *
 * Files of other pictures are opened, fibrils run meanwhile.
 *
 * @param pipeline List, it does not change after an error
 * @param text See ifx_pipeline_format()
 * @param problem Place to store new string with an explanation or @c NULL
 */
errno_t ifx_pipeline_parse(ifx_pipeline_t *pipeline, const char *text,
    char **problem)
{
	json_t *json = json_parse(text);
	state_t *state = calloc(1, sizeof(state_t));
	state_t *next;
	errno_t rc = EOK;

	*problem = NULL;
	if (state == NULL) {
		json_free(json);
		return ENOMEM;
	}
	if (json == NULL || json->type != json_array) {
		explain(problem, "It has to be an array of filters in JSON.",
		    "", "", EOK);
		rc = EINVAL;
	} else {
		for (const json_t *item = json->child; item != NULL && rc ==
		    EOK; item = item->next)
			rc = parse_filter(state, item, problem);
	}
	json_free(json);
	if (rc == EOK && (next = change(pipeline)) != NULL) {
		state_t old = *next;

		*next = *state;
		*state = old;
	} else if (rc == EOK) {
		rc = ENOMEM;
	}
	state_free(state);
	return rc;
}

/** @}
 */
