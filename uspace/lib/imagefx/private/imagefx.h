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
 * @file Private parts of the library
 *
 * Colors are computed in floating point numbers. A buffer says in which form
 * it is and it is converted when a filter needs another one: light has to be
 * added in linear values (blur, sizes, exposure), but contrast, curves and
 * similar adjustments follow what people see, that is values with gamma.
 *
 * To add another backend, for example a GPU, implement ifx_tiles_run() for the
 * tree of nodes prepared by ifx_node_prepare(). Bits per channel of sources
 * and color profiles concern only the place where a source is read.
 */

#ifndef LIBIMAGEFX_PRIVATE_IMAGEFX_H
#define LIBIMAGEFX_PRIVATE_IMAGEFX_H

#include <imagefx.h>
#include <stdatomic.h>

enum {
	ifx_tile = 256,
	ifx_max_levels = 12,
	ifx_max_depth = 200,
	ifx_max_workers = 4,
	ifx_max_side = 32000,
	ifx_max_pixels = 64 * 1000 * 1000,
	ifx_spare_buffers = 12
};

/** Red, green, blue, alpha. The compiler uses SIMD where it is available. */
typedef float ifx_v4_t __attribute__((vector_size(16)));
typedef int32_t ifx_v4i_t __attribute__((vector_size(16)));

struct ifx_params {
	atomic_int refs;
	const ifx_filter_t *filter;
	ifx_value_t values[];
};

/** Picture from a file */
typedef struct {
	/** The first one is the original, others are halves of the previous */
	gfximage_t levels[ifx_max_levels];
	int nlevels;
	bool opaque;
	gfximage_info_t info;
	char *path;
} ifx_source_t;

struct ifx_image {
	atomic_int refs;
	/** Different for different contents */
	uint64_t hash;
	int width;
	int height;
	int depth;
	/** It has a source or a filter and an input */
	ifx_source_t *source;
	ifx_params_t *params;
	ifx_image_t *input;
	ifx_image_t *second;
};

/** Rectangle of pixels */
typedef struct {
	int x;
	int y;
	int w;
	int h;
	ifx_v4_t *px;
	/** Allocated size in pixels */
	size_t size;
	/** Without gamma */
	bool linear;
	/** Colors are multiplied by alpha */
	bool premult;
	bool opaque;
} ifx_buf_t;

/** Kept intermediate picture */
typedef struct {
	int refs;
	uint64_t hash;
	uint64_t used;
	ifx_buf_t buf;
} ifx_kept_t;

/** Picture during one rendering */
typedef struct ifx_node {
	const ifx_image_t *image;
	struct ifx_node *in;
	struct ifx_node *second;
	double scale;
	/** Size in this scale */
	int w;
	int h;
	/** Data of the filter */
	void *data;
	ifx_kept_t *kept;
	/** Smaller version of the source */
	const gfximage_t *level;
} ifx_node_t;

/** Thread which computes */
typedef struct {
	/** Work which can be cancelled or @c NULL */
	const atomic_bool *cancel;
	errno_t rc;
	/** Buffers for the next use */
	ifx_buf_t spare[ifx_spare_buffers];
} ifx_worker_t;

/** Tile was computed: destination, tile */
typedef void (*ifx_sink_t)(void *, ifx_buf_t *);

/** Implementation of a filter */
typedef struct ifx_ops {
	/** Size of the result, by default the same: node with sizes in w, h */
	void (*size)(const ifx_params_t *, double, int, int, int *, int *);
	/** Prepare data for rendering, called once */
	errno_t (*prepare)(ifx_worker_t *, ifx_node_t *);
	/** Change pixels, others do not matter. Colors are not multiplied. */
	void (*point)(const ifx_node_t *, ifx_buf_t *);
	/** It is done in linear values */
	bool linear;
	/** Compute a rectangle, for filters where point is not enough */
	bool (*run)(ifx_worker_t *, const ifx_node_t *, ifx_buf_t *);
} ifx_ops_t;

/** What is behind the edge of a picture */
typedef enum {
	ifx_edge_repeat,
	ifx_edge_clear
} ifx_edge_t;

static inline double ifx_num(const ifx_node_t *node, int i)
{
	return node->image->params->values[i].list[0];
}

static inline ifx_v4_t ifx_set1(float value)
{
	return (ifx_v4_t) { value, value, value, value };
}

/** Choose by a mask from a comparison. */
static inline ifx_v4_t ifx_select(ifx_v4i_t mask, ifx_v4_t a, ifx_v4_t b)
{
	return (ifx_v4_t) ((mask & (ifx_v4i_t) a) | (~mask & (ifx_v4i_t) b));
}

static inline ifx_v4_t ifx_min(ifx_v4_t a, ifx_v4_t b)
{
	return ifx_select(a < b, a, b);
}

static inline ifx_v4_t ifx_max(ifx_v4_t a, ifx_v4_t b)
{
	return ifx_select(a > b, a, b);
}

static inline float ifx_clampf(float value, float low, float high)
{
	return value < low ? low : value > high ? high : value;
}

static inline int ifx_clamp(int value, int low, int high)
{
	return value < low ? low : value > high ? high : value;
}

/* color.c */
extern void ifx_color_init(void);
extern float ifx_to_linear(float);
extern float ifx_to_gamma(float);
extern void ifx_convert(ifx_buf_t *, bool, bool);
extern ifx_v4_t ifx_color_value(double, bool);
extern uint32_t ifx_pack(ifx_v4_t);

/* engine.c */
extern bool ifx_buf_init(ifx_worker_t *, ifx_buf_t *, int, int, int, int);
extern void ifx_buf_fini(ifx_worker_t *, ifx_buf_t *);
extern void ifx_worker_fini(ifx_worker_t *);
extern bool ifx_eval(ifx_worker_t *, const ifx_node_t *, ifx_buf_t *, int, int,
    int, int);
extern bool ifx_eval_around(ifx_worker_t *, const ifx_node_t *, ifx_edge_t,
    bool, bool, ifx_buf_t *, int, int, int, int);
extern errno_t ifx_node_prepare(ifx_worker_t *, const ifx_image_t *, double,
    ifx_node_t **);
extern void ifx_node_destroy(ifx_node_t *);
extern ifx_kept_t *ifx_kept_find(uint64_t, int, int);
extern void ifx_kept_release(ifx_kept_t *);
extern bool ifx_kept_add(const ifx_image_t *, ifx_buf_t *);
extern void ifx_engine_init(void);
extern void ifx_size_at(const ifx_image_t *, double, int *, int *);

/* blur.c */
extern bool ifx_blur(ifx_worker_t *, const ifx_node_t *, double, ifx_edge_t,
    bool, ifx_buf_t *, int, int, int, int);

/* filter.c */
extern errno_t ifx_apply(ifx_image_t *, const char *, const double *, size_t,
    ifx_image_t **);

extern const ifx_ops_t ifx_brightness_ops;
extern const ifx_ops_t ifx_contrast_ops;
extern const ifx_ops_t ifx_saturation_ops;
extern const ifx_ops_t ifx_exposure_ops;
extern const ifx_ops_t ifx_gamma_ops;
extern const ifx_ops_t ifx_temperature_ops;
extern const ifx_ops_t ifx_hue_ops;
extern const ifx_ops_t ifx_grayscale_ops;
extern const ifx_ops_t ifx_sepia_ops;
extern const ifx_ops_t ifx_invert_ops;
extern const ifx_ops_t ifx_white_ops;
extern const ifx_ops_t ifx_levels_ops;
extern const ifx_ops_t ifx_curves_ops;
extern const ifx_ops_t ifx_matrix_ops;
extern const ifx_ops_t ifx_gaussian_ops;
extern const ifx_ops_t ifx_box_ops;
extern const ifx_ops_t ifx_motion_ops;
extern const ifx_ops_t ifx_sharpen_ops;
extern const ifx_ops_t ifx_unsharp_ops;
extern const ifx_ops_t ifx_crop_ops;
extern const ifx_ops_t ifx_resize_ops;
extern const ifx_ops_t ifx_rotate_ops;
extern const ifx_ops_t ifx_flip_h_ops;
extern const ifx_ops_t ifx_flip_v_ops;
extern const ifx_ops_t ifx_affine_ops;
extern const ifx_ops_t ifx_perspective_ops;
extern const ifx_ops_t ifx_blend_ops;
extern const ifx_ops_t ifx_multiply_ops;
extern const ifx_ops_t ifx_screen_ops;
extern const ifx_ops_t ifx_overlay_ops;
extern const ifx_ops_t ifx_darken_ops;
extern const ifx_ops_t ifx_lighten_ops;
extern const ifx_ops_t ifx_difference_ops;
extern const ifx_ops_t ifx_mask_ops;
extern const ifx_ops_t ifx_edges_ops;
extern const ifx_ops_t ifx_emboss_ops;
extern const ifx_ops_t ifx_pixelate_ops;
extern const ifx_ops_t ifx_vignette_ops;
extern const ifx_ops_t ifx_shadow_ops;
extern const ifx_ops_t ifx_threshold_ops;
extern const ifx_ops_t ifx_posterize_ops;
extern const ifx_ops_t ifx_denoise_ops;
extern const ifx_ops_t ifx_equalize_ops;
extern const ifx_ops_t ifx_chroma_ops;

#endif

/** @}
 */
