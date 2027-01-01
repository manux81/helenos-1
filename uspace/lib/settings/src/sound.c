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
#include <ctype.h>
#include <deskcfg.h>
#include <errno.h>
#include <hound/protocol.h>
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

/** Do something with the sound server.
 *
 * It is never waited for, a computer without a sound card works without it.
 */
static hound_sess_t *server_connect(void)
{
	service_id_t sid;

	if (loc_service_get_id(HOUND_SERVICE, &sid, 0) != EOK)
		return NULL;
	return loc_service_connect(sid, INTERFACE_HOUND, 0);
}

/** Get volume.
 *
 * Programs which show it ask many times, so the connection is kept.
 *
 * @param program Name from sound_programs(), NULL for everything
 * @param volume Place to store it
 * @return EOK on success, ENOENT if there is no such program or no sound
 */
errno_t sound_get_volume(const char *program, sound_volume_t *volume)
{
	static hound_sess_t *sess;
	errno_t rc;

	if (sess == NULL)
		sess = server_connect();
	if (sess == NULL)
		return ENOENT;
	rc = hound_service_get_volume(sess, program, &volume->percent,
	    &volume->mute, &volume->peak);
	if (rc == EHANGUP) {
		hound_service_disconnect(sess);
		sess = NULL;
	}
	return rc;
}

/** Set volume.
 *
 * @param program Name from sound_programs(), NULL for everything
 * @param percent Volume from 0 to 100
 * @param mute Turn the sound off, the volume is remembered
 * @return EOK on success or an error code
 */
errno_t sound_set_volume(const char *program, unsigned percent, bool mute)
{
	hound_sess_t *sess = server_connect();
	errno_t rc;

	if (sess == NULL)
		return ENOENT;
	rc = hound_service_set_volume(sess, program, percent, mute);
	hound_service_disconnect(sess);
	return rc;
}

/** Get names of programs which play now.
 *
 * @param rnames Place to store new array of strings "number of task:name"
 * @param rcount Place to store their number
 * @return EOK on success or an error code
 */
errno_t sound_programs(char ***rnames, size_t *rcount)
{
	hound_sess_t *sess = server_connect();
	char **names = NULL;
	size_t count = 0;
	size_t found = 0;
	errno_t rc;

	*rnames = NULL;
	*rcount = 0;
	if (sess == NULL)
		return ENOENT;
	rc = hound_service_get_list_all(sess, &names, &count,
	    HOUND_SOURCE_APPS);
	hound_service_disconnect(sess);
	if (rc != EOK)
		return rc;
	for (size_t i = 0; i < count; i++) {
		/* Devices which record are there too */
		if (isdigit(names[i][0]))
			names[found++] = names[i];
		else
			free(names[i]);
	}
	*rnames = names;
	*rcount = found;
	return EOK;
}

static errno_t get_volume(setting_value_t *value)
{
	sound_volume_t volume;
	errno_t rc = sound_get_volume(NULL, &volume);

	value->number = volume.percent;
	return rc;
}

static errno_t set_volume(const setting_value_t *value)
{
	sound_volume_t volume;
	char text[16];
	errno_t rc = sound_get_volume(NULL, &volume);

	/* Who changes the volume wants to hear something */
	if (rc == EOK)
		rc = sound_set_volume(NULL, value->number, false);
	(void) snprintf(text, sizeof(text), "%ld", value->number);
	return rc == EOK ? deskcfg_save_value("sound.volume", text) : rc;
}

static errno_t get_mute(setting_value_t *value)
{
	sound_volume_t volume;
	errno_t rc = sound_get_volume(NULL, &volume);

	value->number = volume.mute;
	return rc;
}

static errno_t set_mute(const setting_value_t *value)
{
	sound_volume_t volume;
	errno_t rc = sound_get_volume(NULL, &volume);

	return rc == EOK ? sound_set_volume(NULL, volume.percent,
	    value->number != 0) : rc;
}

static errno_t get_startup(setting_value_t *value)
{
	char text[16];

	value->number = deskcfg_load_value("sound.startup", text,
	    sizeof(text)) != EOK || str_cmp(text, "false") != 0;
	return EOK;
}

static errno_t set_startup(const setting_value_t *value)
{
	return deskcfg_save_value("sound.startup", value->number != 0 ?
	    "true" : "false");
}

const setting_t settings_sound[] = {
	{
		.key = "sound.volume",
		.name = "Volume",
		.text = "Volume of everything that plays",
		.type = setting_int,
		.min = 0,
		.max = 100,
		.unit = "%",
		.get = get_volume,
		.set = set_volume,
		.restore = true
	},
	{
		.key = "sound.mute",
		.name = "Mute",
		.text = "The volume is remembered",
		.type = setting_bool,
		.get = get_mute,
		.set = set_mute
	},
	{
		.key = "sound.startup",
		.name = "Sound at start",
		.text = "Play a sound when the system has started",
		.type = setting_bool,
		.get = get_startup,
		.set = set_startup
	},
	{ .key = NULL }
};

/** @}
 */
