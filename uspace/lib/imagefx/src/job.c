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
 * @file Work in the background
 *
 * Threads only compute. Files are read and written by fibrils of the program,
 * because IPC belongs to them.
 */

#include <fibril.h>
#include <macros.h>
#include <mem.h>
#include <stats.h>
#include <stdio.h>
#include <stdlib.h>
#include <str.h>
#include <vfs/vfs.h>
#include "../private/futex.h"
#include "../private/imagefx.h"

typedef enum {
	kind_open,
	kind_render,
	kind_histogram,
	kind_save
} job_kind_t;

struct ifx_job {
	/** Next one in the queue */
	struct ifx_job *next;
	/** The program and the one who works on it */
	atomic_int refs;
	job_kind_t kind;
	atomic_bool cancel;
	/** Computing has ended */
	atomic_bool computed;
	atomic_bool done;
	errno_t rc;

	char *path;
	ifx_image_t *image;
	ifx_request_t request;
	gfximage_format_t format;
	unsigned quality;
	/** Contents of the file */
	void *data;
	size_t size;

	gfximage_t pixels;
	ifx_histogram_t histogram;

	/** Tiles which are being computed */
	const ifx_node_t *node;
	ifx_sink_t sink;
	int x;
	int y;
	int w;
	int h;
	int ntiles;
	atomic_int next_tile;
	atomic_int busy;
	atomic_int error;
	/** Buffer for a kept picture */
	ifx_buf_t keep;
};

static futex_t queue_lock;
/** Something was added */
static futex_t news;
static ifx_job_t *queue;
/** Work where other threads can help */
static ifx_job_t *shared;
static int workers;
static bool initialized;

static void job_release(ifx_job_t *job)
{
	if (atomic_fetch_sub(&job->refs, 1) > 1)
		return;
	ifx_image_unref(job->image);
	ifx_image_unref(job->request.keep);
	gfximage_fini(&job->pixels);
	free(job->data);
	free(job->path);
	free(job);
}

/*
 * Tiles
 */

static void sink_pixels(void *arg, ifx_buf_t *buf)
{
	ifx_job_t *job = arg;

	ifx_convert(buf, false, false);
	for (int y = 0; y < buf->h; y++) {
		uint32_t *out = job->pixels.pixels + (size_t) job->w * (buf->y -
		    job->y + y) + buf->x - job->x;
		const ifx_v4_t *in = buf->px + (size_t) buf->w * y;

		for (int x = 0; x < buf->w; x++)
			out[x] = ifx_pack(in[x]);
	}
}

static void sink_keep(void *arg, ifx_buf_t *buf)
{
	ifx_job_t *job = arg;

	ifx_convert(buf, false, false);
	for (int y = 0; y < buf->h; y++) {
		memcpy(job->keep.px + (size_t) job->w * (buf->y + y) + buf->x,
		    buf->px + (size_t) buf->w * y, buf->w * sizeof(ifx_v4_t));
	}
}

static void count_pixel(ifx_histogram_t *histogram, uint32_t p)
{
	unsigned a = p >> 24;
	unsigned c[3] = { p >> 16 & 0xff, p >> 8 & 0xff, p & 0xff };

	if (a == 0)
		return;
	for (int i = 0; i < 3; i++) {
		c[i] = min(c[i] * 255 / a, 255);
		histogram->count[i][c[i]]++;
	}
	histogram->count[3][(299 * c[0] + 587 * c[1] + 114 * c[2]) / 1000]++;
}

static void sink_histogram(void *arg, ifx_buf_t *buf)
{
	ifx_job_t *job = arg;
	ifx_histogram_t part = { 0 };

	ifx_convert(buf, false, false);
	for (int i = 0; i < buf->w * buf->h; i++)
		count_pixel(&part, ifx_pack(buf->px[i]));
	futex_lock(&queue_lock);
	for (int c = 0; c < 4; c++) {
		for (int i = 0; i < 256; i++)
			job->histogram.count[c][i] += part.count[c][i];
	}
	futex_unlock(&queue_lock);
}

/** Compute tiles until there are none. */
static void do_tiles(ifx_worker_t *worker, ifx_job_t *job)
{
	int columns = (job->w + ifx_tile - 1) / ifx_tile;
	int tile;

	worker->cancel = &job->cancel;
	while (atomic_load(&job->error) == EOK &&
	    (tile = atomic_fetch_add(&job->next_tile, 1)) < job->ntiles) {
		int x = tile % columns * ifx_tile;
		int y = tile / columns * ifx_tile;
		ifx_buf_t buf;

		worker->rc = EOK;
		if (!ifx_eval(worker, job->node, &buf, job->x + x, job->y + y,
		    min(job->w - x, (int) ifx_tile), min(job->h - y,
		    (int) ifx_tile))) {
			atomic_store(&job->error, worker->rc != EOK ?
			    worker->rc : ENOMEM);
			break;
		}
		job->sink(job, &buf);
		ifx_buf_fini(worker, &buf);
	}
	worker->cancel = NULL;
}

/** Compute a rectangle with help of other threads. */
static errno_t run_tiles(ifx_worker_t *worker, ifx_job_t *job,
    const ifx_node_t *node, ifx_sink_t sink)
{
	job->node = node;
	job->sink = sink;
	job->ntiles = ((job->w + ifx_tile - 1) / ifx_tile) *
	    ((job->h + ifx_tile - 1) / ifx_tile);
	atomic_store(&job->next_tile, 0);
	atomic_store(&job->error, EOK);

	if (job->ntiles > 1 && workers > 1) {
		futex_lock(&queue_lock);
		/* Only one work is shared at the same time */
		if (shared == NULL)
			shared = job;
		futex_unlock(&queue_lock);
		for (int i = 1; i < workers; i++)
			(void) futex_up(&news);
	}
	do_tiles(worker, job);

	/* After this nobody else can start to help */
	futex_lock(&queue_lock);
	if (shared == job)
		shared = NULL;
	futex_unlock(&queue_lock);
	while (atomic_load(&job->busy) > 0)
		thread_usleep(500);
	return atomic_load(&job->error);
}

/** Compute the intermediate picture which will be needed again. */
static errno_t make_kept(ifx_worker_t *worker, ifx_job_t *job)
{
	ifx_image_t *image = job->request.keep;
	ifx_kept_t *found;
	ifx_node_t *node;
	int w, h;
	errno_t rc;

	if (image == NULL || image->source != NULL)
		return EOK;
	ifx_size_at(image, job->request.scale, &w, &h);
	if ((int64_t) w * h > 1500 * 1000)
		return EOK;
	found = ifx_kept_find(image->hash, w, h);
	if (found == NULL) {
		rc = ifx_node_prepare(worker, image, job->request.scale,
		    &node);
		if (rc != EOK)
			return rc;
		job->x = job->y = 0;
		job->w = w;
		job->h = h;
		memset(&job->keep, 0, sizeof(job->keep));
		job->keep.w = w;
		job->keep.h = h;
		job->keep.px = memalign(16, (size_t) w * h * sizeof(ifx_v4_t));
		/* It is only faster with it */
		if (job->keep.px == NULL) {
			ifx_node_destroy(node);
			return EOK;
		}
		rc = run_tiles(worker, job, node, sink_keep);
		ifx_node_destroy(node);
		if (rc != EOK || !ifx_kept_add(image, &job->keep))
			free(job->keep.px);
		return rc;
	}
	ifx_kept_release(found);
	return EOK;
}

static errno_t render(ifx_worker_t *worker, ifx_job_t *job)
{
	ifx_request_t *r = &job->request;
	ifx_node_t *node;
	errno_t rc = make_kept(worker, job);

	if (rc != EOK)
		return rc;
	rc = ifx_node_prepare(worker, job->image, r->scale, &node);
	if (rc != EOK)
		return rc;
	job->x = ifx_clamp(r->x, 0, node->w - 1);
	job->y = ifx_clamp(r->y, 0, node->h - 1);
	job->w = r->w <= 0 ? node->w - job->x : ifx_clamp(r->w, 1, node->w -
	    job->x);
	job->h = r->h <= 0 ? node->h - job->y : ifx_clamp(r->h, 1, node->h -
	    job->y);
	if (job->kind != kind_histogram)
		rc = gfximage_create(job->w, job->h, &job->pixels);
	if (rc == EOK) {
		rc = run_tiles(worker, job, node, job->kind == kind_histogram ?
		    sink_histogram : sink_pixels);
	}
	ifx_node_destroy(node);
	return rc;
}

static errno_t decode(ifx_job_t *job)
{
	gfximage_info_t info = { 0 };
	gfximage_t pixels = { 0 };
	errno_t rc = gfximage_decode(job->data, job->size, 0, &pixels, &info);

	if (rc != EOK)
		return rc;
	rc = ifx_image_create(&pixels, &info, job->path, &job->image);
	if (rc != EOK)
		gfximage_fini(&pixels);
	return rc;
}

/** Do what does not need any files. */
static void compute(ifx_worker_t *worker, ifx_job_t *job)
{
	errno_t rc = EINTR;

	if (!atomic_load(&job->cancel))
		rc = job->kind == kind_open ? decode(job) : render(worker, job);
	if (rc == EOK && job->kind == kind_save) {
		rc = gfximage_encode(&job->pixels, job->format, job->quality,
		    &job->data, &job->size);
		gfximage_fini(&job->pixels);
		memset(&job->pixels, 0, sizeof(job->pixels));
	}
	if (atomic_load(&job->cancel))
		rc = EINTR;
	job->rc = rc;
	atomic_store(&job->computed, true);
	/* A fibril still has to write the file */
	if (job->kind != kind_save)
		atomic_store(&job->done, true);
	job_release(job);
}

/** Thread which computes. */
static errno_t worker_main(void *arg)
{
	ifx_worker_t worker = { .cancel = NULL };

	while (true) {
		ifx_job_t *job;
		bool help = false;

		(void) futex_down_composable(&news, NULL);
		while (true) {
			futex_lock(&queue_lock);
			job = shared;
			if (job != NULL && atomic_load(&job->next_tile) <
			    job->ntiles) {
				help = true;
				atomic_fetch_add(&job->busy, 1);
			} else {
				help = false;
				job = queue;
				if (job != NULL)
					queue = job->next;
			}
			futex_unlock(&queue_lock);
			if (job == NULL)
				break;
			if (help) {
				do_tiles(&worker, job);
				atomic_fetch_sub(&job->busy, 1);
			} else {
				compute(&worker, job);
			}
		}
		/* Do not hold memory of large buffers without any work */
		ifx_worker_fini(&worker);
	}
	return EOK;
}

/** Compute without threads, if they cannot be created. */
static errno_t compute_fibril(void *arg)
{
	ifx_worker_t worker = { .cancel = NULL };

	compute(&worker, arg);
	ifx_worker_fini(&worker);
	return EOK;
}

static bool start(errno_t (*func)(void *), void *arg)
{
	fid_t fibril = fibril_create(func, arg);

	if (fibril == 0)
		return false;
	fibril_add_ready(fibril);
	return true;
}

/** Give work to threads. */
static void enqueue(ifx_job_t *job)
{
	ifx_job_t **last = &queue;

	atomic_fetch_add(&job->refs, 1);
	if (workers == 0) {
		if (!start(compute_fibril, job))
			(void) compute_fibril(job);
		return;
	}
	futex_lock(&queue_lock);
	while (*last != NULL)
		last = &(*last)->next;
	*last = job;
	futex_unlock(&queue_lock);
	(void) futex_up(&news);
}

static void initialize(void)
{
	stats_cpu_t *cpus;
	size_t count = 0;

	if (initialized)
		return;
	initialized = true;
	ifx_engine_init();
	(void) futex_initialize(&queue_lock, 1);
	(void) futex_initialize(&news, 0);
	cpus = stats_get_cpus(&count);
	free(cpus);
	count = ifx_clamp(count, 1, ifx_max_workers);
	while (workers < (int) count && thread_create(worker_main, NULL,
	    "imagefx") == EOK)
		workers++;
}

static errno_t job_create(job_kind_t kind, ifx_image_t *image,
    const char *path, ifx_job_t **rjob)
{
	ifx_job_t *job;

	initialize();
	job = calloc(1, sizeof(ifx_job_t));
	if (job == NULL)
		return ENOMEM;
	atomic_store(&job->refs, 1);
	job->kind = kind;
	job->request.scale = 1;
	if (path != NULL) {
		job->path = str_dup(path);
		if (job->path == NULL) {
			free(job);
			return ENOMEM;
		}
	}
	if (image != NULL)
		job->image = ifx_image_ref(image);
	*rjob = job;
	return EOK;
}

/*
 * Files
 */

static errno_t read_file(ifx_job_t *job)
{
	vfs_stat_t stat;
	aoff64_t pos = 0;
	size_t n = 0;
	int fd;
	errno_t rc = vfs_lookup_open(job->path, WALK_REGULAR, MODE_READ, &fd);

	if (rc != EOK)
		return rc;
	rc = vfs_stat(fd, &stat);
	/* The same limit as in gfximage_load() */
	if (rc == EOK && stat.size > 64 * 1024 * 1024)
		rc = ELIMIT;
	if (rc == EOK) {
		job->size = stat.size;
		job->data = malloc(job->size + 1);
		rc = job->data != NULL ? vfs_read(fd, &pos, job->data,
		    job->size, &n) : ENOMEM;
		if (rc == EOK && n != job->size)
			rc = EIO;
	}
	vfs_put(fd);
	return rc;
}

static errno_t open_fibril(void *arg)
{
	ifx_job_t *job = arg;
	errno_t rc = read_file(job);

	if (rc != EOK) {
		job->rc = rc;
		atomic_store(&job->done, true);
	} else {
		enqueue(job);
	}
	job_release(job);
	return EOK;
}

static errno_t write_data(const char *path, const void *data, size_t size)
{
	aoff64_t pos = 0;
	size_t n;
	int fd;
	errno_t rc = vfs_lookup_open(path, WALK_REGULAR | WALK_MAY_CREATE,
	    MODE_WRITE, &fd);

	if (rc != EOK)
		return rc;
	rc = vfs_resize(fd, 0);
	if (rc == EOK)
		rc = vfs_write(fd, &pos, data, size, &n);
	if (rc == EOK && n != size)
		rc = ENOSPC;
	if (rc == EOK)
		(void) vfs_sync(fd);
	vfs_put(fd);
	return rc;
}

/** Write the file, the old one is not lost if the disk is full. */
static errno_t write_file(ifx_job_t *job)
{
	char *copy;
	errno_t rc;

	if (asprintf(&copy, "%s.new", job->path) < 0)
		return ENOMEM;
	rc = write_data(copy, job->data, job->size);
	/* FAT cannot rename a file, the copy is there until it is complete */
	if (rc == EOK) {
		rc = write_data(job->path, job->data, job->size);
		if (rc != EOK) {
			free(copy);
			return rc;
		}
	}
	(void) vfs_unlink_path(copy);
	free(copy);
	return rc;
}

static errno_t save_fibril(void *arg)
{
	ifx_job_t *job = arg;

	while (!atomic_load(&job->computed))
		fibril_usleep(10000);
	if (job->rc == EOK)
		job->rc = write_file(job);
	atomic_store(&job->done, true);
	job_release(job);
	return EOK;
}

/*
 * Functions for programs
 */

/** Start opening of a file, see ifx_job_image(). */
errno_t ifx_open_start(const char *path, ifx_job_t **rjob)
{
	ifx_job_t *job;
	errno_t rc = job_create(kind_open, NULL, path, &job);

	if (rc != EOK)
		return rc;
	atomic_fetch_add(&job->refs, 1);
	if (!start(open_fibril, job)) {
		job_release(job);
		job_release(job);
		return ENOMEM;
	}
	*rjob = job;
	return EOK;
}

/** Start computing of pixels, see ifx_job_pixels().
 *
 * @param image Picture
 * @param request What is needed or @c NULL for everything in the full size
 * @param rjob Place to store the work
 */
errno_t ifx_render_start(ifx_image_t *image, const ifx_request_t *request,
    ifx_job_t **rjob)
{
	ifx_job_t *job;
	errno_t rc;

	if (request != NULL && !(request->scale > 0 && request->scale <= 1))
		return EINVAL;
	rc = job_create(kind_render, image, NULL, &job);
	if (rc != EOK)
		return rc;
	if (request != NULL)
		job->request = *request;
	if (job->request.keep != NULL)
		(void) ifx_image_ref(job->request.keep);
	enqueue(job);
	*rjob = job;
	return EOK;
}

/** Start counting of values in the full size, see ifx_job_histogram(). */
errno_t ifx_histogram_start(ifx_image_t *image, ifx_job_t **rjob)
{
	errno_t rc = job_create(kind_histogram, image, NULL, rjob);

	if (rc == EOK)
		enqueue(*rjob);
	return rc;
}

/** Start saving in the full size.
 *
 * @param image Picture
 * @param path File
 * @param format PNG, JPEG, BMP or TIFF
 * @param quality From 1 to 100 for JPEG
 * @param rjob Place to store the work
 */
errno_t ifx_save_start(ifx_image_t *image, const char *path,
    gfximage_format_t format, unsigned quality, ifx_job_t **rjob)
{
	ifx_job_t *job;
	errno_t rc;

	if (format != gfximage_png && format != gfximage_jpeg &&
	    format != gfximage_bmp && format != gfximage_tiff)
		return ENOTSUP;
	rc = job_create(kind_save, image, path, &job);
	if (rc != EOK)
		return rc;
	job->format = format;
	job->quality = quality;
	atomic_fetch_add(&job->refs, 1);
	if (!start(save_fibril, job)) {
		job_release(job);
		job_release(job);
		return ENOMEM;
	}
	enqueue(job);
	*rjob = job;
	return EOK;
}

bool ifx_job_done(const ifx_job_t *job)
{
	return atomic_load(&job->done);
}

/** How much is done, from 0 to 1. */
double ifx_job_progress(const ifx_job_t *job)
{
	int count = job->ntiles;
	int tile = atomic_load(&job->next_tile);

	if (ifx_job_done(job))
		return 1;
	return count > 0 ? 0.95 * min(tile, count) / count : 0;
}

/** Tell a work to stop, it ends with EINTR a little later. */
void ifx_job_cancel(ifx_job_t *job)
{
	atomic_store(&job->cancel, true);
}

/** Wait until a work ends. Other fibrils run meanwhile. */
errno_t ifx_job_wait(ifx_job_t *job)
{
	while (!ifx_job_done(job))
		fibril_usleep(2000);
	return job->rc;
}

errno_t ifx_job_result(const ifx_job_t *job)
{
	return job->rc;
}

/** Get the opened picture, it belongs to the work. */
ifx_image_t *ifx_job_image(ifx_job_t *job)
{
	return job->image;
}

/** Take computed pixels. */
bool ifx_job_pixels(ifx_job_t *job, gfximage_t *pixels)
{
	if (!ifx_job_done(job) || job->rc != EOK || job->pixels.pixels == NULL)
		return false;
	*pixels = job->pixels;
	memset(&job->pixels, 0, sizeof(job->pixels));
	return true;
}

const ifx_histogram_t *ifx_job_histogram(const ifx_job_t *job)
{
	return &job->histogram;
}

/** Forget a work, it is cancelled if it has not ended. */
void ifx_job_destroy(ifx_job_t *job)
{
	if (job == NULL)
		return;
	/* Files which are being saved have to be complete */
	if (job->kind != kind_save)
		ifx_job_cancel(job);
	job_release(job);
}

/** Open a file and wait for it. */
errno_t ifx_image_open(const char *path, ifx_image_t **rimage)
{
	ifx_job_t *job;
	errno_t rc = ifx_open_start(path, &job);

	if (rc != EOK)
		return rc;
	rc = ifx_job_wait(job);
	if (rc == EOK)
		*rimage = ifx_image_ref(ifx_job_image(job));
	ifx_job_destroy(job);
	return rc;
}

/** Count values in computed pixels. */
void ifx_histogram_count(const gfximage_t *pixels, ifx_histogram_t *histogram)
{
	size_t count = (size_t) pixels->width * pixels->height;

	memset(histogram, 0, sizeof(*histogram));
	for (size_t i = 0; i < count; i++)
		count_pixel(histogram, pixels->pixels[i]);
}

/** Get format of a file by its name. */
gfximage_format_t ifx_format_of(const char *path)
{
	static const struct {
		const char *end;
		gfximage_format_t format;
	} formats[] = {
		{ ".png", gfximage_png },
		{ ".jpg", gfximage_jpeg },
		{ ".jpeg", gfximage_jpeg },
		{ ".bmp", gfximage_bmp },
		{ ".tif", gfximage_tiff },
		{ ".tiff", gfximage_tiff }
	};
	const char *end = str_rchr(path, '.');

	for (size_t i = 0; end != NULL && i < ARRAY_SIZE(formats); i++) {
		if (str_casecmp(end, formats[i].end) == 0)
			return formats[i].format;
	}
	return gfximage_unknown;
}

/** @}
 */
