/*
 * Copyright (c) 2023 Jiri Svoboda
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

/** @addtogroup libinput
 * @{
 */
/** @file
 */

#ifndef _LIBINPUT_INPUT_H_
#define _LIBINPUT_INPUT_H_

#include <async.h>
#include <io/kbd_event.h>
#include <stdbool.h>

struct input_ev_ops;

typedef struct {
	async_sess_t *sess;
	struct input_ev_ops *ev_ops;
	void *user;
} input_t;

typedef struct input_ev_ops {
	errno_t (*active)(input_t *);
	errno_t (*deactive)(input_t *);
	errno_t (*key)(input_t *, unsigned, kbd_event_type_t, keycode_t,
	    keymod_t, char32_t);
	errno_t (*move)(input_t *, unsigned, int, int);
	errno_t (*abs_move)(input_t *, unsigned, unsigned, unsigned, unsigned,
	    unsigned);
	errno_t (*button)(input_t *, unsigned, int, int);
	errno_t (*dclick)(input_t *, unsigned, int);
	/** Steps of a wheel, others get keys instead of it */
	errno_t (*wheel)(input_t *, unsigned, int);
} input_ev_ops_t;

/** Configuration of keyboards and mice */
typedef struct {
	/** Index of the keyboard layout, see input_layout_name() */
	unsigned layout;
	/** Speed of mice in percent, does not apply to tablets */
	unsigned speed;
	/** The main button is the right one */
	bool left_handed;
	/** The wheel moves the content instead of the view */
	bool natural_scroll;
} input_config_t;

extern const char *input_layout_name(unsigned);
extern errno_t input_get_config(input_config_t *);
extern errno_t input_set_layout(unsigned);
extern errno_t input_set_mouse(const input_config_t *);
extern errno_t input_open(async_sess_t *, input_ev_ops_t *, void *, input_t **);
extern void input_close(input_t *);
extern errno_t input_activate(input_t *);

#endif

/** @}
 */
