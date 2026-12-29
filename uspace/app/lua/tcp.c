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

/** @addtogroup lua
 * @{
 */
/**
 * @file Network connections for Lua
 *
 * Programs with a window must not wait for the network. Each connection has
 * two fibrils, one connects and receives, the other one sends. Functions for
 * Lua only look at the data which are in memory, unless they are told to wait.
 */

#include <errno.h>
#include <fibril.h>
#include <fibril_synch.h>
#include <inet/endpoint.h>
#include <inet/hostport.h>
#include <inet/tcp.h>
#include <lauxlib.h>
#include <lua.h>
#include <macros.h>
#include <mem.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <str.h>
#include <str_error.h>
#include <time.h>
#include "tcp.h"

#define SOCKET "helenos.tcp.socket"

enum {
	/** Data which the program has not read yet */
	max_input = 1024 * 1024,
	/** Data which are waiting to be sent */
	max_output = 4 * 1024 * 1024,
	block_size = 4096,
	connect_time = 20 * 1000 * 1000,
	/** How long the last data are being sent after the end of the program */
	finish_time = 2 * 1000 * 1000
};

typedef struct {
	char *data;
	size_t size;
	size_t capacity;
} buffer_t;

typedef struct {
	fibril_mutex_t lock;
	/** Something has changed */
	fibril_condvar_t cv;
	char *address;
	tcp_conn_t *conn;
	bool connected;
	/** The server has sent everything or the connection is broken */
	bool ended;
	/** The program does not need it any more */
	bool closed;
	/** Data can be waiting in the TCP server */
	bool news;
	/** Problem for the program, empty if there is none */
	char error[128];
	buffer_t input;
	buffer_t output;
	/** Fibrils which use it, and the program */
	unsigned users;
} sock_t;

static tcp_t *tcp;
static FIBRIL_MUTEX_INITIALIZE(tcp_lock);
/** Connections with fibrils */
static unsigned active;
static FIBRIL_CONDVAR_INITIALIZE(active_cv);

static void on_change(tcp_conn_t *conn)
{
	sock_t *sock = tcp_conn_userptr(conn);

	fibril_mutex_lock(&sock->lock);
	sock->news = true;
	fibril_condvar_broadcast(&sock->cv);
	fibril_mutex_unlock(&sock->lock);
}

static tcp_cb_t callbacks = {
	.conn_reset = on_change,
	.data_avail = on_change
};

static bool buffer_add(buffer_t *buffer, const void *data, size_t size)
{
	if (buffer->size + size > buffer->capacity) {
		size_t capacity = max(2 * buffer->capacity, buffer->size +
		    size);
		char *bigger = realloc(buffer->data, capacity);

		if (bigger == NULL)
			return false;
		buffer->data = bigger;
		buffer->capacity = capacity;
	}
	memcpy(buffer->data + buffer->size, data, size);
	buffer->size += size;
	return true;
}

/** Give up a connection, the last user frees it. */
static void release(sock_t *sock)
{
	bool last;

	fibril_mutex_lock(&sock->lock);
	last = --sock->users == 0;
	fibril_mutex_unlock(&sock->lock);
	if (!last)
		return;
	if (sock->conn != NULL)
		tcp_conn_destroy(sock->conn);
	free(sock->address);
	free(sock->input.data);
	free(sock->output.data);
	free(sock);

	fibril_mutex_lock(&tcp_lock);
	active--;
	fibril_condvar_broadcast(&active_cv);
	fibril_mutex_unlock(&tcp_lock);
}

/** The connection cannot be used any more. The lock is held. */
static void end(sock_t *sock, const char *error)
{
	sock->ended = true;
	if (sock->error[0] == '\0')
		str_cpy(sock->error, sizeof(sock->error), error);
	fibril_condvar_broadcast(&sock->cv);
}

static errno_t connect_to(sock_t *sock, const char **error)
{
	tcp_conn_t *conn;
	inet_ep2_t epp;
	errno_t rc;

	*error = NULL;
	inet_ep2_init(&epp);
	rc = inet_hostport_plookup_one(sock->address, ip_any, &epp.remote, NULL,
	    error);
	if (rc != EOK)
		return rc;

	fibril_mutex_lock(&tcp_lock);
	if (tcp == NULL)
		rc = tcp_create(&tcp);
	fibril_mutex_unlock(&tcp_lock);
	if (rc != EOK)
		return rc;

	rc = tcp_conn_create(tcp, &epp, &callbacks, sock, &conn);
	if (rc != EOK)
		return rc;
	rc = tcp_conn_wait_connected_timeout(conn, connect_time);
	fibril_mutex_lock(&sock->lock);
	/* It is destroyed by the last user */
	sock->conn = conn;
	fibril_mutex_unlock(&sock->lock);
	return rc;
}

/** Send what the program has written. */
static errno_t send_fibril(void *arg)
{
	sock_t *sock = arg;
	buffer_t data;
	errno_t rc = EOK;

	fibril_mutex_lock(&sock->lock);
	while (!sock->ended) {
		if (sock->output.size == 0) {
			if (sock->closed)
				break;
			fibril_condvar_wait(&sock->cv, &sock->lock);
			continue;
		}
		data = sock->output;
		sock->output = (buffer_t) { 0 };
		fibril_mutex_unlock(&sock->lock);

		for (size_t i = 0; i < data.size && rc == EOK; i += block_size) {
			rc = tcp_conn_send(sock->conn, data.data + i,
			    min(data.size - i, (size_t) block_size));
		}
		if (rc == EOK)
			rc = tcp_conn_push(sock->conn);
		free(data.data);

		fibril_mutex_lock(&sock->lock);
		if (rc != EOK)
			end(sock, "the connection was lost");
	}
	fibril_mutex_unlock(&sock->lock);
	(void) tcp_conn_send_fin(sock->conn);
	release(sock);
	return EOK;
}

/** Connect and then receive data. */
static errno_t receive_fibril(void *arg)
{
	sock_t *sock = arg;
	char block[block_size];
	const char *error;
	size_t size;
	errno_t rc;
	fid_t sender;

	rc = connect_to(sock, &error);
	fibril_mutex_lock(&sock->lock);
	if (rc != EOK) {
		end(sock, error != NULL ? error : rc == ETIMEOUT ?
		    "the server does not answer" : sock->conn != NULL ?
		    "the server has refused the connection" : str_error(rc));
		goto finish;
	}
	sender = fibril_create(send_fibril, sock);
	if (sender == 0) {
		end(sock, "not enough memory");
		goto finish;
	}
	sock->users++;
	sock->connected = true;
	sock->news = true;
	fibril_condvar_broadcast(&sock->cv);
	fibril_add_ready(sender);

	while (!sock->closed && !sock->ended) {
		if (!sock->news || sock->input.size >= max_input) {
			fibril_condvar_wait(&sock->cv, &sock->lock);
			continue;
		}
		sock->news = false;
		fibril_mutex_unlock(&sock->lock);
		rc = tcp_conn_recv(sock->conn, block, sizeof(block), &size);
		fibril_mutex_lock(&sock->lock);
		if (rc == EAGAIN)
			continue;
		if (rc != EOK) {
			end(sock, "the connection was lost");
		} else if (size == 0) {
			end(sock, "the server has closed the connection");
		} else {
			/* There can be more of them */
			sock->news = true;
			if (!buffer_add(&sock->input, block, size))
				end(sock, "not enough memory");
			fibril_condvar_broadcast(&sock->cv);
		}
	}
finish:
	fibril_mutex_unlock(&sock->lock);
	release(sock);
	return EOK;
}

static sock_t *get_socket(lua_State *L)
{
	sock_t **place = luaL_checkudata(L, 1, SOCKET);

	if (*place == NULL)
		luaL_error(L, "the connection is closed");
	return *place;
}

/** Get how long a function can wait. */
static usec_t get_time(lua_State *L, int arg)
{
	lua_Number seconds = luaL_optnumber(L, arg, 0);

	luaL_argcheck(L, seconds >= 0 && seconds <= 86400, arg,
	    "seconds expected");
	return seconds * 1000000;
}

/** Wait for a change. The lock is held.
 *
 * @param until Uptime when the waiting ends
 * @return @c false if the time is over
 */
static bool wait_change(sock_t *sock, const struct timespec *until)
{
	struct timespec now;
	nsec_t left;

	getuptime(&now);
	left = ts_sub_diff(until, &now);
	if (left <= 0)
		return false;
	(void) fibril_condvar_wait_timeout(&sock->cv, &sock->lock,
	    NSEC2USEC(left) + 1);
	return true;
}

static void get_deadline(usec_t time, struct timespec *until)
{
	getuptime(until);
	ts_add_diff(until, USEC2NSEC(time));
}

static int push_error(lua_State *L, const char *error)
{
	luaL_pushfail(L);
	lua_pushstring(L, error);
	return 2;
}

/** connect(address) or connect(host, port): returns a connection at once, it is
 * being connected in the background
 */
static int module_connect(lua_State *L)
{
	const char *address = luaL_checkstring(L, 1);
	sock_t **place;
	sock_t *sock;
	fid_t fid;

	if (!lua_isnoneornil(L, 2)) {
		lua_Integer port = luaL_checkinteger(L, 2);

		luaL_argcheck(L, port > 0 && port < 65536, 2,
		    "bad number of a port");
		address = lua_pushfstring(L, "%s:%I", address, port);
	} else if (str_rchr(address, ':') == NULL) {
		return push_error(L, "address like host:port expected");
	}

	place = lua_newuserdatauv(L, sizeof(sock_t *), 0);
	*place = NULL;
	luaL_setmetatable(L, SOCKET);
	sock = calloc(1, sizeof(sock_t));
	if (sock == NULL)
		return push_error(L, "not enough memory");
	fibril_mutex_initialize(&sock->lock);
	fibril_condvar_initialize(&sock->cv);
	sock->users = 2;
	sock->address = str_dup(address);
	fid = sock->address != NULL ? fibril_create(receive_fibril, sock) : 0;
	if (fid == 0) {
		free(sock->address);
		free(sock);
		return push_error(L, "not enough memory");
	}
	fibril_mutex_lock(&tcp_lock);
	active++;
	fibril_mutex_unlock(&tcp_lock);
	*place = sock;
	fibril_add_ready(fid);
	return 1;
}

/** ready([seconds]): true if it is connected, false if not yet, nil and a
 * message if it has failed
 */
static int socket_ready(lua_State *L)
{
	sock_t *sock = get_socket(L);
	usec_t left = get_time(L, 2);
	char error[sizeof(sock->error)];
	bool connected, ended;
	struct timespec until;

	get_deadline(left, &until);
	fibril_mutex_lock(&sock->lock);
	while (!sock->connected && !sock->ended && wait_change(sock, &until)) {
	}
	connected = sock->connected;
	ended = sock->ended;
	str_cpy(error, sizeof(error), sock->error);
	fibril_mutex_unlock(&sock->lock);

	if (ended)
		return push_error(L, error);
	lua_pushboolean(L, connected);
	return 1;
}

/** send(data): send data in the background, true or nil and a message */
static int socket_send(lua_State *L)
{
	sock_t *sock = get_socket(L);
	char message[sizeof(sock->error)] = "";
	size_t size;
	const char *data = luaL_checklstring(L, 2, &size);

	fibril_mutex_lock(&sock->lock);
	if (sock->ended) {
		str_cpy(message, sizeof(message), sock->error);
	} else if (sock->output.size + size > max_output) {
		str_cpy(message, sizeof(message), "too many data are waiting");
	} else if (size > 0 && !buffer_add(&sock->output, data, size)) {
		str_cpy(message, sizeof(message), "not enough memory");
	}
	fibril_condvar_broadcast(&sock->cv);
	fibril_mutex_unlock(&sock->lock);

	if (message[0] != '\0')
		return push_error(L, message);
	lua_pushboolean(L, true);
	return 1;
}

/** receive([seconds]): data which have come, an empty string if there are none,
 * nil and a message after the end of the connection
 */
static int socket_receive(lua_State *L)
{
	sock_t *sock = get_socket(L);
	usec_t left = get_time(L, 2);
	char message[sizeof(sock->error)];
	buffer_t input;
	struct timespec until;
	bool ended;

	get_deadline(left, &until);
	fibril_mutex_lock(&sock->lock);
	while (sock->input.size == 0 && !sock->ended &&
	    wait_change(sock, &until)) {
	}
	input = sock->input;
	sock->input = (buffer_t) { 0 };
	ended = sock->ended;
	str_cpy(message, sizeof(message), sock->error);
	/* There is a place for more */
	fibril_condvar_broadcast(&sock->cv);
	fibril_mutex_unlock(&sock->lock);

	if (input.size == 0 && ended)
		return push_error(L, message);
	lua_pushlstring(L, input.data != NULL ? input.data : "", input.size);
	free(input.data);
	return 1;
}

/** close(): what was sent before is still delivered */
static int socket_close(lua_State *L)
{
	sock_t **place = luaL_checkudata(L, 1, SOCKET);
	sock_t *sock = *place;

	*place = NULL;
	if (sock == NULL)
		return 0;
	fibril_mutex_lock(&sock->lock);
	sock->closed = true;
	fibril_condvar_broadcast(&sock->cv);
	fibril_mutex_unlock(&sock->lock);
	release(sock);
	return 0;
}

static const luaL_Reg socket_methods[] = {
	{ "ready", socket_ready },
	{ "send", socket_send },
	{ "receive", socket_receive },
	{ "close", socket_close },
	{ "__gc", socket_close },
	{ "__close", socket_close },
	{ NULL, NULL }
};

static const luaL_Reg functions[] = {
	{ "connect", module_connect },
	{ NULL, NULL }
};

/** Open the module helenos.tcp. */
int tcp_module_open(lua_State *L)
{
	luaL_newmetatable(L, SOCKET);
	luaL_setfuncs(L, socket_methods, 0);
	lua_pushvalue(L, -1);
	lua_setfield(L, -2, "__index");
	lua_pop(L, 1);
	luaL_newlib(L, functions);
	return 1;
}

/** Wait until connections which were closed send their last data. */
void tcp_module_finish(void)
{
	fibril_mutex_lock(&tcp_lock);
	while (active > 0) {
		if (fibril_condvar_wait_timeout(&active_cv, &tcp_lock,
		    finish_time) == ETIMEOUT)
			break;
	}
	fibril_mutex_unlock(&tcp_lock);
}

/** @}
 */
