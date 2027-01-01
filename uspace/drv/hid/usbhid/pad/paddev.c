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

/** @addtogroup drvusbhid
 * @{
 */
/** @file Gamepads and joysticks
 */

#include <ddf/driver.h>
#include <errno.h>
#include <gamepad_srv.h>
#include <stdlib.h>
#include <str.h>
#include <str_error.h>
#include <usb/debug.h>
#include <usb/dev/request.h>
#include <usb/hid/request.h>
#include "paddev.h"

/** Language of texts in the device */
#define ENGLISH 0x0409

/** It belongs to the function, programs can use it longer than the device */
typedef struct {
	ddf_fun_t *fun;
	gamepad_map_t map;
	gamepad_srv_t srv;
} usb_pad_t;

static void handle_call(ddf_fun_t *fun, ipc_call_t *icall)
{
	usb_pad_t *pad = ddf_fun_data_get(fun);

	gamepad_srv_call(&pad->srv, icall);
}

static ddf_dev_ops_t ops = {
	.default_handler = handle_call
};

/** Get what the device says about itself. */
static void fill_info(usb_pad_t *pad, usb_device_t *dev)
{
	const usb_standard_device_descriptor_t *desc =
	    &usb_device_descriptors(dev)->device;
	gamepad_info_t *info = &pad->srv.info;
	char *name = NULL;

	info->kind = pad->map.kind;
	info->buttons = pad->map.buttons;
	info->vendor = desc->vendor_id;
	info->product = desc->product_id;
	str_cpy(info->name, sizeof(info->name), "Gamepad");
	if (desc->str_product != 0 && usb_request_get_string(
	    usb_device_get_default_pipe(dev), desc->str_product, ENGLISH,
	    &name) == EOK && name != NULL && *name != '\0')
		str_cpy(info->name, sizeof(info->name), name);
	free(name);
}

/** Ask a controller of PlayStation 3 to send reports.
 *
 * It is quiet until somebody has read these. Those which only pretend to be it
 * can refuse, they send reports always.
 */
static void wake_ps3(usb_device_t *dev)
{
	static const struct {
		uint8_t number;
		uint16_t size;
	} reports[] = { { 0xf2, 17 }, { 0xf5, 8 } };
	uint8_t data[17];

	for (size_t i = 0; i < 2; i++) {
		const usb_device_request_setup_packet_t setup = {
			/* From an interface to the computer */
			.request_type = 0xa1,
			.request = USB_HIDREQ_GET_REPORT,
			.value = uint16_host2usb(
			    USB_HID_REPORT_TYPE_FEATURE << 8 |
			    reports[i].number),
			.index = uint16_host2usb(
			    usb_device_get_iface_number(dev)),
			.length = uint16_host2usb(reports[i].size)
		};
		size_t size;
		errno_t rc = usb_pipe_control_read(
		    usb_device_get_default_pipe(dev), &setup, sizeof(setup),
		    data, reports[i].size, &size);

		if (rc != EOK)
			usb_log_debug("Report %x: %s", reports[i].number,
			    str_error(rc));
	}
}

/** Prepare a gamepad. */
errno_t usb_pad_init(usb_hid_dev_t *hid_dev, void **data)
{
	usb_device_t *dev = hid_dev->usb_dev;
	const usb_standard_device_descriptor_t *desc =
	    &usb_device_descriptors(dev)->device;
	gamepad_map_t map;
	usb_pad_t *pad;
	ddf_fun_t *fun;
	errno_t rc;

	rc = gamepad_map_hid(&map, hid_dev->report_desc,
	    hid_dev->report_desc_size, desc->vendor_id, desc->product_id);
	if (rc != EOK)
		return rc;
	fun = usb_device_ddf_fun_create(dev, fun_exposed, "gamepad");
	if (fun == NULL)
		return ENOMEM;
	pad = ddf_fun_data_alloc(fun, sizeof(usb_pad_t));
	if (pad == NULL) {
		ddf_fun_destroy(fun);
		return ENOMEM;
	}
	pad->fun = fun;
	pad->map = map;
	gamepad_srv_init(&pad->srv);
	fill_info(pad, dev);
	if (map.kind == gamepad_ps3)
		wake_ps3(dev);
	ddf_fun_set_ops(pad->fun, &ops);
	rc = ddf_fun_bind(pad->fun);
	if (rc == EOK) {
		rc = ddf_fun_add_to_category(pad->fun, GAMEPAD_CATEGORY);
		if (rc != EOK)
			(void) ddf_fun_unbind(pad->fun);
	}
	if (rc != EOK) {
		ddf_fun_destroy(pad->fun);
		return rc;
	}
	usb_log_info("Gamepad `%s' (%04x:%04x) is ready.", pad->srv.info.name,
	    desc->vendor_id, desc->product_id);
	*data = pad;
	return EOK;
}

/** Forget a gamepad. */
void usb_pad_deinit(usb_hid_dev_t *hid_dev, void *data)
{
	usb_pad_t *pad = data;

	if (pad == NULL)
		return;
	gamepad_srv_gone(&pad->srv);
	if (ddf_fun_unbind(pad->fun) == EOK)
		ddf_fun_destroy(pad->fun);
}

/** Use a new report.
 *
 * @return True, reports are wanted until the device is disconnected
 */
bool usb_pad_polling_callback(usb_hid_dev_t *hid_dev, void *data)
{
	usb_pad_t *pad = data;

	if (pad != NULL)
		gamepad_srv_report(&pad->srv, &pad->map, hid_dev->input_report,
		    hid_dev->input_report_size);
	return true;
}

/** @}
 */
