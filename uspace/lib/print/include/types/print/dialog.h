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

/** @addtogroup libprint
 * @{
 */
/**
 * @file Print dialog
 */

#ifndef _TYPES_PRINT_DIALOG_H
#define _TYPES_PRINT_DIALOG_H

#include <errno.h>
#include <types/doc/doc.h>

struct print_dialog;
typedef struct print_dialog print_dialog_t;

/** What is going to be printed */
typedef struct {
	/** Name of the document */
	const char *title;
	/** Divide the document to pages. It is called again when the paper
	 * changes. The caller destroys the result.
	 */
	errno_t (*layout)(void *, const doc_setup_t *, doc_t **);
	void *arg;
} print_source_t;

/** Print dialog callback */
typedef struct {
	/** The dialog should be destroyed.
	 *
	 * The second argument is @c true if the document was accepted by
	 * the print service or saved.
	 */
	void (*done)(print_dialog_t *, void *, bool);
} print_dialog_cb_t;

#endif

/** @}
 */
