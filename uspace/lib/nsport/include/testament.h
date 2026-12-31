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

/** @addtogroup nsport
 * @{
 */
/**
 * @file Description of the sources
 */

#ifndef _NETSURF_PORT_TESTAMENT_H
#define _NETSURF_PORT_TESTAMENT_H

#define WT_ROOT "HelenOS"
#define WT_HOSTNAME "HelenOS"
#define WT_COMPILEDATE ""
#define WT_BRANCHPATH "release 3.13 with changes for HelenOS"
#define WT_REVID "release/3.13"
/* They are described in lib/netsurf/patches and in its README */
#define WT_MODIFIED 5
#define WT_MODIFICATIONS { \
	{ "configuration and time for HelenOS", "M" }, \
	{ "variables, calc() and other newer parts of CSS", "M" }, \
	{ "layout of flex boxes and order of drawing", "M" }, \
	{ "boxes are made again after changes of scripts", "M" }, \
	{ "scripts are run by QuickJS instead of Duktape", "M" } \
}
#define WT_SBOM { NULL }

#endif

/** @}
 */
