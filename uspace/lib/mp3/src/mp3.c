/*
 * Copyright (c) 2027 Manuele Conti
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

/** @addtogroup libmp3
 * @{
 */
/**
 * @file Files with sound compressed by MPEG audio layer 1 to 3
 *
 * Decoding is done by minimp3, this is everything around it: reading by parts,
 * length, going to any place and texts.
 *
 * Frames of these files have no fixed size, so places of them have to be found
 * by reading the whole file. mp3_scan() does it and can be called in another
 * fibril with another mp3_t, mp3_learn() takes the result over.
 */

#include <errno.h>
#include <fibril.h>
#include <mem.h>
#include <mp3.h>
#include <stdio.h>
#include <stdlib.h>
#include <str.h>

#define MINIMP3_IMPLEMENTATION
#define MINIMP3_ONLY_MP3
#define MINIMP3_NO_SIMD
#include "minimp3.h"

/** The decoder looks at more frames ahead */
#define AHEAD   16384
#define BUFFER  (4 * AHEAD)
/** Place of each frame with a number divisible by this is remembered */
#define INDEX_STEP 8
/** Data of a frame can begin in so many frames before it */
#define RESERVOIR 10
/** Samples which the decoder adds to the beginning */
#define DECODER_DELAY 529
/** Parts of texts longer than this are not read */
#define TEXT_MAX 512

struct mp3 {
	FILE *file;
	mp3dec_t decoder;
	mp3_info_t info;
	/** Samples in one frame */
	unsigned frame_samples;
	/** Where the first frame with sound is */
	long start;
	/** Samples to leave out from the beginning */
	unsigned delay;
	/** Samples of silence at the end, if it is known */
	unsigned padding;

	/** Data which were read, and their place in the file */
	uint8_t data[BUFFER];
	size_t used;
	size_t count;
	long data_place;

	/** Decoded samples which were not taken yet */
	int16_t samples[MINIMP3_MAX_SAMPLES_PER_FRAME];
	size_t sample_used;
	size_t sample_count;
	/** The next sample which will be taken, with the delay */
	uint64_t place;

	/** Places of frames in the file */
	uint32_t *index;
	size_t index_count;
	/** The length is known, also without the silence at the end */
	bool scanned;
};

/** Go to a place in the file. */
static void data_seek(mp3_t *m, long place)
{
	(void) fseek(m->file, place, SEEK_SET);
	m->data_place = place;
	m->used = 0;
	m->count = 0;
}

/** Have enough data for the decoder, or everything up to the end. */
static void data_fill(mp3_t *m)
{
	if (m->count - m->used >= AHEAD)
		return;
	memmove(m->data, m->data + m->used, m->count - m->used);
	m->data_place += m->used;
	m->count -= m->used;
	m->used = 0;
	m->count += fread(m->data + m->count, 1, BUFFER - m->count, m->file);
}

/** Get the next frame.
 *
 * Frames with another rate or number of channels are left out.
 *
 * @param m The file
 * @param samples Place for samples, NULL if only the place is important
 * @param place Place to store where the frame is, or NULL
 * @return Number of samples of each channel, zero at the end
 */
static size_t next_frame(mp3_t *m, int16_t *samples, long *place)
{
	while (true) {
		mp3dec_frame_info_t info;
		int count;

		data_fill(m);
		count = mp3dec_decode_frame(&m->decoder, m->data + m->used,
		    m->count - m->used, samples, &info);
		if (info.frame_bytes == 0)
			return 0;
		if (place != NULL)
			*place = m->data_place + m->used + info.frame_offset;
		m->used += info.frame_bytes;
		if (m->info.rate == 0 && info.hz != 0) {
			m->info.rate = info.hz;
			m->info.channels = info.channels;
			m->info.bitrate = info.bitrate_kbps * 1000;
			m->frame_samples = count;
		}
		/*
		 * A frame whose beginning is missing gives no samples, but
		 * time goes on
		 */
		if (info.hz == (int) m->info.rate &&
		    info.channels == (int) m->info.channels) {
			if (count == 0 && samples != NULL) {
				memset(samples, 0, m->frame_samples *
				    m->info.channels * sizeof(int16_t));
			}
			return m->frame_samples != 0 ? m->frame_samples :
			    (size_t) count;
		}
	}
}

static uint32_t read_be32(const uint8_t *p)
{
	return (uint32_t) p[0] << 24 | (uint32_t) p[1] << 16 |
	    (uint32_t) p[2] << 8 | p[3];
}

/** Read a number with seven bits in each byte. */
static uint32_t read_syncsafe(const uint8_t *p)
{
	return (p[0] & 0x7f) << 21 | (p[1] & 0x7f) << 14 |
	    (p[2] & 0x7f) << 7 | (p[3] & 0x7f);
}

/** Get a text of a tag as UTF-8.
 *
 * @param data The text, its first byte is the encoding
 * @param size Size in bytes
 * @param out Place to store the text
 * @param out_size Size of that place
 */
static void tag_text(const uint8_t *data, size_t size, char *out,
    size_t out_size)
{
	uint8_t encoding = data[0];
	size_t offset = 0;
	bool big = encoding == 2;

	data++;
	size--;
	if (encoding == 1 && size >= 2) {
		big = data[0] == 0xfe;
		data += 2;
		size -= 2;
	}
	out[0] = '\0';
	if (encoding == 3) {
		size_t i = 0;

		while (i < size && data[i] != '\0') {
			size_t step = i;
			char32_t c = str_decode((const char *) data, &step,
			    size);

			if (c == 0 || step == i || chr_encode(c, out, &offset,
			    out_size - 1) != EOK)
				break;
			i = step;
		}
	} else if (encoding == 0) {
		for (size_t i = 0; i < size && data[i] != 0; i++) {
			if (chr_encode(data[i], out, &offset, out_size - 1) !=
			    EOK)
				break;
		}
	} else {
		for (size_t i = 0; i + 1 < size; i += 2) {
			char32_t c = big ? data[i] << 8 | data[i + 1] :
			    data[i + 1] << 8 | data[i];

			/* Pairs are for characters which fonts do not have */
			if (c >= 0xd800 && c < 0xe000)
				c = '?';
			if (c == 0 || chr_encode(c, out, &offset, out_size -
			    1) != EOK)
				break;
		}
	}
	out[offset] = '\0';
}

/** Read the tag ID3v2 at the beginning.
 *
 * @return Place where it ends
 */
static long read_tag(mp3_t *m)
{
	uint8_t head[10];
	long place = 10;
	long end;
	unsigned version;

	if (fread(head, 1, 10, m->file) != 10 || memcmp(head, "ID3", 3) != 0)
		return 0;
	version = head[3];
	end = 10 + read_syncsafe(head + 6);
	/* Version 2 has other names, parts in the others can be compressed */
	while ((version == 3 || version == 4) && place + 10 < end) {
		uint8_t text[TEXT_MAX];
		uint32_t size;
		char *out;

		if (fseek(m->file, place, SEEK_SET) != 0 ||
		    fread(head, 1, 10, m->file) != 10 || head[0] == 0)
			break;
		size = version == 4 ? read_syncsafe(head + 4) :
		    read_be32(head + 4);
		if (size > (uint32_t) (end - place - 10))
			break;
		out = memcmp(head, "TIT2", 4) == 0 ? m->info.title :
		    memcmp(head, "TPE1", 4) == 0 ? m->info.artist : NULL;
		if (out != NULL && size > 1 && head[9] == 0) {
			size_t part = size < TEXT_MAX ? size : TEXT_MAX;

			if (fread(text, 1, part, m->file) != part)
				break;
			tag_text(text, part, out, sizeof(m->info.title));
		}
		place += 10 + size;
	}
	return end;
}

/** Read what encoders write to the first frame, which has no sound.
 *
 * @param m The file
 * @param p The frame
 * @param size Size of data from its beginning
 * @return True if it is such a frame
 */
static bool read_info_frame(mp3_t *m, const uint8_t *p, size_t size)
{
	bool low = (p[1] & 0x08) == 0;
	bool mono = (p[3] >> 6) == 3;
	size_t at = 4 + (low ? mono ? 9 : 17 : mono ? 17 : 32);
	uint32_t flags;
	uint32_t frames = 0;

	if (size < at + 160 || (memcmp(p + at, "Xing", 4) != 0 &&
	    memcmp(p + at, "Info", 4) != 0))
		return false;
	flags = read_be32(p + at + 4);
	at += 8;
	if (flags & 1) {
		frames = read_be32(p + at);
		at += 4;
	}
	at += (flags & 2 ? 4 : 0) + (flags & 4 ? 100 : 0) + (flags & 8 ? 4 : 0);
	/* Who has made it, and how much silence was added */
	if (size >= at + 24 && p[at] != 0) {
		unsigned delay = p[at + 21] << 4 | p[at + 22] >> 4;
		unsigned padding = (p[at + 22] & 0x0f) << 8 | p[at + 23];

		if (delay < 4000 && padding < 4000) {
			m->delay = delay + DECODER_DELAY;
			m->padding = padding > DECODER_DELAY ? padding -
			    DECODER_DELAY : 0;
		}
	}
	m->info.length = (uint64_t) frames * m->frame_samples;
	return true;
}

/** Use the number of samples with silence. */
static void set_length(mp3_t *m, uint64_t samples)
{
	uint64_t silence = m->delay + m->padding;

	m->info.length = samples > silence ? samples - silence : samples;
}

/** Open a file.
 *
 * @param name Its path
 * @param rm Place to store the opened file
 * @return EOK on success, ENOTSUP if it is another kind of file, or another
 *         error code
 */
errno_t mp3_open(const char *name, mp3_t **rm)
{
	mp3_t *m = calloc(1, sizeof(mp3_t));
	long place = 0;
	long end;

	if (m == NULL)
		return ENOMEM;
	m->file = fopen(name, "rb");
	if (m->file == NULL) {
		free(m);
		return ENOENT;
	}
	mp3dec_init(&m->decoder);
	data_seek(m, read_tag(m));
	if (next_frame(m, NULL, &place) == 0 || m->frame_samples == 0) {
		mp3_close(m);
		return ENOTSUP;
	}
	m->start = place;
	data_seek(m, place);
	data_fill(m);
	if (read_info_frame(m, m->data, m->count)) {
		(void) next_frame(m, NULL, NULL);
		m->start = m->data_place + m->used;
	}
	if (m->info.length == 0) {
		/* A guess until mp3_scan() */
		(void) fseek(m->file, 0, SEEK_END);
		end = ftell(m->file);
		m->info.length = m->info.bitrate == 0 ? 1 : (uint64_t)
		    (end - m->start) * 8 * m->info.rate / m->info.bitrate;
	}
	set_length(m, m->info.length);
	(void) mp3_seek(m, 0);
	*rm = m;
	return EOK;
}

/** Close a file.
 *
 * @param m The file or NULL
 */
void mp3_close(mp3_t *m)
{
	if (m == NULL)
		return;
	(void) fclose(m->file);
	free(m->index);
	free(m);
}

/** Get what is in the file. */
void mp3_info(mp3_t *m, mp3_info_t *info)
{
	*info = m->info;
}

/** Find places of all frames, it reads the whole file.
 *
 * @param m The file, it goes to the beginning
 * @param stop It ends when this is true, or NULL
 * @return EOK on success, EINTR if it was stopped or ENOMEM
 */
errno_t mp3_scan(mp3_t *m, const volatile bool *stop)
{
	uint32_t *index = NULL;
	size_t allocated = 0;
	size_t frames = 0;
	long place;
	errno_t rc = EOK;

	data_seek(m, m->start);
	mp3dec_init(&m->decoder);
	while (next_frame(m, NULL, &place) != 0) {
		if (frames / INDEX_STEP >= allocated) {
			size_t more = allocated == 0 ? 512 : 2 * allocated;
			uint32_t *grown = realloc(index, more *
			    sizeof(uint32_t));

			if (grown == NULL) {
				rc = ENOMEM;
				break;
			}
			index = grown;
			allocated = more;
		}
		if (frames % INDEX_STEP == 0)
			index[frames / INDEX_STEP] = place;
		frames++;
		if (frames % 64 == 0) {
			/* Others work too */
			fibril_usleep(1000);
			if (stop != NULL && *stop) {
				rc = EINTR;
				break;
			}
		}
	}
	if (rc == EOK && frames > 0) {
		free(m->index);
		m->index = index;
		m->index_count = (frames + INDEX_STEP - 1) / INDEX_STEP;
		m->scanned = true;
		set_length(m, (uint64_t) frames * m->frame_samples);
	} else {
		free(index);
	}
	(void) mp3_seek(m, 0);
	return rc;
}

/** Take places of frames from the same file which is opened twice.
 *
 * @param m The file
 * @param from The same one after mp3_scan()
 * @return EOK on success, ENOENT if they are not known, or ENOMEM
 */
errno_t mp3_learn(mp3_t *m, const mp3_t *from)
{
	size_t size = from->index_count * sizeof(uint32_t);
	uint32_t *index;

	if (!from->scanned)
		return ENOENT;
	index = malloc(size);
	if (index == NULL)
		return ENOMEM;
	memcpy(index, from->index, size);
	free(m->index);
	m->index = index;
	m->index_count = from->index_count;
	m->info.length = from->info.length;
	m->scanned = true;
	return EOK;
}

/** Go to a sample.
 *
 * @param m The file
 * @param sample Number of the sample, the first one is zero
 * @param before Number of frames to decode before it
 * @return EOK on success, EAGAIN if the place is only a guess because
 *         mp3_scan() was not used
 */
static errno_t seek(mp3_t *m, uint64_t sample, unsigned before)
{
	uint64_t wanted = sample + m->delay;
	uint64_t frame = wanted / m->frame_samples;
	uint64_t first = frame > before ? frame - before : 0;
	errno_t rc = EOK;

	if (first > 0 && m->index_count > 0) {
		first /= INDEX_STEP;
		if (first >= m->index_count)
			first = m->index_count - 1;
		data_seek(m, m->index[first]);
		first *= INDEX_STEP;
	} else {
		if (first > 0) {
			data_seek(m, m->start + first * m->frame_samples *
			    m->info.bitrate / 8 / m->info.rate);
			rc = EAGAIN;
		} else {
			data_seek(m, m->start);
		}
	}
	mp3dec_init(&m->decoder);
	m->sample_used = 0;
	m->sample_count = 0;
	m->place = first * m->frame_samples;
	/* Frames before it are needed for the right sound */
	while (m->place < wanted) {
		size_t count = next_frame(m, m->samples, NULL);

		if (count == 0)
			break;
		if (m->place + count > wanted) {
			m->sample_used = wanted - m->place;
			m->sample_count = count;
			m->place = wanted;
			break;
		}
		m->place += count;
	}
	return rc;
}

/** Go to a sample.
 *
 * @param m The file
 * @param sample Number of the sample, the first one is zero
 * @return EOK on success, EAGAIN if the place is only a guess because
 *         mp3_scan() was not used
 */
errno_t mp3_seek(mp3_t *m, uint64_t sample)
{
	return seek(m, sample, RESERVOIR);
}

/** Find how loud a place is, several times faster than by reading it.
 *
 * @param m The file after mp3_scan(), mp3_seek() is needed after this
 * @param sample Number of the sample
 * @return The highest sample near it, from 0 to 32768
 */
int mp3_peak(mp3_t *m, uint64_t sample)
{
	int16_t samples[MINIMP3_MAX_SAMPLES_PER_FRAME];
	size_t frame = (sample + m->delay) / m->frame_samples / INDEX_STEP;
	int high = 0;

	if (frame >= m->index_count)
		return 0;
	data_seek(m, m->index[frame]);
	mp3dec_init(&m->decoder);
	/* Data of the first frames can be in those before them */
	for (int i = 0; i < 3; i++) {
		size_t count = next_frame(m, samples, NULL);

		for (size_t j = 0; j < count * m->info.channels; j++) {
			if (abs(samples[j]) > high)
				high = abs(samples[j]);
		}
	}
	return high;
}

/** Read samples.
 *
 * @param m The file
 * @param out Place for samples of all channels
 * @param count Number of samples of each channel
 * @return How many were read, zero at the end
 */
size_t mp3_read(mp3_t *m, int16_t *out, size_t count)
{
	const uint64_t end = m->info.length + m->delay;
	const unsigned channels = m->info.channels;
	size_t done = 0;

	/* Silence at the end is not played */
	if (m->scanned) {
		if (m->place >= end)
			return 0;
		if (count > end - m->place)
			count = end - m->place;
	}
	while (done < count) {
		size_t part = m->sample_count - m->sample_used;

		if (part == 0) {
			m->sample_used = 0;
			m->sample_count = next_frame(m, m->samples, NULL);
			if (m->sample_count == 0)
				break;
			continue;
		}
		if (part > count - done)
			part = count - done;
		memcpy(out + done * channels, m->samples + m->sample_used *
		    channels, part * channels * sizeof(int16_t));
		m->sample_used += part;
		done += part;
	}
	m->place += done;
	return done;
}

/** @}
 */
