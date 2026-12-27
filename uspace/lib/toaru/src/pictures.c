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

/** @addtogroup libtoaru
 * @{
 */
/**
 * @file Loading of sprites by libgfximage
 */

#include <gfximage/image.h>
#include <stdlib.h>
#include <string.h>
#include <toaru/graphics.h>

int toaru_load_picture(sprite_t *, const char *);

/** Load a picture in any format that is known to the system.
 *
 * @return Zero on success
 */
int toaru_load_picture(sprite_t *sprite, const char *path)
{
	gfximage_info_t info;
	gfximage_t image;

	if (gfximage_load(path, 0, &image, &info) != EOK)
		return 1;
	memset(sprite, 0, sizeof(*sprite));
	sprite->width = image.width;
	sprite->height = image.height;
	sprite->bitmap = image.pixels;
	sprite->alpha = info.alpha ? ALPHA_EMBEDDED : 0;
	return 0;
}

/** @}
 */
