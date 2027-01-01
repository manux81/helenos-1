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

/** @addtogroup libpcm
 * @{
 */
/**
 * @file Blocks of samples as numbers from -1 to 1
 *
 * Everything that calculates with sound works with them, so it does not have
 * to know all formats.
 */

#include <byteorder.h>
#include <errno.h>
#include <pcm/block.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/** Read one sample.
 *
 * @param p The sample
 * @param format Its format
 * @return Value from -1 to 1, zero if the format is not supported
 */
static float sample_get(const uint8_t *p, pcm_sample_format_t format)
{
	uint32_t v;

	switch (format) {
	case PCM_SAMPLE_UINT8:
		return (p[0] - 128) / 128.0f;
	case PCM_SAMPLE_SINT8:
		return (int8_t) p[0] / 128.0f;
	case PCM_SAMPLE_UINT16_LE:
		return ((p[0] | p[1] << 8) - 32768) / 32768.0f;
	case PCM_SAMPLE_SINT16_LE:
		return (int16_t) (p[0] | p[1] << 8) / 32768.0f;
	case PCM_SAMPLE_UINT16_BE:
		return ((p[1] | p[0] << 8) - 32768) / 32768.0f;
	case PCM_SAMPLE_SINT16_BE:
		return (int16_t) (p[1] | p[0] << 8) / 32768.0f;
	case PCM_SAMPLE_UINT24_LE:
	case PCM_SAMPLE_SINT24_LE:
		v = (uint32_t) p[0] << 8 | (uint32_t) p[1] << 16 |
		    (uint32_t) p[2] << 24;
		break;
	case PCM_SAMPLE_UINT24_BE:
	case PCM_SAMPLE_SINT24_BE:
		v = (uint32_t) p[2] << 8 | (uint32_t) p[1] << 16 |
		    (uint32_t) p[0] << 24;
		break;
	case PCM_SAMPLE_UINT24_32_LE:
	case PCM_SAMPLE_SINT24_32_LE:
	case PCM_SAMPLE_UINT32_LE:
	case PCM_SAMPLE_SINT32_LE:
		v = (uint32_t) p[0] | (uint32_t) p[1] << 8 |
		    (uint32_t) p[2] << 16 | (uint32_t) p[3] << 24;
		break;
	case PCM_SAMPLE_UINT24_32_BE:
	case PCM_SAMPLE_SINT24_32_BE:
	case PCM_SAMPLE_UINT32_BE:
	case PCM_SAMPLE_SINT32_BE:
		v = (uint32_t) p[3] | (uint32_t) p[2] << 8 |
		    (uint32_t) p[1] << 16 | (uint32_t) p[0] << 24;
		break;
	default:
		return 0.0f;
	}
	if (!pcm_sample_format_is_signed(format))
		v ^= 0x80000000;
	return (int32_t) v / 2147483648.0f;
}

/** Read a block.
 *
 * One channel is played by all speakers. Channels which the source does not
 * have are silent, and those the target does not have are left out.
 *
 * @param dst Place for frames * channels numbers
 * @param channels Channels to make
 * @param src Samples
 * @param frames Number of frames
 * @param f Format of the samples
 */
void pcm_block_read(float *dst, unsigned channels, const void *src,
    size_t frames, const pcm_format_t *f)
{
	size_t sample = pcm_sample_format_size(f->sample_format);
	const uint8_t *p = src;

	for (size_t i = 0; i < frames; i++) {
		for (unsigned c = 0; c < channels; c++) {
			unsigned from = f->channels == 1 ? 0 : c;

			*dst++ = from < f->channels ? sample_get(p + from *
			    sample, f->sample_format) : 0.0f;
		}
		p += f->channels * sample;
	}
}

/** Add a block to samples which are there.
 *
 * @param dst Samples with the same number of channels
 * @param src The block
 * @param frames Number of frames
 * @param f Format of dst
 * @return EOK on success, ENOTSUP if the format is not supported
 */
errno_t pcm_block_mix(void *dst, const float *src, size_t frames,
    const pcm_format_t *f)
{
	pcm_sample_format_t format = f->sample_format;
	size_t sample = pcm_sample_format_size(format);
	size_t count = frames * f->channels;
	uint8_t *p = dst;
	bool flip = !pcm_sample_format_is_signed(format);

	for (size_t i = 0; i < count; i++, p += sample) {
		float v = src[i] + sample_get(p, format);
		int32_t n;

		if (v < -1.0f)
			v = -1.0f;
		switch (sample) {
		case 1:
			n = v * 128.0f + (v < 0 ? -0.5f : 0.5f);
			p[0] = (n > INT8_MAX ? INT8_MAX : n) ^
			    (flip ? 0x80 : 0);
			break;
		case 2:
			n = v * 32768.0f + (v < 0 ? -0.5f : 0.5f);
			n = (n > INT16_MAX ? INT16_MAX : n) ^
			    (flip ? 0x8000 : 0);
			if (format == PCM_SAMPLE_UINT16_BE ||
			    format == PCM_SAMPLE_SINT16_BE)
				n = (n >> 8 & 0xff) | (n & 0xff) << 8;
			p[0] = n;
			p[1] = n >> 8;
			break;
		case 4:
			n = v >= 1.0f ? INT32_MAX : v * 2147483648.0f;
			n ^= flip ? INT32_MIN : 0;
			if (format == PCM_SAMPLE_UINT32_LE ||
			    format == PCM_SAMPLE_SINT32_LE ||
			    format == PCM_SAMPLE_UINT24_32_LE ||
			    format == PCM_SAMPLE_SINT24_32_LE)
				*(uint32_t *) p = host2uint32_t_le(n);
			else
				*(uint32_t *) p = host2uint32_t_be(n);
			break;
		default:
			return ENOTSUP;
		}
	}

	return EOK;
}

/** @}
 */
