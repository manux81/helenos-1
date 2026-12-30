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
 * @file Processing of pictures by chains of filters
 *
 * A picture (ifx_image_t) never changes. A filter takes a picture and makes a
 * new one, which only remembers what has to be done. Pixels are computed when
 * they are needed, only those which are needed and in the needed size, by
 * threads which do not block the program.
 *
 * ifx_pipeline_t is a list of filters which can be edited, with undo, and
 * applied to any picture.
 */

#ifndef LIBIMAGEFX_IMAGEFX_H
#define LIBIMAGEFX_IMAGEFX_H

#include <errno.h>
#include <gfximage/image.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum {
	/** Numbers in one parameter */
	ifx_max_list = 32
};

/** Type of a parameter */
typedef enum {
	ifx_float,
	ifx_int,
	/** Zero or one */
	ifx_bool,
	/** Position in the list of choices */
	ifx_choice,
	/** 0xRRGGBB */
	ifx_color,
	/** Pairs x, y */
	ifx_points,
	/** Fixed count of numbers */
	ifx_numbers,
	/** Another picture */
	ifx_picture
} ifx_type_t;

/** Description of a parameter */
typedef struct {
	const char *name;
	/** Explanation */
	const char *text;
	ifx_type_t type;
	/** Default value and the range */
	double def;
	double min;
	double max;
	/** For example px, or @c NULL */
	const char *unit;
	/** Names separated by commas for ifx_choice */
	const char *choices;
	/** Default for ifx_points and ifx_numbers */
	const double *list;
	size_t count;
} ifx_param_t;

typedef struct ifx_image ifx_image_t;
struct ifx_ops;

/** Filter */
typedef struct {
	const char *id;
	const char *name;
	const char *text;
	const char *category;
	const ifx_param_t *params;
	size_t nparams;
	/** How it is done, private */
	const struct ifx_ops *ops;
} ifx_filter_t;

/** Value of a parameter */
typedef struct {
	size_t count;
	double list[ifx_max_list];
	ifx_image_t *image;
} ifx_value_t;

typedef struct ifx_params ifx_params_t;
typedef struct ifx_pipeline ifx_pipeline_t;
typedef struct ifx_job ifx_job_t;

/** Part of a picture which should be computed */
typedef struct {
	/** Size against the full one, up to one */
	double scale;
	/** Rectangle in the picture of that size, zero size is everything */
	int x;
	int y;
	int w;
	int h;
	/** Intermediate picture worth keeping for next requests or @c NULL */
	ifx_image_t *keep;
} ifx_request_t;

/** Counts of values 0 to 255 of red, green, blue and luminance */
typedef struct {
	uint32_t count[4][256];
} ifx_histogram_t;

/*
 * Filters
 */

extern const ifx_filter_t *ifx_filter_get(size_t);
extern const ifx_filter_t *ifx_filter_find(const char *);
extern int ifx_param_find(const ifx_filter_t *, const char *);
extern char *ifx_describe(const char *);

extern errno_t ifx_params_create(const ifx_filter_t *, ifx_params_t **);
extern errno_t ifx_params_copy(const ifx_params_t *, ifx_params_t **);
extern ifx_params_t *ifx_params_ref(ifx_params_t *);
extern void ifx_params_unref(ifx_params_t *);
extern const ifx_filter_t *ifx_params_filter(const ifx_params_t *);
extern const ifx_value_t *ifx_params_get(const ifx_params_t *, size_t);
extern errno_t ifx_params_set(ifx_params_t *, size_t, const double *, size_t);
extern errno_t ifx_params_set_choice(ifx_params_t *, size_t, const char *);
extern errno_t ifx_params_set_image(ifx_params_t *, size_t, ifx_image_t *);

/*
 * Pictures
 */

extern errno_t ifx_image_create(gfximage_t *, const gfximage_info_t *,
    const char *, ifx_image_t **);
extern errno_t ifx_image_open(const char *, ifx_image_t **);
extern ifx_image_t *ifx_image_ref(ifx_image_t *);
extern void ifx_image_unref(ifx_image_t *);
extern errno_t ifx_image_apply(ifx_image_t *, ifx_params_t *, ifx_image_t **);
extern void ifx_image_size(const ifx_image_t *, int *, int *);
extern const char *ifx_image_path(const ifx_image_t *);
extern const gfximage_info_t *ifx_image_info(const ifx_image_t *);
extern ifx_image_t *ifx_image_source(ifx_image_t *);

/*
 * Work in the background
 */

extern errno_t ifx_open_start(const char *, ifx_job_t **);
extern errno_t ifx_render_start(ifx_image_t *, const ifx_request_t *,
    ifx_job_t **);
extern errno_t ifx_histogram_start(ifx_image_t *, ifx_job_t **);
extern errno_t ifx_save_start(ifx_image_t *, const char *, gfximage_format_t,
    unsigned, ifx_job_t **);
extern bool ifx_job_done(const ifx_job_t *);
extern double ifx_job_progress(const ifx_job_t *);
extern void ifx_job_cancel(ifx_job_t *);
extern errno_t ifx_job_wait(ifx_job_t *);
extern errno_t ifx_job_result(const ifx_job_t *);
extern ifx_image_t *ifx_job_image(ifx_job_t *);
extern bool ifx_job_pixels(ifx_job_t *, gfximage_t *);
extern const ifx_histogram_t *ifx_job_histogram(const ifx_job_t *);
extern void ifx_job_destroy(ifx_job_t *);

extern void ifx_histogram_count(const gfximage_t *, ifx_histogram_t *);
extern gfximage_format_t ifx_format_of(const char *);

/*
 * Lists of filters
 */

extern errno_t ifx_pipeline_create(ifx_pipeline_t **);
extern void ifx_pipeline_destroy(ifx_pipeline_t *);
extern size_t ifx_pipeline_count(const ifx_pipeline_t *);
extern const ifx_params_t *ifx_pipeline_get(const ifx_pipeline_t *, size_t,
    bool *);
extern errno_t ifx_pipeline_add(ifx_pipeline_t *, ifx_params_t *, size_t);
extern errno_t ifx_pipeline_remove(ifx_pipeline_t *, size_t);
extern errno_t ifx_pipeline_move(ifx_pipeline_t *, size_t, size_t);
extern errno_t ifx_pipeline_enable(ifx_pipeline_t *, size_t, bool);
extern errno_t ifx_pipeline_replace(ifx_pipeline_t *, size_t, ifx_params_t *,
    size_t);
extern void ifx_pipeline_commit(ifx_pipeline_t *);
extern bool ifx_pipeline_undo(ifx_pipeline_t *, bool);
extern bool ifx_pipeline_can_undo(const ifx_pipeline_t *, bool);
extern errno_t ifx_pipeline_apply(const ifx_pipeline_t *, ifx_image_t *,
    size_t, ifx_image_t **);
extern errno_t ifx_pipeline_format(const ifx_pipeline_t *, char **);
extern errno_t ifx_pipeline_parse(ifx_pipeline_t *, const char *, char **);

#endif

/** @}
 */
