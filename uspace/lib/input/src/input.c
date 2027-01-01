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
/**
 * @file
 * @brief Input protocol client stub
 */

#include <async.h>
#include <assert.h>
#include <errno.h>
#include <io/kbd_event.h>
#include <io/input.h>
#include <ipc/input.h>
#include <loc.h>
#include <stdlib.h>

enum {
	/** Keys instead of a step of a wheel */
	wheel_lines = 3
};

static void input_ev_wheel(input_t *input, ipc_call_t *call)
{
	unsigned pos_id;
	int steps;
	keycode_t key;
	errno_t rc = EOK;

	pos_id = ipc_get_arg1(call);
	steps = ipc_get_arg2(call);

	if (input->ev_ops->wheel != NULL) {
		rc = input->ev_ops->wheel(input, pos_id, steps);
	} else {
		key = steps > 0 ? KC_UP : KC_DOWN;
		for (int i = 0; i < wheel_lines && rc == EOK; i++)
			rc = input->ev_ops->key(input, 0, KEY_PRESS, key, 0, 0);
		if (rc == EOK)
			rc = input->ev_ops->key(input, 0, KEY_RELEASE, key, 0,
			    0);
	}
	async_answer_0(call, rc);
}

static void input_cb_conn(ipc_call_t *icall, void *arg);

/** Names of keyboard layouts in the order of the input server */
static const char *const layout_names[] = {
	"US QWERTY",
	"US Dvorak",
	"Czech",
	"Arabic",
	"French AZERTY",
	"Italian"
};

/** Get name of a keyboard layout.
 *
 * @param index Index from zero
 * @return Name or @c NULL if there is no such layout
 */
const char *input_layout_name(unsigned index)
{
	return index < sizeof(layout_names) / sizeof(layout_names[0]) ?
	    layout_names[index] : NULL;
}

static async_sess_t *input_connect(void)
{
	service_id_t sid;

	if (loc_service_get_id("hid/input", &sid, 0) != EOK)
		return NULL;
	return loc_service_connect(sid, INTERFACE_INPUT, 0);
}

/** Get configuration of keyboards and mice.
 *
 * @param config Place to store it
 * @return EOK on success or an error code
 */
errno_t input_get_config(input_config_t *config)
{
	async_sess_t *sess = input_connect();
	async_exch_t *exch;
	sysarg_t layout;
	sysarg_t speed;
	sysarg_t left_handed;
	sysarg_t natural;
	errno_t rc;

	if (sess == NULL)
		return ENOENT;
	exch = async_exchange_begin(sess);
	rc = async_req_0_4(exch, INPUT_GET_CONFIG, &layout, &speed,
	    &left_handed, &natural);
	async_exchange_end(exch);
	(void) async_hangup(sess);
	if (rc != EOK)
		return rc;

	config->layout = layout;
	config->speed = speed;
	config->left_handed = left_handed != 0;
	config->natural_scroll = natural != 0;
	return EOK;
}

/** Use another layout on all keyboards.
 *
 * @param index Index of the layout, see input_layout_name()
 * @return EOK on success or an error code
 */
errno_t input_set_layout(unsigned index)
{
	async_sess_t *sess = input_connect();
	async_exch_t *exch;
	errno_t rc;

	if (sess == NULL)
		return ENOENT;
	exch = async_exchange_begin(sess);
	rc = async_req_1_0(exch, INPUT_SET_LAYOUT, index);
	async_exchange_end(exch);
	(void) async_hangup(sess);
	return rc;
}

/** Configure all mice.
 *
 * @param config Configuration, the keyboard layout is not used
 * @return EOK on success or an error code
 */
errno_t input_set_mouse(const input_config_t *config)
{
	async_sess_t *sess = input_connect();
	async_exch_t *exch;
	errno_t rc;

	if (sess == NULL)
		return ENOENT;
	exch = async_exchange_begin(sess);
	rc = async_req_3_0(exch, INPUT_SET_MOUSE, config->speed,
	    config->left_handed, config->natural_scroll);
	async_exchange_end(exch);
	(void) async_hangup(sess);
	return rc;
}

errno_t input_open(async_sess_t *sess, input_ev_ops_t *ev_ops,
    void *arg, input_t **rinput)
{
	input_t *input = calloc(1, sizeof(input_t));
	if (input == NULL)
		return ENOMEM;

	input->sess = sess;
	input->ev_ops = ev_ops;
	input->user = arg;

	async_exch_t *exch = async_exchange_begin(sess);

	port_id_t port;
	errno_t rc = async_create_callback_port(exch, INTERFACE_INPUT_CB, 0, 0,
	    input_cb_conn, input, &port);

	async_exchange_end(exch);

	if (rc != EOK)
		goto error;

	*rinput = input;
	return EOK;

error:
	if (input != NULL)
		free(input);

	return rc;
}

void input_close(input_t *input)
{
	/* XXX Synchronize with input_cb_conn */
	free(input);
}

errno_t input_activate(input_t *input)
{
	async_exch_t *exch = async_exchange_begin(input->sess);
	errno_t rc = async_req_0_0(exch, INPUT_ACTIVATE);
	async_exchange_end(exch);

	return rc;
}

static void input_ev_active(input_t *input, ipc_call_t *call)
{
	errno_t rc = input->ev_ops->active(input);
	async_answer_0(call, rc);
}

static void input_ev_deactive(input_t *input, ipc_call_t *call)
{
	errno_t rc = input->ev_ops->deactive(input);
	async_answer_0(call, rc);
}

static void input_ev_key(input_t *input, ipc_call_t *call)
{
	unsigned kbd_id;
	kbd_event_type_t type;
	keycode_t key;
	keymod_t mods;
	char32_t c;
	errno_t rc;

	kbd_id = ipc_get_arg1(call);
	type = ipc_get_arg2(call);
	key = ipc_get_arg3(call);
	mods = ipc_get_arg4(call);
	c = ipc_get_arg5(call);

	rc = input->ev_ops->key(input, kbd_id, type, key, mods, c);
	async_answer_0(call, rc);
}

static void input_ev_move(input_t *input, ipc_call_t *call)
{
	unsigned pos_id;
	int dx;
	int dy;
	errno_t rc;

	pos_id = ipc_get_arg1(call);
	dx = ipc_get_arg2(call);
	dy = ipc_get_arg3(call);

	rc = input->ev_ops->move(input, pos_id, dx, dy);
	async_answer_0(call, rc);
}

static void input_ev_abs_move(input_t *input, ipc_call_t *call)
{
	unsigned pos_id;
	unsigned x;
	unsigned y;
	unsigned max_x;
	unsigned max_y;
	errno_t rc;

	pos_id = ipc_get_arg1(call);
	x = ipc_get_arg2(call);
	y = ipc_get_arg3(call);
	max_x = ipc_get_arg4(call);
	max_y = ipc_get_arg5(call);

	rc = input->ev_ops->abs_move(input, pos_id, x, y, max_x, max_y);
	async_answer_0(call, rc);
}

static void input_ev_button(input_t *input, ipc_call_t *call)
{
	unsigned pos_id;
	int bnum;
	int press;
	errno_t rc;

	pos_id = ipc_get_arg1(call);
	bnum = ipc_get_arg2(call);
	press = ipc_get_arg3(call);

	rc = input->ev_ops->button(input, pos_id, bnum, press);
	async_answer_0(call, rc);
}

static void input_ev_dclick(input_t *input, ipc_call_t *call)
{
	unsigned pos_id;
	int bnum;
	errno_t rc;

	pos_id = ipc_get_arg1(call);
	bnum = ipc_get_arg2(call);

	rc = input->ev_ops->dclick(input, pos_id, bnum);
	async_answer_0(call, rc);
}

static void input_cb_conn(ipc_call_t *icall, void *arg)
{
	input_t *input = (input_t *) arg;

	while (true) {
		ipc_call_t call;
		async_get_call(&call);

		if (!ipc_get_imethod(&call)) {
			async_answer_0(&call, EOK);
			return;
		}

		switch (ipc_get_imethod(&call)) {
		case INPUT_EVENT_ACTIVE:
			input_ev_active(input, &call);
			break;
		case INPUT_EVENT_DEACTIVE:
			input_ev_deactive(input, &call);
			break;
		case INPUT_EVENT_WHEEL:
			input_ev_wheel(input, &call);
			break;
		case INPUT_EVENT_KEY:
			input_ev_key(input, &call);
			break;
		case INPUT_EVENT_MOVE:
			input_ev_move(input, &call);
			break;
		case INPUT_EVENT_ABS_MOVE:
			input_ev_abs_move(input, &call);
			break;
		case INPUT_EVENT_BUTTON:
			input_ev_button(input, &call);
			break;
		case INPUT_EVENT_DCLICK:
			input_ev_dclick(input, &call);
			break;
		default:
			async_answer_0(&call, ENOTSUP);
		}
	}
}

/** @}
 */
