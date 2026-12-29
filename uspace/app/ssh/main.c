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
 * @file Client of SSH
 */

#include <errno.h>
#include <ssh/files.h>
#include <ssh/prompt.h>
#include <ssh/key.h>
#include <ssh/transport.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <str.h>
#include "auth.h"
#include "hostkey.h"
#include "session.h"

#define NAME "ssh"

/** Status when the connection has failed, others are of the program */
#define FAILED 255

typedef struct {
	const char *host;
	const char *user;
	const char *key_path;
	uint16_t port;
	bool terminal;
	bool create_key;
	bool copy_key;
	/** Command from all remaining arguments or @c NULL */
	char *command;
} options_t;

static void print_syntax(void)
{
	printf("Work on another computer by the protocol SSH.\n"
	    "Syntax:\n"
	    "\t" NAME " [options] [user@]host            Open its shell\n"
	    "\t" NAME " [options] [user@]host <command>  Run one command\n"
	    "\t" NAME " -k [options] [user@]host         Let it know your key, so "
	    "that\n"
	    "\t                                     it does not ask for a "
	    "password\n"
	    "\t" NAME " -g                               Print your public key, "
	    "create it\n"
	    "\t                                     if you do not have any\n"
	    "Options:\n"
	    "\t-p <port>  Port, 22 if it is not given\n"
	    "\t-l <user>  Name of the user on that computer\n"
	    "\t-i <file>  Private key ECDSA P-256 in the format PEM\n"
	    "\t-t         Use a terminal also for a command\n"
	    "Files can be copied by " NAME " host 'cat file' > file\n"
	    "In the shell, Enter ~ . ends a connection which does not answer.\n");
}

/** Join arguments to one command like other clients do. */
static char *join(int argc, char *argv[])
{
	size_t size = 1;
	char *text;

	for (int i = 0; i < argc; i++)
		size += str_size(argv[i]) + 1;
	text = calloc(1, size);
	for (int i = 0; text != NULL && i < argc; i++) {
		if (i > 0)
			str_append(text, size, " ");
		str_append(text, size, argv[i]);
	}
	return text;
}

/** Read arguments.
 *
 * @return @c false if they are wrong
 */
static bool read_options(int argc, char *argv[], options_t *options)
{
	int i = 1;
	char *at;

	options->port = 22;
	for (; i < argc && argv[i][0] == '-'; i++) {
		const char *name = argv[i];
		const char *value;

		if (str_cmp(name, "-t") == 0) {
			options->terminal = true;
			continue;
		}
		if (str_cmp(name, "-g") == 0) {
			options->create_key = true;
			continue;
		}
		if (str_cmp(name, "-k") == 0) {
			options->copy_key = true;
			continue;
		}
		if (++i >= argc)
			return false;
		value = argv[i];
		if (str_cmp(name, "-p") == 0) {
			if (str_uint16_t(value, NULL, 10, true,
			    &options->port) != EOK || options->port == 0)
				return false;
		} else if (str_cmp(name, "-l") == 0) {
			options->user = value;
		} else if (str_cmp(name, "-i") == 0) {
			options->key_path = value;
		} else {
			return false;
		}
	}
	if (options->create_key)
		return i == argc;
	if (i >= argc)
		return false;

	/* The name of the user can contain @ too */
	at = str_rchr(argv[i], '@');
	if (at != NULL) {
		*at = '\0';
		options->user = argv[i];
		options->host = at + 1;
	} else {
		options->host = argv[i];
	}
	i++;
	if (options->host[0] == '\0' || (options->copy_key && i < argc))
		return false;
	if (i < argc) {
		options->command = join(argc - i, argv + i);
		return options->command != NULL;
	}
	options->terminal = !options->copy_key;
	return true;
}

/** Load the key, create the usual one if it does not exist. */
static errno_t prepare_key(const options_t *options, bool create,
    user_key_t *key)
{
	char path[files_max_path];
	const char *reason = "there is not enough memory";
	errno_t rc;

	if (options->key_path != NULL) {
		rc = key_load(key, options->key_path, &reason);
		if (rc != EOK) {
			fprintf(stderr, NAME ": The key %s cannot be used, %s.\n",
			    options->key_path, reason);
		}
		return rc;
	}

	rc = files_path(KEY_FILE, path, sizeof(path));
	if (rc != EOK)
		return rc;
	rc = key_load(key, path, &reason);
	if (rc == ENOENT && create) {
		rc = key_create(path);
		if (rc != EOK) {
			fprintf(stderr, NAME ": The key cannot be created%s.\n",
			    rc == ENOTSUP ? ", the processor has no generator of "
			    "random numbers (RDRAND)" : "");
			return rc;
		}
		fprintf(stderr, "Your new key is in %s\n"
		    "Do not give this file to anybody.%s\n", path,
		    files_are_saved() ? "" :
		    " There is no disk, it will be lost after a restart.");
		rc = key_load(key, path, &reason);
	}
	if (rc != EOK && (rc != ENOENT || create))
		fprintf(stderr, NAME ": The key %s cannot be used, %s.\n", path,
		    reason);
	return rc;
}

static errno_t print_key(const options_t *options)
{
	user_key_t key;
	char line[300];
	errno_t rc = prepare_key(options, true, &key);

	if (rc != EOK)
		return rc;
	rc = key_line(&key, "helenos", line, sizeof(line));
	if (rc == EOK)
		printf("%s\n", line);
	key_free(&key);
	return rc;
}

/** Find out if the user has pressed Ctrl-C while we wait. */
static bool is_canceled(ssh_t *ssh)
{
	(void) ssh;
	return prompt_canceled();
}

static const ssh_ops_t client_ops = {
	.host_algorithms = hostkey_algorithms,
	.check_host = hostkey_check,
	.canceled = is_canceled
};

/** Connect and do what the user wants.
 *
 * @param key Key or @c NULL
 * @param status Place to store status of the program
 */
static errno_t work(const options_t *options, const char *user,
    user_key_t *key, int *status)
{
	static ssh_t ssh;
	session_params_t params = {
		.command = options->command,
		.terminal = options->terminal
	};
	char line[320] = "";
	errno_t rc;

	rc = ssh_connect(&ssh, &client_ops, options->host, options->port);
	if (rc == EOK)
		rc = auth_run(&ssh, user, key);
	/* Programs can be silent as long as they want */
	ssh_set_limit(&ssh, 0);
	if (rc == EOK && options->copy_key) {
		/* The file must not be writable by others */
		params.command = "umask 077; mkdir -p ~/.ssh && "
		    "cat >> ~/.ssh/authorized_keys";
		rc = key_line(key, "helenos", line, sizeof(line) - 1);
		/* Functions for strings replace the end of a line */
		line[str_size(line) + 1] = '\0';
		line[str_size(line)] = '\n';
		params.input = line;
	}
	if (rc == EOK)
		rc = session_run(&ssh, &params, status);
	if (rc != EOK) {
		fprintf(stderr, "%s\n", ssh.error[0] != '\0' ? ssh.error :
		    "The connection has failed.");
	} else if (options->copy_key) {
		if (*status == 0)
			printf("%s knows your key now.\n", options->host);
		else
			fprintf(stderr, "The key could not be saved there.\n");
	}
	ssh_disconnect(&ssh);
	return rc;
}

int main(int argc, char *argv[])
{
	options_t options = { 0 };
	user_key_t key;
	char *name = NULL;
	const char *user;
	bool have_key;
	int status = FAILED;
	errno_t rc;

	if (!read_options(argc, argv, &options)) {
		print_syntax();
		return FAILED;
	}
	if (options.create_key)
		return print_key(&options) == EOK ? 0 : FAILED;

	have_key = prepare_key(&options, options.copy_key, &key) == EOK;
	if (!have_key && (options.copy_key || options.key_path != NULL))
		return FAILED;

	user = options.user;
	if (user == NULL) {
		name = prompt_line("User on that computer: ", true);
		if (name == NULL || name[0] == '\0') {
			fprintf(stderr, NAME ": Say who you are there, like "
			    NAME " user@%s\n", options.host);
			return FAILED;
		}
		user = name;
	}

	rc = work(&options, user, have_key ? &key : NULL, &status);
	if (have_key)
		key_free(&key);
	prompt_free(name);
	free(options.command);
	return rc == EOK ? status : FAILED;
}

/** @}
 */
