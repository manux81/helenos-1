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

/** @addtogroup netsurf
 * @{
 */
/**
 * @file Functions which libc does not have
 */

#include <ctype.h>
#include <errno.h>
#include <inet/addr.h>
#include <math.h>
#include <mem.h>
#include <nsutils/time.h>
#include <stdbool.h>
#include <str.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <unistd.h>
#include <vfs/vfs.h>
#include <sys/utsname.h>
#include <netsurf_port.h>
#include "content/fetchers/file/file.h"
#include "desktop/gui_internal.h"
#include "netsurf/misc.h"

/** Convert a decimal number.
 *
 * It is used only for lengths in HTML, the last bit does not have to be exact.
 */
double strtod(const char *text, char **end)
{
	const char *p = text;
	bool negative = false;
	bool digits = false;
	double value = 0;
	int exp = 0;

	while (isspace((unsigned char) *p))
		p++;
	if (*p == '-' || *p == '+')
		negative = *p++ == '-';
	for (; isdigit((unsigned char) *p); p++, digits = true)
		value = value * 10 + (*p - '0');
	if (*p == '.') {
		for (p++; isdigit((unsigned char) *p); p++, digits = true) {
			value = value * 10 + (*p - '0');
			exp--;
		}
	}
	if (!digits)
		p = text;

	if (digits && (*p == 'e' || *p == 'E')) {
		const char *e = p + 1;
		bool minus = false;
		int n = 0;

		if (*e == '-' || *e == '+')
			minus = *e++ == '-';
		if (isdigit((unsigned char) *e)) {
			for (; isdigit((unsigned char) *e); e++) {
				if (n < 10000)
					n = n * 10 + (*e - '0');
			}
			exp += minus ? -n : n;
			p = e;
		}
	}

	if (end != NULL)
		*end = (char *) p;
	if (exp != 0)
		value = exp > 0 ? value * pow(10, exp) : value / pow(10, -exp);
	return negative ? -value : value;
}

int access(const char *path, int mode)
{
	vfs_stat_t stat;

	(void) mode;
	return vfs_stat_path(path, &stat) == EOK ? 0 : -1;
}

int unlink(const char *path)
{
	return vfs_unlink_path(path) == EOK ? 0 : -1;
}

int rmdir(const char *path)
{
	return unlink(path);
}

int stat(const char *path, struct stat *st)
{
	vfs_stat_t s;

	if (vfs_stat_path(path, &s) != EOK)
		return -1;
	st->st_mode = s.is_directory ? S_IFDIR : S_IFREG;
	st->st_size = s.size;
	st->st_mtime = 0;
	return 0;
}

int mkdir(const char *path, unsigned mode)
{
	(void) mode;
	return vfs_link_path(path, KIND_DIRECTORY, NULL) == EOK ? 0 : -1;
}

int gettimeofday(struct timeval *tv, void *zone)
{
	struct timespec ts;

	(void) zone;
	getrealtime(&ts);
	tv->tv_sec = ts.tv_sec;
	tv->tv_usec = ts.tv_nsec / 1000;
	return 0;
}

nsuerror nsu_getmonotonic_ms(uint64_t *current)
{
	struct timespec ts;

	getuptime(&ts);
	*current = (uint64_t) ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
	return NSUERROR_OK;
}

static void trace_nothing_begin(port_work_t work, const char *label)
{
	(void) work;
	(void) label;
}

static void trace_nothing_end(void)
{
}

void (*port_trace_begin)(port_work_t, const char *) = trace_nothing_begin;
void (*port_trace_end)(void) = trace_nothing_end;

bool (*port_code_find)(const char *, const char *, size_t, uint8_t **,
    size_t *);
void (*port_code_store)(const char *, const char *, size_t, const uint8_t *,
    size_t);
nserror (*port_file_fetcher)(void);
nserror (*port_script_timer)(int, void (*)(void *), void *);
void *(*port_request_start)(struct nsurl *, const char *, const char *,
    const uint8_t *, size_t, bool, void (*)(void *, const port_answer_t *),
    void *);
void (*port_request_cancel)(void *);
void *(*port_socket_start)(struct nsurl *, const char *, const char *,
    port_socket_cb_t, void *);
bool (*port_socket_send)(void *, bool, const uint8_t *, size_t);
void (*port_socket_close)(void *, int, const char *);
void (*port_socket_drop)(void *);
bool (*port_random)(uint8_t *, size_t);

/** Schedule a timer of a page, it can be less important than others. */
int port_opacity = 256;
void *(*port_group_start)(const struct redraw_context *, const struct rect *);
void (*port_group_end)(const struct redraw_context *, void *, int);
port_paint_t port_paint;

nserror port_schedule_script(int ms, void (*func)(void *), void *arg)
{
	return port_script_timer != NULL ? port_script_timer(ms, func, arg) :
	    guit->misc->schedule(ms, func, arg);
}

/** Register the reader of files, the application has its own. */
nserror fetch_file_register(void)
{
	return port_file_fetcher != NULL ? port_file_fetcher() : NSERROR_OK;
}

/** Name of the system for servers. */
int uname(struct utsname *name)
{
	memset(name, 0, sizeof(*name));
	str_cpy(name->sysname, sizeof(name->sysname), "HelenOS");
	return 0;
}

/** There are no sockets, connections are made by libhttps. */
int socket(int family, int type, int protocol)
{
	(void) family;
	(void) type;
	(void) protocol;
	errno = ENOTSUP;
	return -1;
}

int close(int fd)
{
	(void) fd;
	return -1;
}

/** Convert IPv4 address, all four numbers have to be there. */
int inet_aton(const char *text, struct in_addr *raddr)
{
	addr32_t v4;
	inet_addr_t addr;

	if (inet_addr_parse(text, &addr, NULL) != EOK ||
	    inet_addr_get(&addr, &v4, NULL) != ip_v4)
		return 0;
	raddr->s_addr = v4;
	return 1;
}

int inet_pton(int family, const char *text, void *raddr)
{
	inet_addr_t addr;
	addr128_t v6;

	if (family == AF_INET)
		return inet_aton(text, raddr);
	if (family != AF_INET6)
		return -1;
	if (inet_addr_parse(text, &addr, NULL) != EOK ||
	    inet_addr_get(&addr, NULL, &v6) != ip_v6)
		return 0;
	memcpy(raddr, v6, sizeof(v6));
	return 1;
}

/** @}
 */
