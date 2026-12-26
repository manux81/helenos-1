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

/** @addtogroup agents
 * @{
 */
/**
 * @file Accounts
 *
 * HelenOS has neither users nor access rights, so the file with keys can be
 * read by any program. It is kept away from the agent itself by tools.c.
 */

#include <dirent.h>
#include <errno.h>
#include <fibril.h>
#include <https/https.h>
#include <mem.h>
#include <stdio.h>
#include <stdlib.h>
#include <str.h>
#include <time.h>
#include <vfs/vfs.h>
#include "accounts.h"
#include "api.h"
#include "json.h"
#include "strbuf.h"
#include "tools.h"

#define VOLUMES "/vol"
#define FILE_NAME "accounts.json"

account_t accounts[acct_count] = {
	[acct_chatgpt] = { .label = "ChatGPT" },
	[acct_openai] = { .label = "OpenAI API" },
	[acct_claude] = { .label = "Claude API" }
};

acct_id_t account_current = acct_chatgpt;
unsigned agent_changes;

static const char *const names[acct_count] = {
	"chatgpt", "openai", "claude"
};

static const char *const hosts[acct_count] = {
	"api.openai.com", "api.openai.com", "api.anthropic.com"
};

static char *dir;
static bool persistent;
static char host_id[64];

/** Replace a string, an empty one is stored as @c NULL. */
void set_str(char **dest, const char *src)
{
	char *str = src != NULL && src[0] != '\0' ? text_dup(src) : NULL;

	if (*dest != NULL) {
		memset(*dest, 0, str_size(*dest));
		free(*dest);
	}
	*dest = str;
}

/** Try to use a directory for our files. */
static bool try_dir(const char *parent)
{
	vfs_stat_t stat;
	char *path;
	char *probe;
	FILE *f = NULL;

	if (asprintf(&path, "%s/agents", parent) < 0)
		return false;
	/* An empty file may be there if the power was lost at a wrong moment */
	if (vfs_stat_path(path, &stat) == EOK && stat.is_file &&
	    stat.size == 0)
		(void) vfs_unlink_path(path);
	if (vfs_stat_path(path, &stat) != EOK) {
		(void) vfs_link_path(path, KIND_DIRECTORY, NULL);
		file_sync(path);
	}

	/* The volume may be read only */
	if (asprintf(&probe, "%s/probe.tmp", path) >= 0) {
		f = fopen(probe, "w");
		if (f != NULL) {
			fclose(f);
			(void) vfs_unlink_path(probe);
		}
		free(probe);
	}

	if (f == NULL) {
		free(path);
		return false;
	}
	free(dir);
	dir = path;
	return true;
}

/** Find the place for our files on a disk. */
static void find_disk(void)
{
	struct dirent *entry;
	char *path;
	DIR *vol;

	vol = opendir(VOLUMES);
	if (vol != NULL) {
		while (!persistent && (entry = readdir(vol)) != NULL) {
			if (asprintf(&path, VOLUMES "/%s", entry->d_name) < 0)
				break;
			persistent = try_dir(path);
			free(path);
		}
		closedir(vol);
	}
}

/** Directory with files of the application, must not be read by agents. */
const char *accounts_path(void)
{
	return dir != NULL ? dir : "/cfg/agents";
}

bool accounts_persistent(void)
{
	return persistent;
}

/** Identifier of this installation for signing in. */
const char *accounts_host_id(void)
{
	uint8_t b[16];

	if (host_id[0] == '\0' && https_random(b, sizeof(b)) == EOK) {
		b[6] = (b[6] & 0x0f) | 0x40;
		b[8] = (b[8] & 0x3f) | 0x80;
		(void) snprintf(host_id, sizeof(host_id), "urn:uuid:"
		    "%02x%02x%02x%02x-%02x%02x-%02x%02x-%02x%02x-"
		    "%02x%02x%02x%02x%02x%02x", b[0], b[1], b[2], b[3], b[4],
		    b[5], b[6], b[7], b[8], b[9], b[10], b[11], b[12], b[13],
		    b[14], b[15]);
	}
	return host_id;
}

static char *read_file(const char *path)
{
	strbuf_t sb = { 0 };
	char buf[1024];
	size_t n;
	FILE *f;

	f = fopen(path, "r");
	if (f == NULL)
		return NULL;
	while ((n = fread(buf, 1, sizeof(buf), f)) > 0)
		strbuf_add_bytes(&sb, buf, n);
	fclose(f);
	memset(buf, 0, sizeof(buf));
	return sb.str;
}

/** Read a file with accounts.
 *
 * @param suffix Suffix of the name
 * @return Contents or @c NULL if it is not valid
 */
static json_t *read_accounts(const char *suffix)
{
	json_t *root = NULL;
	char *path;
	char *text;

	if (asprintf(&path, "%s/" FILE_NAME "%s", accounts_path(), suffix) < 0)
		return NULL;
	text = read_file(path);
	free(path);
	if (text != NULL) {
		root = json_parse(text);
		memset(text, 0, str_size(text));
		free(text);
	}
	return root;
}

/** Load accounts from the file. */
static void load_file(void)
{
	json_t *root;
	json_t *item;

	root = read_accounts("");
	/* The power may have been lost while it was being written */
	if (root == NULL)
		root = read_accounts(".new");
	if (root == NULL)
		return;

	str_cpy(host_id, sizeof(host_id), json_str(root, "host_id"));
	for (int i = 0; i < acct_count; i++) {
		account_t *acct = &accounts[i];

		if (str_cmp(json_str(root, "current"), names[i]) == 0)
			account_current = i;
		item = json_get(root, names[i]);
		if (item == NULL)
			continue;
		set_str(&acct->key, json_str(item, "key"));
		set_str(&acct->model, json_str(item, "model"));
		set_str(&acct->user, json_str(item, "user"));
		set_str(&acct->refresh, json_str(item, "refresh"));
		set_str(&acct->client_id, json_str(item, "client_id"));
		set_str(&acct->ca_file, json_str(item, "ca_file"));
		if (json_str(item, "host")[0] != '\0')
			set_str(&acct->host, json_str(item, "host"));
		acct->port = json_int(item, "port", 443);
		acct->expires = json_int(item, "expires", 0);
	}
	json_free(root);
	agent_changes++;
}

/** Wait until disks are mounted, we may be started sooner. */
static errno_t wait_for_disk(void *arg)
{
	(void) arg;

	for (int i = 0; i < 60 && !persistent; i++) {
		fibril_usleep(500000);
		find_disk();
	}
	if (!persistent)
		return EOK;

	/* Keep what the user has entered meanwhile */
	if (account_any())
		(void) accounts_save();
	else
		load_file();
	agent_changes++;
	return EOK;
}

/** Load accounts from the disk. */
void accounts_load(void)
{
	fid_t fid;

	for (int i = 0; i < acct_count; i++) {
		set_str(&accounts[i].host, hosts[i]);
		accounts[i].port = 443;
	}

	find_disk();
	if (persistent) {
		load_file();
		return;
	}

	(void) try_dir("/cfg");
	fid = fibril_create(wait_for_disk, NULL);
	if (fid != 0)
		fibril_add_ready(fid);
}

static void save_str(strbuf_t *sb, const char *name, const char *value)
{
	if (value != NULL) {
		strbuf_printf(sb, ",\n\t\t\"%s\": ", name);
		strbuf_json(sb, value);
	}
}

/** Save accounts to the disk.
 *
 * @return @c true on success
 */
bool accounts_save(void)
{
	strbuf_t sb = { 0 };
	char *path = NULL;
	bool ok = false;

	strbuf_printf(&sb, "{\n\t\"current\": \"%s\",\n\t\"host_id\": \"%s\"",
	    names[account_current], host_id);
	for (int i = 0; i < acct_count; i++) {
		account_t *acct = &accounts[i];

		strbuf_printf(&sb, ",\n\t\"%s\": {\n\t\t\"expires\": %ld",
		    names[i], acct->expires);
		save_str(&sb, "key", acct->key);
		save_str(&sb, "refresh", acct->refresh);
		save_str(&sb, "client_id", acct->client_id);
		save_str(&sb, "user", acct->user);
		save_str(&sb, "model", acct->model);
		save_str(&sb, "ca_file", acct->ca_file);
		if (str_cmp(acct->host, hosts[i]) != 0)
			save_str(&sb, "host", acct->host);
		if (acct->port != 443)
			strbuf_printf(&sb, ",\n\t\t\"port\": %u", acct->port);
		strbuf_add(&sb, "\n\t}");
	}
	strbuf_add(&sb, "\n}\n");

	if (sb.failed || asprintf(&path, "%s/" FILE_NAME, accounts_path()) < 0)
		goto finish;

	ok = file_store(path, sb.str, sb.len) == EOK;
finish:
	if (sb.str != NULL)
		memset(sb.str, 0, sb.len);
	strbuf_free(&sb);
	free(path);
	agent_changes++;
	return ok;
}

bool account_ready(acct_id_t id)
{
	return accounts[id].key != NULL;
}

bool account_any(void)
{
	for (int i = 0; i < acct_count; i++) {
		if (account_ready(i))
			return true;
	}
	return false;
}

/** Use the account for new conversations. */
void account_select(acct_id_t id)
{
	account_current = id;
	(void) accounts_save();
}

/** Set key of an API and use the account. */
void account_set_key(acct_id_t id, const char *key)
{
	set_str(&accounts[id].key, key);
	set_str(&accounts[id].model, NULL);
	account_current = id;
	models_request(id);
	(void) accounts_save();
}

/** Forget keys of the account. */
void account_forget(acct_id_t id)
{
	set_str(&accounts[id].key, NULL);
	set_str(&accounts[id].refresh, NULL);
	set_str(&accounts[id].user, NULL);
	set_str(&accounts[id].model, NULL);
	accounts[id].expires = 0;
	(void) accounts_save();
}

/** Get a new access token if the current one is about to expire.
 *
 * @param id Account
 * @param error Buffer for description of the error
 * @param size Size of the buffer
 * @return EOK on success or an error code
 */
errno_t account_refresh(acct_id_t id, char *error, size_t size)
{
	static bool busy;
	account_t *acct = &accounts[id];
	errno_t rc = EOK;

	if (id != acct_chatgpt || acct->refresh == NULL)
		return EOK;

	/* The refresh token can be used only once */
	while (busy)
		fibril_usleep(20000);
	if (time(NULL) < acct->expires - 120)
		return EOK;

	busy = true;
	rc = oauth_refresh(acct, error, size);
	busy = false;
	if (rc == EOK)
		(void) accounts_save();
	return rc;
}

/** @}
 */
