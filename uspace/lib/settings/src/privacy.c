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
 * @file Access to the computer from outside
 */

#include <deskcfg.h>
#include <errno.h>
#include <stats.h>
#include <stdlib.h>
#include <str.h>
#include <task.h>
#include "../private/settings.h"

#define REMCONS "/srv/hid/remcons"

/** Find the server or end it.
 *
 * @param end End it
 * @param running Place to store if it was running
 */
static errno_t find_remcons(bool end, bool *running)
{
	size_t count;
	stats_task_t *tasks = stats_get_tasks(&count);
	errno_t rc = EOK;

	*running = false;
	if (tasks == NULL)
		return ENOMEM;
	for (size_t i = 0; i < count; i++) {
		if (str_cmp(tasks[i].name, REMCONS) != 0)
			continue;
		*running = true;
		if (end)
			rc = task_kill(tasks[i].task_id);
	}
	free(tasks);
	return rc;
}

static errno_t get_remote_terminal(setting_value_t *value)
{
	bool running;
	errno_t rc = find_remcons(false, &running);

	value->number = running;
	return rc;
}

static errno_t set_remote_terminal(const setting_value_t *value)
{
	bool enable = value->number != 0;
	bool running;
	errno_t rc = find_remcons(!enable, &running);

	if (rc == EOK && enable && !running)
		rc = task_spawnl(NULL, NULL, REMCONS, REMCONS, NULL);
	return rc == EOK ? deskcfg_save_value("privacy.remote_terminal",
	    enable ? "true" : "false") : rc;
}

const setting_t settings_privacy[] = {
	{
		.key = "privacy.remote_terminal",
		.name = "Remote terminal",
		.text = "Anybody in the network can use this computer by telnet, "
		    "without a password",
		.type = setting_bool,
		.sensitive = true,
		.get = get_remote_terminal,
		.set = set_remote_terminal,
		.restore = true
	},
	{ .key = NULL }
};

/** @}
 */
