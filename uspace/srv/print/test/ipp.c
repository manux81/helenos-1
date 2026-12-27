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
 * @file Tests of messages of IPP
 */

#include <errno.h>
#include <mem.h>
#include <pcut/pcut.h>
#include <stdlib.h>
#include <str.h>
#include "../ipp.h"

PCUT_INIT;

PCUT_TEST_SUITE(ipp);

static void make(ipp_out_t *out)
{
	ipp_begin(out, 0x200, ipp_get_printer_attributes, 7);
	ipp_group(out, ipp_tag_printer);
	ipp_add_number(out, ipp_tag_enum, "printer-state", 3);
	ipp_add_string(out, ipp_tag_mime, "document-format-supported",
	    "application/pdf");
	ipp_add_string(out, ipp_tag_mime, NULL, "image/pwg-raster");
	ipp_add_number(out, ipp_tag_boolean, "color-supported", 1);
	ipp_end(out);
}

/** A message can be read back */
PCUT_TEST(parse)
{
	ipp_out_t out;
	ipp_in_t in;
	char text[40];

	make(&out);
	PCUT_ASSERT_ERRNO_VAL(EOK, out.rc);
	PCUT_ASSERT_ERRNO_VAL(EOK, ipp_parse(out.data, out.size, &in));
	PCUT_ASSERT_INT_EQUALS(ipp_get_printer_attributes, in.status);
	PCUT_ASSERT_INT_EQUALS(3, ipp_get_number(&in, ipp_tag_printer,
	    "printer-state", 0));
	PCUT_ASSERT_INT_EQUALS(1, ipp_get_number(&in, ipp_tag_printer,
	    "color-supported", 0));
	PCUT_ASSERT_TRUE(ipp_has(&in, ipp_tag_printer,
	    "document-format-supported", "image/pwg-raster"));
	PCUT_ASSERT_FALSE(ipp_has(&in, ipp_tag_printer,
	    "document-format-supported", "image/pwg"));
	PCUT_ASSERT_TRUE(ipp_get_string(&in, ipp_tag_operation,
	    "attributes-charset", text, sizeof(text)));
	PCUT_ASSERT_STR_EQUALS("utf-8", text);
	/* It is in another group */
	PCUT_ASSERT_FALSE(ipp_get_string(&in, ipp_tag_printer,
	    "attributes-charset", text, sizeof(text)));
	ipp_in_fini(&in);
}

/** A message which was cut anywhere is refused */
PCUT_TEST(cut)
{
	ipp_out_t out;
	ipp_in_t in;

	make(&out);
	PCUT_ASSERT_ERRNO_VAL(EOK, out.rc);
	for (size_t size = 0; size < out.size; size++)
		PCUT_ASSERT_ERRNO_VAL(EINVAL, ipp_parse(out.data, size, &in));
	ipp_out_fini(&out);
}

PCUT_EXPORT(ipp);

/** @}
 */
