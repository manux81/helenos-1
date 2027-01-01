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

/** @addtogroup xboxpad
 * @{
 */
/**
 * @file Driver of controllers for Xbox 360 and those which pretend to be them
 *
 * They do not describe themselves by USB HID. Cheap controllers do it only if
 * they are switched to this mode, which is often called XInput.
 */

#include <ddf/driver.h>
#include <ddf/log.h>
#include <errno.h>
#include <gamepad_srv.h>
#include <io/log.h>
#include <stdio.h>
#include <stdlib.h>
#include <str.h>
#include <str_error.h>
#include <usb/classes/classes.h>
#include <usb/debug.h>
#include <usb/dev/driver.h>
#include <usb/dev/poll.h>
#include <usb/dev/request.h>

#define NAME "xboxpad"
/** Language of texts in the device */
#define ENGLISH 0x0409

enum {
	/** Numbers of the interface with buttons */
	pad_subclass = 0x5d,
	pad_protocol = 0x01
};

typedef struct {
	usb_device_t *dev;
	ddf_fun_t *fun;
	usb_polling_t polling;
	gamepad_map_t map;
	/** It belongs to the function, programs can use it longer */
	gamepad_srv_t *srv;
} xboxpad_t;

static const usb_endpoint_description_t ep_in = {
	.transfer_type = USB_TRANSFER_INTERRUPT,
	.direction = USB_DIRECTION_IN,
	.interface_class = USB_CLASS_VENDOR_SPECIFIC,
	.interface_subclass = pad_subclass,
	.interface_protocol = pad_protocol,
	.flags = 0
};

static const usb_endpoint_description_t ep_out = {
	.transfer_type = USB_TRANSFER_INTERRUPT,
	.direction = USB_DIRECTION_OUT,
	.interface_class = USB_CLASS_VENDOR_SPECIFIC,
	.interface_subclass = pad_subclass,
	.interface_protocol = pad_protocol,
	.flags = 0
};

static const usb_endpoint_description_t *endpoints[] = {
	&ep_in,
	&ep_out,
	NULL
};

static void handle_call(ddf_fun_t *fun, ipc_call_t *icall)
{
	gamepad_srv_call(ddf_fun_data_get(fun), icall);
}

static ddf_dev_ops_t fun_ops = {
	.default_handler = handle_call
};

/** Send a message to the device. */
static errno_t pad_send(xboxpad_t *pad, const uint8_t *data, size_t size)
{
	usb_endpoint_mapping_t *out = usb_device_get_mapped_ep_desc(pad->dev,
	    &ep_out);

	if (out == NULL || !out->present)
		return ENOTSUP;
	return usb_pipe_write(&out->pipe, data, size);
}

static errno_t pad_rumble(void *arg, unsigned strong, unsigned weak)
{
	const uint8_t message[] = { 0, 8, 0, strong, weak, 0, 0, 0 };

	return pad_send(arg, message, sizeof(message));
}

static bool on_data(usb_device_t *dev, uint8_t *data, size_t size, void *arg)
{
	xboxpad_t *pad = arg;

	gamepad_srv_report(pad->srv, &pad->map, data, size);
	return true;
}

static void on_polling_end(usb_device_t *dev, bool due_to_errors, void *arg)
{
}

static bool on_error(usb_device_t *dev, errno_t rc, void *arg)
{
	usb_log_warning("Device %s: %s", usb_device_get_name(dev),
	    str_error(rc));
	/* It ends when the device is gone */
	return rc != ENOENT && rc != EPARTY;
}

/** Get what the device says about itself. */
static void fill_info(xboxpad_t *pad)
{
	const usb_standard_device_descriptor_t *desc =
	    &usb_device_descriptors(pad->dev)->device;
	gamepad_info_t *info = &pad->srv->info;
	char *name = NULL;

	info->kind = pad->map.kind;
	info->buttons = pad->map.buttons;
	info->vendor = desc->vendor_id;
	info->product = desc->product_id;
	str_cpy(info->name, sizeof(info->name), "Xbox Controller");
	if (desc->str_product != 0 && usb_request_get_string(
	    usb_device_get_default_pipe(pad->dev), desc->str_product, ENGLISH,
	    &name) == EOK && name != NULL && *name != '\0')
		str_cpy(info->name, sizeof(info->name), name);
	free(name);
}

static errno_t device_add(usb_device_t *dev)
{
	/* Turn on the light which says that it is the first player */
	static const uint8_t light[] = { 1, 3, 6 };
	const usb_standard_configuration_descriptor_t *config =
	    usb_device_descriptors(dev)->full_config;
	usb_endpoint_mapping_t *in = usb_device_get_mapped_ep_desc(dev,
	    &ep_in);
	xboxpad_t *pad;
	errno_t rc;

	if (in == NULL || !in->present) {
		usb_log_info("%s is not a controller.",
		    usb_device_get_name(dev));
		return ENOTSUP;
	}
	/* Who has more interfaces was not prepared by anybody yet */
	if (usb_device_get_iface_number(dev) < 0) {
		rc = usb_request_set_configuration(
		    usb_device_get_default_pipe(dev),
		    config->configuration_number);
		if (rc != EOK)
			return rc;
	}
	pad = usb_device_data_alloc(dev, sizeof(xboxpad_t));
	if (pad == NULL)
		return ENOMEM;
	pad->dev = dev;
	gamepad_map_xbox(&pad->map);

	rc = usb_polling_init(&pad->polling);
	if (rc != EOK)
		return rc;
	pad->polling.device = dev;
	pad->polling.ep_mapping = in;
	pad->polling.request_size = in->pipe.desc.max_transfer_size;
	pad->polling.buffer = malloc(pad->polling.request_size);
	pad->polling.on_data = on_data;
	pad->polling.on_polling_end = on_polling_end;
	pad->polling.on_error = on_error;
	pad->polling.arg = pad;
	if (pad->polling.buffer == NULL) {
		rc = ENOMEM;
		goto error;
	}

	pad->fun = usb_device_ddf_fun_create(dev, fun_exposed, "gamepad");
	if (pad->fun == NULL) {
		rc = ENOMEM;
		goto error;
	}
	pad->srv = ddf_fun_data_alloc(pad->fun, sizeof(gamepad_srv_t));
	if (pad->srv == NULL) {
		ddf_fun_destroy(pad->fun);
		rc = ENOMEM;
		goto error;
	}
	gamepad_srv_init(pad->srv);
	pad->srv->rumble = pad_rumble;
	pad->srv->arg = pad;
	fill_info(pad);
	ddf_fun_set_ops(pad->fun, &fun_ops);
	rc = ddf_fun_bind(pad->fun);
	if (rc != EOK) {
		ddf_fun_destroy(pad->fun);
		goto error;
	}
	rc = ddf_fun_add_to_category(pad->fun, GAMEPAD_CATEGORY);
	if (rc == EOK)
		rc = usb_polling_start(&pad->polling);
	if (rc != EOK) {
		(void) ddf_fun_unbind(pad->fun);
		ddf_fun_destroy(pad->fun);
		goto error;
	}
	(void) pad_send(pad, light, sizeof(light));
	usb_log_info("Controller `%s' is ready.", pad->srv->info.name);
	return EOK;
error:
	free(pad->polling.buffer);
	usb_polling_fini(&pad->polling);
	return rc;
}

static errno_t device_gone(usb_device_t *dev)
{
	xboxpad_t *pad = usb_device_data_get(dev);

	(void) usb_polling_join(&pad->polling);
	gamepad_srv_gone(pad->srv);
	if (ddf_fun_unbind(pad->fun) == EOK)
		ddf_fun_destroy(pad->fun);
	free(pad->polling.buffer);
	usb_polling_fini(&pad->polling);
	usb_log_info("The controller was disconnected.");
	return EOK;
}

static const usb_driver_ops_t ops = {
	.device_add = device_add,
	.device_remove = device_gone,
	.device_gone = device_gone
};

static const usb_driver_t driver = {
	.name = NAME,
	.ops = &ops,
	.endpoints = endpoints
};

int main(int argc, char *argv[])
{
	printf(NAME ": HelenOS driver of controllers for Xbox\n");
	log_init(NAME);
	return usb_driver_main(&driver);
}

/** @}
 */
