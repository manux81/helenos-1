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

/** @addtogroup libsettings
 * @{
 */
/**
 * @file Network
 *
 * Addresses and routes are lists, use inetcfg for them. The network server saves
 * them by itself.
 */

#include <deskcfg.h>
#include <errno.h>
#include <inet/addr.h>
#include <inet/dnsr.h>
#include <stdlib.h>
#include <str.h>
#include "../private/settings.h"

static errno_t get_dns(setting_value_t *value)
{
	inet_addr_t addr;
	char *text;
	errno_t rc = dnsr_get_srvaddr(&addr);

	if (rc != EOK || inet_addr_is_any(&addr))
		return rc;
	rc = inet_addr_format(&addr, &text);
	if (rc == EOK) {
		str_cpy(value->text, sizeof(value->text), text);
		free(text);
	}
	return rc;
}

static errno_t set_dns(const setting_value_t *value)
{
	inet_addr_t addr;
	errno_t rc;

	/* The address from DHCP is used again after the next start */
	if (value->text[0] == '\0')
		return deskcfg_save_value("network.dns", NULL);
	rc = inet_addr_parse(value->text, &addr, NULL);
	if (rc == EOK)
		rc = dnsr_set_srvaddr(&addr);
	return rc == EOK ? deskcfg_save_value("network.dns", value->text) : rc;
}

const setting_t settings_network[] = {
	{
		.key = "network.dns",
		.name = "DNS server",
		.text = "Leave it empty to use the one from the network after the "
		    "next start",
		.type = setting_text,
		.sensitive = true,
		.get = get_dns,
		.set = set_dns,
		.restore = true
	},
	{ .key = NULL }
};

/** @}
 */
