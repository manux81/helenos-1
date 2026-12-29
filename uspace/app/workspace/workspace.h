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

/** @addtogroup workspace
 * @{
 */
/**
 * @file State of the workspace
 */

#ifndef WORKSPACE_H
#define WORKSPACE_H

#include <errno.h>
#include <gfx/coord.h>
#include <stdbool.h>
#include <stddef.h>
#include <task.h>
#include <wndmgt.h>

#define NAME "workspace"
/** Directory with workspaces which were saved under a name */
#define NAMED_DIR "Workspaces"
/**
 * End of names of their directories. FAT keeps lower case only in names which
 * do not fit to 8 + 3 characters.
 */
#define NAMED_SUFFIX ".workspace"
/** The workspace before another one was opened */
#define PREVIOUS "Previous"

enum {
	/** Directory */
	ws_max_path = 400,
	/** File in a directory */
	ws_max_file = 700,
	ws_max_name = 40
};

/** Program with windows */
typedef struct {
	/** Task, it is not known for a saved workspace */
	task_id_t task;
	/** How to start it, see restart_format() */
	char *restart;
} ws_program_t;

/** Window */
typedef struct {
	sysarg_t id;
	/** Index of its program */
	size_t program;
	/** Order in which windows of the program were opened */
	size_t number;
	gfx_rect_t rect;
	bool minimized;
	bool maximized;
	/** The user works with it */
	bool active;
} ws_window_t;

/** Workspace, windows are ordered from the bottom */
typedef struct {
	ws_program_t *programs;
	size_t nprograms;
	ws_window_t *windows;
	size_t nwindows;
} ws_t;

extern errno_t ws_capture(wndmgt_t *, ws_t *);
extern void ws_free(ws_t *);
extern char *ws_format(const ws_t *);
extern errno_t ws_parse(const char *, ws_t *);
extern errno_t ws_write(const char *, const char *);
extern errno_t ws_read(const char *, ws_t *);

extern bool ws_name_valid(const char *);
extern errno_t ws_named_dir(const char *, char *, size_t);
extern errno_t ws_save_named(const char *, const ws_t *);
extern errno_t ws_load_named(const char *, ws_t *);
extern errno_t ws_delete_named(const char *);

extern errno_t ws_restore(wndmgt_t *, const ws_t *, bool);
extern void ws_window_added(void *, sysarg_t);

#endif

/** @}
 */
