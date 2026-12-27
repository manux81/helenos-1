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
 * @file Addresses of web pages
 */

#include <errno.h>
#include <https/https.h>
#include <mem.h>
#include <stdio.h>
#include <stdlib.h>
#include <str.h>

/** Free what https_url_parse() has allocated. */
void https_url_fini(https_url_t *url)
{
	free(url->host);
	free(url->target);
	memset(url, 0, sizeof(*url));
}

/** Copy a part of an address, encode what cannot be sent in a request.
 *
 * @param prefix Start of the result
 * @param str Rest of the result
 * @param size Size of @a str
 * @return New string or @c NULL
 */
static char *encode(const char *prefix, const char *str, size_t size)
{
	static const char digits[] = "0123456789ABCDEF";
	size_t len = str_size(prefix);
	char *res = malloc(len + 3 * size + 1);

	if (res == NULL)
		return NULL;
	memcpy(res, prefix, len);
	for (size_t i = 0; i < size; i++) {
		uint8_t c = str[i];

		if (c > ' ' && c < 0x7f) {
			res[len++] = c;
		} else {
			res[len++] = '%';
			res[len++] = digits[c >> 4];
			res[len++] = digits[c & 0xf];
		}
	}
	res[len] = '\0';
	return res;
}

/** Parse an address like https://example.com:8080/path?query
 *
 * @param str Address
 * @param url Place to store the result, free it by https_url_fini()
 * @return EOK, EINVAL if it is not valid, ENOTSUP if it is something else than
 *         HTTP or it has a password, or ENOMEM
 */
errno_t https_url_parse(const char *str, https_url_t *url)
{
	const char *host;
	const char *end;
	size_t host_size;
	size_t size;

	memset(url, 0, sizeof(*url));
	for (const char *c = str; *c != '\0'; c++) {
		if ((uint8_t) *c < ' ' || *c == 0x7f)
			return EINVAL;
	}

	if (str_lcasecmp(str, "https://", 8) == 0) {
		url->port = 443;
		str += 8;
	} else if (str_lcasecmp(str, "http://", 7) == 0) {
		url->port = 80;
		url->plain = true;
		str += 7;
	} else {
		return str_str(str, "://") != NULL ? ENOTSUP : EINVAL;
	}

	size = 0;
	while (str[size] != '\0' && str_chr("/?#", str[size]) == NULL) {
		if (str[size] == '@')
			return ENOTSUP;
		size++;
	}
	end = str + size;

	/* Address of IPv6 is in brackets, because it has colons */
	host = str;
	if (*str == '[') {
		host++;
		while (str < end && *str != ']')
			str++;
		if (str == end)
			return EINVAL;
		host_size = str - host;
		str++;
	} else {
		while (str < end && *str != ':')
			str++;
		host_size = str - host;
	}
	if (host_size == 0)
		return EINVAL;
	for (size_t i = 0; i < host_size; i++) {
		if (host[i] <= ' ' || host[i] == '%')
			return EINVAL;
	}

	if (str < end && *str != ':')
		return EINVAL;
	if (str < end && str + 1 < end) {
		uint32_t port = 0;

		for (str++; str < end; str++) {
			if (*str < '0' || *str > '9')
				return EINVAL;
			port = port * 10 + (*str - '0');
			if (port > 65535)
				return EINVAL;
		}
		if (port == 0)
			return EINVAL;
		url->port = port;
	}

	/* The part after # is not for the server */
	size = 0;
	while (end[size] != '\0' && end[size] != '#')
		size++;
	url->host = str_ndup(host, host_size);
	url->target = encode(*end == '/' ? "" : "/", end, size);
	if (url->host == NULL || url->target == NULL) {
		https_url_fini(url);
		return ENOMEM;
	}
	return EOK;
}

/** Remove . and .. from a path. */
static void normalize(char *path)
{
	char *query = str_chr(path, '?');
	size_t len = query != NULL ? (size_t) (query - path) : str_size(path);
	size_t in = 0;
	size_t out = 0;

	while (in < len) {
		size_t part = 1;

		while (in + part < len && path[in + part] != '/')
			part++;
		bool last = in + part == len;
		if (part == 2 && path[in + 1] == '.') {
			if (last)
				path[out++] = '/';
		} else if (part == 3 && path[in + 1] == '.' &&
		    path[in + 2] == '.') {
			while (out > 0 && path[--out] != '/')
				;
			if (last)
				path[out++] = '/';
		} else {
			memmove(path + out, path + in, part);
			out += part;
		}
		in += part;
	}
	memmove(path + out, path + len, str_size(path + len) + 1);
}

/** Go to another address, which may be relative to the current one.
 *
 * @param url Current address, it is replaced
 * @param location New address
 * @return EOK on success or an error code, then @a url is not changed
 */
errno_t https_url_follow(https_url_t *url, const char *location)
{
	bool ipv6 = str_chr(url->host, ':') != NULL;
	const char *scheme = url->plain ? "http:" : "https:";
	https_url_t next;
	char *base = NULL;
	char *full;
	errno_t rc;
	int ret;

	/* A scheme is before the first / ? or # */
	size_t i = 0;
	while (location[i] != '\0' && str_chr(":/?#", location[i]) == NULL)
		i++;

	if (location[i] == ':') {
		ret = asprintf(&full, "%s", location);
	} else if (location[0] == '/' && location[1] == '/') {
		ret = asprintf(&full, "%s%s", scheme, location);
	} else {
		if (location[0] != '/') {
			base = str_dup(url->target);
			if (base == NULL)
				return ENOMEM;
			char *end = str_chr(base, '?');
			if (end != NULL && location[0] != '\0' &&
			    location[0] != '#')
				*end = '\0';
			if (location[0] != '?' && location[0] != '\0' &&
			    location[0] != '#')
				str_rchr(base, '/')[1] = '\0';
		}
		ret = asprintf(&full, "%s//%s%s%s:%u%s%s", scheme,
		    ipv6 ? "[" : "", url->host, ipv6 ? "]" : "",
		    (unsigned) url->port, base != NULL ? base : "", location);
	}
	free(base);
	if (ret < 0)
		return ENOMEM;

	rc = https_url_parse(full, &next);
	free(full);
	if (rc != EOK)
		return rc;
	normalize(next.target);
	https_url_fini(url);
	*url = next;
	return EOK;
}

/** @}
 */
