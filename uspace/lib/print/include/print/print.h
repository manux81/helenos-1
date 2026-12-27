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
 * @file Client of the print service
 *
 * Functions wait only for the service, never for a printer.
 */

#ifndef _PRINT_PRINT_H
#define _PRINT_PRINT_H

#include <errno.h>
#include <stdbool.h>
#include <stddef.h>
#include <types/doc/doc.h>
#include <types/print/print.h>

extern errno_t print_open(print_t **);
extern void print_close(print_t *);
extern errno_t print_get_version(print_t *, sysarg_t *);

extern errno_t print_get_printers(print_t *, print_printer_info_t **,
    size_t *);
extern errno_t print_add_printer(print_t *, const char *, const char *,
    print_id_t *);
extern errno_t print_remove_printer(print_t *, print_id_t);
extern errno_t print_set_default(print_t *, print_id_t);
extern errno_t print_check_printer(print_t *, print_id_t);
extern errno_t print_discover(print_t *);

extern void print_params_init(print_params_t *, const char *);
extern errno_t print_submit_doc(print_t *, const print_params_t *,
    const doc_t *, size_t, size_t, print_id_t *);
extern errno_t print_submit_file(print_t *, const print_params_t *,
    const char *, print_id_t *);
extern errno_t print_get_jobs(print_t *, print_job_info_t **, size_t *);
extern errno_t print_get_job(print_t *, print_id_t, print_job_info_t *);
extern errno_t print_cancel_job(print_t *, print_id_t);
extern errno_t print_retry_job(print_t *, print_id_t);
extern errno_t print_remove_job(print_t *, print_id_t);

extern bool print_job_active(const print_job_info_t *);
extern const char *print_job_state_name(print_job_state_t);
extern const char *print_printer_state_name(print_printer_state_t);

#endif

/** @}
 */
