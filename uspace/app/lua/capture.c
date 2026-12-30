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


/** @addtogroup lua
 * @{
 */
/**
 * @file Reading of the screen
 *
 * It is not in luascreen.c, because libgfx and libtoaru have types with the
 * same names.
 */

#include <deskcfg.h>
#include <display.h>
#include <stdbool.h>
#include <task.h>
#include <wndmgt.h>
#include "capture.h"

static display_t *display;

static errno_t connect(void)
{
	return display != NULL ? EOK : display_open(DISPLAY_DEFAULT,
	    &display);
}

/** Tell the display server which task can read the screen, zero is all. */
static errno_t allow(task_id_t task, bool allowed)
{
	wndmgt_t *wndmgt;
	errno_t rc = wndmgt_open(NULL, NULL, NULL, &wndmgt);

	if (rc != EOK)
		return rc;
	rc = wndmgt_allow_capture(wndmgt, task, allowed);
	wndmgt_close(wndmgt);
	return rc;
}

/** Read pixels, use the permission if the user has given it.
 *
 * @param program Path of the program which wants them
 * @param x Left side
 * @param y Top side
 * @param w Width
 * @param h Height
 * @param pixels Place for them
 * @return EOK on success, EPERM if it is not allowed or an error code
 */
errno_t capture_pixels(const char *program, int x, int y, int w, int h,
    uint32_t *pixels)
{
	gfx_rect_t rect = { { x, y }, { x + w, y + h } };
	bool allowed = false;
	errno_t rc = connect();

	if (rc == EOK)
		rc = display_capture(display, &rect, pixels);
	if (rc != EPERM)
		return rc;
	if (screen_access_find(program, &allowed) != EOK || !allowed)
		return EPERM;
	rc = allow(task_get_id(), true);
	return rc == EOK ? display_capture(display, &rect, pixels) : rc;
}

/** Get position of the mouse on the screen. */
errno_t capture_pointer(int *x, int *y)
{
	gfx_coord2_t pos = { 0, 0 };
	errno_t rc = connect();

	if (rc == EOK)
		rc = display_get_pointer(display, &pos);
	*x = pos.x;
	*y = pos.y;
	return rc;
}

/** Take permissions back from all running programs.
 *
 * Those which are still allowed will use it again by themselves.
 */
errno_t capture_forbid(void)
{
	return allow(0, false);
}

/** @}
 */
