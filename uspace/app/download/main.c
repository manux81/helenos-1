/*
 * Copyright (c) 2013 Martin Sucha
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

/** @addtogroup download
 * @{
 */

/** @file
 * Download a file from a HTTP or HTTPS server
 */

#include <errno.h>
#include <https/https.h>
#include <inttypes.h>
#include <macros.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <str.h>
#include <str_error.h>
#include <time.h>

#define NAME "download"
#ifdef TIMESTAMP_UNIX
#define VERSION STRING(HELENOS_RELEASE) "-" STRING(TIMESTAMP_UNIX)
#else
#define VERSION STRING(HELENOS_RELEASE)
#endif
#define USER_AGENT "HelenOS-" NAME "/" VERSION

enum {
	max_redirects = 10,
	/** Seconds without any data */
	timeout = 60,
	buf_size = 16384
};

static void syntax_print(void)
{
	fprintf(stderr, "Usage: download [-q] [-o <outfile> | -O] <url>\n");
	fprintf(stderr, "  -o <outfile>  Write data to this file\n");
	fprintf(stderr, "  -O            Write data to a file named as in the url\n");
	fprintf(stderr, "  -q            Do not show progress\n");
	fprintf(stderr, "  The url starts with https:// or http://. Certificates of https\n");
	fprintf(stderr, "  servers are verified. Without -o and -O, data will be written to\n");
	fprintf(stderr, "  stdout, so you may want to redirect the output, e.g.\n");
	fprintf(stderr, "\n");
	fprintf(stderr, "    download https://www.helenos.org/ | to test.html\n\n");
}

/** Send a request for the address.
 *
 * @param url Address
 * @param rhttps Place to store the connection
 * @param status Place to store status of the response
 * @return EOK on success or an error code, the error was already printed
 */
static errno_t request(const https_url_t *url, https_t **rhttps, int *status)
{
	bool ipv6 = str_chr(url->host, ':') != NULL;
	https_params_t params;
	char error[256];
	char port[8] = "";
	https_t *https;
	char *headers;
	errno_t rc;

	https_params_init(&params);
	params.host = url->host;
	params.port = url->port;
	params.plain = url->plain;
	params.plain_public = true;
	params.timeout = timeout;
	rc = https_connect(&params, &https, error, sizeof(error));
	if (rc != EOK) {
		fprintf(stderr, "%s\n", error);
		return rc;
	}

	if (url->port != (url->plain ? 80 : 443))
		(void) snprintf(port, sizeof(port), ":%u", (unsigned) url->port);
	if (asprintf(&headers, "Host: %s%s%s%s\r\nUser-Agent: %s\r\n"
	    "Accept: */*\r\nConnection: close\r\n", ipv6 ? "[" : "", url->host,
	    ipv6 ? "]" : "", port, USER_AGENT) < 0) {
		fprintf(stderr, "Out of memory\n");
		https_close(https);
		return ENOMEM;
	}

	rc = https_request(https, "GET", url->target, headers, NULL, 0, status);
	free(headers);
	if (rc != EOK) {
		fprintf(stderr, "%s\n", https_error(https));
		https_close(https);
		return rc;
	}

	*rhttps = https;
	return EOK;
}

/** Send a request and follow redirects.
 *
 * @param url Address, it is changed to the final one
 * @param rhttps Place to store the connection
 * @return EOK if the server sends the file, otherwise the error was printed
 */
static errno_t open_url(https_url_t *url, https_t **rhttps)
{
	https_t *https;
	int status;
	errno_t rc;

	for (int i = 0; i <= max_redirects; i++) {
		rc = request(url, &https, &status);
		if (rc != EOK)
			return rc;
		if (status == 200) {
			*rhttps = https;
			return EOK;
		}

		if ((status != 301 && status != 302 && status != 303 &&
		    status != 307 && status != 308) ||
		    https_location(https) == NULL) {
			fprintf(stderr, "Server returned status %d%s\n", status,
			    status == 404 ? ", there is no such file" :
			    status == 401 || status == 403 ?
			    ", access is not allowed" : "");
			https_close(https);
			return ENOENT;
		}

		bool plain = url->plain;
		rc = https_url_follow(url, https_location(https));
		if (rc == EOK && url->plain && !plain) {
			fprintf(stderr, "The server redirects from https to "
			    "http, which is not safe: http://%s%s\n", url->host,
			    url->target);
			rc = EPERM;
		} else if (rc != EOK) {
			fprintf(stderr, "The server redirects to an address "
			    "which cannot be used: %s\n", https_location(https));
		}
		https_close(https);
		if (rc != EOK)
			return rc;
	}

	fprintf(stderr, "Too many redirects\n");
	return ELIMIT;
}

/** Show how much was received. */
static void print_progress(uint64_t done, uint64_t total, bool known)
{
	if (done < 10240 && (!known || total < 10240)) {
		fprintf(stderr, "\r%" PRIu64 " bytes ", done);
	} else if (known && total > 0) {
		fprintf(stderr, "\r%3" PRIu64 " %%  %" PRIu64 " of %" PRIu64
		    " KB ", done * 100 / total, done / 1024, total / 1024);
	} else {
		fprintf(stderr, "\r%" PRIu64 " KB ", done / 1024);
	}
	fflush(stderr);
}

/** Receive the file.
 *
 * @param https Connection
 * @param file Where to write it
 * @param progress Show progress
 * @return EOK on success, otherwise the error was printed
 */
static errno_t receive(https_t *https, FILE *file, bool progress)
{
	uint64_t total;
	uint64_t done = 0;
	bool known = https_length(https, &total);
	struct timespec last;
	struct timespec now;
	errno_t rc;
	size_t n;
	char *buf;

	buf = malloc(buf_size);
	if (buf == NULL) {
		fprintf(stderr, "Out of memory\n");
		return ENOMEM;
	}

	getuptime(&last);
	while ((rc = https_read(https, buf, buf_size, &n)) == EOK && n > 0) {
		if (fwrite(buf, 1, n, file) != n) {
			fprintf(stderr, "%sCannot write, the disk may be full\n",
			    progress ? "\n" : "");
			free(buf);
			return EIO;
		}
		done += n;
		getuptime(&now);
		if (progress && ts_sub_diff(&now, &last) > 500000000) {
			print_progress(done, total, known);
			last = now;
		}
	}
	free(buf);

	if (progress) {
		print_progress(done, total, known);
		fprintf(stderr, "\n");
	}
	if (rc != EOK)
		fprintf(stderr, "%s\n", https_error(https));
	return rc;
}

/** Get name of a file from the address.
 *
 * @return New string or @c NULL if there is none
 */
static char *name_from_url(const https_url_t *url)
{
	const char *end = str_chr(url->target, '?');
	const char *start;

	if (end == NULL)
		end = url->target + str_size(url->target);
	start = end;
	while (start > url->target && start[-1] != '/')
		start--;
	if (start == end)
		return NULL;
	return str_ndup(start, end - start);
}

int main(int argc, char *argv[])
{
	const char *ofname = NULL;
	char *name = NULL;
	bool url_name = false;
	bool quiet = false;
	https_url_t url;
	https_t *https;
	FILE *ofile = stdout;
	errno_t rc;
	int i;

	for (i = 1; i < argc && argv[i][0] == '-'; i++) {
		if (str_cmp(argv[i], "-o") == 0 && i + 1 < argc) {
			ofname = argv[++i];
		} else if (str_cmp(argv[i], "-O") == 0) {
			url_name = true;
		} else if (str_cmp(argv[i], "-q") == 0) {
			quiet = true;
		} else {
			syntax_print();
			return EINVAL;
		}
	}
	if (argc != i + 1 || (url_name && ofname != NULL)) {
		syntax_print();
		return EINVAL;
	}

	rc = https_url_parse(argv[i], &url);
	if (rc != EOK) {
		fprintf(stderr, rc == ENOTSUP ? "Only https and http addresses "
		    "without a password are supported\n" :
		    rc == EINVAL ? "The address is invalid, it should be like "
		    "https://www.helenos.org/\n" : "Out of memory\n");
		return rc;
	}

	if (url_name) {
		name = name_from_url(&url);
		if (name == NULL) {
			fprintf(stderr, "There is no name of a file in the "
			    "address, use -o\n");
			https_url_fini(&url);
			return EINVAL;
		}
		ofname = name;
	}

	rc = open_url(&url, &https);
	if (rc != EOK)
		goto finish;

	/* An existing file is not touched until there is something to write */
	if (ofname != NULL) {
		ofile = fopen(ofname, "wb");
		if (ofile == NULL) {
			fprintf(stderr, "Error creating '%s'.\n", ofname);
			https_close(https);
			rc = EIO;
			goto finish;
		}
	}

	rc = receive(https, ofile, ofname != NULL && !quiet);
	https_close(https);
	if (ofname != NULL) {
		if (fclose(ofile) != 0 && rc == EOK) {
			fprintf(stderr, "Error writing '%s'.\n", ofname);
			rc = EIO;
		}
		/* A part of a file could be taken for the whole one */
		if (rc != EOK)
			(void) remove(ofname);
	} else if (fflush(stdout) != 0 && rc == EOK) {
		rc = EIO;
	}
finish:
	https_url_fini(&url);
	free(name);
	return rc;
}

/** @}
 */
