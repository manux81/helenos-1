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

/** @addtogroup printsrv
 * @{
 */
/**
 * @file Driver of printers with IPP
 *
 * No driver for a particular model is needed. The printer says which formats,
 * papers and resolutions it supports. It gets PDF if it is possible and PWG
 * Raster otherwise. A job is complete only when the printer says so.
 */

#include <doc/doc.h>
#include <errno.h>
#include <fibril.h>
#include <https/https.h>
#include <inttypes.h>
#include <mem.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <str.h>
#include <str_error.h>
#include <vfs/vfs.h>
#include <vgfx/context.h>
#include <vgfx/fix.h>
#include <vgfx/pwg.h>
#include "ipp.h"
#include "mdns.h"
#include "print.h"

#define FORMAT_PDF     "application/pdf"
#define FORMAT_RASTER  "image/pwg-raster"
#define DEFAULT_PATH   "/ipp/print"

enum {
	default_port = 631,
	response_max = 1024 * 1024,
	timeout_seconds = 30,
	/** Rendering of a page is slow on some printers */
	print_timeout = 180,
	poll_usec = 1000000,
	/** Attempts to find out the result when the connection is lost */
	lost_max = 60,
	resolution_wanted = 300
};

/** Values of job-state */
enum {
	job_held = 4,
	job_processing = 5,
	job_stopped = 6,
	job_canceled = 7,
	job_aborted = 8,
	job_completed = 9
};

/** Paper names used by IPP, bits of the set are vgfx_paper_t */
static const struct {
	vgfx_paper_t paper;
	const char *name;
} papers[] = {
	{ vgfx_paper_a4, "iso_a4_210x297mm" },
	{ vgfx_paper_a3, "iso_a3_297x420mm" },
	{ vgfx_paper_letter, "na_letter_8.5x11in" },
	{ vgfx_paper_a5, "iso_a5_148x210mm" },
	{ vgfx_paper_legal, "na_legal_8.5x14in" }
};

/** What can be wrong with a printer in words for the user */
static const struct {
	const char *reason;
	const char *text;
} reasons[] = {
	{ "media-empty", "There is no paper" },
	{ "media-needed", "Paper has to be added" },
	{ "media-jam", "Paper is jammed" },
	{ "input-tray-missing", "Paper tray is missing" },
	{ "cover-open", "A cover is open" },
	{ "door-open", "A door is open" },
	{ "interlock-open", "A door is open" },
	{ "toner-empty", "There is no toner" },
	{ "marker-supply-empty", "There is no ink or toner" },
	{ "marker-waste-full", "Waste container is full" },
	{ "output-area-full", "Output tray is full" },
	{ "paused", "The printer is paused" },
	{ "moving-to-paused", "The printer is being paused" },
	{ "shutdown", "The printer is turned off" },
	{ "connecting-to-device", "The server connects to the printer" },
	{ "timed-out", "The printer does not answer to its server" },
	{ "stopped-partly", "A part of the printer is stopped" },
	{ "offline", "The printer is offline" },
	{ "toner-low", "Toner is low" },
	{ "marker-supply-low", "Ink or toner is low" },
	{ "media-low", "There is little paper" }
};

/** Connection to a printer */
typedef struct {
	https_t *http;
	https_url_t url;
	char *headers;
	/** Version of IPP which the printer understands */
	unsigned version;
	uint32_t request;
	const char *uri;
	char *message;
	size_t message_size;
	const volatile bool *cancel;
} conn_t;

static errno_t fail(conn_t *c, errno_t rc, const char *fmt, ...)
    __attribute__((format(printf, 3, 4)));

/** Set message about an error. */
static errno_t fail(conn_t *c, errno_t rc, const char *fmt, ...)
{
	va_list ap;

	va_start(ap, fmt);
	(void) vsnprintf(c->message, c->message_size, fmt, ap);
	va_end(ap);
	return rc;
}

/** Complete the address, for example only a name or an address of a page. */
static bool ipp_match(char *uri, size_t size)
{
	const char *rest = str_str(uri, "://");
	char res[print_uri_size];
	bool secure = false;
	https_url_t url;
	char *full;
	bool ok;

	if (rest != NULL) {
		size_t len = rest - uri;

		if ((len == 4 && str_lcasecmp(uri, "ipps", 4) == 0) ||
		    (len == 5 && str_lcasecmp(uri, "https", 5) == 0))
			secure = true;
		else if (!(len == 3 && str_lcasecmp(uri, "ipp", 3) == 0) &&
		    !(len == 4 && str_lcasecmp(uri, "http", 4) == 0))
			return false;
		rest += 3;
	} else {
		/* Neither a file nor another scheme */
		if (uri[0] == '/' || str_lcmp(uri, "file:", 5) == 0)
			return false;
		rest = uri;
	}

	if (asprintf(&full, "http://%s", rest) < 0)
		return false;
	ok = https_url_parse(full, &url) == EOK;
	if (ok) {
		/* Port 80 is chosen by the parser if there is none */
		uint16_t port = url.port == 80 && str_str(rest, ":80") == NULL ?
		    default_port : url.port;
		bool ipv6 = str_chr(url.host, ':') != NULL;

		(void) snprintf(res, sizeof(res), "%s://%s%s%s:%u%s",
		    secure ? "ipps" : "ipp", ipv6 ? "[" : "", url.host,
		    ipv6 ? "]" : "", (unsigned) port,
		    str_cmp(url.target, "/") == 0 ? DEFAULT_PATH : url.target);
		str_cpy(uri, size, res);
		https_url_fini(&url);
	}
	free(full);
	return ok;
}

/*
 * Connection
 */

static void conn_close(conn_t *c)
{
	https_close(c->http);
	c->http = NULL;
}

static void conn_fini(conn_t *c)
{
	conn_close(c);
	https_url_fini(&c->url);
	free(c->headers);
}

/** Connect to the printer or use the existing connection. */
static errno_t conn_open(conn_t *c, unsigned timeout)
{
	char address[64];
	char error[print_message_size - 20];
	char certs[320];
	https_params_t params;
	vfs_stat_t st;
	errno_t rc;

	if (c->http != NULL && https_reusable(c->http))
		return EOK;
	conn_close(c);

	https_params_init(&params);
	params.host = c->url.host;
	params.port = c->url.port;
	params.plain = c->url.plain;
	params.timeout = timeout;
	params.cancel = c->cancel;

	/* Printers often have certificates that nobody else knows */
	store_cert_path(certs, sizeof(certs));
	if (vfs_stat_path(certs, &st) == EOK)
		params.ca_file = certs;

	/* Names in the local network are not in DNS */
	if (mdns_is_local(c->url.host)) {
		rc = mdns_resolve(c->url.host, address, sizeof(address));
		if (rc != EOK)
			return fail(c, ETIMEOUT, "%s was not found in the "
			    "network", c->url.host);
		params.address = address;
	}

	rc = https_connect(&params, &c->http, error, sizeof(error));
	if (rc != EOK) {
		c->http = NULL;
		return fail(c, rc, "%s", error);
	}
	return EOK;
}

/** Prepare connection to a printer.
 *
 * @param uri Address, it must exist as long as the connection
 * @param message Buffer for messages about errors
 * @param size Size of the buffer
 */
static errno_t conn_init(conn_t *c, const char *uri, char *message,
    size_t size, const volatile bool *cancel)
{
	bool secure = str_lcmp(uri, "ipps:", 5) == 0;
	const char *rest = str_str(uri, "://");
	char *full;
	errno_t rc;

	memset(c, 0, sizeof(*c));
	c->version = 0x200;
	c->uri = uri;
	c->message = message;
	c->message_size = size;
	c->cancel = cancel;
	message[0] = '\0';
	if (rest == NULL)
		return EINVAL;
	if (asprintf(&full, "http%s%s", secure ? "s" : "", rest) < 0)
		return ENOMEM;
	rc = https_url_parse(full, &c->url);
	free(full);
	if (rc != EOK)
		return rc;
	if (asprintf(&c->headers, "Host: %s:%u\r\n"
	    "Content-Type: application/ipp\r\n"
	    "User-Agent: HelenOS IPP/2.0\r\n", c->url.host,
	    (unsigned) c->url.port) < 0) {
		c->headers = NULL;
		return ENOMEM;
	}
	return EOK;
}

/** Start request with attributes that are in all of them. */
static void begin(conn_t *c, ipp_out_t *out, uint16_t operation)
{
	ipp_begin(out, c->version, operation, ++c->request);
	ipp_add_string(out, ipp_tag_uri, "printer-uri", c->uri);
}

/** Read whole response. */
static errno_t receive(conn_t *c, int status, ipp_in_t *in)
{
	uint8_t *data = NULL;
	size_t size = 0;
	size_t alloc = 0;
	errno_t rc = EOK;

	switch (status) {
	case 200:
		break;
	case 401:
	case 403:
		conn_close(c);
		return fail(c, EPERM, "The printer wants a password, which is "
		    "not supported");
	case 404:
		conn_close(c);
		return fail(c, EINVAL, "There is no printer at this address");
	case 426:
		conn_close(c);
		return fail(c, EPERM, "The printer wants encryption, use an "
		    "address with ipps");
	case 503:
		conn_close(c);
		return fail(c, EAGAIN, "The printer is busy");
	default:
		conn_close(c);
		return fail(c, EIO, "The printer answered with HTTP error %d",
		    status);
	}

	while (true) {
		size_t n;

		if (alloc - size < 4096) {
			uint8_t *bigger;

			alloc = alloc * 2 + 16384;
			bigger = realloc(data, alloc);
			if (bigger == NULL) {
				rc = ENOMEM;
				break;
			}
			data = bigger;
		}
		rc = https_read(c->http, data + size, alloc - size, &n);
		if (rc != EOK) {
			(void) fail(c, rc, "%s", https_error(c->http));
			break;
		}
		if (n == 0)
			break;
		size += n;
		if (size > response_max) {
			rc = ELIMIT;
			break;
		}
	}
	if (rc == EOK) {
		rc = ipp_parse(data, size, in);
		if (rc != EOK)
			(void) fail(c, rc, "It does not answer like a printer");
	}
	if (rc != EOK) {
		free(data);
		conn_close(c);
	}
	return rc;
}

/** Convert status of a response to an error with a message. */
static errno_t check_status(conn_t *c, const ipp_in_t *in)
{
	char text[120];

	if (in->status <= ipp_ok_last)
		return EOK;
	(void) ipp_get_string(in, ipp_tag_operation, "status-message", text,
	    sizeof(text));

	switch (in->status) {
	case ipp_forbidden:
	case ipp_not_authenticated:
	case ipp_not_authorized:
		return fail(c, EPERM, "The printer does not allow it. %s",
		    text);
	case ipp_not_found:
		return fail(c, ENOENT, "The printer does not know it. %s",
		    text);
	case ipp_format_not_supported:
		return fail(c, ENOTSUP, "The printer does not support this "
		    "format. %s", text);
	case ipp_attributes_not_supported:
		return fail(c, ENOTSUP, "The printer does not support these "
		    "settings. %s", text);
	case ipp_service_unavailable:
	case ipp_not_accepting:
	case ipp_busy:
		return fail(c, EAGAIN, "The printer does not accept jobs now. "
		    "%s", text);
	default:
		return fail(c, EIO, "The printer reported error 0x%04x. %s",
		    in->status, text);
	}
}

/** Send a request without data and get the response. */
static errno_t request(conn_t *c, ipp_out_t *out, ipp_in_t *in)
{
	int status;
	errno_t rc = out->rc;

	/* The server could have closed the old connection in the meantime */
	for (int i = 0; i < 2 && rc == EOK; i++) {
		bool old = c->http != NULL;

		rc = conn_open(c, timeout_seconds);
		if (rc != EOK)
			break;
		rc = https_request(c->http, "POST", c->url.target, c->headers,
		    out->data, out->size, &status);
		if (rc == EOK) {
			rc = receive(c, status, in);
			break;
		}
		(void) fail(c, rc, "%s", https_error(c->http));
		conn_close(c);
		if (!old || rc == EINTR)
			break;
		rc = EOK;
	}
	ipp_out_fini(out);
	return rc;
}

/*
 * Printer
 */

/** Describe why the printer does not work. */
static void get_reasons(const ipp_in_t *in, bool stopped, char *text,
    size_t size)
{
	char reason[80];

	text[0] = '\0';
	for (const ipp_value_t *v = ipp_find(in, ipp_tag_printer,
	    "printer-state-reasons"); v != NULL; v = ipp_next(in, v)) {
		ipp_value_string(v, reason, sizeof(reason));
		for (size_t i = 0; i < sizeof(reasons) / sizeof(reasons[0]);
		    i++) {
			/* There can be -error, -warning or -report after it */
			if (str_lcmp(reason, reasons[i].reason,
			    str_size(reasons[i].reason)) == 0) {
				str_cpy(text, size, reasons[i].text);
				return;
			}
		}
	}
	if (stopped && !ipp_get_string(in, ipp_tag_printer,
	    "printer-state-message", text, size))
		str_cpy(text, size, "The printer does not say why");
}

/** Choose resolution for raster. */
static uint32_t get_resolution(const ipp_in_t *in)
{
	uint32_t best = 0;

	for (const ipp_value_t *v = ipp_find(in, ipp_tag_printer,
	    "pwg-raster-document-resolution-supported"); v != NULL;
	    v = ipp_next(in, v)) {
		uint32_t x, y;

		if (v->tag != ipp_tag_resolution || v->size != 9)
			continue;
		x = (v->data[0] << 24) | (v->data[1] << 16) |
		    (v->data[2] << 8) | v->data[3];
		y = (v->data[4] << 24) | (v->data[5] << 16) |
		    (v->data[6] << 8) | v->data[7];
		/* Dots per centimeter */
		if (v->data[8] == 4) {
			x = x * 254 / 100;
			y = y * 254 / 100;
		}
		if (x != y || x < 50 || x > 2400)
			continue;
		if (best == 0 || (best < resolution_wanted && x > best) ||
		    (x >= resolution_wanted && x < best))
			best = x;
	}
	return best;
}

/** Everything about a printer that is needed to print */
typedef struct {
	print_printer_info_t info;
	bool gray8;
	bool rgb8;
	bool black1;
	vgfx_pwg_back_t back;
	/** Which settings can be sent with a job */
	bool copies;
	bool sides;
	bool color_mode;
	bool media;
} caps_t;

static errno_t get_caps(conn_t *c, caps_t *caps)
{
	static const char *const wanted[] = {
		"printer-make-and-model", "printer-location", "printer-state",
		"printer-state-reasons", "printer-state-message",
		"printer-is-accepting-jobs", "document-format-supported",
		"color-supported", "sides-supported", "copies-supported",
		"media-supported", "print-color-mode-supported",
		"pwg-raster-document-resolution-supported",
		"pwg-raster-document-type-supported",
		"pwg-raster-document-sheet-back", "operations-supported"
	};
	print_printer_info_t *info = &caps->info;
	const uint8_t group = ipp_tag_printer;
	const char *types = "pwg-raster-document-type-supported";
	ipp_out_t out;
	ipp_in_t in;
	char back[32];
	int32_t state;
	errno_t rc;

	while (true) {
		begin(c, &out, ipp_get_printer_attributes);
		ipp_add_string(&out, ipp_tag_name, "requesting-user-name",
		    "helenos");
		for (size_t i = 0; i < sizeof(wanted) / sizeof(wanted[0]);
		    i++) {
			ipp_add_string(&out, ipp_tag_keyword, i == 0 ?
			    "requested-attributes" : NULL, wanted[i]);
		}
		ipp_end(&out);
		rc = request(c, &out, &in);
		if (rc != EOK)
			return rc;
		if (in.status != ipp_version_not_supported ||
		    c->version == 0x101)
			break;
		/* An older printer */
		c->version = 0x101;
		ipp_in_fini(&in);
	}
	rc = check_status(c, &in);
	if (rc != EOK) {
		ipp_in_fini(&in);
		return rc;
	}

	state = ipp_get_number(&in, group, "printer-state", 0);
	info->state = state == 5 ? print_printer_stopped : state == 4 ?
	    print_printer_busy : print_printer_ready;
	get_reasons(&in, state == 5, info->message, sizeof(info->message));
	if (ipp_get_number(&in, group, "printer-is-accepting-jobs", 1) == 0) {
		info->state = print_printer_stopped;
		str_cpy(info->message, sizeof(info->message),
		    "The printer does not accept jobs");
	}

	info->known = true;
	(void) ipp_get_string(&in, group, "printer-make-and-model", info->model,
	    sizeof(info->model));
	(void) ipp_get_string(&in, group, "printer-location", info->location,
	    sizeof(info->location));
	info->pdf = ipp_has(&in, group, "document-format-supported",
	    FORMAT_PDF);
	info->raster = ipp_has(&in, group, "document-format-supported",
	    FORMAT_RASTER);
	info->color = ipp_get_number(&in, group, "color-supported", 0) != 0;
	info->duplex = ipp_has(&in, group, "sides-supported",
	    "two-sided-long-edge");
	info->copies_max = ipp_get_number(&in, group, "copies-supported", 1);
	info->resolution = get_resolution(&in);
	info->papers = 0;
	for (size_t i = 0; i < sizeof(papers) / sizeof(papers[0]); i++) {
		if (ipp_has(&in, group, "media-supported", papers[i].name))
			info->papers |= 1U << papers[i].paper;
	}

	caps->rgb8 = ipp_has(&in, group, types, "srgb_8");
	caps->gray8 = ipp_has(&in, group, types, "sgray_8");
	caps->black1 = ipp_has(&in, group, types, "black_1");
	(void) ipp_get_string(&in, group, "pwg-raster-document-sheet-back",
	    back, sizeof(back));
	caps->back = str_cmp(back, "flipped") == 0 ? vgfx_pwg_back_flipped :
	    str_cmp(back, "rotated") == 0 ? vgfx_pwg_back_rotated :
	    str_cmp(back, "manual-tumble") == 0 ? vgfx_pwg_back_tumble :
	    vgfx_pwg_back_normal;
	caps->copies = info->copies_max > 1;
	caps->sides = ipp_find(&in, group, "sides-supported") != NULL;
	caps->media = info->papers != 0;
	caps->color_mode = ipp_has(&in, group, "print-color-mode-supported",
	    "monochrome");
	ipp_in_fini(&in);
	return EOK;
}

static errno_t drv_check(const char *uri, print_printer_info_t *info)
{
	char message[print_message_size];
	caps_t caps;
	conn_t c;
	errno_t rc;

	memset(&caps, 0, sizeof(caps));
	caps.info = *info;
	rc = conn_init(&c, uri, message, sizeof(message), NULL);
	if (rc == EOK)
		rc = get_caps(&c, &caps);
	conn_fini(&c);
	if (rc == EOK)
		*info = caps.info;
	else
		str_cpy(info->message, sizeof(info->message), message);
	return rc;
}

/*
 * Printing
 */

/** Sending of a document */
typedef struct {
	conn_t *c;
	task_info_t *task;
	const caps_t *caps;
	doc_t *doc;
	size_t page;
} sending_t;

static errno_t send_data(void *arg, const void *data, size_t size)
{
	sending_t *s = arg;
	errno_t rc;

	if (*s->task->cancel)
		return EINTR;
	rc = https_request_data(s->c->http, data, size);
	if (rc != EOK)
		return fail(s->c, rc, "%s", https_error(s->c->http));
	return EOK;
}

static errno_t draw_page(void *arg, vgfx_context_t *ctx,
    const vgfx_rect_t *visible)
{
	sending_t *s = arg;

	/* Other clients of the service must not wait for the whole page */
	fibril_yield();
	return doc_draw_page(s->doc, s->page, ctx, visible);
}

/** Find paper of a page.
 *
 * @return Its name or @c NULL
 */
static const char *find_paper(vgfx_fix_t width, vgfx_fix_t height)
{
	for (size_t i = 0; i < sizeof(papers) / sizeof(papers[0]); i++) {
		for (int landscape = 0; landscape < 2; landscape++) {
			vgfx_fix_t w, h;

			if (vgfx_pdf_paper_size(papers[i].paper, landscape, &w,
			    &h) == EOK && abs(w - width) < VGFX_FIX(3) &&
			    abs(h - height) < VGFX_FIX(3))
				return papers[i].name;
		}
	}
	return NULL;
}

/** Turn a page in landscape, sheets are always fed in portrait. */
static errno_t draw_turned(void *arg, vgfx_context_t *ctx,
    const vgfx_rect_t *visible)
{
	sending_t *s = arg;
	const vgfx_matrix_t turn = { 0, vgfx_fix_one, -vgfx_fix_one, 0, 0, 0 };
	vgfx_fix_t w, h;
	vgfx_rect_t part;

	doc_page_size(s->doc, s->page, &w, &h);
	/* The left side of the page is the top of the sheet */
	part.p0.x = visible->p0.y;
	part.p1.x = visible->p1.y;
	part.p0.y = 0;
	part.p1.y = h;
	vgfx_translate(ctx, h, 0);
	vgfx_transform(ctx, &turn);
	fibril_yield();
	return doc_draw_page(s->doc, s->page, ctx, &part);
}

/** Determine whether pages are turned over the short edge of the sheet.
 *
 * It is the other edge for pages in landscape.
 */
static bool use_short_edge(const sending_t *s)
{
	vgfx_fix_t w = 0;
	vgfx_fix_t h = 0;

	if (s->doc != NULL)
		doc_page_size(s->doc, 0, &w, &h);
	return (s->task->job->params.sides == print_short_edge) != (w > h);
}

static errno_t send_raster(sending_t *s, unsigned copies)
{
	const print_params_t *p = &s->task->job->params;
	const caps_t *caps = s->caps;
	size_t count = doc_page_count(s->doc);
	bool mono = p->mono || !caps->info.color;
	vgfx_pwg_params_t params = {
		.resolution = caps->info.resolution,
		.duplex = p->sides != print_one_side,
		.short_edge = use_short_edge(s),
		.back = caps->back
	};
	uint32_t number = 0;
	errno_t rc;

	params.color = caps->rgb8 && (!mono || (!caps->gray8 &&
	    !caps->black1)) ? vgfx_pwg_rgb : caps->gray8 ? vgfx_pwg_gray :
	    vgfx_pwg_black;
	/* Every copy starts on a new sheet */
	params.pages = params.duplex && copies > 1 && count % 2 != 0 ? 0 :
	    count * copies;

	rc = vgfx_pwg_begin(send_data, s);
	for (unsigned copy = 0; copy < copies && rc == EOK; copy++) {
		if (params.duplex)
			number += number & 1;
		for (s->page = 0; s->page < count && rc == EOK; s->page++) {
			vgfx_fix_t w, h;
			const char *name;

			doc_page_size(s->doc, s->page, &w, &h);
			name = find_paper(w, h);
			rc = vgfx_pwg_page(&params, number++, w < h ? w : h,
			    w < h ? h : w, name != NULL ? name : "", w > h ?
			    draw_turned : draw_page, s, send_data, s);
			if (rc == EOK)
				task_progress(s->task, print_job_sending, 0,
				    "Page %zu of %zu was sent", s->page + 1,
				    count);
		}
	}
	return rc;
}

static errno_t send_file(sending_t *s, FILE *f)
{
	uint8_t *buf = malloc(16384);
	errno_t rc = EOK;
	size_t n;

	if (buf == NULL)
		return ENOMEM;
	while (rc == EOK && (n = fread(buf, 1, 16384, f)) > 0)
		rc = send_data(s, buf, n);
	if (rc == EOK && ferror(f))
		rc = EIO;
	free(buf);
	return rc;
}

/** Make PDF in a temporary file.
 *
 * @param name Place to store name of the file, it has to be removed
 * @param rfile Place to store open file
 */
static errno_t make_pdf(sending_t *s, char *name, FILE **rfile)
{
	errno_t rc;

	name[0] = '\0';
	if (tmpnam(name) == NULL)
		return EIO;
	rc = doc_export_pdf(s->doc, 0, doc_page_count(s->doc), name);
	if (rc != EOK)
		return fail(s->c, rc, "Cannot make PDF: %s", str_error(rc));
	*rfile = fopen(name, "rb");
	return *rfile != NULL ? EOK : EIO;
}

/** Send Print-Job request with the document.
 *
 * @param f Open file with the job
 * @param remote Place to store number of the job in the printer
 */
static errno_t send_job(sending_t *s, FILE *f, int32_t *remote)
{
	const print_params_t *p = &s->task->job->params;
	const caps_t *caps = s->caps;
	conn_t *c = s->c;
	unsigned copies = p->copies;
	bool pdf = s->doc == NULL || caps->info.pdf;
	const char *paper = NULL;
	uint64_t size = HTTPS_UNKNOWN_SIZE;
	char name[L_tmpnam] = "";
	FILE *data = s->doc == NULL ? f : NULL;
	ipp_out_t out;
	ipp_in_t in;
	int status;
	errno_t rc;

	/* PDF is made first, so that its size is known */
	if (s->doc != NULL && pdf) {
		rc = make_pdf(s, name, &data);
		if (rc != EOK)
			goto exit;
	}

	begin(c, &out, ipp_print_job);
	ipp_add_string(&out, ipp_tag_name, "requesting-user-name", "helenos");
	ipp_add_string(&out, ipp_tag_name, "job-name", p->title);
	ipp_add_string(&out, ipp_tag_mime, "document-format", pdf ? FORMAT_PDF :
	    FORMAT_RASTER);
	ipp_group(&out, ipp_tag_job);
	if (copies > 1 && caps->copies && pdf) {
		ipp_add_number(&out, ipp_tag_integer, "copies", copies);
		copies = 1;
	}
	if (s->doc != NULL && caps->media) {
		vgfx_fix_t w, h;

		doc_page_size(s->doc, 0, &w, &h);
		paper = find_paper(w, h);
		if (paper != NULL)
			ipp_add_string(&out, ipp_tag_keyword, "media", paper);
	}
	if (caps->sides) {
		ipp_add_string(&out, ipp_tag_keyword, "sides",
		    p->sides == print_one_side ? "one-sided" :
		    use_short_edge(s) ? "two-sided-short-edge" :
		    "two-sided-long-edge");
	}
	if (p->mono && caps->color_mode)
		ipp_add_string(&out, ipp_tag_keyword, "print-color-mode",
		    "monochrome");
	ipp_end(&out);

	rc = out.rc;
	if (rc == EOK && data != NULL) {
		long len = -1;

		if (fseek(data, 0, SEEK_END) == 0)
			len = ftell(data);
		if (len < 0 || fseek(data, 0, SEEK_SET) != 0)
			rc = EIO;
		else
			size = (uint64_t) len + out.size;
	}
	/* A new connection, the document cannot be sent again */
	conn_close(c);
	if (rc == EOK)
		rc = conn_open(c, print_timeout);
	if (rc == EOK) {
		rc = https_request_begin(c->http, "POST", c->url.target,
		    c->headers, size);
		if (rc != EOK)
			(void) fail(c, rc, "%s", https_error(c->http));
	}
	if (rc == EOK)
		rc = send_data(s, out.data, out.size);
	ipp_out_fini(&out);
	if (rc == EOK) {
		if (data != NULL)
			rc = send_file(s, data);
		else
			rc = send_raster(s, copies);
	}
	/* Incomplete request is not a job for the printer */
	if (rc != EOK) {
		conn_close(c);
		goto exit;
	}

	rc = https_request_end(c->http, &status);
	if (rc != EOK) {
		(void) fail(c, rc, "%s", https_error(c->http));
		conn_close(c);
		goto exit;
	}
	rc = receive(c, status, &in);
	if (rc != EOK)
		goto exit;
	rc = check_status(c, &in);
	if (rc == EOK) {
		*remote = ipp_get_number(&in, ipp_tag_job, "job-id", 0);
		if (*remote == 0)
			rc = fail(c, EIO, "The printer did not accept the job");
	}
	ipp_in_fini(&in);
exit:
	if (name[0] != '\0') {
		if (data != NULL)
			(void) fclose(data);
		(void) vfs_unlink_path(name);
	}
	return rc;
}

static errno_t job_request(conn_t *c, uint16_t operation, int32_t remote,
    ipp_in_t *in)
{
	ipp_out_t out;

	begin(c, &out, operation);
	ipp_add_number(&out, ipp_tag_integer, "job-id", remote);
	ipp_add_string(&out, ipp_tag_name, "requesting-user-name", "helenos");
	if (operation == ipp_get_job_attributes) {
		ipp_add_string(&out, ipp_tag_keyword, "requested-attributes",
		    "job-state");
		ipp_add_string(&out, ipp_tag_keyword, NULL,
		    "job-state-reasons");
		ipp_add_string(&out, ipp_tag_keyword, NULL,
		    "job-state-message");
		ipp_add_string(&out, ipp_tag_keyword, NULL,
		    "job-printer-state-message");
		ipp_add_string(&out, ipp_tag_keyword, NULL,
		    "job-impressions-completed");
	}
	ipp_end(&out);
	return request(c, &out, in);
}

/** Wait until the printer finishes the job. */
static errno_t wait_job(conn_t *c, task_info_t *task, int32_t remote)
{
	bool canceled = false;
	unsigned lost = 0;

	/* The connection has to work even after the job was canceled */
	c->cancel = NULL;
	if (c->http != NULL)
		https_set_cancel(c->http, NULL);

	while (true) {
		char text[120];
		char reason[60];
		int32_t state, pages;
		ipp_in_t in;
		errno_t rc;

		if (*task->cancel && !canceled) {
			task_progress(task, print_job_printing, 0,
			    "Canceling");
			rc = job_request(c, ipp_cancel_job, remote, &in);
			if (rc == EOK) {
				canceled = true;
				ipp_in_fini(&in);
			}
		}

		rc = job_request(c, ipp_get_job_attributes, remote, &in);
		if (rc != EOK) {
			if (++lost > lost_max)
				return fail(c, EIO, "The connection was lost, "
				    "the printer has the job but its result is "
				    "not known");
			task_progress(task, print_job_printing, 0,
			    "The printer does not answer, trying again");
			fibril_usleep(2 * poll_usec);
			continue;
		}
		lost = 0;

		if (in.status == ipp_not_found) {
			ipp_in_fini(&in);
			return canceled ? EINTR : fail(c, EIO, "The printer "
			    "has forgotten the job, it is not known whether it "
			    "was printed");
		}
		rc = check_status(c, &in);
		if (rc != EOK) {
			ipp_in_fini(&in);
			return rc == EAGAIN ? EIO : rc;
		}

		state = ipp_get_number(&in, ipp_tag_job, "job-state", 0);
		pages = ipp_get_number(&in, ipp_tag_job,
		    "job-impressions-completed", 0);
		(void) ipp_get_string(&in, ipp_tag_job, "job-state-reasons",
		    reason, sizeof(reason));
		if (!ipp_get_string(&in, ipp_tag_job, "job-state-message", text,
		    sizeof(text)))
			(void) ipp_get_string(&in, ipp_tag_job,
			    "job-printer-state-message", text, sizeof(text));
		ipp_in_fini(&in);

		switch (state) {
		case job_completed:
			c->message[0] = '\0';
			return EOK;
		case job_canceled:
			if (canceled || *task->cancel)
				return EINTR;
			return fail(c, EIO, "The job was canceled at the "
			    "printer");
		case job_aborted:
			return fail(c, EIO, "The printer gave up: %s", text[0] !=
			    '\0' ? text : reason[0] != '\0' ? reason :
			    "it does not say why");
		case job_held:
			str_cpy(text, sizeof(text), "The printer holds the "
			    "job");
			break;
		case job_stopped:
			if (text[0] == '\0')
				str_cpy(text, sizeof(text), "The printer has "
				    "stopped");
			break;
		}
		if (!canceled)
			task_progress(task, print_job_printing, pages < 0 ? 0 :
			    pages, "%s", text);
		fibril_usleep(poll_usec);
	}
}

/** Find out whether the printer can print the job. */
static errno_t check_job(conn_t *c, const caps_t *caps,
    const print_params_t *p)
{
	if (p->format == print_format_pdf && !caps->info.pdf)
		return fail(c, ENOTSUP, "This printer does not understand PDF "
		    "files");
	if (!caps->info.pdf && (!caps->info.raster ||
	    caps->info.resolution == 0 || (!caps->rgb8 && !caps->gray8 &&
	    !caps->black1)))
		return fail(c, ENOTSUP, "This printer supports neither PDF nor "
		    "PWG Raster");
	if (p->sides != print_one_side && !caps->info.duplex)
		return fail(c, ENOTSUP, "This printer uses only one side");
	if (p->copies > 1 && caps->info.pdf && p->copies >
	    caps->info.copies_max)
		return fail(c, ENOTSUP, "This printer makes at most %" PRIu32
		    " copies", caps->info.copies_max);
	return EOK;
}

/** Determine whether the printer can be available later. */
static bool temporary(errno_t rc)
{
	return rc == ETIMEOUT || rc == EREFUSED || rc == EAGAIN ||
	    rc == EIO || rc == ECONNREFUSED || rc == ENOENT;
}

static errno_t drv_print(task_info_t *task)
{
	const print_params_t *p = &task->job->params;
	sending_t s = { .task = task };
	int32_t remote = task->remote;
	caps_t caps;
	FILE *f = NULL;
	conn_t c;
	errno_t rc;

	rc = conn_init(&c, task->uri, task->message, sizeof(task->message),
	    task->cancel);
	if (rc != EOK)
		goto exit;
	if (remote != 0) {
		/* It was sent before the service was restarted */
		rc = wait_job(&c, task, remote);
		goto exit;
	}

	memset(&caps, 0, sizeof(caps));
	rc = get_caps(&c, &caps);
	if (rc != EOK) {
		if (*task->cancel)
			rc = EINTR;
		else if (temporary(rc))
			rc = EAGAIN;
		goto exit;
	}
	rc = check_job(&c, &caps, p);
	if (rc != EOK)
		goto exit;

	f = fopen(task->path, "rb");
	if (f == NULL) {
		rc = fail(&c, ENOENT, "Data of the job are missing");
		goto exit;
	}
	if (p->format == print_format_doc) {
		rc = doc_load(f, &s.doc);
		if (rc != EOK) {
			rc = fail(&c, rc, "Data of the job are damaged");
			goto exit;
		}
	}
	s.c = &c;
	s.caps = &caps;
	rc = send_job(&s, f, &remote);
	if (*task->cancel && remote == 0) {
		task->message[0] = '\0';
		rc = EINTR;
	}
	if (remote == 0)
		goto exit;

	task_accepted(task, remote);
	rc = wait_job(&c, task, remote);
exit:
	doc_destroy(s.doc);
	if (f != NULL)
		(void) fclose(f);
	conn_fini(&c);
	if (rc == EINTR)
		task->message[0] = '\0';
	return rc;
}

const backend_t ipp_backend = {
	.match = ipp_match,
	.check = drv_check,
	.print = drv_print
};

/** @}
 */
