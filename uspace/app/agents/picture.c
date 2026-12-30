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

/** @addtogroup agents
 * @{
 */
/**
 * @file Tool which changes pictures
 *
 * Agents find filters and their parameters in descriptions from the library
 * imagefx, nothing about them is written here.
 */

#include <errno.h>
#include <fibril.h>
#include <imagefx.h>
#include <stdio.h>
#include <stdlib.h>
#include <str.h>
#include <str_error.h>
#include <vfs/vfs.h>
#include "picture.h"

enum {
	quality = 92
};

/** Read filters and explain what is wrong. */
static ifx_pipeline_t *parse(const char *text, strbuf_t *out)
{
	ifx_pipeline_t *pipeline;
	char *problem = NULL;
	errno_t rc = ifx_pipeline_create(&pipeline);

	if (rc == EOK) {
		rc = ifx_pipeline_parse(pipeline, text, &problem);
		if (rc == EOK)
			return pipeline;
		ifx_pipeline_destroy(pipeline);
	}
	strbuf_add(out, problem != NULL ? problem : str_error(rc));
	free(problem);
	return NULL;
}

/** Decide what is going to be done, see tool_plan(). */
bool picture_plan(const json_t *args, tool_plan_t *plan, strbuf_t *out)
{
	const char *action = json_str(args, "action");
	const char *source = json_str(args, "source");
	const char *target = json_str(args, "target");
	ifx_pipeline_t *pipeline;
	vfs_stat_t stat;
	char *path;

	if (str_cmp(action, "filters") == 0) {
		(void) snprintf(plan->summary, sizeof(plan->summary),
		    "Looking at filters for pictures");
		return true;
	}
	path = tool_check_path(source, out);
	if (path == NULL)
		return false;
	free(path);
	if (str_cmp(action, "info") == 0) {
		(void) snprintf(plan->summary, sizeof(plan->summary),
		    "Looking at %s", source);
		return true;
	}
	if (str_cmp(action, "apply") != 0) {
		strbuf_add(out, "Unknown action.");
		return false;
	}

	/* Do not ask the user about something that cannot be done */
	path = tool_check_path(target, out);
	if (path == NULL)
		return false;
	if (ifx_format_of(path) == gfximage_unknown) {
		strbuf_add(out, "The target has to end by .png, .jpg, .bmp or "
		    ".tif.");
		free(path);
		return false;
	}
	pipeline = parse(json_str(args, "filters"), out);
	if (pipeline == NULL) {
		free(path);
		return false;
	}
	plan->ask = true;
	(void) snprintf(plan->summary, sizeof(plan->summary), "%s %s",
	    vfs_stat_path(path, &stat) == EOK ? "Replace" : "Create", path);
	strbuf_printf(&plan->detail, "From %s with filters:\n", source);
	for (size_t i = 0; i < ifx_pipeline_count(pipeline); i++) {
		strbuf_printf(&plan->detail, "%s\n", ifx_params_filter(
		    ifx_pipeline_get(pipeline, i, NULL))->name);
	}
	ifx_pipeline_destroy(pipeline);
	free(path);
	return true;
}

static bool save(const char *source, const char *target, const char *filters,
    const bool *cancel, strbuf_t *out)
{
	ifx_pipeline_t *pipeline = parse(filters, out);
	ifx_image_t *image = NULL;
	ifx_image_t *result = NULL;
	ifx_job_t *job;
	int width, height;
	errno_t rc;

	if (pipeline == NULL)
		return false;
	rc = ifx_image_open(source, &image);
	if (rc != EOK) {
		strbuf_printf(out, "Cannot open %s: ", source);
	} else {
		rc = ifx_pipeline_apply(pipeline, image, SIZE_MAX, &result);
		ifx_image_unref(image);
	}
	ifx_pipeline_destroy(pipeline);
	if (rc == EOK) {
		rc = ifx_save_start(result, target, ifx_format_of(target),
		    quality, &job);
	}
	if (rc == EOK) {
		while (!ifx_job_done(job)) {
			if (*cancel)
				ifx_job_cancel(job);
			fibril_usleep(20000);
		}
		rc = ifx_job_result(job);
		ifx_job_destroy(job);
	}
	if (rc == EOK) {
		ifx_image_size(result, &width, &height);
		strbuf_printf(out, "%s was saved, %d x %d pixels.", target,
		    width, height);
	} else {
		strbuf_add(out, str_error(rc));
	}
	ifx_image_unref(result);
	return rc == EOK;
}

static bool info(const char *path, strbuf_t *out)
{
	const gfximage_info_t *file;
	ifx_image_t *image;
	int width, height;
	errno_t rc = ifx_image_open(path, &image);

	if (rc != EOK) {
		strbuf_printf(out, "Cannot open %s: %s", path, str_error(rc));
		return false;
	}
	ifx_image_size(image, &width, &height);
	file = ifx_image_info(image);
	strbuf_printf(out, "%s, %d x %d pixels, %u bits per pixel%s",
	    gfximage_format_name(file->format), width, height, file->depth,
	    file->alpha ? ", with transparency" : "");
	ifx_image_unref(image);
	return true;
}

/** Do it, see tool_run(). */
bool picture_run(const json_t *args, const bool *cancel, strbuf_t *out)
{
	const char *action = json_str(args, "action");
	const char *what = json_str(args, "filters");
	char *source, *target;
	char *text;
	bool ok = false;

	if (str_cmp(action, "filters") == 0) {
		text = ifx_describe(what[0] != '\0' ? what : NULL);
		if (text == NULL)
			return false;
		strbuf_add(out, text);
		free(text);
		return true;
	}
	source = tool_check_path(json_str(args, "source"), out);
	if (source == NULL)
		return false;
	if (str_cmp(action, "info") == 0) {
		ok = info(source, out);
	} else {
		target = tool_check_path(json_str(args, "target"), out);
		if (target != NULL)
			ok = save(source, target, what, cancel, out);
		free(target);
	}
	free(source);
	return ok;
}

/** @}
 */
