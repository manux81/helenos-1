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

/** @addtogroup lua
 * @{
 */
/**
 * @file Processing of pictures for programs in Lua
 *
 * The module image.lua adds what is easier in Lua, see image.txt.
 */

#include <errno.h>
#include <imagefx.h>
#include <lauxlib.h>
#include <macros.h>
#include <mem.h>
#include <stdlib.h>
#include <str.h>
#include <str_error.h>
#include "core.h"
#include "luaimage.h"

#define IMAGE "helenos.imagefx.image"
#define PIPELINE "helenos.imagefx.pipeline"
#define JOB "helenos.imagefx.job"

enum {
	/** Size of pictures which can be drawn */
	max_side = 8192
};

static int push_error(lua_State *L, errno_t rc)
{
	luaL_pushfail(L);
	switch (rc) {
	case ENOTSUP:
		lua_pushstring(L, "this format is not supported");
		break;
	case EINTR:
		lua_pushstring(L, "it was cancelled");
		break;
	case ELIMIT:
		lua_pushstring(L, "the picture is too large");
		break;
	case ENOENT:
		lua_pushstring(L, "it was not found");
		break;
	default:
		lua_pushstring(L, str_error(rc));
	}
	return 2;
}

static ifx_image_t *get_image(lua_State *L, int arg)
{
	return *(ifx_image_t **) luaL_checkudata(L, arg, IMAGE);
}

/** Push a picture, it takes the reference. */
static int push_image(lua_State *L, ifx_image_t *image)
{
	ifx_image_t **place = lua_newuserdatauv(L, sizeof(ifx_image_t *), 0);

	*place = image;
	luaL_setmetatable(L, IMAGE);
	return 1;
}

/** Push pixels which can be drawn. */
static int push_pixels(lua_State *L, gfximage_t *pixels)
{
	core_image_t *image = lua_newuserdatauv(L, sizeof(core_image_t), 0);
	size_t count = (size_t) pixels->width * pixels->height;

	memset(image, 0, sizeof(*image));
	luaL_setmetatable(L, CORE_IMAGE);
	image->sprite.width = pixels->width;
	image->sprite.height = pixels->height;
	image->sprite.bitmap = pixels->pixels;
	image->sprite.alpha = ALPHA_OPAQUE;
	for (size_t i = 0; i < count; i++) {
		if (pixels->pixels[i] >> 24 != 0xff) {
			image->sprite.alpha = ALPHA_EMBEDDED;
			break;
		}
	}
	return 1;
}

static int push_histogram(lua_State *L, const ifx_histogram_t *histogram)
{
	static const char *const names[] = { "red", "green", "blue", "light" };

	lua_newtable(L);
	for (int c = 0; c < 4; c++) {
		lua_createtable(L, 256, 0);
		for (int i = 0; i < 256; i++) {
			lua_pushinteger(L, histogram->count[c][i]);
			lua_rawseti(L, -2, i + 1);
		}
		lua_setfield(L, -2, names[c]);
	}
	return 1;
}

/*
 * Parameters
 */

/** Set a parameter from a value in Lua, raises an error if it is wrong. */
static void set_param(lua_State *L, ifx_params_t *params, size_t index, int arg)
{
	const ifx_filter_t *filter = ifx_params_filter(params);
	const ifx_param_t *param = &filter->params[index];
	double list[ifx_max_list];
	size_t count = 1;
	const char *text;
	char *end;
	errno_t rc;

	arg = lua_absindex(L, arg);
	if (param->type == ifx_picture) {
		ifx_image_t **image = luaL_testudata(L, arg, IMAGE);

		rc = image != NULL ? ifx_params_set_image(params, index,
		    *image) : EINVAL;
	} else if (param->type == ifx_choice && lua_type(L, arg) ==
	    LUA_TSTRING) {
		rc = ifx_params_set_choice(params, index, lua_tostring(L,
		    arg));
	} else if (param->type == ifx_color && lua_type(L, arg) ==
	    LUA_TSTRING) {
		text = lua_tostring(L, arg);
		list[0] = text[0] == '#' && str_size(text) == 7 ?
		    (double) strtoul(text + 1, &end, 16) : -1;
		rc = ifx_params_set(params, index, list, 1);
	} else {
		if (lua_istable(L, arg)) {
			count = lua_rawlen(L, arg);
			if (count > ifx_max_list)
				count = ifx_max_list + 1;
			for (size_t i = 0; i < count && i < ifx_max_list;
			    i++) {
				lua_geti(L, arg, i + 1);
				list[i] = luaL_checknumber(L, -1);
				lua_pop(L, 1);
			}
		} else if (lua_isboolean(L, arg)) {
			list[0] = lua_toboolean(L, arg);
		} else if (lua_isnumber(L, arg)) {
			list[0] = lua_tonumber(L, arg);
		} else {
			count = 0;
		}
		rc = ifx_params_set(params, index, list, count);
	}
	if (rc != EOK) {
		ifx_params_unref(params);
		luaL_error(L, "%s: parameter %s %s", filter->id, param->name,
		    rc == ERANGE ? "is out of the range" :
		    "has a wrong value");
	}
}

/** Get parameters from arguments: a table with names, or values in order. */
static ifx_params_t *get_params(lua_State *L, const char *id, int arg)
{
	const ifx_filter_t *filter = ifx_filter_find(id);
	ifx_params_t *params;
	int top = lua_gettop(L);

	if (filter == NULL)
		luaL_error(L, "there is no filter %s", id);
	if (ifx_params_create(filter, &params) != EOK)
		luaL_error(L, "not enough memory");
	if (lua_istable(L, arg)) {
		lua_pushnil(L);
		while (lua_next(L, arg) != 0) {
			const char *name = lua_type(L, -2) == LUA_TSTRING ?
			    lua_tostring(L, -2) : "?";
			int index = ifx_param_find(filter, name);

			if (index < 0) {
				ifx_params_unref(params);
				luaL_error(L, "%s does not have a parameter "
				    "%s", id, name);
			}
			set_param(L, params, index, -1);
			lua_pop(L, 1);
		}
		return params;
	}
	for (int i = arg; i <= top && i - arg < (int) filter->nparams; i++) {
		if (!lua_isnil(L, i))
			set_param(L, params, i - arg, i);
	}
	return params;
}

static void push_value(lua_State *L, const ifx_param_t *param,
    const ifx_value_t *value)
{
	int choice = value->list[0];
	const char *name = param->choices;
	const char *end;

	switch (param->type) {
	case ifx_bool:
		lua_pushboolean(L, value->list[0] != 0);
		break;
	case ifx_int:
	case ifx_color:
		lua_pushinteger(L, value->list[0]);
		break;
	case ifx_choice:
		while (choice-- > 0)
			name = str_chr(name, ',') + 1;
		end = str_chr(name, ',');
		lua_pushlstring(L, name, end != NULL ? (size_t) (end - name) :
		    str_size(name));
		break;
	case ifx_points:
	case ifx_numbers:
		lua_createtable(L, value->count, 0);
		for (size_t i = 0; i < value->count; i++) {
			lua_pushnumber(L, value->list[i]);
			lua_rawseti(L, -2, i + 1);
		}
		break;
	case ifx_picture:
		if (value->image != NULL)
			(void) push_image(L, ifx_image_ref(value->image));
		else
			lua_pushnil(L);
		break;
	default:
		lua_pushnumber(L, value->list[0]);
	}
}

/*
 * Work in the background
 */

static ifx_job_t *get_job(lua_State *L)
{
	ifx_job_t *job = *(ifx_job_t **) luaL_checkudata(L, 1, JOB);

	if (job == NULL)
		luaL_error(L, "the result was already taken");
	return job;
}

static int push_job(lua_State *L, errno_t rc, ifx_job_t *job)
{
	ifx_job_t **place;

	if (rc != EOK)
		return push_error(L, rc);
	place = lua_newuserdatauv(L, sizeof(ifx_job_t *), 0);
	*place = job;
	luaL_setmetatable(L, JOB);
	return 1;
}

/** Return what a finished work has made, or nil and a message. */
static int push_result(lua_State *L, ifx_job_t *job)
{
	const ifx_histogram_t *histogram = ifx_job_histogram(job);
	gfximage_t pixels;
	bool counted = false;

	if (ifx_job_result(job) != EOK)
		return push_error(L, ifx_job_result(job));
	if (ifx_job_pixels(job, &pixels))
		return push_pixels(L, &pixels);
	for (int i = 0; i < 256; i++)
		counted |= histogram->count[3][i] != 0;
	if (counted)
		return push_histogram(L, histogram);
	lua_pushboolean(L, true);
	return 1;
}

static int job_done(lua_State *L)
{
	lua_pushboolean(L, ifx_job_done(get_job(L)));
	return 1;
}

static int job_progress(lua_State *L)
{
	lua_pushnumber(L, ifx_job_progress(get_job(L)));
	return 1;
}

static int job_cancel(lua_State *L)
{
	ifx_job_cancel(get_job(L));
	return 0;
}

static int job_free(lua_State *L)
{
	ifx_job_t **place = luaL_checkudata(L, 1, JOB);

	ifx_job_destroy(*place);
	*place = NULL;
	return 0;
}

/** result(): wait if it is needed and take the result */
static int job_result(lua_State *L)
{
	ifx_job_t *job = get_job(L);
	int count;

	(void) ifx_job_wait(job);
	count = push_result(L, job);
	(void) job_free(L);
	return count;
}

static const luaL_Reg job_methods[] = {
	{ "done", job_done },
	{ "progress", job_progress },
	{ "cancel", job_cancel },
	{ "result", job_result },
	{ NULL, NULL }
};

/*
 * Pictures
 */

static int image_free(lua_State *L)
{
	ifx_image_t **place = luaL_checkudata(L, 1, IMAGE);

	ifx_image_unref(*place);
	*place = NULL;
	return 0;
}

/** size(): width and height in pixels */
static int image_size(lua_State *L)
{
	int width, height;

	ifx_image_size(get_image(L, 1), &width, &height);
	lua_pushinteger(L, width);
	lua_pushinteger(L, height);
	return 2;
}

/** info(): table about the file */
static int image_info(lua_State *L)
{
	ifx_image_t *image = get_image(L, 1);
	const gfximage_info_t *info = ifx_image_info(image);
	int width, height;

	ifx_image_size(image, &width, &height);
	lua_newtable(L);
	lua_pushinteger(L, width);
	lua_setfield(L, -2, "width");
	lua_pushinteger(L, height);
	lua_setfield(L, -2, "height");
	lua_pushstring(L, ifx_image_path(image));
	lua_setfield(L, -2, "path");
	ifx_image_size(ifx_image_source(image), &width, &height);
	lua_pushinteger(L, width);
	lua_setfield(L, -2, "source_width");
	lua_pushinteger(L, height);
	lua_setfield(L, -2, "source_height");
	if (info->format != gfximage_unknown) {
		lua_pushstring(L, gfximage_format_name(info->format));
		lua_setfield(L, -2, "format");
		lua_pushinteger(L, info->depth);
		lua_setfield(L, -2, "depth");
		lua_pushboolean(L, info->alpha);
		lua_setfield(L, -2, "alpha");
	}
	if (info->dpi_x != 0) {
		lua_pushinteger(L, info->dpi_x);
		lua_setfield(L, -2, "dpi");
	}
	return 1;
}

static int apply(lua_State *L, const char *id, int arg)
{
	ifx_image_t *image = get_image(L, 1);
	ifx_params_t *params = get_params(L, id, arg);
	ifx_image_t *result;
	errno_t rc = ifx_image_apply(image, params, &result);

	ifx_params_unref(params);
	if (rc != EOK) {
		return luaL_error(L, "%s: %s", id, rc == EINVAL ?
		    "another picture is needed" : rc == ELIMIT ?
		    "the result would be too large" : str_error(rc));
	}
	return push_image(L, result);
}

/** apply(id, parameters): new picture */
static int image_apply(lua_State *L)
{
	return apply(L, luaL_checkstring(L, 2), 3);
}

/** Function for one filter, its name is in the upvalue. */
static int image_filter(lua_State *L)
{
	return apply(L, lua_tostring(L, lua_upvalueindex(1)), 2);
}

/** Methods of pictures are also all filters. */
static int image_index(lua_State *L)
{
	lua_pushvalue(L, 2);
	if (lua_rawget(L, lua_upvalueindex(1)) != LUA_TNIL)
		return 1;
	if (lua_type(L, 2) != LUA_TSTRING ||
	    ifx_filter_find(lua_tostring(L, 2)) == NULL)
		return 0;
	lua_pushvalue(L, 2);
	lua_pushcclosure(L, image_filter, 1);
	return 1;
}

static double get_field(lua_State *L, int arg, const char *name, double def)
{
	double value = def;

	if (lua_getfield(L, arg, name) != LUA_TNIL)
		value = luaL_checknumber(L, -1);
	lua_pop(L, 1);
	return value;
}

/** Read { width, height, scale, x, y, w, h, keep }. */
static void get_request(lua_State *L, int arg, ifx_image_t *image,
    ifx_request_t *request)
{
	ifx_image_t **keep;
	int width, height;
	double w, h;

	memset(request, 0, sizeof(*request));
	request->scale = 1;
	ifx_image_size(image, &width, &height);
	if (!lua_isnoneornil(L, arg)) {
		luaL_checktype(L, arg, LUA_TTABLE);
		/* The picture should fit there */
		w = get_field(L, arg, "width", 0);
		h = get_field(L, arg, "height", 0);
		if (w > 0)
			request->scale = min(request->scale, w / width);
		if (h > 0)
			request->scale = min(request->scale, h / height);
		request->scale = get_field(L, arg, "scale", request->scale);
		request->x = get_field(L, arg, "x", 0);
		request->y = get_field(L, arg, "y", 0);
		request->w = get_field(L, arg, "w", 0);
		request->h = get_field(L, arg, "h", 0);
		(void) lua_getfield(L, arg, "keep");
		keep = luaL_testudata(L, -1, IMAGE);
		request->keep = keep != NULL ? *keep : NULL;
		lua_pop(L, 1);
		luaL_argcheck(L, request->scale > 0 && request->scale <= 1,
		    arg, "scale has to be from 0 to 1");
	}
	w = request->w > 0 ? request->w : width * request->scale;
	h = request->h > 0 ? request->h : height * request->scale;
	luaL_argcheck(L, w <= max_side && h <= max_side, arg,
	    "the result would be too large, set width");
}

/** start_render(request): work whose result can be drawn */
static int image_start_render(lua_State *L)
{
	ifx_image_t *image = get_image(L, 1);
	ifx_request_t request;
	ifx_job_t *job = NULL;
	errno_t rc;

	get_request(L, 2, image, &request);
	rc = ifx_render_start(image, &request, &job);
	return push_job(L, rc, job);
}

/** Wait for a work and return its result. */
static int finish(lua_State *L, errno_t rc, ifx_job_t *job)
{
	int count;

	if (rc != EOK)
		return push_error(L, rc);
	(void) ifx_job_wait(job);
	count = push_result(L, job);
	ifx_job_destroy(job);
	return count;
}

/** render(request): what can be drawn by canvas:image() */
static int image_render(lua_State *L)
{
	ifx_image_t *image = get_image(L, 1);
	ifx_request_t request;
	ifx_job_t *job = NULL;
	errno_t rc;

	get_request(L, 2, image, &request);
	rc = ifx_render_start(image, &request, &job);
	return finish(L, rc, job);
}

static errno_t start_save(lua_State *L, ifx_job_t **job)
{
	ifx_image_t *image = get_image(L, 1);
	const char *path = luaL_checkstring(L, 2);
	lua_Integer quality = luaL_optinteger(L, 3, 90);

	luaL_argcheck(L, quality >= 1 && quality <= 100, 3,
	    "quality has to be from 1 to 100");
	return ifx_save_start(image, path, ifx_format_of(path), quality, job);
}

/** start_save(path, quality) */
static int image_start_save(lua_State *L)
{
	ifx_job_t *job = NULL;
	errno_t rc = start_save(L, &job);

	return push_job(L, rc, job);
}

/** save(path, quality): true or nil and a message */
static int image_save(lua_State *L)
{
	ifx_job_t *job = NULL;
	errno_t rc = start_save(L, &job);

	return finish(L, rc, job);
}

/** start_histogram() */
static int image_start_histogram(lua_State *L)
{
	ifx_job_t *job = NULL;
	errno_t rc = ifx_histogram_start(get_image(L, 1), &job);

	return push_job(L, rc, job);
}

/** histogram(): { red, green, blue, light }, each has 256 counts */
static int image_histogram(lua_State *L)
{
	ifx_job_t *job = NULL;
	errno_t rc = ifx_histogram_start(get_image(L, 1), &job);

	return finish(L, rc, job);
}

/** pixel(x, y): red, green, blue and alpha from 0 to 255 */
static int image_pixel(lua_State *L)
{
	ifx_image_t *image = get_image(L, 1);
	lua_Integer x = luaL_checkinteger(L, 2);
	lua_Integer y = luaL_checkinteger(L, 3);
	ifx_request_t request = { .scale = 1, .x = x, .y = y, .w = 1, .h = 1 };
	gfximage_t pixels;
	ifx_job_t *job;
	int width, height;
	unsigned a;
	errno_t rc;

	ifx_image_size(image, &width, &height);
	luaL_argcheck(L, x >= 0 && x < width, 2, "it is not in the picture");
	luaL_argcheck(L, y >= 0 && y < height, 3, "it is not in the picture");
	rc = ifx_render_start(image, &request, &job);
	if (rc != EOK)
		return push_error(L, rc);
	rc = ifx_job_wait(job);
	if (!ifx_job_pixels(job, &pixels)) {
		ifx_job_destroy(job);
		return push_error(L, rc);
	}
	ifx_job_destroy(job);
	a = pixels.pixels[0] >> 24;
	for (int shift = 16; shift >= 0; shift -= 8) {
		unsigned c = pixels.pixels[0] >> shift & 0xff;

		lua_pushinteger(L, a > 0 ? min(c * 255 / a, 255) : 0);
	}
	lua_pushinteger(L, a);
	gfximage_fini(&pixels);
	return 4;
}

/** source(): picture without any filters */
static int image_source(lua_State *L)
{
	return push_image(L, ifx_image_ref(ifx_image_source(get_image(L, 1))));
}

static const luaL_Reg image_methods[] = {
	{ "size", image_size },
	{ "info", image_info },
	{ "apply", image_apply },
	{ "render", image_render },
	{ "start_render", image_start_render },
	{ "save", image_save },
	{ "start_save", image_start_save },
	{ "histogram", image_histogram },
	{ "start_histogram", image_start_histogram },
	{ "pixel", image_pixel },
	{ "source", image_source },
	{ NULL, NULL }
};

/*
 * Lists of filters
 */

static ifx_pipeline_t *get_pipeline(lua_State *L)
{
	return *(ifx_pipeline_t **) luaL_checkudata(L, 1, PIPELINE);
}

/** Get position of an existing filter. */
static size_t get_index(lua_State *L, ifx_pipeline_t *pipeline, int arg)
{
	lua_Integer index = luaL_checkinteger(L, arg);

	luaL_argcheck(L, index >= 1 && index <=
	    (lua_Integer) ifx_pipeline_count(pipeline), arg,
	    "there is no such filter in the pipeline");
	return index - 1;
}

static int check(lua_State *L, errno_t rc)
{
	if (rc != EOK)
		return luaL_error(L, "%s", str_error(rc));
	lua_settop(L, 1);
	return 1;
}

static int pipeline_free(lua_State *L)
{
	ifx_pipeline_t **place = luaL_checkudata(L, 1, PIPELINE);

	ifx_pipeline_destroy(*place);
	*place = NULL;
	return 0;
}

static int pipeline_count(lua_State *L)
{
	lua_pushinteger(L, ifx_pipeline_count(get_pipeline(L)));
	return 1;
}

/** add(id, parameters, position) */
static int pipeline_add(lua_State *L)
{
	ifx_pipeline_t *pipeline = get_pipeline(L);
	const char *id = luaL_checkstring(L, 2);
	lua_Integer pos = luaL_optinteger(L, 4, LUA_MAXINTEGER);
	ifx_params_t *params;
	errno_t rc;

	luaL_argcheck(L, pos >= 1, 4, "positions start at 1");
	luaL_argcheck(L, lua_isnoneornil(L, 3) || lua_istable(L, 3), 3,
	    "a table is needed");
	lua_settop(L, 3);
	params = get_params(L, id, 3);
	rc = ifx_pipeline_add(pipeline, params, pos == LUA_MAXINTEGER ?
	    SIZE_MAX : (size_t) pos - 1);
	ifx_params_unref(params);
	return check(L, rc);
}

/** get(position): { id, name, enabled, parameters } */
static int pipeline_get(lua_State *L)
{
	ifx_pipeline_t *pipeline = get_pipeline(L);
	size_t index = get_index(L, pipeline, 2);
	bool enabled;
	const ifx_params_t *params = ifx_pipeline_get(pipeline, index,
	    &enabled);
	const ifx_filter_t *filter = ifx_params_filter(params);

	lua_newtable(L);
	lua_pushstring(L, filter->id);
	lua_setfield(L, -2, "id");
	lua_pushstring(L, filter->name);
	lua_setfield(L, -2, "name");
	lua_pushboolean(L, enabled);
	lua_setfield(L, -2, "enabled");
	lua_newtable(L);
	for (size_t i = 0; i < filter->nparams; i++) {
		push_value(L, &filter->params[i], ifx_params_get(params, i));
		lua_setfield(L, -2, filter->params[i].name);
	}
	lua_setfield(L, -2, "parameters");
	return 1;
}

/** set(position, name, value) */
static int pipeline_set(lua_State *L)
{
	ifx_pipeline_t *pipeline = get_pipeline(L);
	size_t index = get_index(L, pipeline, 2);
	const char *name = luaL_checkstring(L, 3);
	const ifx_params_t *old = ifx_pipeline_get(pipeline, index, NULL);
	int param = ifx_param_find(ifx_params_filter(old), name);
	ifx_params_t *params;
	errno_t rc;

	luaL_argcheck(L, param >= 0, 3, "there is no such parameter");
	rc = ifx_params_copy(old, &params);
	if (rc != EOK)
		return check(L, rc);
	set_param(L, params, param, 4);
	rc = ifx_pipeline_replace(pipeline, index, params, param);
	ifx_params_unref(params);
	return check(L, rc);
}

static int pipeline_remove(lua_State *L)
{
	ifx_pipeline_t *pipeline = get_pipeline(L);

	return check(L, ifx_pipeline_remove(pipeline, get_index(L, pipeline,
	    2)));
}

/** move(from, to) */
static int pipeline_move(lua_State *L)
{
	ifx_pipeline_t *pipeline = get_pipeline(L);

	return check(L, ifx_pipeline_move(pipeline, get_index(L, pipeline, 2),
	    get_index(L, pipeline, 3)));
}

/** enable(position, true or false) */
static int pipeline_enable(lua_State *L)
{
	ifx_pipeline_t *pipeline = get_pipeline(L);

	return check(L, ifx_pipeline_enable(pipeline, get_index(L, pipeline,
	    2), lua_toboolean(L, 3)));
}

static int pipeline_commit(lua_State *L)
{
	ifx_pipeline_commit(get_pipeline(L));
	return 0;
}

static int pipeline_undo(lua_State *L)
{
	lua_pushboolean(L, ifx_pipeline_undo(get_pipeline(L), false));
	return 1;
}

static int pipeline_redo(lua_State *L)
{
	lua_pushboolean(L, ifx_pipeline_undo(get_pipeline(L), true));
	return 1;
}

static int pipeline_can_undo(lua_State *L)
{
	lua_pushboolean(L, ifx_pipeline_can_undo(get_pipeline(L), false));
	return 1;
}

static int pipeline_can_redo(lua_State *L)
{
	lua_pushboolean(L, ifx_pipeline_can_undo(get_pipeline(L), true));
	return 1;
}

/** apply(image, count): new picture */
static int pipeline_apply(lua_State *L)
{
	ifx_pipeline_t *pipeline = get_pipeline(L);
	ifx_image_t *image = get_image(L, 2);
	lua_Integer count = luaL_optinteger(L, 3, LUA_MAXINTEGER);
	ifx_image_t *result;
	errno_t rc;

	luaL_argcheck(L, count >= 0, 3, "wrong count");
	rc = ifx_pipeline_apply(pipeline, image, count == LUA_MAXINTEGER ?
	    SIZE_MAX : (size_t) count, &result);
	return rc == EOK ? push_image(L, result) : push_error(L, rc);
}

/** text(): JSON or nil and a message */
static int pipeline_text(lua_State *L)
{
	char *text;
	errno_t rc = ifx_pipeline_format(get_pipeline(L), &text);

	if (rc == ENOENT) {
		luaL_pushfail(L);
		lua_pushstring(L, "it uses a picture which is not in a file");
		return 2;
	}
	if (rc != EOK)
		return push_error(L, rc);
	lua_pushstring(L, text);
	free(text);
	return 1;
}

/** parse(text): the pipeline or nil and a message */
static int pipeline_parse(lua_State *L)
{
	char *problem;
	errno_t rc = ifx_pipeline_parse(get_pipeline(L), luaL_checkstring(L,
	    2), &problem);

	if (rc == EOK)
		return check(L, rc);
	if (problem == NULL)
		return push_error(L, rc);
	luaL_pushfail(L);
	lua_pushstring(L, problem);
	free(problem);
	return 2;
}

static const luaL_Reg pipeline_methods[] = {
	{ "count", pipeline_count },
	{ "add", pipeline_add },
	{ "get", pipeline_get },
	{ "set", pipeline_set },
	{ "remove", pipeline_remove },
	{ "move", pipeline_move },
	{ "enable", pipeline_enable },
	{ "commit", pipeline_commit },
	{ "undo", pipeline_undo },
	{ "redo", pipeline_redo },
	{ "can_undo", pipeline_can_undo },
	{ "can_redo", pipeline_can_redo },
	{ "apply", pipeline_apply },
	{ "text", pipeline_text },
	{ "parse", pipeline_parse },
	{ NULL, NULL }
};

/*
 * Module
 */

/** Return the opened picture. */
static int push_opened(lua_State *L, ifx_job_t *job)
{
	errno_t rc = ifx_job_wait(job);

	if (rc != EOK)
		return push_error(L, rc);
	return push_image(L, ifx_image_ref(ifx_job_image(job)));
}

/** open(path): picture or nil and a message */
static int module_open(lua_State *L)
{
	const char *path = luaL_checkstring(L, 1);
	ifx_image_t *image;
	errno_t rc = ifx_image_open(path, &image);

	return rc == EOK ? push_image(L, image) : push_error(L, rc);
}

/** start_open(path): work, its picture is returned by opened(work) */
static int module_start_open(lua_State *L)
{
	ifx_job_t *job = NULL;
	errno_t rc = ifx_open_start(luaL_checkstring(L, 1), &job);

	return push_job(L, rc, job);
}

/** opened(work): the picture from start_open() */
static int module_opened(lua_State *L)
{
	int count = push_opened(L, get_job(L));

	(void) job_free(L);
	return count;
}

/** from(picture): make a picture from ui.image() or a rendered one */
static int module_from(lua_State *L)
{
	core_image_t *from = luaL_checkudata(L, 1, CORE_IMAGE);
	gfximage_t pixels;
	ifx_image_t *image;
	errno_t rc;

	luaL_argcheck(L, from->sprite.bitmap != NULL, 1, "it is empty");
	rc = gfximage_create(from->sprite.width, from->sprite.height, &pixels);
	if (rc != EOK)
		return push_error(L, rc);
	for (size_t i = 0; i < (size_t) pixels.width * pixels.height; i++) {
		pixels.pixels[i] = from->sprite.bitmap[i] |
		    (from->sprite.alpha == ALPHA_OPAQUE ? 0xff000000 : 0);
	}
	rc = ifx_image_create(&pixels, NULL, NULL, &image);
	if (rc != EOK) {
		gfximage_fini(&pixels);
		return push_error(L, rc);
	}
	return push_image(L, image);
}

/** count(picture): histogram of a rendered picture */
static int module_count(lua_State *L)
{
	core_image_t *from = luaL_checkudata(L, 1, CORE_IMAGE);
	gfximage_t pixels = {
		.width = from->sprite.width,
		.height = from->sprite.height,
		.pixels = from->sprite.bitmap
	};
	ifx_histogram_t histogram;

	luaL_argcheck(L, pixels.pixels != NULL, 1, "it is empty");
	ifx_histogram_count(&pixels, &histogram);
	return push_histogram(L, &histogram);
}

/** opaque(picture): nothing behind a rendered picture is visible */
static int module_opaque(lua_State *L)
{
	core_image_t *image = luaL_checkudata(L, 1, CORE_IMAGE);

	lua_pushboolean(L, image->sprite.alpha == ALPHA_OPAQUE);
	return 1;
}

/** describe(filter or category): JSON */
static int module_describe(lua_State *L)
{
	char *text = ifx_describe(luaL_optstring(L, 1, NULL));

	if (text == NULL)
		return push_error(L, ENOMEM);
	lua_pushstring(L, text);
	free(text);
	return 1;
}

/** pipeline(): empty list of filters */
static int module_pipeline(lua_State *L)
{
	ifx_pipeline_t **place = lua_newuserdatauv(L, sizeof(ifx_pipeline_t *),
	    0);
	errno_t rc;

	*place = NULL;
	rc = ifx_pipeline_create(place);
	if (rc != EOK)
		return push_error(L, rc);
	luaL_setmetatable(L, PIPELINE);
	return 1;
}

static const luaL_Reg module_functions[] = {
	{ "open", module_open },
	{ "start_open", module_start_open },
	{ "opened", module_opened },
	{ "from", module_from },
	{ "count", module_count },
	{ "opaque", module_opaque },
	{ "describe", module_describe },
	{ "pipeline", module_pipeline },
	{ NULL, NULL }
};

static void add_class(lua_State *L, const char *name, const luaL_Reg *methods,
    lua_CFunction free_object)
{
	luaL_newmetatable(L, name);
	lua_newtable(L);
	luaL_setfuncs(L, methods, 0);
	lua_setfield(L, -2, "__index");
	lua_pushcfunction(L, free_object);
	lua_setfield(L, -2, "__gc");
	lua_pop(L, 1);
}

/** Open module helenos.imagefx. */
int image_module_open(lua_State *L)
{
	add_class(L, JOB, job_methods, job_free);
	add_class(L, PIPELINE, pipeline_methods, pipeline_free);
	add_class(L, IMAGE, image_methods, image_free);
	/* Filters are methods too */
	luaL_getmetatable(L, IMAGE);
	lua_getfield(L, -1, "__index");
	lua_pushcclosure(L, image_index, 1);
	lua_setfield(L, -2, "__index");
	lua_pop(L, 1);
	luaL_newlib(L, module_functions);
	return 1;
}

/** @}
 */
