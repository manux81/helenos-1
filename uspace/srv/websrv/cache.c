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


/** @addtogroup websrv
 * @{
 */
/**
 * @file Files and scripts which do not have to be made again
 *
 * There are answers of servers which say that they never change, and scripts
 * after they were read by the engine. They are in a directory in memory, so
 * all engines use them and they are forgotten when the computer stops.
 */

#include <dirent.h>
#include <errno.h>
#include <fibril.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <str.h>
#include <strbuf.h>
#include <string.h>
#include <task.h>
#include <vfs/vfs.h>
#include "server.h"

#include <netsurf_port.h>

#define CACHE_DIR "/tmp/webcache"

enum {
	cache_magic = 0x57435232,
	max_path = 320,
	/** Everything is forgotten when there would be more */
	max_total = 64 * 1024 * 1024,
	max_one = 24 * 1024 * 1024,
	/** It is faster to read a short script again */
	min_code = 2048,
	/** Milliseconds */
	store_delay = 3000
};

/** Beginning of a file, the key, the text and data are after it */
typedef struct {
	uint32_t magic;
	uint32_t key_size;
	uint32_t text_size;
	uint32_t data_size;
	/** What the data were made from */
	uint64_t source;
	uint64_t source_size;
} cache_head_t;

/** Code which waits until it is written */
typedef struct code {
	struct code *next;
	char *name;
	uint64_t source;
	size_t source_size;
	size_t size;
	uint8_t data[];
} code_t;

static code_t *codes;
static bool writing;

/** Calculate a number which tells texts from each other.
 *
 * It does not have to withstand attacks: a file is used only for the address
 * which it came from.
 */
static uint64_t get_mark(const char *data, size_t size)
{
	uint64_t mark = 0x9e3779b97f4a7c15 ^ size;
	uint64_t word;

	for (; size >= sizeof(word); size -= sizeof(word)) {
		memcpy(&word, data, sizeof(word));
		mark = (mark ^ word) * 0xff51afd7ed558ccd;
		mark ^= mark >> 32;
		data += sizeof(word);
	}
	word = 0;
	memcpy(&word, data, size);
	mark = (mark ^ word) * 0xff51afd7ed558ccd;
	return mark ^ (mark >> 32);
}

static void get_path(char *path, char kind, const char *key)
{
	snprintf(path, max_path, CACHE_DIR "/%c%016llx", kind,
	    (unsigned long long) get_mark(key, str_size(key)));
}

/** Read a file from the cache.
 *
 * @param kind Kind of the file
 * @param key Address
 * @param source Mark of the source
 * @param source_size Size of the source
 * @param text Place for the text or @c NULL
 * @param data Place for data, they have to be freed
 * @param size Place for the size
 * @return @c true if it was there
 */
static bool cache_read(char kind, const char *key, uint64_t source,
    size_t source_size, strbuf_t *text, uint8_t **data, size_t *size)
{
	char path[max_path];
	cache_head_t head;
	bool found = false;
	char *rest = NULL;
	FILE *f;

	get_path(path, kind, key);
	f = fopen(path, "rb");
	if (f == NULL)
		return false;
	if (fread(&head, sizeof(head), 1, f) != 1 ||
	    head.magic != cache_magic || head.source != source ||
	    head.source_size != source_size ||
	    head.key_size != str_size(key) || head.text_size > max_one ||
	    head.data_size > max_one)
		goto end;
	rest = malloc(head.key_size + head.text_size + 1);
	if (rest == NULL || fread(rest, head.key_size + head.text_size, 1,
	    f) != 1 || memcmp(rest, key, head.key_size) != 0)
		goto end;
	*data = malloc(head.data_size + 1);
	if (*data == NULL)
		goto end;
	if (head.data_size > 0 && fread(*data, head.data_size, 1, f) != 1) {
		free(*data);
		goto end;
	}
	*size = head.data_size;
	if (text != NULL)
		strbuf_add_bytes(text, rest + head.key_size, head.text_size);
	found = true;
end:
	free(rest);
	fclose(f);
	return found;
}

/** Forget everything if there is no more space. */
static void make_space(size_t size)
{
	uint64_t total = size;
	char path[max_path];
	struct dirent *item;
	vfs_stat_t stat;

	for (int pass = 0; pass < 2; pass++) {
		DIR *dir = opendir(CACHE_DIR);

		if (dir == NULL) {
			(void) vfs_link_path(CACHE_DIR, KIND_DIRECTORY, NULL);
			return;
		}
		while ((item = readdir(dir)) != NULL) {
			snprintf(path, sizeof(path), CACHE_DIR "/%s",
			    item->d_name);
			if (pass > 0)
				(void) vfs_unlink_path(path);
			else if (vfs_stat_path(path, &stat) == EOK)
				total += stat.size;
		}
		closedir(dir);
		if (total <= max_total)
			return;
	}
}

static void cache_write(char kind, const char *key, uint64_t source,
    size_t source_size, const char *text, size_t text_size,
    const uint8_t *data, size_t size)
{
	char path[max_path];
	char part[max_path + 32];
	cache_head_t head = {
		.magic = cache_magic,
		.key_size = str_size(key),
		.text_size = text_size,
		.data_size = size,
		.source = source,
		.source_size = source_size
	};
	bool good;
	FILE *f;

	if (size > max_one || text_size > max_one)
		return;
	make_space(size);
	get_path(path, kind, key);
	/* Others must not see a part of it */
	snprintf(part, sizeof(part), "%s-%llu", path,
	    (unsigned long long) task_get_id());
	f = fopen(part, "wb");
	if (f == NULL)
		return;
	good = fwrite(&head, sizeof(head), 1, f) == 1 &&
	    fwrite(key, head.key_size, 1, f) == 1 &&
	    (text_size == 0 || fwrite(text, text_size, 1, f) == 1) &&
	    (size == 0 || fwrite(data, size, 1, f) == 1);
	if (fclose(f) != 0)
		good = false;
	if (good) {
		(void) vfs_unlink_path(path);
		good = vfs_rename_path(part, path) == EOK;
	}
	if (!good)
		(void) vfs_unlink_path(part);
}

/** Find an answer of a server.
 *
 * @param url Address
 * @param headers Headers are added to it, each of them ends by zero
 * @param data Place for the body, it has to be freed
 * @param size Place for the size of the body
 * @return @c true if it was there
 */
bool cache_find(const char *url, strbuf_t *headers, uint8_t **data,
    size_t *size)
{
	return cache_read('a', url, 0, 0, headers, data, size);
}

/** Remember an answer which never changes. */
void cache_store(const char *url, const strbuf_t *headers,
    const uint8_t *data, size_t size)
{
	cache_write('a', url, 0, 0, headers->str, headers->len, data, size);
}

static bool find_code(const char *name, const char *text, size_t size,
    uint8_t **code, size_t *code_size)
{
	return size >= min_code && cache_read('c', name, get_mark(text, size),
	    size, NULL, code, code_size);
}

static errno_t write_codes(void *arg)
{
	(void) arg;

	while (codes != NULL) {
		code_t *c = codes;

		codes = c->next;
		cache_write('c', c->name, c->source, c->source_size, NULL, 0,
		    c->data, c->size);
		free(c->name);
		free(c);
	}
	writing = false;
	return EOK;
}

static void start_writing(void *arg)
{
	fid_t fibril = fibril_create(write_codes, NULL);

	(void) arg;
	if (fibril != 0)
		fibril_add_ready(fibril);
	else
		writing = false;
}

/** Remember code of a script, but let the page load first. */
static void store_code(const char *name, const char *text, size_t size,
    const uint8_t *code, size_t code_size)
{
	code_t *c;

	if (size < min_code || code_size > max_one)
		return;
	c = malloc(sizeof(code_t) + code_size);
	if (c == NULL)
		return;
	c->name = str_dup(name);
	if (c->name == NULL) {
		free(c);
		return;
	}
	c->source = get_mark(text, size);
	c->source_size = size;
	c->size = code_size;
	memcpy(c->data, code, code_size);
	c->next = codes;
	codes = c;
	if (!writing)
		writing = engine_schedule(store_delay, start_writing, NULL) ==
		    NSERROR_OK;
}

void cache_init(void)
{
	port_code_find = find_code;
	port_code_store = store_code;
}

/** @}
 */
