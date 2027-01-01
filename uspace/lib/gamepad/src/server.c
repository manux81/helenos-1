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
/** @file Answers of drivers to programs
 */

#include <gamepad_srv.h>
#include <mem.h>

/** Prepare a controller, nothing is pressed. */
void gamepad_srv_init(gamepad_srv_t *pad)
{
	memset(pad, 0, sizeof(*pad));
	fibril_mutex_initialize(&pad->lock);
}

/** Use a report from the device. */
void gamepad_srv_report(gamepad_srv_t *pad, const gamepad_map_t *map,
    const uint8_t *data, size_t size)
{
	fibril_mutex_lock(&pad->lock);
	(void) gamepad_decode(map, data, size, &pad->state);
	fibril_mutex_unlock(&pad->lock);
}

/** The device was disconnected, nothing else than calls comes after this. */
void gamepad_srv_gone(gamepad_srv_t *pad)
{
	fibril_mutex_lock(&pad->lock);
	pad->gone = true;
	fibril_mutex_unlock(&pad->lock);
}

/** Answer a call by something that is read after it. */
static void send(ipc_call_t *icall, const void *data, size_t size)
{
	ipc_call_t call;
	size_t wanted;
	errno_t rc = EINVAL;

	if (!async_data_read_receive(&call, &wanted)) {
		async_answer_0(&call, EINVAL);
	} else if (wanted != size) {
		/* The program was made with another version */
		async_answer_0(&call, EINVAL);
	} else {
		rc = async_data_read_finalize(&call, data, size);
	}
	async_answer_0(icall, rc);
}

/** Answer a call from a program. */
void gamepad_srv_call(gamepad_srv_t *pad, ipc_call_t *icall)
{
	gamepad_state_t state;
	errno_t rc;

	if (pad->gone) {
		async_answer_0(icall, ENOENT);
		return;
	}
	switch (ipc_get_imethod(icall)) {
	case GAMEPAD_GET_INFO:
		send(icall, &pad->info, sizeof(pad->info));
		break;
	case GAMEPAD_GET_STATE:
		fibril_mutex_lock(&pad->lock);
		state = pad->state;
		fibril_mutex_unlock(&pad->lock);
		send(icall, &state, sizeof(state));
		break;
	case GAMEPAD_RUMBLE:
		/* The device cannot disappear while it is locked */
		fibril_mutex_lock(&pad->lock);
		rc = pad->gone ? ENOENT : pad->rumble == NULL ? ENOTSUP :
		    pad->rumble(pad->arg, ipc_get_arg1(icall) & 0xff,
		    ipc_get_arg2(icall) & 0xff);
		fibril_mutex_unlock(&pad->lock);
		async_answer_0(icall, rc);
		break;
	default:
		async_answer_0(icall, ENOTSUP);
		break;
	}
}

/** @}
 */
