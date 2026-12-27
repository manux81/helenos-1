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

/** @addtogroup libprint
 * @{
 */
/**
 * @file Printing of files
 */

#include <doc/story.h>
#include <errno.h>
#include <mem.h>
#include <print/file.h>
#include <stdio.h>
#include <stdlib.h>
#include <str.h>
#include <toaru/graphics.h>
#include <vgfx/fix.h>

enum {
	/** Longer texts would have thousands of pages */
	text_max = 4 * 1024 * 1024
};

/** Find out what can be done with a file from its contents. */
print_file_kind_t print_file_kind(const char *path)
{
	uint8_t head[8] = { 0 };
	FILE *f = fopen(path, "rb");

	if (f == NULL)
		return print_file_text;
	(void) fread(head, 1, sizeof(head), f);
	(void) fclose(f);
	if (memcmp(head, "%PDF-", 5) == 0)
		return print_file_pdf;
	if (memcmp(head, "\x89PNG", 4) == 0 ||
	    memcmp(head, "\xff\xd8\xff", 3) == 0 ||
	    memcmp(head, "BM", 2) == 0)
		return print_file_image;
	return print_file_text;
}

static const char *base_name(const char *path)
{
	const char *slash = str_rchr(path, '/');

	return slash != NULL ? slash + 1 : path;
}

/** Make document from a text which keeps its lines and spaces.
 *
 * @param title Name of the document
 * @param text Text
 * @param rstory Place to store the document
 */
errno_t print_text_story(const char *title, const char *text,
    doc_story_t **rstory)
{
	doc_story_t *story;
	errno_t rc;

	rc = doc_story_create(title, &story);
	if (rc != EOK)
		return rc;
	rc = doc_story_set_header(story, "{title}", NULL, "{date}");
	if (rc == EOK)
		rc = doc_story_set_footer(story, NULL, NULL,
		    "Page {page} of {pages}");
	if (rc == EOK)
		rc = doc_story_add_exact(story, text, VGFX_FIX(9));
	if (rc != EOK) {
		doc_story_destroy(story);
		return rc;
	}
	*rstory = story;
	return EOK;
}

static errno_t load_text(const char *path, doc_story_t **rstory)
{
	FILE *f = fopen(path, "rb");
	size_t alloc = 0;
	size_t size = 0;
	char *text = NULL;
	errno_t rc = EOK;

	if (f == NULL)
		return ENOENT;
	while (rc == EOK) {
		size_t n;

		if (size + 1 >= alloc) {
			char *bigger;

			alloc = alloc * 2 + 65536;
			bigger = realloc(text, alloc);
			if (bigger == NULL) {
				rc = ENOMEM;
				break;
			}
			text = bigger;
		}
		n = fread(text + size, 1, alloc - size - 1, f);
		if (n == 0)
			break;
		size += n;
		if (size > text_max)
			rc = ELIMIT;
	}
	if (rc == EOK && ferror(f))
		rc = EIO;
	(void) fclose(f);
	if (rc == EOK) {
		text[size] = '\0';
		/* Zero bytes are not in texts */
		if (str_size(text) != size)
			rc = ENOTSUP;
	}
	if (rc == EOK)
		rc = print_text_story(base_name(path), text, rstory);
	free(text);
	return rc;
}

static errno_t load_image(const char *path, doc_story_t **rstory)
{
	doc_story_t *story;
	vgfx_image_t image;
	sprite_t sprite;
	errno_t rc;

	memset(&sprite, 0, sizeof(sprite));
	if (load_sprite(&sprite, path) != 0 || sprite.bitmap == NULL)
		return ENOTSUP;
	image = (vgfx_image_t) {
		.pixels = sprite.bitmap,
		.width = sprite.width,
		.height = sprite.height,
		.stride = sprite.width
	};
	rc = doc_story_create(base_name(path), &story);
	if (rc == EOK) {
		/* Small pictures are not enlarged, large ones fit the page */
		rc = doc_story_add_image(story, &image, 0, doc_center, NULL);
		if (rc != EOK)
			doc_story_destroy(story);
	}
	free(sprite.bitmap);
	if (rc == EOK)
		*rstory = story;
	return rc;
}

/** Make document from a text file or a picture.
 *
 * @return EOK on success, ENOTSUP if the contents cannot be printed this way.
 *         PDF files have to be printed by print_submit_file().
 */
errno_t print_file_load(const char *path, doc_story_t **rstory)
{
	switch (print_file_kind(path)) {
	case print_file_text:
		return load_text(path, rstory);
	case print_file_image:
		return load_image(path, rstory);
	default:
		return ENOTSUP;
	}
}

/** @}
 */
