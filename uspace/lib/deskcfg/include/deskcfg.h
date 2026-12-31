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

/** @addtogroup libdeskcfg
 * @{
 */
/**
 * @file Configuration of the desktop on a disk of the user
 */

#ifndef LIBDESKCFG_DESKCFG_H
#define LIBDESKCFG_DESKCFG_H

#include <errno.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/** How an application starts */
typedef enum {
	startup_normal,
	startup_minimized,
	/** On the desktop, only for programs in Lua */
	startup_widget
} startup_mode_t;

/** Application which starts with the desktop */
typedef struct {
	char name[64];
	/** Program or script in Lua, it is different in all entries */
	char path[256];
	startup_mode_t mode;
	/** Seconds after the desktop is ready */
	unsigned delay;
	/** The user has allowed it */
	bool enabled;
	/** An application or an agent asks for it, the user has not answered */
	bool requested;
	/** Why it should start, from who asks for it */
	char reason[160];
	/** Put its window where it was */
	bool restore;
	/** Last position of its window */
	bool has_pos;
	int x;
	int y;
	/** How many times in a row it has failed after the start */
	unsigned failures;
} startup_entry_t;

/** It is disabled after so many failures */
#define STARTUP_FAILURES 3

/** Decision of the user about a program */
typedef struct {
	char path[256];
	/** It can read pixels of the whole screen */
	bool allowed;
} screen_access_t;

extern errno_t screen_access_load(screen_access_t **, size_t *);
extern errno_t screen_access_find(const char *, bool *);
extern errno_t screen_access_put(const char *, bool);
extern errno_t screen_access_remove(const char *);

extern errno_t deskcfg_open_dir(void);
extern errno_t deskcfg_set_dir(const char *);
extern const char *deskcfg_get_dir(void);
extern char *deskcfg_documents(void);

extern errno_t deskcfg_load_appearance(uint32_t *);
extern errno_t deskcfg_save_appearance(uint32_t);

extern errno_t deskcfg_load_value(const char *, char *, size_t);
extern errno_t deskcfg_save_value(const char *, const char *);

extern const char *deskcfg_get_program(const char *, char *, size_t);
extern errno_t deskcfg_load_extension(const char *, char *, size_t);
extern errno_t deskcfg_save_extension(const char *, const char *);
extern void deskcfg_resolve(const char *, char *, size_t);

extern const char *startup_mode_name(startup_mode_t);
extern bool startup_mode_parse(const char *, startup_mode_t *);
extern errno_t startup_load(startup_entry_t **, size_t *);
extern errno_t startup_find(const char *, startup_entry_t *);
extern errno_t startup_put(const startup_entry_t *);
extern errno_t startup_remove(const char *);
extern errno_t startup_save_state(const startup_entry_t *);
extern unsigned startup_load_unfinished(void);
extern errno_t startup_save_unfinished(unsigned);

#endif

/** @}
 */
