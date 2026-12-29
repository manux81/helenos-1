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

/** @addtogroup sshd
 * @{
 */
/**
 * @file Server of SSH
 */

#include <async.h>
#include <errno.h>
#include <inet/endpoint.h>
#include <inet/tcp.h>
#include <io/log.h>
#include <ssh/access.h>
#include <ssh/files.h>
#include <ssh/key.h>
#include <ssh/prompt.h>
#include <ssh/pubkey.h>
#include <ssh/transport.h>
#include <stdio.h>
#include <stdlib.h>
#include <str.h>
#include <str_error.h>
#include <task.h>
#include "auth.h"
#include "console.h"
#include "session.h"

#define NAME "sshd"

enum {
	default_port = 22,
	max_clients = 8
};

static user_key_t host_key;
static unsigned clients;

static void print_syntax(void)
{
	printf("Let other computers use this one by the protocol SSH.\n"
	    "Syntax:\n"
	    "\t" NAME " -d [-p <port>]  Run the server, port 22 if it is not "
	    "given\n"
	    "\t" NAME " -w              Choose the password for access\n"
	    "\t" NAME " -n              Accept only keys, no password\n"
	    "\t" NAME " -a              Accept a public key from standard input\n"
	    "\t" NAME " -r <print>      Do not accept the key with this "
	    "fingerprint\n"
	    "\t" NAME " -l              List accepted keys and the host key\n"
	    "It is also in System Settings, Privacy & Security.\n");
}

static errno_t sign(ssh_t *ssh, const buf_t *data, buf_t *signature)
{
	return key_sign(ssh, &host_key, data, signature);
}

static const ssh_ops_t server_ops = {
	.sign = sign
};

/** Load the host key, create it if it does not exist. */
static errno_t load_host_key(void)
{
	char path[files_max_path];
	const char *reason;
	errno_t rc;

	rc = files_path(KEY_FILE_HOST, path, sizeof(path));
	if (rc != EOK)
		return rc;
	rc = key_load(&host_key, path, &reason);
	if (rc != ENOENT)
		return rc;
	rc = key_create(path);
	return rc == EOK ? key_load(&host_key, path, &reason) : rc;
}

/** Serve one client, each has its own fibril. */
static void new_client(tcp_listener_t *listener, tcp_conn_t *conn)
{
	ssh_t *ssh;
	errno_t rc;

	(void) listener;
	ssh = clients < max_clients ? calloc(1, sizeof(ssh_t)) : NULL;
	/* The library destroys the connection when this function returns */
	if (ssh == NULL)
		return;
	clients++;
	rc = ssh_accept(ssh, &server_ops, &host_key.public, conn);
	if (rc == EOK)
		rc = auth_run(ssh);
	if (rc == EOK) {
		log_msg(LOG_DEFAULT, LVL_NOTE, "A client has connected.");
		rc = session_run(ssh);
	}
	if (ssh->error[0] != '\0')
		log_msg(LOG_DEFAULT, LVL_NOTE, "%s", ssh->error);
	(void) tcp_conn_send_fin(conn);
	ssh->conn = NULL;
	ssh_disconnect(ssh);
	free(ssh);
	clients--;
}

static tcp_listen_cb_t listen_cb = {
	.new_conn = new_client
};

static tcp_cb_t conn_cb;

static int run_server(uint16_t port)
{
	tcp_listener_t *listener;
	tcp_t *tcp;
	inet_ep_t ep;
	errno_t rc;

	(void) log_init(NAME);
	rc = load_host_key();
	if (rc != EOK) {
		fprintf(stderr, NAME ": The host key cannot be used (%s).\n",
		    str_error(rc));
		return 1;
	}
	rc = console_server_init();
	if (rc == EOK)
		rc = tcp_create(&tcp);
	if (rc == EOK) {
		inet_ep_init(&ep);
		ep.port = port;
		rc = tcp_listener_create(tcp, &ep, &listen_cb, NULL, &conn_cb,
		    NULL, &listener);
	}
	if (rc != EOK) {
		fprintf(stderr, NAME ": Port %u cannot be used (%s).\n", port,
		    str_error(rc));
		return 1;
	}
	log_msg(LOG_DEFAULT, LVL_NOTE, "Waiting for clients at port %u", port);
	(void) task_retval(0);
	async_manager();
	return 0;
}

static int choose_password(void)
{
	char *first = prompt_line("New password for access from outside: ", false);
	char *second = first != NULL ? prompt_line("The same again: ", false) :
	    NULL;
	errno_t rc = EINTR;

	if (second != NULL && str_cmp(first, second) != 0)
		fprintf(stderr, "They are different, nothing was changed.\n");
	else if (second != NULL)
		rc = access_set_password(first);
	if (rc == ELIMIT) {
		fprintf(stderr, "It must have at least %d characters.\n",
		    (int) access_min_password);
	} else if (rc != EOK && rc != EINTR) {
		fprintf(stderr, NAME ": The password was not saved (%s).\n",
		    str_error(rc));
	}
	prompt_free(first);
	prompt_free(second);
	return rc == EOK ? 0 : 1;
}

static int add_key(void)
{
	char line[4096];
	errno_t rc;

	if (fgets(line, sizeof(line), stdin) == NULL)
		return 1;
	rc = access_add_key(line);
	if (rc == EINVAL) {
		fprintf(stderr, NAME ": It is not a public key ssh-ed25519, "
		    "ecdsa-sha2-nistp256 or ssh-rsa.\n");
	} else if (rc != EOK) {
		fprintf(stderr, NAME ": The key was not added (%s).\n",
		    str_error(rc));
	}
	return rc == EOK ? 0 : 1;
}

static int list_keys(void)
{
	access_key_t *keys;
	char print[64];
	size_t count;
	errno_t rc = load_host_key();

	if (rc == EOK) {
		pubkey_fingerprint(host_key.public.data, host_key.public.size,
		    print, sizeof(print));
		printf("This computer: %s\n", print);
		rc = access_keys(&keys, &count);
	}
	if (rc != EOK) {
		fprintf(stderr, NAME ": Keys cannot be read (%s).\n",
		    str_error(rc));
		return 1;
	}
	printf("Password: %s\n", access_has_password() ? "accepted" :
	    "not accepted");
	for (size_t i = 0; i < count; i++) {
		printf("%s %s %s\n", keys[i].fingerprint, keys[i].type,
		    keys[i].comment);
	}
	free(keys);
	return 0;
}

int main(int argc, char *argv[])
{
	uint16_t port = default_port;
	errno_t rc;

	if (argc == 2 && str_cmp(argv[1], "-d") == 0)
		return run_server(port);
	if (argc == 4 && str_cmp(argv[1], "-d") == 0 &&
	    str_cmp(argv[2], "-p") == 0 && str_uint16_t(argv[3], NULL, 10, true,
	    &port) == EOK && port != 0)
		return run_server(port);
	if (argc == 2 && str_cmp(argv[1], "-w") == 0)
		return choose_password();
	if (argc == 2 && str_cmp(argv[1], "-a") == 0)
		return add_key();
	if (argc == 2 && str_cmp(argv[1], "-l") == 0)
		return list_keys();
	if ((argc == 2 && str_cmp(argv[1], "-n") == 0) ||
	    (argc == 3 && str_cmp(argv[1], "-r") == 0)) {
		rc = argc == 2 ? access_set_password(NULL) :
		    access_remove_key(argv[2]);
		if (rc != EOK)
			fprintf(stderr, NAME ": %s\n", str_error(rc));
		return rc == EOK ? 0 : 1;
	}
	print_syntax();
	return 1;
}

/** @}
 */
