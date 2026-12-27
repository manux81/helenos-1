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
 * @file Printers and jobs
 */

#ifndef _TYPES_PRINT_PRINT_H
#define _TYPES_PRINT_PRINT_H

#include <stdbool.h>
#include <stdint.h>
#include <time.h>

enum {
	print_name_size = 80,
	print_title_size = 160,
	print_uri_size = 256,
	print_message_size = 200,
	/** Greatest numbers of items, all have to fit to one IPC transfer */
	print_printers_max = 64,
	print_jobs_max = 100,
	print_copies_max = 99
};

/** Identifier of a printer or a job, never zero and never used again */
typedef uint32_t print_id_t;

struct print;
/** Connection to the print service */
typedef struct print print_t;

typedef enum {
	print_one_side,
	/** Pages are turned like in a book */
	print_long_edge,
	/** Pages are turned like in a calendar */
	print_short_edge
} print_sides_t;

/** What is in the data of a job */
typedef enum {
	/** Pages saved by doc_save() */
	print_format_doc,
	/** PDF, only for printers which can print it */
	print_format_pdf
} print_format_t;

/** Parameters of a new job */
typedef struct {
	/** Printer or zero for the default one */
	print_id_t printer;
	char title[print_title_size];
	print_format_t format;
	/** Number of pages or zero if it is not known */
	uint32_t pages;
	uint32_t copies;
	print_sides_t sides;
	/** Do not use colors */
	bool mono;
} print_params_t;

typedef enum {
	/** The service is receiving it from the application */
	print_job_receiving,
	/** Waits for its turn or for the printer */
	print_job_waiting,
	/** Is being sent to the printer */
	print_job_sending,
	/** The printer has it and prints it */
	print_job_printing,
	/** The printer reported that it is complete */
	print_job_done,
	print_job_canceled,
	print_job_failed
} print_job_state_t;

typedef struct {
	print_id_t id;
	print_params_t params;
	/** Name of the printer, also after the printer was removed */
	char printer[print_name_size];
	print_job_state_t state;
	/** Details about the state, for example a reason of failure */
	char message[print_message_size];
	/** Pages which are finished according to the printer or service */
	uint32_t pages_done;
	time_t created;
	/** Zero if it is not finished */
	time_t finished;
} print_job_info_t;

typedef enum {
	/** Nobody asked the printer yet */
	print_printer_unknown,
	print_printer_ready,
	print_printer_busy,
	/** The printer answers, but it does not print */
	print_printer_stopped,
	print_printer_offline
} print_printer_state_t;

typedef struct {
	print_id_t id;
	char name[print_name_size];
	/** Address, for example ipp://192.168.1.20/ipp/print */
	char uri[print_uri_size];
	bool is_default;
	/** It was only found in the network, jobs need a configured one */
	bool found;
	print_printer_state_t state;
	char message[print_message_size];
	/** What the printer said about itself, valid if @c known is set */
	bool known;
	char model[print_name_size];
	char location[print_name_size];
	bool pdf;
	bool raster;
	bool color;
	bool duplex;
	/** Dots per inch for raster */
	uint32_t resolution;
	uint32_t copies_max;
	/** Set of supported papers, bits are vgfx_paper_t */
	uint32_t papers;
} print_printer_info_t;

typedef struct {
	char name[print_name_size];
	char uri[print_uri_size];
} print_new_printer_t;

#endif

/** @}
 */
