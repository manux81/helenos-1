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

/** @addtogroup netsurf
 * @{
 */
/**
 * @file Conversion of character sets with libparserutils
 */

#include <errno.h>
#include <iconv.h>
#include <parserutils/charset/codec.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

struct iconv {
	parserutils_charset_codec *from;
	parserutils_charset_codec *to;
	/** Size of the smallest character in the input */
	unsigned unit;
	bool utf8;
};

/** Get size of the character at the start of the input. */
static size_t char_size(iconv_t cd, const uint8_t *in)
{
	if (cd->utf8) {
		if (*in >= 0xf0)
			return 4;
		return *in >= 0xe0 ? 3 : *in >= 0xc0 ? 2 : 1;
	}
	return cd->unit;
}

/** Create codec that does not replace what it does not know. */
static parserutils_charset_codec *create(const char *name)
{
	parserutils_charset_codec_optparams params = {
		.error_mode.mode = PARSERUTILS_CHARSET_CODEC_ERROR_STRICT
	};
	parserutils_charset_codec *codec;
	size_t size = strcspn(name, "/");
	char *base = strndup(name, size);

	/* There can be //TRANSLIT after the name */
	if (base == NULL)
		return NULL;
	if (parserutils_charset_codec_create(base, &codec) != PARSERUTILS_OK)
		codec = NULL;
	free(base);
	if (codec != NULL) {
		(void) parserutils_charset_codec_setopt(codec,
		    PARSERUTILS_CHARSET_CODEC_ERROR_MODE, &params);
	}
	return codec;
}

iconv_t iconv_open(const char *to, const char *from)
{
	iconv_t cd = calloc(1, sizeof(struct iconv));

	if (cd != NULL) {
		cd->from = create(from);
		cd->to = create(to);
		cd->utf8 = strncasecmp(from, "utf-8", 5) == 0 ||
		    strncasecmp(from, "utf8", 4) == 0;
		cd->unit = strncasecmp(from, "utf-16", 6) == 0 ? 2 : 1;
		if (cd->from != NULL && cd->to != NULL)
			return cd;
		(void) iconv_close(cd);
	}
	errno = EINVAL;
	return (iconv_t) -1;
}

int iconv_close(iconv_t cd)
{
	if (cd->from != NULL)
		(void) parserutils_charset_codec_destroy(cd->from);
	if (cd->to != NULL)
		(void) parserutils_charset_codec_destroy(cd->to);
	free(cd);
	return 0;
}

/** Convert text character by character, so that it can stop at any of them. */
size_t iconv(iconv_t cd, char **in, size_t *inleft, char **out,
    size_t *outleft)
{
	if (in == NULL || *in == NULL) {
		(void) parserutils_charset_codec_reset(cd->from);
		(void) parserutils_charset_codec_reset(cd->to);
		return 0;
	}

	while (*inleft > 0) {
		const uint8_t *src = (const uint8_t *) *in;
		size_t size = char_size(cd, src);
		size_t srcleft;
		uint32_t wide[1];
		uint8_t *dst = (uint8_t *) wide;
		size_t dstleft = sizeof(wide);
		const uint8_t *mid = (const uint8_t *) wide;
		size_t midleft;
		uint8_t *end = (uint8_t *) *out;
		size_t endleft = *outleft;
		parserutils_error rc;

		if (size > *inleft) {
			errno = EINVAL;
			return (size_t) -1;
		}
		srcleft = size;
		rc = parserutils_charset_codec_decode(cd->from, &src, &srcleft,
		    &dst, &dstleft);
		if (rc != PARSERUTILS_OK && rc != PARSERUTILS_NEEDDATA) {
			errno = EILSEQ;
			return (size_t) -1;
		}
		midleft = sizeof(wide) - dstleft;
		if (midleft > 0) {
			rc = parserutils_charset_codec_encode(cd->to, &mid,
			    &midleft, &end, &endleft);
			if (rc != PARSERUTILS_OK || midleft > 0) {
				(void) parserutils_charset_codec_reset(
				    cd->from);
				errno = rc == PARSERUTILS_NOMEM ? E2BIG :
				    EILSEQ;
				return (size_t) -1;
			}
		}
		*in += size;
		*inleft -= size;
		*out = (char *) end;
		*outleft = endleft;
	}
	return 0;
}

/** @}
 */
