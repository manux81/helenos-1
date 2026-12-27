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
 * @file Messages of the Internet Printing Protocol (RFC 8010, RFC 8011)
 */

#ifndef IPP_H
#define IPP_H

#include <errno.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/** Operations */
enum {
	ipp_print_job = 0x0002,
	ipp_cancel_job = 0x0008,
	ipp_get_job_attributes = 0x0009,
	ipp_get_printer_attributes = 0x000b
};

/** Status codes */
enum {
	ipp_ok_last = 0x00ff,
	ipp_forbidden = 0x0401,
	ipp_not_authenticated = 0x0402,
	ipp_not_authorized = 0x0403,
	ipp_not_possible = 0x0404,
	ipp_not_found = 0x0406,
	ipp_format_not_supported = 0x040a,
	ipp_attributes_not_supported = 0x040b,
	ipp_service_unavailable = 0x0502,
	ipp_version_not_supported = 0x0503,
	ipp_device_error = 0x0504,
	ipp_not_accepting = 0x0506,
	ipp_busy = 0x0507
};

/** Tags */
enum {
	ipp_tag_operation = 0x01,
	ipp_tag_job = 0x02,
	ipp_tag_end = 0x03,
	ipp_tag_printer = 0x04,
	/** Tags of values start here */
	ipp_tag_values = 0x10,
	ipp_tag_integer = 0x21,
	ipp_tag_boolean = 0x22,
	ipp_tag_enum = 0x23,
	ipp_tag_resolution = 0x32,
	ipp_tag_range = 0x33,
	ipp_tag_begin_collection = 0x34,
	ipp_tag_end_collection = 0x37,
	ipp_tag_text_lang = 0x35,
	ipp_tag_name_lang = 0x36,
	ipp_tag_text = 0x41,
	ipp_tag_name = 0x42,
	ipp_tag_keyword = 0x44,
	ipp_tag_uri = 0x45,
	ipp_tag_charset = 0x47,
	ipp_tag_language = 0x48,
	ipp_tag_mime = 0x49
};

/** Message being made */
typedef struct {
	uint8_t *data;
	size_t size;
	size_t alloc;
	errno_t rc;
} ipp_out_t;

/** Value of an attribute, more values follow each other */
typedef struct {
	/** Name of the attribute, not terminated */
	const char *name;
	size_t name_size;
	uint8_t group;
	uint8_t tag;
	const uint8_t *data;
	size_t size;
} ipp_value_t;

/** Received message */
typedef struct {
	uint8_t *data;
	uint16_t status;
	ipp_value_t *values;
	size_t count;
} ipp_in_t;

extern void ipp_begin(ipp_out_t *, unsigned, uint16_t, uint32_t);
extern void ipp_group(ipp_out_t *, uint8_t);
extern void ipp_add_string(ipp_out_t *, uint8_t, const char *, const char *);
extern void ipp_add_number(ipp_out_t *, uint8_t, const char *, int32_t);
extern void ipp_add_resolution(ipp_out_t *, const char *, int32_t);
extern void ipp_end(ipp_out_t *);
extern void ipp_out_fini(ipp_out_t *);

extern errno_t ipp_parse(uint8_t *, size_t, ipp_in_t *);
extern void ipp_in_fini(ipp_in_t *);
extern const ipp_value_t *ipp_find(const ipp_in_t *, uint8_t, const char *);
extern const ipp_value_t *ipp_next(const ipp_in_t *, const ipp_value_t *);
extern int32_t ipp_get_number(const ipp_in_t *, uint8_t, const char *,
    int32_t);
extern bool ipp_get_string(const ipp_in_t *, uint8_t, const char *, char *,
    size_t);
extern void ipp_value_string(const ipp_value_t *, char *, size_t);
extern bool ipp_has(const ipp_in_t *, uint8_t, const char *, const char *);

#endif

/** @}
 */
