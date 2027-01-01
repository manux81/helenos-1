/*
 * Copyright (c) 2027 Manuele Conti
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

/** @addtogroup libgamepad
 * @{
 */
/** @file Gamepads and joysticks
 */

#ifndef GAMEPAD_H
#define GAMEPAD_H

#include <async.h>
#include <errno.h>
#include <stddef.h>
#include <stdint.h>

/** Buttons by their place, numbers are the same as in web browsers
 *
 * Names are from Xbox. On controllers made like PlayStation, A is the cross,
 * B the circle, X the square and Y the triangle.
 */
typedef enum {
	gamepad_a,
	gamepad_b,
	gamepad_x,
	gamepad_y,
	gamepad_lb,
	gamepad_rb,
	gamepad_lt,
	gamepad_rt,
	gamepad_back,
	gamepad_start,
	gamepad_left_stick,
	gamepad_right_stick,
	gamepad_up,
	gamepad_down,
	gamepad_left,
	gamepad_right,
	gamepad_guide,
	gamepad_buttons
} gamepad_button_t;

/** How a controller talks to the computer */
typedef enum {
	gamepad_hid,
	gamepad_xbox,
	gamepad_ps3
} gamepad_kind_t;

/** What a controller is */
typedef struct {
	char name[64];
	uint16_t vendor;
	uint16_t product;
	gamepad_kind_t kind;
	/** Number of buttons which the device says it has */
	unsigned buttons;
} gamepad_info_t;

/** What is pressed now */
typedef struct {
	/** Bit 1 << gamepad_a and so on */
	uint32_t buttons;
	/** Buttons in the order of the device, for those with a strange order */
	uint32_t raw;
	/** Sticks from -32767 to 32767, right and down are positive */
	int16_t left_x;
	int16_t left_y;
	int16_t right_x;
	int16_t right_y;
	/** Triggers from 0 to 32767 */
	int16_t left_trigger;
	int16_t right_trigger;
	/** How many times the device has sent something */
	uint32_t reports;
} gamepad_state_t;

typedef struct {
	async_sess_t *sess;
} gamepad_t;

extern errno_t gamepad_list(char ***, size_t *);
extern errno_t gamepad_open(const char *, gamepad_t **);
extern void gamepad_close(gamepad_t *);
extern errno_t gamepad_get_info(gamepad_t *, gamepad_info_t *);
extern errno_t gamepad_get_state(gamepad_t *, gamepad_state_t *);
extern errno_t gamepad_rumble(gamepad_t *, unsigned, unsigned);

#endif

/** @}
 */
