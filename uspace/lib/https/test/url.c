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

#include <errno.h>
#include <https/https.h>
#include <pcut/pcut.h>
#include <str.h>

PCUT_INIT;

PCUT_TEST_SUITE(url);

static errno_t parse(const char *str)
{
	https_url_t url;
	errno_t rc = https_url_parse(str, &url);

	https_url_fini(&url);
	return rc;
}

/** Parts of addresses */
PCUT_TEST(parse)
{
	https_url_t url;

	PCUT_ASSERT_ERRNO_VAL(EOK, https_url_parse("https://example.com",
	    &url));
	PCUT_ASSERT_FALSE(url.plain);
	PCUT_ASSERT_INT_EQUALS(443, url.port);
	PCUT_ASSERT_STR_EQUALS("example.com", url.host);
	PCUT_ASSERT_STR_EQUALS("/", url.target);
	https_url_fini(&url);

	PCUT_ASSERT_ERRNO_VAL(EOK, https_url_parse(
	    "HTTP://a.b:8080?x=1&y=/#part", &url));
	PCUT_ASSERT_TRUE(url.plain);
	PCUT_ASSERT_INT_EQUALS(8080, url.port);
	PCUT_ASSERT_STR_EQUALS("/?x=1&y=/", url.target);
	https_url_fini(&url);

	PCUT_ASSERT_ERRNO_VAL(EOK, https_url_parse(
	    "https://[fe80::1]:44/a b/\xc3\xa8", &url));
	PCUT_ASSERT_STR_EQUALS("fe80::1", url.host);
	PCUT_ASSERT_INT_EQUALS(44, url.port);
	PCUT_ASSERT_STR_EQUALS("/a%20b/%C3%A8", url.target);
	https_url_fini(&url);
}

/** Addresses which cannot be used */
PCUT_TEST(invalid)
{
	PCUT_ASSERT_ERRNO_VAL(EINVAL, parse("example.com"));
	PCUT_ASSERT_ERRNO_VAL(EINVAL, parse("https://"));
	PCUT_ASSERT_ERRNO_VAL(EINVAL, parse("https:///path"));
	PCUT_ASSERT_ERRNO_VAL(EINVAL, parse("https://a:0/"));
	PCUT_ASSERT_ERRNO_VAL(EINVAL, parse("https://a:65536/"));
	PCUT_ASSERT_ERRNO_VAL(EINVAL, parse("https://a:4294967739/"));
	PCUT_ASSERT_ERRNO_VAL(EINVAL, parse("https://a:x/"));
	PCUT_ASSERT_ERRNO_VAL(EINVAL, parse("https://[::1/"));
	PCUT_ASSERT_ERRNO_VAL(EINVAL, parse("https://[::1]x/"));
	PCUT_ASSERT_ERRNO_VAL(EINVAL, parse("https://a/\r\nHost: b"));
	PCUT_ASSERT_ERRNO_VAL(ENOTSUP, parse("ftp://a/"));
	PCUT_ASSERT_ERRNO_VAL(ENOTSUP, parse("https://good.com@bad.com/"));
}

static void follow(const char *location, const char *host, const char *target)
{
	https_url_t url;

	PCUT_ASSERT_ERRNO_VAL(EOK, https_url_parse("https://a.org:44/b/c/d?q",
	    &url));
	PCUT_ASSERT_ERRNO_VAL(EOK, https_url_follow(&url, location));
	PCUT_ASSERT_STR_EQUALS(host, url.host);
	PCUT_ASSERT_STR_EQUALS(target, url.target);
	PCUT_ASSERT_FALSE(url.plain);
	https_url_fini(&url);
}

/** Relative addresses, see RFC 3986, 5.4 */
PCUT_TEST(follow)
{
	follow("https://b.org/x", "b.org", "/x");
	follow("//b.org/x", "b.org", "/x");
	follow("/x?y", "a.org", "/x?y");
	follow("g", "a.org", "/b/c/g");
	follow("./g", "a.org", "/b/c/g");
	follow("g/", "a.org", "/b/c/g/");
	follow("?y", "a.org", "/b/c/d?y");
	follow("", "a.org", "/b/c/d?q");
	follow("#s", "a.org", "/b/c/d?q");
	follow(".", "a.org", "/b/c/");
	follow("..", "a.org", "/b/");
	follow("../g", "a.org", "/b/g");
	follow("../../../g", "a.org", "/g");
	follow("g?y=/../x:1", "a.org", "/b/c/g?y=/../x:1");
}

/** Failure does not change the address */
PCUT_TEST(follow_invalid)
{
	https_url_t url;

	PCUT_ASSERT_ERRNO_VAL(EOK, https_url_parse("http://[::1]:81/b", &url));
	PCUT_ASSERT_ERRNO_VAL(ENOTSUP, https_url_follow(&url, "ftp://x/"));
	PCUT_ASSERT_STR_EQUALS("/b", url.target);
	PCUT_ASSERT_ERRNO_VAL(EOK, https_url_follow(&url, "/c"));
	PCUT_ASSERT_STR_EQUALS("::1", url.host);
	PCUT_ASSERT_INT_EQUALS(81, url.port);
	PCUT_ASSERT_TRUE(url.plain);
	https_url_fini(&url);
}

PCUT_EXPORT(url);
