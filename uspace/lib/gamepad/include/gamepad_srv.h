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
/** @file Part of libgamepad for drivers
 */

#ifndef GAMEPAD_SRV_H
#define GAMEPAD_SRV_H

#include <async.h>
#include <errno.h>
#include <fibril_synch.h>
#include <gamepad.h>
#include <ipc/dev_iface.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/** Category of gamepads in the location service */
#define GAMEPAD_CATEGORY "gamepad"
/** Most parts of reports which are used */
#define GAMEPAD_FIELDS 64

/** Messages for the driver */
typedef enum {
	GAMEPAD_GET_INFO = DEV_FIRST_CUSTOM_METHOD,
	GAMEPAD_GET_STATE,
	GAMEPAD_RUMBLE
} gamepad_request_t;

/** One number in a report */
typedef struct {
	/** Number of the report */
	uint8_t report;
	/** Bits in the number */
	uint8_t size;
	/** Place in bits, without the number of the report */
	uint16_t place;
	uint16_t page;
	uint16_t usage;
	int32_t min;
	int32_t max;
} gamepad_field_t;

/** How to read reports of a device */
typedef struct {
	gamepad_kind_t kind;
	gamepad_field_t fields[GAMEPAD_FIELDS];
	size_t count;
	/** Reports begin with their number */
	bool numbered;
	unsigned buttons;
	/** Order of buttons, see decode.c */
	unsigned order;
	/** Usages of axes of the right stick and of triggers, or zero */
	uint32_t right_x;
	uint32_t right_y;
	uint32_t left_trigger;
	uint32_t right_trigger;
} gamepad_map_t;

/** Controller as its driver sees it */
typedef struct {
	fibril_mutex_t lock;
	/** The device was disconnected, programs can still ask for it */
	bool gone;
	gamepad_info_t info;
	gamepad_state_t state;
	/** Shake it, strong and weak motor from 0 to 255, or NULL */
	errno_t (*rumble)(void *, unsigned, unsigned);
	void *arg;
} gamepad_srv_t;

extern errno_t gamepad_map_hid(gamepad_map_t *, const uint8_t *, size_t,
    uint16_t, uint16_t);
extern void gamepad_map_xbox(gamepad_map_t *);
extern bool gamepad_decode(const gamepad_map_t *, const uint8_t *, size_t,
    gamepad_state_t *);

extern void gamepad_srv_init(gamepad_srv_t *);
extern void gamepad_srv_report(gamepad_srv_t *, const gamepad_map_t *,
    const uint8_t *, size_t);
extern void gamepad_srv_gone(gamepad_srv_t *);
extern void gamepad_srv_call(gamepad_srv_t *, ipc_call_t *);

#endif

/** @}
 */
