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
 * @file Computing of pixels
 *
 * The result is computed by tiles. Each tile asks the last filter for its
 * pixels, that one asks the filter before for what it needs and so on to the
 * source. Therefore only small buffers are needed, regardless of the size of
 * the picture and of the number of filters.
 */

#pragma GCC optimize("O3")

#include <macros.h>
#include <math.h>
#include <mem.h>
#include <stdlib.h>
#include "../private/futex.h"
#include "../private/imagefx.h"

enum {
	kept_count = 4,
	/** The largest kept picture and all of them, in pixels */
	kept_pixels = 1500 * 1000,
	kept_total = 3000 * 1000
};

/** Intermediate pictures for next renderings */
static ifx_kept_t *kept[kept_count];
static futex_t kept_lock;
static uint64_t kept_time;
/** Smaller versions of sources are being made */
static futex_t level_lock;

void ifx_engine_init(void)
{
	(void) futex_initialize(&kept_lock, 1);
	(void) futex_initialize(&level_lock, 1);
	ifx_color_init();
}

/*
 * Buffers
 */

/** Get a buffer for a rectangle, its contents are not defined. */
bool ifx_buf_init(ifx_worker_t *worker, ifx_buf_t *buf, int x, int y, int w,
    int h)
{
	size_t size = (size_t) w * h;
	int best = -1;

	memset(buf, 0, sizeof(*buf));
	buf->x = x;
	buf->y = y;
	buf->w = w;
	buf->h = h;
	for (int i = 0; i < ifx_spare_buffers; i++) {
		ifx_buf_t *spare = &worker->spare[i];

		if (spare->px != NULL && spare->size >= size && (best < 0 ||
		    spare->size < worker->spare[best].size))
			best = i;
	}
	/* Do not use a huge buffer for something small */
	if (best >= 0 && worker->spare[best].size / 8 <= size) {
		buf->px = worker->spare[best].px;
		buf->size = worker->spare[best].size;
		worker->spare[best].px = NULL;
		return true;
	}
	buf->px = memalign(16, max(size, 1) * sizeof(ifx_v4_t));
	buf->size = size;
	if (buf->px == NULL)
		worker->rc = ENOMEM;
	return buf->px != NULL;
}

/** Return a buffer. */
void ifx_buf_fini(ifx_worker_t *worker, ifx_buf_t *buf)
{
	int place = 0;

	if (buf->px == NULL)
		return;
	/* Replace the smallest one */
	for (int i = 0; i < ifx_spare_buffers; i++) {
		if (worker->spare[i].px == NULL) {
			place = i;
			break;
		}
		if (worker->spare[i].size < worker->spare[place].size)
			place = i;
	}
	free(worker->spare[place].px);
	worker->spare[place] = *buf;
	buf->px = NULL;
}

void ifx_worker_fini(ifx_worker_t *worker)
{
	for (int i = 0; i < ifx_spare_buffers; i++) {
		free(worker->spare[i].px);
		worker->spare[i].px = NULL;
	}
}

/*
 * Kept intermediate pictures
 */

void ifx_kept_release(ifx_kept_t *item)
{
	bool last;

	futex_lock(&kept_lock);
	last = --item->refs == 0;
	futex_unlock(&kept_lock);
	if (last) {
		free(item->buf.px);
		free(item);
	}
}

/** Find a kept picture, it has to be released. */
ifx_kept_t *ifx_kept_find(uint64_t hash, int w, int h)
{
	ifx_kept_t *found = NULL;

	futex_lock(&kept_lock);
	for (int i = 0; i < kept_count; i++) {
		if (kept[i] != NULL && kept[i]->hash == hash &&
		    kept[i]->buf.w == w && kept[i]->buf.h == h) {
			found = kept[i];
			found->refs++;
			found->used = ++kept_time;
			break;
		}
	}
	futex_unlock(&kept_lock);
	return found;
}

/** Keep a picture, the buffer belongs to the list after success. */
bool ifx_kept_add(const ifx_image_t *image, ifx_buf_t *buf)
{
	ifx_kept_t *item = calloc(1, sizeof(ifx_kept_t));
	ifx_kept_t *old[kept_count];
	int count = 0;

	if (item == NULL)
		return false;
	item->refs = 1;
	item->hash = image->hash;
	item->buf = *buf;

	futex_lock(&kept_lock);
	item->used = ++kept_time;
	while (true) {
		size_t total = (size_t) buf->w * buf->h;
		int oldest = -1;
		int empty = -1;

		for (int i = 0; i < kept_count; i++) {
			if (kept[i] == NULL) {
				empty = i;
				continue;
			}
			total += (size_t) kept[i]->buf.w * kept[i]->buf.h;
			if (oldest < 0 || kept[i]->used < kept[oldest]->used)
				oldest = i;
		}
		if (empty >= 0 && (total <= kept_total || oldest < 0)) {
			kept[empty] = item;
			break;
		}
		old[count++] = kept[oldest];
		kept[oldest] = NULL;
	}
	futex_unlock(&kept_lock);
	for (int i = 0; i < count; i++)
		ifx_kept_release(old[i]);
	return true;
}

/*
 * Tree for one rendering
 */

/** Make a half of a picture. */
static bool make_half(const gfximage_t *from, gfximage_t *to)
{
	static const int shift[] = { 16, 8, 0, 24 };
	int w = (from->width + 1) / 2;
	int h = (from->height + 1) / 2;

	if (gfximage_create(w, h, to) != EOK)
		return false;
	for (int y = 0; y < h; y++) {
		const uint32_t *a = from->pixels + (size_t) from->width * 2 * y;
		const uint32_t *b = 2 * y + 1 < from->height ? a +
		    from->width : a;

		for (int x = 0; x < w; x++) {
			int x1 = min(2 * x + 1, from->width - 1);
			uint32_t px[] = { a[2 * x], a[x1], b[2 * x], b[x1] };
			uint32_t result = 0;

			for (int c = 0; c < 4; c++) {
				float sum = 0;

				for (int i = 0; i < 4; i++) {
					float v = (px[i] >> shift[c] & 0xff) *
					    (1 / 255.0f);

					sum += c < 3 ? ifx_to_linear(v) : v;
				}
				sum /= 4;
				if (c < 3)
					sum = ifx_to_gamma(sum);
				result |= (uint32_t) (sum * 255 + 0.5f) <<
				    shift[c];
			}
			to->pixels[(size_t) w * y + x] = result;
		}
	}
	return true;
}

/** Choose a version of the source for a scale. */
static const gfximage_t *get_level(ifx_source_t *source, double scale)
{
	int level = 0;

	while (scale <= 0.5 && level < ifx_max_levels - 1 &&
	    source->levels[0].width >> level > 1 &&
	    source->levels[0].height >> level > 1) {
		scale *= 2;
		level++;
	}
	futex_lock(&level_lock);
	while (source->nlevels <= level && make_half(&source->levels[
	    source->nlevels - 1], &source->levels[source->nlevels]))
		source->nlevels++;
	level = min(level, source->nlevels - 1);
	futex_unlock(&level_lock);
	return &source->levels[level];
}

void ifx_node_destroy(ifx_node_t *node)
{
	while (node != NULL) {
		ifx_node_t *in = node->in;

		ifx_node_destroy(node->second);
		if (node->kept != NULL)
			ifx_kept_release(node->kept);
		free(node->data);
		free(node);
		node = in;
	}
}

/** Prepare a picture for computing of its pixels.
 *
 * @param worker Thread
 * @param image Picture
 * @param scale Size against the full one
 * @param rnode Place to store new tree
 */
errno_t ifx_node_prepare(ifx_worker_t *worker, const ifx_image_t *image,
    double scale, ifx_node_t **rnode)
{
	ifx_node_t *node = calloc(1, sizeof(ifx_node_t));
	const ifx_ops_t *ops;
	errno_t rc = EOK;

	if (node == NULL)
		return ENOMEM;
	node->image = image;
	node->scale = scale;
	ifx_size_at(image, scale, &node->w, &node->h);
	if (image->source != NULL) {
		node->level = get_level(image->source, scale);
		*rnode = node;
		return EOK;
	}
	node->kept = ifx_kept_find(image->hash, node->w, node->h);
	if (node->kept != NULL) {
		*rnode = node;
		return EOK;
	}

	rc = ifx_node_prepare(worker, image->input, scale, &node->in);
	if (rc == EOK && image->second != NULL) {
		rc = ifx_node_prepare(worker, image->second, scale,
		    &node->second);
	}
	ops = image->params->filter->ops;
	if (rc == EOK && ops->prepare != NULL)
		rc = ops->prepare(worker, node);
	if (rc != EOK) {
		ifx_node_destroy(node);
		return rc;
	}
	*rnode = node;
	return EOK;
}

/*
 * Pixels
 */

static inline ifx_v4_t unpack(uint32_t p)
{
	ifx_v4i_t v = { p >> 16 & 0xff, p >> 8 & 0xff, p & 0xff, p >> 24 };

	return __builtin_convertvector(v, ifx_v4_t) * ifx_set1(1 / 255.0f);
}

/** Read pixels of a source. */
static bool read_source(ifx_worker_t *worker, const ifx_node_t *node,
    ifx_buf_t *buf, int x, int y, int w, int h)
{
	const gfximage_t *src = node->level;
	float sx = (float) src->width / node->w;
	float sy = (float) src->height / node->h;

	if (!ifx_buf_init(worker, buf, x, y, w, h))
		return false;
	buf->premult = true;
	buf->opaque = node->image->source->opaque;
	for (int j = 0; j < h; j++) {
		ifx_v4_t *out = buf->px + (size_t) w * j;
		const uint32_t *a, *b;
		float fy;
		int iy;

		if (src->width == node->w && src->height == node->h) {
			a = src->pixels + (size_t) src->width * (y + j) + x;
			for (int i = 0; i < w; i++)
				out[i] = unpack(a[i]);
			continue;
		}
		fy = max((y + j + 0.5f) * sy - 0.5f, 0);
		iy = min((int) fy, src->height - 1);
		fy -= iy;
		a = src->pixels + (size_t) src->width * iy;
		b = iy + 1 < src->height ? a + src->width : a;
		for (int i = 0; i < w; i++) {
			float fx = max((x + i + 0.5f) * sx - 0.5f, 0);
			int ix = min((int) fx, src->width - 1);
			int ix1 = min(ix + 1, src->width - 1);
			ifx_v4_t top, bottom;

			fx -= ix;
			top = unpack(a[ix]) * ifx_set1(1 - fx) +
			    unpack(a[ix1]) * ifx_set1(fx);
			bottom = unpack(b[ix]) * ifx_set1(1 - fx) +
			    unpack(b[ix1]) * ifx_set1(fx);
			out[i] = top * ifx_set1(1 - fy) + bottom *
			    ifx_set1(fy);
		}
	}
	return true;
}

/** Copy a rectangle from another buffer. */
static bool copy_part(ifx_worker_t *worker, const ifx_buf_t *from,
    ifx_buf_t *buf, int x, int y, int w, int h)
{
	if (!ifx_buf_init(worker, buf, x, y, w, h))
		return false;
	buf->linear = from->linear;
	buf->premult = from->premult;
	buf->opaque = from->opaque;
	for (int j = 0; j < h; j++) {
		memcpy(buf->px + (size_t) w * j, from->px + (size_t) from->w *
		    (y + j - from->y) + x - from->x, w * sizeof(ifx_v4_t));
	}
	return true;
}

/** Compute a rectangle of a picture, it must not go beyond its edges.
 *
 * @param worker Thread
 * @param node Picture
 * @param buf Place to store new buffer, in any form
 * @return @c false if it was cancelled or there is not enough memory
 */
bool ifx_eval(ifx_worker_t *worker, const ifx_node_t *node, ifx_buf_t *buf,
    int x, int y, int w, int h)
{
	const ifx_ops_t *ops;

	if (worker->cancel != NULL && atomic_load(worker->cancel)) {
		worker->rc = EINTR;
		return false;
	}
	if (node->kept != NULL)
		return copy_part(worker, &node->kept->buf, buf, x, y, w, h);
	if (node->level != NULL)
		return read_source(worker, node, buf, x, y, w, h);

	ops = node->image->params->filter->ops;
	if (ops->run != NULL) {
		if (!ifx_buf_init(worker, buf, x, y, w, h))
			return false;
		if (ops->run(worker, node, buf))
			return true;
		ifx_buf_fini(worker, buf);
		return false;
	}
	if (!ifx_eval(worker, node->in, buf, x, y, w, h))
		return false;
	ifx_convert(buf, ops->linear, false);
	ops->point(node, buf);
	return true;
}

/** Compute a rectangle which can go beyond edges of a picture.
 *
 * @param worker Thread
 * @param node Picture
 * @param edge What is there
 * @param linear Values without gamma are needed
 * @param premult Colors multiplied by alpha are needed
 * @param buf Place to store new buffer
 */
bool ifx_eval_around(ifx_worker_t *worker, const ifx_node_t *node,
    ifx_edge_t edge, bool linear, bool premult, ifx_buf_t *buf, int x, int y,
    int w, int h)
{
	int x0 = ifx_clamp(x, 0, node->w - 1);
	int y0 = ifx_clamp(y, 0, node->h - 1);
	int x1 = ifx_clamp(x + w, x0 + 1, node->w);
	int y1 = ifx_clamp(y + h, y0 + 1, node->h);
	ifx_buf_t part;

	if (!ifx_eval(worker, node, &part, x0, y0, x1 - x0, y1 - y0))
		return false;
	ifx_convert(&part, linear, premult);
	if (x0 == x && y0 == y && part.w == w && part.h == h) {
		*buf = part;
		return true;
	}
	if (!ifx_buf_init(worker, buf, x, y, w, h)) {
		ifx_buf_fini(worker, &part);
		return false;
	}
	buf->linear = linear;
	buf->premult = premult;
	buf->opaque = part.opaque && edge == ifx_edge_repeat;
	for (int j = 0; j < h; j++) {
		ifx_v4_t *out = buf->px + (size_t) w * j;
		int row = ifx_clamp(y + j, y0, y1 - 1);
		const ifx_v4_t *in = part.px + (size_t) part.w * (row - y0);
		int left = ifx_clamp(x0 - x, 0, w);
		int right = ifx_clamp(x1 - x, left, w);

		if (edge == ifx_edge_clear && row != y + j) {
			memset(out, 0, w * sizeof(ifx_v4_t));
			continue;
		}
		memcpy(out + left, in + (x + left - x0), (right - left) *
		    sizeof(ifx_v4_t));
		for (int i = 0; i < left; i++)
			out[i] = edge == ifx_edge_clear ? ifx_set1(0) : in[0];
		for (int i = right; i < w; i++) {
			out[i] = edge == ifx_edge_clear ? ifx_set1(0) :
			    in[part.w - 1];
		}
	}
	ifx_buf_fini(worker, &part);
	return true;
}

/** @}
 */
