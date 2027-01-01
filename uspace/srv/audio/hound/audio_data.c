/*
 * Copyright (c) 2013 Jan Vesely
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

/** @addtogroup audio
 * @brief HelenOS sound server
 * @{
 */
/** @file
 */

#include <macros.h>
#include <mem.h>
#include <pcm/block.h>
#include <stdlib.h>

#include "audio_data.h"
#include "log.h"

/** Samples which are calculated at once */
#define BLOCK_SAMPLES 512

/**
 * Create reference counted buffer out of ordinary data buffer.
 * @param data audio buffer. The memory passed will be freed eventually.
 * @param size Size of the @p data buffer.
 * @param format audio data format.
 * @return pointer to valid audio data structure, NULL on failure.
 */
audio_data_t *audio_data_create(void *data, size_t size,
    pcm_format_t format)
{
	audio_data_t *adata = malloc(sizeof(audio_data_t) + size);
	if (adata) {
		unsigned overflow = size % pcm_format_frame_size(&format);
		if (overflow)
			log_warning("Data not a multiple of frame size, "
			    "clipping.");
		adata->data = data;
		adata->size = size - overflow;
		adata->format = format;
		refcount_init(&adata->refcount);
	}
	return adata;
}

/**
 * Get a new reference to the audio data buffer.
 * @param adata The audio data buffer.
 */
void audio_data_addref(audio_data_t *adata)
{
	assert(adata);
	refcount_up(&adata->refcount);
}

/**
 * Release a reference to the audio data buffer.
 * @param adata The audio data buffer.
 */
void audio_data_unref(audio_data_t *adata)
{
	assert(adata);
	if (refcount_down(&adata->refcount)) {
		free(adata->data);
		free(adata);
	}
}

/* Data link helpers */

/** Audio data buffer list helper structure. */
typedef struct {
	link_t link;
	audio_data_t *adata;
	size_t position;
} audio_data_link_t;

/** List instance helper function.
 * @param l link
 * @return valid pointer to data link structure, NULL on failure.
 */
static inline audio_data_link_t *audio_data_link_list_instance(link_t *l)
{
	return l ? list_get_instance(l, audio_data_link_t, link) : NULL;
}

/**
 * Create a new audio data link.
 * @param adata Audio data to store.
 * @return Valid pointer to a new audio data link structure, NULL on failure.
 */
static audio_data_link_t *audio_data_link_create(audio_data_t *adata)
{
	assert(adata);
	audio_data_link_t *link = malloc(sizeof(audio_data_link_t));
	if (link) {
		audio_data_addref(adata);
		link->adata = adata;
		link->position = 0;
	}
	return link;
}

/**
 * Destroy audio data link.
 * @param link The link to destroy.
 *
 * Releases data reference.
 */
static void audio_data_link_destroy(audio_data_link_t *link)
{
	assert(link);
	assert(!link_in_use(&link->link));
	audio_data_unref(link->adata);
	free(link);
}

/**
 * Data link buffer start helper function.
 * @param alink audio data link
 * @return pointer to the beginning of data buffer.
 */
static inline const void *audio_data_link_start(audio_data_link_t *alink)
{
	assert(alink);
	assert(alink->adata);
	return alink->adata->data + alink->position;
}

/**
 * Data link remaining size getter.
 * @param alink audio data link
 * @return Remaining size of valid data in the buffer.
 */
static inline size_t audio_data_link_remain_size(audio_data_link_t *alink)
{
	assert(alink);
	assert(alink->adata);
	assert(alink->position <= alink->adata->size);
	return alink->adata->size - alink->position;
}

/**
 * Data link remaining frames getter.
 * @param alink audio data link
 * @return Number of remaining frames in the buffer.
 */
static inline size_t audio_data_link_available_frames(audio_data_link_t *alink)
{
	assert(alink);
	assert(alink->adata);
	return pcm_format_size_to_frames(audio_data_link_remain_size(alink),
	    &alink->adata->format);
}

/* Audio Pipe */

/**
 * Initialize audio pipe structure.
 * @param pipe The pipe structure to initialize.
 */
void audio_pipe_init(audio_pipe_t *pipe)
{
	assert(pipe);
	list_initialize(&pipe->list);
	fibril_mutex_initialize(&pipe->guard);
	pipe->frames = 0;
	pipe->bytes = 0;
	pipe->phase = 0;
	pipe->rate = 0;
	pipe->gain = -1.0f;
}

/**
 * Destroy all data in a pipe.
 * @param pipe The audio pipe to clean.
 */
void audio_pipe_fini(audio_pipe_t *pipe)
{
	assert(pipe);
	while (!list_empty(&pipe->list)) {
		audio_data_t *adata = audio_pipe_pop(pipe);
		audio_data_unref(adata);
	}
}

/**
 * Add new audio data to a pipe.
 * @param pipe The target pipe.
 * @param data The data.
 * @return Error code.
 */
errno_t audio_pipe_push(audio_pipe_t *pipe, audio_data_t *data)
{
	assert(pipe);
	assert(data);
	audio_data_link_t *alink = audio_data_link_create(data);
	if (!alink)
		return ENOMEM;

	fibril_mutex_lock(&pipe->guard);
	list_append(&alink->link, &pipe->list);
	pipe->bytes += audio_data_link_remain_size(alink);
	pipe->frames += audio_data_link_available_frames(alink);
	fibril_mutex_unlock(&pipe->guard);
	return EOK;
}

/**
 * Retrieve data form a audio pipe.
 * @param pipe THe target pipe.
 * @return Valid pointer to audio data, NULL if the pipe was empty.
 */
audio_data_t *audio_pipe_pop(audio_pipe_t *pipe)
{
	assert(pipe);
	fibril_mutex_lock(&pipe->guard);
	audio_data_t *adata = NULL;
	link_t *l = list_first(&pipe->list);
	if (l) {
		audio_data_link_t *alink = audio_data_link_list_instance(l);
		list_remove(&alink->link);
		pipe->bytes -= audio_data_link_remain_size(alink);
		pipe->frames -= audio_data_link_available_frames(alink);
		adata = alink->adata;
		audio_data_addref(adata);
		audio_data_link_destroy(alink);
	}
	fibril_mutex_unlock(&pipe->guard);
	return adata;
}

/** Make a curve through the two middle values of four.
 *
 * @param v The values
 * @param c Channel
 * @param t Place between the middle ones, from 0 to 1
 * @return Value at that place
 */
static float between(float v[4][AUDIO_CHANNELS_MAX], unsigned c, float t)
{
	const float a = v[0][c], b = v[1][c], d = v[2][c], e = v[3][c];
	const float c1 = (d - a) * 0.5f;
	const float c2 = a - 2.5f * b + 2.0f * d - 0.5f * e;
	const float c3 = (e - a) * 0.5f + (b - d) * 1.5f;

	return ((c3 * t + c2) * t + c1) * t + b;
}

/** Count frames to add to a pipe before it can fill a buffer.
 *
 * @param pipe The pipe
 * @param frames Frames in the buffer
 * @param to Format of the buffer
 * @param from Format of the data which will be added
 * @return Number of frames in the second format, zero if nothing is missing
 */
size_t audio_pipe_missing(audio_pipe_t *pipe, size_t frames,
    const pcm_format_t *to, const pcm_format_t *from)
{
	size_t needed = frames;

	fibril_mutex_lock(&pipe->guard);
	if (from->sampling_rate != to->sampling_rate) {
		const uint64_t step = ((uint64_t) from->sampling_rate << 32) /
		    to->sampling_rate;

		needed = ((pipe->rate == to->sampling_rate ? pipe->phase :
		    (uint64_t) 1 << 32) + step * frames) >> 32;
	}
	needed = needed > pipe->frames ? needed - pipe->frames : 0;
	fibril_mutex_unlock(&pipe->guard);
	return needed;
}

/** Forget used data at the beginning of a pipe. */
static void audio_pipe_skip(audio_pipe_t *pipe, audio_data_link_t *alink,
    size_t frames)
{
	const size_t size = frames *
	    pcm_format_frame_size(&alink->adata->format);

	assert(size <= audio_data_link_remain_size(alink));
	alink->position += size;
	pipe->bytes -= size;
	pipe->frames -= frames;
	if (audio_data_link_remain_size(alink) == 0) {
		list_remove(&alink->link);
		audio_data_link_destroy(alink);
	}
}

/** Take data from a pipe with another rate than is needed.
 *
 * @param pipe The pipe, it is locked
 * @param out Place for the result
 * @param frames Number of frames which fit there
 * @param f Format with the rate to make
 * @param channels Number of channels to make
 * @return Number of frames made, less if there are no more data
 */
static size_t audio_pipe_resample(audio_pipe_t *pipe, float *out,
    size_t frames, const pcm_format_t *f, unsigned channels)
{
	const uint64_t one = (uint64_t) 1 << 32;
	audio_data_link_t *alink = audio_data_link_list_instance(
	    list_first(&pipe->list));
	const pcm_format_t from = alink->adata->format;
	const uint64_t step = ((uint64_t) from.sampling_rate << 32) /
	    f->sampling_rate;
	const size_t frame_size = pcm_format_frame_size(&from);
	const size_t available = audio_data_link_available_frames(alink);
	const uint8_t *data = audio_data_link_start(alink);
	size_t used = 0;
	size_t made = 0;

	if (pipe->rate != f->sampling_rate) {
		memset(pipe->last, 0, sizeof(pipe->last));
		pipe->rate = f->sampling_rate;
		pipe->phase = one;
	}
	while (made < frames) {
		while (pipe->phase >= one && used < available) {
			memmove(pipe->last[0], pipe->last[1],
			    3 * sizeof(pipe->last[0]));
			pcm_block_read(pipe->last[3], channels,
			    data + used * frame_size, 1, &from);
			used++;
			pipe->phase -= one;
		}
		if (pipe->phase >= one)
			break;
		for (unsigned c = 0; c < channels; c++) {
			*out++ = between(pipe->last, c,
			    pipe->phase / 4294967296.0f);
		}
		pipe->phase += step;
		made++;
	}
	audio_pipe_skip(pipe, alink, used);
	return made;
}

/**
 * Use data store in a pipe and mix it into the provided buffer.
 * @param pipe The piep that should provide data.
 * @param data Target buffer.
 * @param size Target buffer size.
 * @param format Target data format.
 * @param gain Loudness, 1 leaves it as it is.
 * @param peak Place to store the highest value, or NULL.
 * @return Size of the target buffer used.
 *
 * Data with another sampling rate are converted.
 */
size_t audio_pipe_mix_data(audio_pipe_t *pipe, void *data,
    size_t size, const pcm_format_t *f, float gain, float *peak)
{
	assert(pipe);

	const size_t dst_frame_size = pcm_format_frame_size(f);
	const unsigned channels = min(f->channels, AUDIO_CHANNELS_MAX);
	size_t needed_frames = pcm_format_size_to_frames(size, f);
	size_t copied_size = 0;
	float highest = 0.0f;
	float block[BLOCK_SAMPLES];

	if (f->channels > AUDIO_CHANNELS_MAX)
		return 0;

	fibril_mutex_lock(&pipe->guard);
	if (pipe->gain < 0)
		pipe->gain = gain;
	while (needed_frames > 0 && !list_empty(&pipe->list)) {
		/* Get first audio chunk */
		audio_data_link_t *alink = audio_data_link_list_instance(
		    list_first(&pipe->list));
		size_t frames = min(needed_frames, BLOCK_SAMPLES / channels);

		if (alink->adata->format.sampling_rate != f->sampling_rate) {
			frames = audio_pipe_resample(pipe, block, frames, f,
			    channels);
		} else {
			frames = min(frames,
			    audio_data_link_available_frames(alink));
			pcm_block_read(block, channels,
			    audio_data_link_start(alink), frames,
			    &alink->adata->format);
			audio_pipe_skip(pipe, alink, frames);
			pipe->rate = 0;
		}

		/* Change the loudness step by step */
		const float change = frames == 0 ? 0 :
		    (gain - pipe->gain) / frames;
		for (size_t i = 0; i < frames; i++) {
			pipe->gain += change;
			for (unsigned c = 0; c < channels; c++) {
				float *v = &block[i * channels + c];

				*v *= pipe->gain;
				highest = max(highest, *v < 0 ? -*v : *v);
			}
		}
		if (frames > 0)
			pipe->gain = gain;
		if (pcm_block_mix(data, block, frames, f) != EOK)
			break;

		/* Update values */
		needed_frames -= frames;
		copied_size += frames * dst_frame_size;
		data += frames * dst_frame_size;
	}
	fibril_mutex_unlock(&pipe->guard);
	if (peak != NULL)
		*peak = highest;
	return copied_size;
}

/**
 * @}
 */
