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
 * @file Protocol of the print service
 */

#ifndef _IPC_PRINT_H
#define _IPC_PRINT_H

#include <ipc/common.h>

typedef enum {
	/** Get number that changes with every change of printers and jobs */
	PRINT_GET_VERSION = IPC_FIRST_USER_METHOD,
	/** Get array of print_printer_info_t, returns their number */
	PRINT_GET_PRINTERS,
	/** Add printer (data: print_new_printer_t), returns its ID */
	PRINT_ADD_PRINTER,
	/** Remove printer (ID) */
	PRINT_REMOVE_PRINTER,
	/** Set default printer (ID) */
	PRINT_SET_DEFAULT,
	/** Find out state of a printer (ID), does not wait for the result */
	PRINT_CHECK_PRINTER,
	/** Look for printers in the network, does not wait for the result */
	PRINT_DISCOVER,
	/** Get array of print_job_info_t, returns their number */
	PRINT_GET_JOBS,
	/** Create job (data: print_params_t), returns its ID */
	PRINT_CREATE_JOB,
	/** Add data to the created job */
	PRINT_WRITE_JOB,
	/** All data of the created job were sent */
	PRINT_CLOSE_JOB,
	/** Cancel job (ID) */
	PRINT_CANCEL_JOB,
	/** Print failed or canceled job again (ID) */
	PRINT_RETRY_JOB,
	/** Forget job that is not active (ID) */
	PRINT_REMOVE_JOB
} print_request_t;

#endif

/** @}
 */
