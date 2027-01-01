/*
 * Copyright (c) 2011 Jiri Svoboda
 * Copyright (c) 2011 Martin Sucha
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

#include <stdbool.h>
#include <dirent.h>
#include <errno.h>
#include <macros.h>
#include <stdlib.h>
#include <vfs/vfs.h>
#include <str.h>
#include <adt/odict.h>

#include "scli.h"
#include "cmds/cmds.h"
#include "compl.h"
#include "exec.h"
#include "tok.h"
#include "util.h"

static errno_t compl_init(char32_t *text, size_t pos, size_t *cstart, void **state);
static errno_t compl_get_next(void *state, char **compl);
static void compl_fini(void *state);

/** Bdsh implementation of completion ops. */
tinput_compl_ops_t compl_ops = {
	.init = compl_init,
	.get_next = compl_get_next,
	.fini = compl_fini
};

typedef struct {
	char *word;
	const char *prefix;
	char *path;
	odlink_t *alias;
	module_t *module;
	builtin_t *builtin;
	const char *const *options;
	DIR *dir;
	DIR *volumes;
	bool directories;
	bool scripts;
	char *result;
} compl_t;

static const char *const help_topics[] = { "commands", "keys", NULL };
static const char *const color_names[] = {
	"auto", "off", "on", "blue", "green", "cyan", "red",
	"magenta", "yellow", "white", NULL
};

/** Only parse the portion before the cursor. An incomplete quote or a
 * later command must not prevent completion of the current word.
 */
static errno_t context(compl_t *cs, char *line, size_t pos, size_t *start)
{
	tokenizer_t tok;
	size_t n;
	size_t limit = min(pos + 1, WORD_MAX);
	token_t *tokens = calloc(limit, sizeof(token_t));
	if (tokens == NULL)
		return ENOMEM;
	errno_t rc = tok_init(&tok, line, tokens, limit);
	if (rc == EOK)
		rc = tok_tokenize_partial(&tok, &n);
	if (rc != EOK)
		goto out;

	*start = pos;
	if (n > 0 && tokens[n - 1].type == TOKTYPE_TEXT) {
		*start = tokens[--n].char_start;
		cs->word = str_dup(tokens[n].text);
	} else {
		cs->word = str_dup("");
	}
	if (!cs->word) {
		rc = ENOMEM;
		goto out;
	}

	const char *command = NULL;
	bool redirect = false;
	for (size_t i = 0; i < n; i++) {
		if (tokens[i].type == TOKTYPE_SPACE)
			continue;
		if (tok_separator(tokens[i].type)) {
			command = NULL;
			redirect = false;
		} else if (tok_redirection(tokens[i].type)) {
			redirect = true;
		} else if (redirect) {
			redirect = false;
		} else if (!command) {
			command = tokens[i].text;
		}
	}

	cs->prefix = cs->word;
	char *slash = str_rchr(cs->word, '/');
	if (slash) {
		cs->prefix = slash + 1;
		cs->path = str_ndup(cs->word, max(1, slash - cs->word));
	} else if (!redirect && command && !str_cmp(command, "help")) {
		cs->options = help_topics;
		cs->alias = odict_first(&alias_dict);
		cs->module = modules;
		cs->builtin = builtins;
		goto out;
	} else if (!redirect && command && (!str_cmp(command, "alias") ||
	    !str_cmp(command, "unalias"))) {
		cs->alias = odict_first(&alias_dict);
		goto out;
	} else if (!redirect && command && !str_cmp(command, "color")) {
		cs->options = color_names;
		goto out;
	} else if (!redirect && !command) {
		cs->alias = odict_first(&alias_dict);
		cs->module = modules;
		cs->builtin = builtins;
		cs->path = str_dup(search_dir[0]);
		cs->volumes = opendir("/vol");
	} else {
		cs->path = str_dup(".");
	}

	if (!cs->path) {
		rc = ENOMEM;
		goto out;
	}
	cs->directories = !redirect && command && !str_cmp(command, "cd");
	cs->dir = opendir(cs->path);
out:
	tok_fini(&tok);
	free(tokens);
	return rc;
}

static errno_t compl_init(char32_t *text, size_t pos, size_t *cstart, void **state)
{
	compl_t *cs = calloc(1, sizeof(*cs));
	if (!cs)
		return ENOMEM;
	char32_t save = text[pos];
	text[pos] = 0;
	char *line = wstr_to_astr(text);
	text[pos] = save;
	errno_t rc = line ? context(cs, line, pos, cstart) : ENOMEM;
	free(line);
	if (rc != EOK) {
		compl_fini(cs);
		return rc;
	}
	*state = cs;
	return EOK;
}

/** Enumerate the same Lua commands that can be invoked by name. */
static errno_t next_volume(compl_t *cs)
{
	struct dirent *entry;
	while (cs->volumes && (entry = readdir(cs->volumes)) != NULL) {
		free(cs->path);
		cs->path = NULL;
		if (asprintf(&cs->path, "/vol/%s/uspace/commands", entry->d_name) < 0)
			return ENOMEM;
		cs->dir = opendir(cs->path);
		if (cs->dir) {
			cs->scripts = true;
			return EOK;
		}
	}
	return ENOENT;
}

static errno_t next_name(compl_t *cs, const char **name, bool *directory)
{
	*directory = false;
	if (cs->options && *cs->options) {
		*name = *cs->options++;
		return EOK;
	}
	if (cs->alias) {
		*name = odict_get_instance(cs->alias, alias_t, odict)->name;
		cs->alias = odict_next(cs->alias, &alias_dict);
		return EOK;
	}
	if (cs->module && cs->module->name) {
		*name = cs->module++->name;
		return EOK;
	}
	if (cs->builtin && cs->builtin->name) {
		*name = cs->builtin++->name;
		return EOK;
	}

	while (true) {
		if (!cs->dir) {
			errno_t rc = next_volume(cs);
			if (rc != EOK)
				return rc;
		}
		struct dirent *entry = readdir(cs->dir);
		if (!entry) {
			closedir(cs->dir);
			cs->dir = NULL;
			continue;
		}
		char *base = entry->d_name;
		if (!str_test_prefix(base, cs->prefix))
			continue;

		char *path;
		if (asprintf(&path, "%s/%s", cs->path, base) < 0)
			return ENOMEM;
		vfs_stat_t st;
		errno_t rc = vfs_stat_path(path, &st);
		free(path);
		if (rc != EOK || (cs->directories && !st.is_directory))
			continue;

		if (cs->scripts) {
			/* The directory stays when the command is removed */
			if (asprintf(&path, "%s/%s/%s.lua", cs->path, base,
			    base) < 0)
				return ENOMEM;
			rc = vfs_stat_path(path, &st);
			free(path);
			if (rc != EOK)
				continue;
		}
		*name = base;
		*directory = !cs->scripts && st.is_directory;
		return EOK;
	}
}

static errno_t compl_get_next(void *state, char **compl)
{
	compl_t *cs = state;
	const char *name;
	bool directory;

	do {
		errno_t rc = next_name(cs, &name, &directory);
		if (rc != EOK)
			return rc;
	} while (!str_test_prefix(name, cs->prefix) ||
	    str_chr(name, '\n') || str_chr(name, '\r') || str_chr(name, '\t'));

	char *word;
	if (asprintf(&word, "%.*s%s", (int)(cs->prefix - cs->word), cs->word,
	    name) < 0)
		return ENOMEM;
	char *escaped = tok_escape(word);
	free(word);
	if (!escaped)
		return ENOMEM;
	free(cs->result);
	cs->result = NULL;
	int len = asprintf(&cs->result, "%s%c", escaped, directory ? '/' : ' ');
	free(escaped);
	if (len < 0)
		return ENOMEM;
	*compl = cs->result;
	return EOK;
}

static void compl_fini(void *state)
{
	compl_t *cs = state;
	if (cs->dir)
		closedir(cs->dir);
	if (cs->volumes)
		closedir(cs->volumes);
	free(cs->result);
	free(cs->word);
	free(cs->path);
	free(cs);
}
