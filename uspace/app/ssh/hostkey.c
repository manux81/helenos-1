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

/** @addtogroup ssh
 * @{
 */
/**
 * @file Host keys of servers and the list of those which are known
 */

#include <mbedtls/base64.h>
#include <ssh/files.h>
#include <ssh/prompt.h>
#include <ssh/pubkey.h>
#include <stdio.h>
#include <stdlib.h>
#include <str.h>
#include "hostkey.h"

#define KNOWN_HOSTS "known_hosts"

enum {
	max_key = pubkey_max_size,
	max_line = 4096
};

/** Name of the server in the list. */
static void host_name(ssh_t *ssh, char *name, size_t size)
{
	if (ssh->port == 22)
		str_cpy(name, size, ssh->host);
	else
		(void) snprintf(name, size, "[%s]:%u", ssh->host, ssh->port);
}

/** Find the key of the server in the list.
 *
 * @param type Place to store type of the key
 * @param key Place to store the key in Base64
 * @param size Size of both places
 * @return @c false if the server is not known
 */
static bool find_known(ssh_t *ssh, char *type, char *key, size_t size)
{
	char path[files_max_path];
	char host[300];
	char name[300];
	char *line;
	bool found = false;
	FILE *f;

	host_name(ssh, host, sizeof(host));
	line = malloc(max_line);
	if (line == NULL || files_path(KNOWN_HOSTS, path, sizeof(path)) != EOK) {
		free(line);
		return false;
	}
	f = fopen(path, "r");
	while (f != NULL && !found && fgets(line, max_line, f) != NULL) {
		char *rest = line;
		char *parts[3];

		for (int i = 0; i < 3; i++) {
			parts[i] = rest;
			while (*rest != '\0' && *rest != ' ' && *rest != '\n')
				rest++;
			if (*rest != '\0')
				*rest++ = '\0';
		}
		str_cpy(name, sizeof(name), parts[0]);
		if (str_casecmp(name, host) == 0) {
			str_cpy(type, size, parts[1]);
			str_cpy(key, size, parts[2]);
			found = true;
		}
	}
	if (f != NULL)
		(void) fclose(f);
	free(line);
	return found;
}

/** Get algorithms which we ask for.
 *
 * The one of a key which is already known is the first.
 *
 * @param names Place for 8 names, NULL is after the last one
 */
void hostkey_algorithms(ssh_t *ssh, const char **names)
{
	char *type = malloc(2 * max_key);
	char *key = malloc(2 * max_key);
	bool known;
	size_t count = 0;

	known = type != NULL && key != NULL && find_known(ssh, type, key,
	    2 * max_key);
	for (int pass = known ? 0 : 1; pass < 2; pass++) {
		for (size_t i = 0; pubkey_algs[i].alg != NULL; i++) {
			bool same = known && str_cmp(pubkey_algs[i].type,
			    type) == 0;

			if (same == (pass == 0))
				names[count++] = pubkey_algs[i].alg;
		}
	}
	names[count] = NULL;
	free(type);
	free(key);
}

/** Compare the host key with the known one, ask the user if it is new. */
errno_t hostkey_check(ssh_t *ssh, const uint8_t *key, size_t size)
{
	size_t text_size = 2 * max_key;
	char *known_type = malloc(text_size);
	char *known = malloc(text_size);
	char *text = malloc(text_size);
	char type[64];
	char name[300];
	char print[80];
	char question[600];
	const uint8_t *type_data;
	size_t type_size;
	size_t length;
	reader_t reader;
	bool confirmed;
	errno_t rc = EOK;

	reader_init(&reader, key, size);
	type_data = read_string(&reader, &type_size);
	copy_text(type, sizeof(type), type_data, type_size);
	if (known_type == NULL || known == NULL || text == NULL ||
	    mbedtls_base64_encode((unsigned char *) text, text_size, &length,
	    key, size) != 0) {
		rc = ssh_error(ssh, ENOMEM, "There is not enough memory.");
		goto finish;
	}
	pubkey_fingerprint(key, size, print, sizeof(print));
	host_name(ssh, name, sizeof(name));

	if (find_known(ssh, known_type, known, text_size)) {
		if (str_cmp(known_type, type) == 0 && str_cmp(known, text) == 0)
			goto finish;
		(void) files_path(KNOWN_HOSTS, question, sizeof(question));
		rc = ssh_error(ssh, EPERM, "THE KEY OF %s HAS CHANGED!\n"
		    "Somebody may be pretending to be this computer, or it was "
		    "installed again.\nThe new key is %s.\nIf you are sure, "
		    "remove its line from\n%s", name, print, question);
		goto finish;
	}

	(void) snprintf(question, sizeof(question),
	    "%s is not known yet. Its key (%s) is\n%s\n"
	    "Is it the right one (yes/no)? ", name, type, print);
	ssh_set_limit(ssh, 0);
	confirmed = prompt_confirm(question);
	ssh_set_limit(ssh, 60);
	if (!confirmed) {
		rc = ssh_error(ssh, EPERM, "The key of %s was not confirmed.",
		    name);
		goto finish;
	}
	if (files_append_host(KNOWN_HOSTS, name, type, text) != EOK) {
		fprintf(stderr, "The key was not saved, you will be asked "
		    "again.\n");
	}
finish:
	free(known_type);
	free(known);
	free(text);
	return rc;
}

/** @}
 */
