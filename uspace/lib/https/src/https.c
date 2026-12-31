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

/** @addtogroup libhttps
 * @{
 */
/**
 * @file Client of HTTP over TLS
 */

#include <errno.h>
#include <fibril.h>
#include <fibril_synch.h>
#include <https/https.h>
#include <inet/addr.h>
#include <inet/endpoint.h>
#include <inet/host.h>
#include <inet/tcp.h>
#include <inttypes.h>
#include <mbedtls/ctr_drbg.h>
#include <mbedtls/entropy.h>
#include <mbedtls/error.h>
#include <mbedtls/platform_time.h>
#include <mbedtls/platform_util.h>
#include <mbedtls/sha1.h>
#include <mbedtls/sha256.h>
#include <mbedtls/ssl.h>
#include <mbedtls/x509_crt.h>
#include <mem.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <str.h>
#include <str_error.h>
#include <time.h>
#include "body.h"

#define CA_FILE "/cfg/ssl/ca.pem"

enum {
	default_timeout = 120,
	poll_usec = 5000,
	/** After this time without data ask less often */
	quiet_msec = 2000,
	quiet_poll_usec = 40000,
	/** Limit of one transfer to the TCP service */
	max_send = 16384
};

/** Certificates of the system, they are read only once */
static mbedtls_x509_crt system_ca;
static bool system_ca_ready;
static FIBRIL_MUTEX_INITIALIZE(system_ca_lock);

/** Session of TLS, the next connection to the server can continue it.
 *
 * The certificate was verified when it was made. It is several times faster
 * than a new one.
 */
typedef struct {
	char *host;
	uint16_t port;
	mbedtls_ssl_session session;
	unsigned used;
} saved_t;

enum {
	max_saved = 16
};

static saved_t saved[max_saved];
static unsigned saved_clock;

struct https {
	https_params_t params;
	tcp_t *tcp;
	tcp_conn_t *conn;
	/** Received data which nobody has asked for yet */
	unsigned char received[16384];
	size_t received_pos;
	size_t received_len;
	mbedtls_ssl_context ssl;
	mbedtls_ssl_config config;
	mbedtls_x509_crt ca;
	https_header_t header;
	void *header_arg;
	mbedtls_entropy_context entropy;
	mbedtls_ctr_drbg_context drbg;
	body_t body;
	/** Response is being received or was not read to the end */
	bool busy;
	/** Body of the request is being sent in chunks */
	bool chunked;
	/** Error of the network below TLS */
	errno_t net_rc;
	char error[256];
};

static int entropy_poll(void *arg, unsigned char *data, size_t size,
    size_t *rsize)
{
	(void) arg;

	*rsize = 0;
	if (https_random(data, size) != EOK)
		return MBEDTLS_ERR_ENTROPY_SOURCE_FAILED;
	*rsize = size;
	return 0;
}

static errno_t set_error(https_t *https, errno_t rc, const char *fmt, ...)
{
	va_list ap;

	va_start(ap, fmt);
	(void) vsnprintf(https->error, sizeof(https->error), fmt, ap);
	va_end(ap);
	return rc;
}

/** Describe error of the TLS library. */
static errno_t set_tls_error(https_t *https, const char *what, int code)
{
	char text[160];
	uint32_t flags;

	if (https->net_rc != EOK) {
		return set_error(https, https->net_rc, "%s: %s", what,
		    https->net_rc == ETIMEOUT ? "the server does not answer" :
		    https->net_rc == EINTR ? "stopped" :
		    "the connection was lost");
	}

	flags = code == MBEDTLS_ERR_X509_CERT_VERIFY_FAILED ?
	    mbedtls_ssl_get_verify_result(&https->ssl) : 0;
	if (flags != 0) {
		(void) mbedtls_x509_crt_verify_info(text, sizeof(text), "",
		    flags);
		char *nl = str_chr(text, '\n');
		if (nl != NULL)
			*nl = '\0';
		return set_error(https, EPERM, "The server cannot be trusted: "
		    "%s", text);
	}

	mbedtls_strerror(code, text, sizeof(text));
	return set_error(https, EIO, "%s: %s", what, text);
}

static int net_send(void *arg, const unsigned char *data, size_t size)
{
	https_t *https = arg;

	if (size > max_send)
		size = max_send;
	if (https->conn->conn_reset) {
		https->net_rc = ECONNRESET;
		return MBEDTLS_ERR_SSL_CONN_EOF;
	}
	https->net_rc = tcp_conn_send(https->conn, data, size);
	return https->net_rc == EOK ? (int) size : MBEDTLS_ERR_SSL_CONN_EOF;
}

/** Receive data, but do not wait forever and let the user stop it.
 *
 * TLS asks for a few bytes at a time and every question to the TCP service is
 * slow, so get as much as there is and keep the rest.
 */
static int net_recv(void *arg, unsigned char *data, size_t size)
{
	https_t *https = arg;
	mbedtls_ms_time_t start = mbedtls_ms_time();
	size_t n;
	errno_t rc;

	while (https->received_pos == https->received_len) {
		if (https->params.cancel != NULL && *https->params.cancel) {
			https->net_rc = EINTR;
			return MBEDTLS_ERR_SSL_TIMEOUT;
		}

		/* Do not bother the service until it says that there is something */
		rc = https->conn->data_avail ?
		    tcp_conn_recv(https->conn, https->received,
		    sizeof(https->received), &n) : EAGAIN;
		if (rc == EOK) {
			https->received_pos = 0;
			https->received_len = n;
			if (n == 0)
				return 0;
			break;
		}
		if (rc != EAGAIN || https->conn->conn_reset) {
			https->net_rc = rc != EAGAIN ? rc : ECONNRESET;
			return MBEDTLS_ERR_SSL_CONN_EOF;
		}

		if (mbedtls_ms_time() - start >
		    (mbedtls_ms_time_t) https->params.timeout * 1000) {
			https->net_rc = ETIMEOUT;
			return MBEDTLS_ERR_SSL_TIMEOUT;
		}

		/* Nobody waits for the next message of a quiet connection */
		fibril_usleep(mbedtls_ms_time() - start > quiet_msec ?
		    quiet_poll_usec : poll_usec);
	}

	n = https->received_len - https->received_pos;
	if (n > size)
		n = size;
	memcpy(data, https->received + https->received_pos, n);
	https->received_pos += n;
	return n;
}

/** Initialize parameters of a connection. */
void https_params_init(https_params_t *params)
{
	memset(params, 0, sizeof(*params));
	params->port = 443;
	params->timeout = default_timeout;
}

/** Load trusted certificates.
 *
 * @param https Connection
 * @param ca Place for certificates
 * @param path Name of file in the PEM format
 * @return EOK on success or an error code
 */
static errno_t load_ca(https_t *https, mbedtls_x509_crt *ca, const char *path)
{
	errno_t rc = EOK;
	size_t size;
	char *data;
	FILE *f;
	long len;

	f = fopen(path, "rb");
	if (f == NULL) {
		return set_error(https, ENOENT, "Cannot open file with "
		    "certificates %s", path);
	}

	if (fseek(f, 0, SEEK_END) != 0 || (len = ftell(f)) <= 0 ||
	    len > 4 * 1024 * 1024 || fseek(f, 0, SEEK_SET) != 0) {
		fclose(f);
		return set_error(https, EIO, "Cannot read %s", path);
	}

	size = len;
	data = malloc(size + 1);
	if (data == NULL) {
		fclose(f);
		return ENOMEM;
	}

	if (fread(data, 1, size, f) != size) {
		rc = set_error(https, EIO, "Cannot read %s", path);
	} else {
		data[size] = '\0';
		/* Some may use algorithms we do not have, that is not an error */
		(void) mbedtls_x509_crt_parse(ca, (uint8_t *) data,
		    size + 1);
		if (ca->version == 0) {
			rc = set_error(https, EINVAL,
			    "There are no certificates in %s", path);
		}
	}

	free(data);
	fclose(f);
	return rc;
}

/** Connection to be closed */
typedef struct {
	tcp_t *tcp;
	tcp_conn_t *conn;
} closing_t;

static errno_t close_fibril(void *arg)
{
	closing_t *closing = arg;

	if (closing->conn != NULL)
		tcp_conn_destroy(closing->conn);
	tcp_destroy(closing->tcp);
	free(closing);
	return EOK;
}

/** Close a TCP connection without waiting for it.
 *
 * The TCP service answers only after the other side has closed the
 * connection too, which can take many seconds.
 */
static void net_close(tcp_t *tcp, tcp_conn_t *conn)
{
	closing_t *closing;
	fid_t fid = 0;

	if (tcp == NULL)
		return;

	closing = calloc(1, sizeof(closing_t));
	if (closing != NULL) {
		closing->tcp = tcp;
		closing->conn = conn;
		fid = fibril_create(close_fibril, closing);
	}

	if (fid != 0) {
		fibril_add_ready(fid);
		return;
	}

	free(closing);
	if (conn != NULL)
		tcp_conn_destroy(conn);
	tcp_destroy(tcp);
}

/** Determine if the address belongs to this computer or to a local network. */
static bool is_private(const inet_addr_t *addr)
{
	addr32_t v4;

	if (inet_addr_get(addr, &v4, NULL) != ip_v4)
		return false;
	return (v4 >> 24) == 10 || (v4 >> 24) == 127 ||
	    (v4 >> 20) == ((172 << 4) | 1) || (v4 >> 16) == ((192 << 8) | 168) ||
	    (v4 >> 16) == ((169 << 8) | 254);
}

/** Connect to a server using the given version of IP.
 *
 * @param https Connection
 * @param host Host name or address
 * @param ver Version of IP
 * @return EOK on success or an error code
 */
static errno_t net_connect(https_t *https, const char *host, ip_ver_t ver)
{
	mbedtls_ms_time_t start;
	inet_ep2_t epp;
	const char *msg;
	errno_t rc;

	inet_ep2_init(&epp);
	epp.remote.port = https->params.port;
	rc = inet_host_plookup_one(https->params.address != NULL ?
	    https->params.address : host, ver, &epp.remote.addr, NULL, &msg);
	if (rc != EOK) {
		return set_error(https, rc, "Cannot find address of %s, is the "
		    "network connected?", host);
	}
	if (https->params.plain && !https->params.plain_public &&
	    !is_private(&epp.remote.addr)) {
		return set_error(https, EPERM, "%s is not in the local "
		    "network, use https", host);
	}

	rc = tcp_create(&https->tcp);
	if (rc == EOK) {
		rc = tcp_conn_create(https->tcp, &epp, NULL, NULL,
		    &https->conn);
	}
	if (rc != EOK) {
		(void) set_error(https, rc, "Cannot connect to %s: %s", host,
		    str_error(rc));
		goto error;
	}

	start = mbedtls_ms_time();
	while (!https->conn->connected) {
		if (https->conn->conn_failed || https->conn->conn_reset) {
			rc = set_error(https, EREFUSED, "%s refused the "
			    "connection", host);
			goto error;
		}
		if (https->params.cancel != NULL && *https->params.cancel) {
			rc = set_error(https, EINTR, "Stopped");
			goto error;
		}
		if (mbedtls_ms_time() - start > 30000) {
			rc = set_error(https, ETIMEOUT, "%s does not answer",
			    host);
			goto error;
		}
		fibril_usleep(poll_usec);
	}

	return EOK;
error:
	net_close(https->tcp, https->conn);
	https->tcp = NULL;
	https->conn = NULL;
	return rc;
}

/** Load certificates of the system if nobody has done it yet. */
static errno_t load_system_ca(https_t *https)
{
	errno_t rc = EOK;

	fibril_mutex_lock(&system_ca_lock);
	if (!system_ca_ready) {
		mbedtls_x509_crt_init(&system_ca);
		rc = load_ca(https, &system_ca, CA_FILE);
		if (rc == EOK)
			system_ca_ready = true;
		else
			mbedtls_x509_crt_free(&system_ca);
	}
	fibril_mutex_unlock(&system_ca_lock);
	return rc;
}

/** Prepare everything needed for TLS. */
static errno_t tls_setup(https_t *https)
{
	errno_t rc;
	int ret;

	ret = mbedtls_entropy_add_source(&https->entropy, entropy_poll, NULL,
	    32, MBEDTLS_ENTROPY_SOURCE_STRONG);
	if (ret == 0) {
		ret = mbedtls_ctr_drbg_seed(&https->drbg, mbedtls_entropy_func,
		    &https->entropy, NULL, 0);
	}
	if (ret != 0) {
		return set_error(https, ENOTSUP, "The processor has no "
		    "generator of random numbers (RDRAND)");
	}

	if (https->params.ca_file != NULL)
		rc = load_ca(https, &https->ca, https->params.ca_file);
	else
		rc = load_system_ca(https);
	if (rc != EOK)
		return rc;

	ret = mbedtls_ssl_config_defaults(&https->config, MBEDTLS_SSL_IS_CLIENT,
	    MBEDTLS_SSL_TRANSPORT_STREAM, MBEDTLS_SSL_PRESET_DEFAULT);
	if (ret == 0) {
		mbedtls_ssl_conf_authmode(&https->config,
		    MBEDTLS_SSL_VERIFY_REQUIRED);
		mbedtls_ssl_conf_ca_chain(&https->config,
		    https->params.ca_file != NULL ? &https->ca : &system_ca,
		    NULL);
		mbedtls_ssl_conf_rng(&https->config, mbedtls_ctr_drbg_random,
		    &https->drbg);
		ret = mbedtls_ssl_setup(&https->ssl, &https->config);
	}
	if (ret == 0)
		ret = mbedtls_ssl_set_hostname(&https->ssl, https->params.host);
	if (ret != 0)
		return set_tls_error(https, "Cannot start TLS", ret);
	mbedtls_ssl_set_bio(&https->ssl, https, net_send, net_recv, NULL);
	return EOK;
}

static saved_t *find_saved(const https_params_t *params)
{
	for (size_t i = 0; i < max_saved; i++) {
		if (saved[i].host != NULL && saved[i].port == params->port &&
		    str_cmp(saved[i].host, params->host) == 0)
			return &saved[i];
	}
	return NULL;
}

static void forget_saved(saved_t *item)
{
	free(item->host);
	item->host = NULL;
	mbedtls_ssl_session_free(&item->session);
}

/** Remember the session for next connections. */
static void save_session(https_t *https)
{
	saved_t *item = find_saved(&https->params);

	if (item == NULL) {
		item = &saved[0];
		for (size_t i = 1; i < max_saved; i++) {
			if (saved[i].used < item->used)
				item = &saved[i];
		}
	}
	if (item->host != NULL)
		forget_saved(item);
	mbedtls_ssl_session_init(&item->session);
	if (mbedtls_ssl_get_session(&https->ssl, &item->session) != 0) {
		mbedtls_ssl_session_free(&item->session);
		item->used = 0;
		return;
	}
	item->host = str_dup(https->params.host);
	item->port = https->params.port;
	item->used = ++saved_clock;
}

static errno_t https_open(https_t *https)
{
	const char *host = https->params.host;
	errno_t rc;
	int ret;

	mbedtls_entropy_init(&https->entropy);
	mbedtls_ctr_drbg_init(&https->drbg);
	mbedtls_ssl_init(&https->ssl);
	mbedtls_ssl_config_init(&https->config);
	mbedtls_x509_crt_init(&https->ca);

	/* TLS first, there is no point in connecting without it */
	if (!https->params.plain) {
		rc = tls_setup(https);
		if (rc != EOK)
			return rc;
	}

	/* A server may have an IPv6 address even if we have no such network */
	rc = net_connect(https, host, ip_v4);
	if (rc != EOK && rc != EINTR) {
		char first[sizeof(https->error)];

		str_cpy(first, sizeof(first), https->error);
		if (net_connect(https, host, ip_v6) != EOK) {
			str_cpy(https->error, sizeof(https->error), first);
			return rc;
		}
	} else if (rc != EOK) {
		return rc;
	}
	https->error[0] = '\0';
	if (https->params.plain)
		return EOK;

	/* Another file with certificates can have other opinion */
	if (https->params.ca_file == NULL) {
		saved_t *item = find_saved(&https->params);

		if (item != NULL)
			(void) mbedtls_ssl_set_session(&https->ssl,
			    &item->session);
	}
	ret = mbedtls_ssl_handshake(&https->ssl);
	if (ret != 0) {
		saved_t *item = find_saved(&https->params);

		if (item != NULL)
			forget_saved(item);
		return set_tls_error(https, "Cannot make secure connection",
		    ret);
	}
	if (https->params.ca_file == NULL)
		save_session(https);
	return EOK;
}

/** Connect to a server and verify its certificate.
 *
 * @param params Parameters
 * @param rhttps Place to store pointer to new connection
 * @param error Buffer for description of the error
 * @param size Size of the buffer
 * @return EOK on success or an error code
 */
errno_t https_connect(const https_params_t *params, https_t **rhttps,
    char *error, size_t size)
{
	https_t *https;
	errno_t rc;

	https = calloc(1, sizeof(https_t));
	if (https == NULL) {
		(void) snprintf(error, size, "Out of memory");
		return ENOMEM;
	}

	https->params = *params;
	rc = https_open(https);
	if (rc != EOK) {
		(void) snprintf(error, size, "%s", https->error[0] != '\0' ?
		    https->error : str_error(rc));
		https_close(https);
		return rc;
	}

	/* The name does not have to be valid any more */
	https->params.host = NULL;
	https->params.ca_file = NULL;
	https->params.address = NULL;
	*rhttps = https;
	return EOK;
}

static errno_t https_write(https_t *https, const void *data, size_t size)
{
	const uint8_t *p = data;
	int ret;

	while (size > 0) {
		ret = https->params.plain ? net_send(https, p, size) :
		    mbedtls_ssl_write(&https->ssl, p, size);
		if (ret <= 0)
			return set_tls_error(https, "Cannot send", ret);
		p += ret;
		size -= ret;
	}

	return EOK;
}

static errno_t ssl_body_read(void *arg, void *data, size_t size, size_t *rn)
{
	https_t *https = arg;
	int ret = https->params.plain ? net_recv(https, data, size) :
	    mbedtls_ssl_read(&https->ssl, data, size);

	*rn = 0;
	if (ret == 0 || ret == MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY)
		return EOK;
	if (ret < 0)
		return set_tls_error(https, "Cannot receive", ret);
	*rn = ret;
	return EOK;
}

/** Receive headers of the response. */
static errno_t receive_response(https_t *https, int *rstatus)
{
	errno_t rc;

	body_fini(&https->body);
	body_init(&https->body, ssl_body_read, https);
	https->body.header = https->header;
	https->body.header_arg = https->header_arg;
	rc = body_start(&https->body, false, rstatus);
	if (rc != EOK && https->error[0] == '\0')
		(void) set_error(https, rc, "The response is not valid");
	return rc;
}

/** Send a request and receive headers of the response.
 *
 * More requests can be sent over a connection one after another, see
 * https_reusable().
 *
 * @param https Connection
 * @param method Method
 * @param target Path including query
 * @param headers Lines with headers ended by CR LF, must include Host
 * @param data Body or @c NULL
 * @param size Size of the body
 * @param rstatus Place to store status code
 * @return EOK on success or an error code
 */
errno_t https_request(https_t *https, const char *method, const char *target,
    const char *headers, const void *data, size_t size, int *rstatus)
{
	char length[64];
	char *head;
	errno_t rc;

	(void) snprintf(length, sizeof(length), "Content-Length: %zu\r\n", size);
	if (asprintf(&head, "%s %s HTTP/1.1\r\n%s%s"
	    "Accept-Encoding: %s\r\n\r\n", method,
	    target, headers, data != NULL ? length : "",
	    https->params.encodings != NULL ? https->params.encodings :
	    "identity") < 0)
		return ENOMEM;

	https->busy = true;
	rc = https_write(https, head, str_size(head));
	/* There may be a key in it */
	mbedtls_platform_zeroize(head, str_size(head));
	free(head);
	if (rc == EOK && size > 0)
		rc = https_write(https, data, size);
	if (rc != EOK)
		return rc;
	return receive_response(https, rstatus);
}

/** Start sending a request.
 *
 * Its body is sent by https_request_data() in parts of any size.
 *
 * @param https Connection
 * @param method Method
 * @param target Path including query
 * @param headers Lines with headers ended by CR LF, must include Host
 * @param size Size of the body or HTTPS_UNKNOWN_SIZE
 * @return EOK on success or an error code
 */
errno_t https_request_begin(https_t *https, const char *method,
    const char *target, const char *headers, uint64_t size)
{
	char length[64];
	char *head;
	errno_t rc;

	https->chunked = size == HTTPS_UNKNOWN_SIZE;
	if (https->chunked)
		str_cpy(length, sizeof(length), "Transfer-Encoding: chunked");
	else
		(void) snprintf(length, sizeof(length), "Content-Length: %"
		    PRIu64, size);
	if (asprintf(&head, "%s %s HTTP/1.1\r\n%s%s\r\n"
	    "Accept-Encoding: identity\r\n\r\n", method, target, headers,
	    length) < 0)
		return ENOMEM;
	https->busy = true;
	rc = https_write(https, head, str_size(head));
	free(head);
	return rc;
}

/** Send data of another protocol.
 *
 * It can be used after the server has answered 101 to https_request(), its data
 * are received by https_read().
 */
errno_t https_send(https_t *https, const void *data, size_t size)
{
	return https_write(https, data, size);
}

/** Send next part of the body of a request. */
errno_t https_request_data(https_t *https, const void *data, size_t size)
{
	uint8_t *chunk;
	size_t len;
	errno_t rc;

	/* An empty chunk would be the end */
	if (size == 0)
		return EOK;
	if (!https->chunked)
		return https_write(https, data, size);

	/* Some servers do not wait for the rest of a divided length, so it is
	 * sent together with the data
	 */
	chunk = malloc(size + 24);
	if (chunk == NULL)
		return ENOMEM;
	len = snprintf((char *) chunk, 20, "%zx\r\n", size);
	memcpy(chunk + len, data, size);
	memcpy(chunk + len + size, "\r\n", 2);
	rc = https_write(https, chunk, len + size + 2);
	free(chunk);
	return rc;
}

/** Finish the request and receive headers of the response. */
errno_t https_request_end(https_t *https, int *rstatus)
{
	errno_t rc = https->chunked ? https_write(https, "0\r\n\r\n", 5) :
	    EOK;

	if (rc != EOK)
		return rc;
	return receive_response(https, rstatus);
}

/** Read from the body of the response.
 *
 * Returns as soon as there are some data.
 *
 * @param https Connection
 * @param data Buffer
 * @param size Size of the buffer
 * @param rn Place to store number of bytes, zero at the end
 * @return EOK on success or an error code
 */
errno_t https_read(https_t *https, void *data, size_t size, size_t *rn)
{
	errno_t rc = body_get(&https->body, data, size, rn);

	if (rc != EOK && https->error[0] == '\0')
		(void) set_error(https, rc, "The response is not complete");
	return rc;
}

/** Get the address to which the response redirects or @c NULL. */
const char *https_location(https_t *https)
{
	return https->body.location;
}

/** Get length of the body of the response.
 *
 * @return @c false if the server did not say it
 */
bool https_length(https_t *https, uint64_t *length)
{
	*length = https->body.length;
	return !https->body.chunked && !https->body.until_close;
}

/** Set function which gets all headers of next responses. */
void https_set_headers(https_t *https, https_header_t header, void *arg)
{
	https->header = header;
	https->header_arg = arg;
}

/** Set what stops operations of the connection. */
void https_set_cancel(https_t *https, const volatile bool *cancel)
{
	https->params.cancel = cancel;
}

/** Determine if another request can be sent.
 *
 * It is possible if the last response was read to its end. The server may
 * still close the connection at any time.
 */
bool https_reusable(https_t *https)
{
	return https->error[0] == '\0' && !https->conn->conn_reset &&
	    (!https->busy || (https->body.done && https->body.keep_alive));
}

/** Get description of the last error. */
const char *https_error(https_t *https)
{
	return https->error[0] != '\0' ? https->error : "Unknown error";
}

/** Close the connection.
 *
 * @param https Connection or @c NULL
 */
void https_close(https_t *https)
{
	if (https == NULL)
		return;

	if (https->conn != NULL) {
		if (https->net_rc == EOK && https->conn->connected &&
		    !https->params.plain)
			(void) mbedtls_ssl_close_notify(&https->ssl);
	}
	net_close(https->tcp, https->conn);

	body_fini(&https->body);
	mbedtls_ssl_free(&https->ssl);
	mbedtls_ssl_config_free(&https->config);
	mbedtls_x509_crt_free(&https->ca);
	mbedtls_ctr_drbg_free(&https->drbg);
	mbedtls_entropy_free(&https->entropy);
	mbedtls_platform_zeroize(https, sizeof(*https));
	free(https);
}

/** Calculate SHA-1, only for protocols which need it, it is not secure. */
errno_t https_sha1(const void *data, size_t size, uint8_t *hash)
{
	return mbedtls_sha1(data, size, hash) == 0 ? EOK : EIO;
}

/** Compute SHA-256. */
errno_t https_sha256(const void *data, size_t size, uint8_t *hash)
{
	return mbedtls_sha256(data, size, hash, 0) == 0 ? EOK : EIO;
}

/** Encode data to base64 for URLs, without padding.
 *
 * @param data Data
 * @param size Size of the data
 * @param str Buffer
 * @param strsize Size of the buffer
 * @return Length of the string, zero if it does not fit
 */
size_t https_base64url(const void *data, size_t size, char *str,
    size_t strsize)
{
	static const char digits[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ"
	    "abcdefghijklmnopqrstuvwxyz0123456789-_";
	const uint8_t *p = data;
	uint32_t bits = 0;
	int nbits = 0;
	size_t n = 0;

	if (strsize <= (size * 4 + 2) / 3)
		return 0;

	for (size_t i = 0; i < size; i++) {
		bits = (bits << 8) | p[i];
		nbits += 8;
		while (nbits >= 6) {
			nbits -= 6;
			str[n++] = digits[(bits >> nbits) & 0x3f];
		}
	}
	if (nbits > 0)
		str[n++] = digits[(bits << (6 - nbits)) & 0x3f];
	str[n] = '\0';
	return n;
}

/** @}
 */
