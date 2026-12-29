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

/** @addtogroup agents
 * @{
 */
/**
 * @file Searching for applications, settings, files and actions
 *
 * Uses only basic types, so that it can be included together with headers
 * of ToaruOS libraries.
 */

#ifndef SEARCH_H
#define SEARCH_H

#include <stdbool.h>
#include <stddef.h>

typedef enum {
	/** Program, also an application of the user */
	found_program,
	/** Page of the settings */
	found_page,
	/** Setting which can be changed at once */
	found_switch,
	found_number,
	/** One value of a setting */
	found_choice,
	found_file,
	found_directory,
	found_window,
	found_arrange,
	found_minimize,
	/** Result of a calculation */
	found_result,
	/** Give the text to an agent */
	found_ask
} found_type_t;

/** What was found */
typedef struct {
	found_type_t type;
	char title[96];
	/** What it is or where it is */
	char text[200];
	char icon[32];
	/** Identifies it among recent ones, empty if it is not kept */
	char key[560];
	/** What is started */
	char command[560];
	/** Setting and its value for found_choice */
	char setting[48];
	char value[64];
	/** Current number of found_number or state of others, if known */
	bool known;
	long number;
	long min;
	long max;
	char unit[8];
	/** The number was written by the user */
	bool wanted;
	unsigned long window;
} found_t;

/** Open window */
typedef struct {
	unsigned long id;
	char title[64];
} search_window_t;

/** Increases when there can be other results for the same text */
extern unsigned search_version;

extern void search_start(void);
extern void search_refresh(void);
extern size_t search_find(const char *, const search_window_t *, size_t,
    found_t *, size_t);
extern void search_used(const found_t *);
extern void search_load(const found_t *, size_t);
extern void search_values(found_t *, size_t);
extern void search_set(const char *, const char *);
extern bool search_copy(const char *);

#endif

/** @}
 */
