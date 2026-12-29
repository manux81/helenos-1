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
 * @file Volume of sound devices, their drivers keep it
 */

#include <async.h>
#include <audio_mixer_iface.h>
#include <deskcfg.h>
#include <errno.h>
#include <loc.h>
#include <stdio.h>
#include <stdlib.h>
#include <str.h>
#include "../private/settings.h"

/** Get names of devices which can play.
 *
 * @param rnames Place to store new array of strings
 * @param rcount Place to store their number
 * @return EOK on success or an error code
 */
errno_t sound_devices(char ***rnames, size_t *rcount)
{
	category_id_t category;
	service_id_t *services;
	char **names;
	size_t count;
	size_t found = 0;
	errno_t rc;

	*rnames = NULL;
	*rcount = 0;
	/* The category does not exist until there is a device */
	if (loc_category_get_id("audio-pcm", &category, 0) != EOK)
		return EOK;
	rc = loc_category_get_svcs(category, &services, &count);
	if (rc != EOK)
		return rc;
	names = calloc(count + 1, sizeof(char *));
	if (names == NULL) {
		free(services);
		return ENOMEM;
	}
	for (size_t i = 0; i < count; i++) {
		if (loc_service_get_name(services[i], &names[found]) == EOK)
			found++;
	}
	free(services);
	*rnames = names;
	*rcount = found;
	return EOK;
}

/** Connect to the mixer, its name is that of the device but the last part. */
static async_sess_t *mixer_connect(const char *device)
{
	char name[160];
	service_id_t sid;
	char *slash;

	str_cpy(name, sizeof(name), device);
	slash = str_rchr(name, '\\');
	if (slash == NULL)
		return NULL;
	slash[1] = '\0';
	str_append(name, sizeof(name), "control");
	if (loc_service_get_id(name, &sid, 0) != EOK)
		return NULL;
	return loc_service_connect(sid, INTERFACE_DDF, 0);
}

/** Get everything whose volume can be changed.
 *
 * @param rlevels Place to store new array
 * @param rcount Place to store its size, it can be zero
 * @return EOK on success or an error code
 */
errno_t sound_levels(sound_level_t **rlevels, size_t *rcount)
{
	sound_level_t *levels = NULL;
	size_t count = 0;
	size_t devices;
	char **names;
	errno_t rc;

	rc = sound_devices(&names, &devices);
	if (rc != EOK)
		return rc;
	for (size_t i = 0; i < devices; i++) {
		async_sess_t *sess = mixer_connect(names[i]);
		async_exch_t *exch;
		sound_level_t *grown;
		char *mixer = NULL;
		unsigned items = 0;

		if (sess == NULL) {
			free(names[i]);
			continue;
		}
		exch = async_exchange_begin(sess);
		if (audio_mixer_get_info(exch, &mixer, &items) != EOK)
			items = 0;
		free(mixer);
		grown = realloc(levels, (count + items + 1) *
		    sizeof(sound_level_t));
		if (grown != NULL)
			levels = grown;
		for (unsigned j = 0; grown != NULL && j < items; j++) {
			sound_level_t *level = &levels[count];
			unsigned steps = 0;
			char *name = NULL;

			if (audio_mixer_get_item_info(exch, j, &name,
			    &steps) != EOK)
				continue;
			if (steps > 1 && audio_mixer_get_item_level(exch, j,
			    &level->level) == EOK) {
				str_cpy(level->device, sizeof(level->device),
				    names[i]);
				str_cpy(level->name, sizeof(level->name), name);
				level->item = j;
				level->max = steps - 1;
				count++;
			}
			free(name);
		}
		async_exchange_end(exch);
		(void) async_hangup(sess);
		free(names[i]);
	}
	free(names);
	*rlevels = levels;
	*rcount = count;
	return EOK;
}

/** Change one volume.
 *
 * @param device Name of the device from sound_levels()
 * @param item Number of the item
 * @param level New level
 * @return EOK on success or an error code
 */
errno_t sound_set_level(const char *device, unsigned item, unsigned level)
{
	async_sess_t *sess = mixer_connect(device);
	async_exch_t *exch;
	errno_t rc;

	if (sess == NULL)
		return ENOENT;
	exch = async_exchange_begin(sess);
	rc = audio_mixer_set_item_level(exch, item, level);
	async_exchange_end(exch);
	(void) async_hangup(sess);
	return rc;
}

/** Get or set levels of all items for the whole volume. */
static errno_t whole_volume(long *percent, bool set)
{
	sound_level_t *levels;
	size_t count;
	size_t found = 0;
	size_t mains = 0;
	errno_t rc = sound_levels(&levels, &count);

	if (rc != EOK)
		return rc;
	for (size_t i = 0; i < count; i++) {
		if (str_str(levels[i].name, "Master") != NULL ||
		    str_str(levels[i].name, "master") != NULL)
			mains++;
	}
	rc = ENOENT;
	for (size_t i = 0; i < count; i++) {
		bool is_main = str_str(levels[i].name, "Master") != NULL ||
		    str_str(levels[i].name, "master") != NULL;

		/* The first item is the best guess if none has that name */
		if (mains > 0 ? !is_main : i > 0)
			continue;
		if (set) {
			rc = sound_set_level(levels[i].device, levels[i].item,
			    (*percent * levels[i].max + 50) / 100);
			if (rc != EOK)
				break;
		} else if (found++ == 0) {
			*percent = (levels[i].level * 100 + levels[i].max / 2) /
			    levels[i].max;
			rc = EOK;
		}
	}
	free(levels);
	return rc;
}

static errno_t get_volume(setting_value_t *value)
{
	return whole_volume(&value->number, false);
}

static errno_t set_volume(const setting_value_t *value)
{
	long percent = value->number;
	char text[16];
	errno_t rc = whole_volume(&percent, true);

	if (rc != EOK)
		return rc;
	(void) snprintf(text, sizeof(text), "%ld", percent);
	return deskcfg_save_value("sound.volume", text);
}

const setting_t settings_sound[] = {
	{
		.key = "sound.volume",
		.name = "Volume",
		.text = "Main volume of all sound devices",
		.type = setting_int,
		.min = 0,
		.max = 100,
		.unit = "%",
		.get = get_volume,
		.set = set_volume,
		.restore = true
	},
	{ .key = NULL }
};

/** @}
 */
