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

/** @addtogroup lua
 * @{
 */
/**
 * @file Module helenos.audio
 *
 * Each player has a fibril which reads the file and waits for the sound
 * server, so the window is never stopped by it. Functions called from Lua only
 * change what the fibril should do.
 */

#include <byteorder.h>
#include <errno.h>
#include <fibril.h>
#include <fibril_synch.h>
#include <hound/client.h>
#include <lauxlib.h>
#include <loc.h>
#include <lua.h>
#include <math.h>
#include <mem.h>
#include <mp3.h>
#include <pcm/block.h>
#include <pcm/format.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <str.h>
#include <str_error.h>
#include <time.h>
#include <trackmod.h>
#include <types/trackmod.h>
#include "luaaudio.h"

#define PLAYER "helenos.player"

/** Time in the buffer of the server, in frames per second divided by this */
#define AHEAD 4
/** Frames read at once */
#define CHUNK 1024
/** Samples which are remembered for pictures, a power of two */
#define MEMORY 32768
/** Time for which the server is kept after the end, games play again soon */
#define LINGER 2000000
/** Samples for one spectrum */
#define WINDOW 1024
/** Modules are mixed with this rate */
#define MODULE_RATE 44100
/** Places in the picture of a file, and frames looked at for each of them */
#define PEAKS 400
#define PEAK_FRAMES 1024

/** Format of decoded samples */
#ifdef __LE__
#define SAMPLES_HERE PCM_SAMPLE_SINT16_LE
#else
#define SAMPLES_HERE PCM_SAMPLE_SINT16_BE
#endif

typedef struct {
	fibril_mutex_t lock;
	fibril_condvar_t changed;
	char *name;
	pcm_format_t format;

	/** WAV file or NULL */
	FILE *file;
	long data_start;
	/** Length in frames, zero if it is not known */
	uint64_t length;

	/** MP3 file or NULL */
	mp3_t *mp3;
	char title[260];

	/** Tracker module or NULL */
	trackmod_module_t *module;
	trackmod_modplay_t *modplay;

	/** What the program wants */
	bool playing;
	bool closed;
	/** Frame to go to, or -1 */
	int64_t seek;

	/** The next frame to send */
	uint64_t frame;
	/** When and where the playback has started */
	usec_t started;
	uint64_t started_at;
	bool ended;
	errno_t error;

	/** The last samples of all channels together, when somebody wants them */
	float *memory;
	/** Peaks of the whole file, when somebody wants them */
	uint8_t *peaks;
	size_t peaks_ready;
	/** They are being looked for, the player has to exist */
	bool looking;
} player_t;

static usec_t now(void)
{
	struct timespec ts;

	getuptime(&ts);
	return SEC2USEC(ts.tv_sec) + NSEC2USEC(ts.tv_nsec);
}

/** Get the frame which is heard now, the lock is held. */
static uint64_t heard(player_t *p)
{
	uint64_t frame;

	if (!p->playing || p->started == 0)
		return p->started_at;
	frame = p->started_at + (now() - p->started) *
	    p->format.sampling_rate / 1000000;
	return frame > p->frame ? p->frame : frame;
}

/** Free a player, nobody uses it any more. */
static void player_free(player_t *p)
{
	if (p->file != NULL)
		(void) fclose(p->file);
	mp3_close(p->mp3);
	if (p->modplay != NULL)
		trackmod_modplay_destroy(p->modplay);
	if (p->module != NULL)
		trackmod_module_destroy(p->module);
	free(p->peaks);
	free(p->memory);
	free(p->name);
	free(p);
}

/** Find format and data in a WAV file.
 *
 * @return EOK on success, ENOTSUP if it is another kind of file
 */
static errno_t wav_open(player_t *p)
{
	uint8_t head[40];
	bool known = false;

	if (fread(head, 1, 12, p->file) != 12 || memcmp(head, "RIFF", 4) != 0 ||
	    memcmp(head + 8, "WAVE", 4) != 0)
		return ENOTSUP;
	while (fread(head, 1, 8, p->file) == 8) {
		uint32_t size = uint32_t_le2host(*(uint32_t *) &head[4]);
		size_t frame;

		if (memcmp(head, "data", 4) == 0) {
			long end;

			if (!known)
				return ENOTSUP;
			p->data_start = ftell(p->file);
			/* Programs which did not finish leave a wrong size */
			(void) fseek(p->file, 0, SEEK_END);
			end = ftell(p->file);
			if (size > end - p->data_start)
				size = end - p->data_start;
			frame = pcm_format_frame_size(&p->format);
			p->length = size / frame;
			return p->length > 0 ? EOK : ENOTSUP;
		}
		if (memcmp(head, "fmt ", 4) == 0 && size >= 16) {
			static const pcm_sample_format_t formats[] = {
				PCM_SAMPLE_UINT8, PCM_SAMPLE_SINT16_LE,
				PCM_SAMPLE_SINT24_LE, PCM_SAMPLE_SINT32_LE
			};
			size_t part = size < sizeof(head) ? size :
			    sizeof(head);
			unsigned tag, bits;

			if (fread(head, 1, part, p->file) != part)
				return EIO;
			tag = head[0] | head[1] << 8;
			bits = head[14] | head[15] << 8;
			if (tag == 0xfffe && part >= 26)
				tag = head[24] | head[25] << 8;
			p->format.channels = head[2] | head[3] << 8;
			p->format.sampling_rate = uint32_t_le2host(
			    *(uint32_t *) &head[4]);
			if (tag != 1 || bits < 8 || bits > 32 || bits % 8 ||
			    p->format.channels == 0 || p->format.channels > 8 ||
			    p->format.sampling_rate < 1000 ||
			    p->format.sampling_rate > 400000)
				return ENOTSUP;
			p->format.sample_format = formats[bits / 8 - 1];
			known = true;
			size -= part;
		}
		/* The size is always even */
		if (fseek(p->file, size + (size & 1), SEEK_CUR) != 0)
			return EIO;
	}
	return ENOTSUP;
}

/** Open a file which is not WAV as MP3.
 *
 * @return EOK on success, ENOTSUP if it is another kind of file
 */
static errno_t mp3_start(player_t *p)
{
	mp3_info_t info;
	errno_t rc = mp3_open(p->name, &p->mp3);

	if (rc != EOK)
		return rc;
	mp3_info(p->mp3, &info);
	p->format.channels = info.channels;
	p->format.sampling_rate = info.rate;
	p->format.sample_format = SAMPLES_HERE;
	p->length = info.length;
	(void) snprintf(p->title, sizeof(p->title), "%s%s%s", info.artist,
	    info.artist[0] != '\0' && info.title[0] != '\0' ? " - " : "",
	    info.title);
	return EOK;
}

/** Look at places of an MP3 file, its exact length is found too. */
static void find_mp3_peaks(player_t *p)
{
	mp3_t *mp3;

	if (mp3_open(p->name, &mp3) != EOK)
		return;
	if (mp3_scan(mp3, &p->closed) != EOK) {
		mp3_close(mp3);
		return;
	}
	fibril_mutex_lock(&p->lock);
	if (mp3_learn(p->mp3, mp3) == EOK) {
		mp3_info_t info;

		mp3_info(mp3, &info);
		p->length = info.length;
	}
	fibril_mutex_unlock(&p->lock);

	for (size_t i = 0; i < PEAKS && !p->closed; i++) {
		usec_t start = now();

		p->peaks[i] = mp3_peak(mp3, p->length * i / PEAKS) * 255 /
		    32768;
		p->peaks_ready = i + 1;
		/* The sound and the window are more important */
		fibril_usleep(1000 + 3 * (now() - start));
	}
	mp3_close(mp3);
}

/** Look at places of the file, so that a picture of it can be drawn. */
static void find_wav_peaks(player_t *p)
{
	size_t size = pcm_format_frame_size(&p->format);
	uint8_t *data = malloc(PEAK_FRAMES * size);
	float *block = malloc(PEAK_FRAMES * sizeof(float));
	FILE *file = fopen(p->name, "rb");

	for (size_t i = 0; i < PEAKS && data != NULL && block != NULL &&
	    file != NULL && !p->closed; i++) {
		uint64_t from = p->length * i / PEAKS;
		float high = 0;
		size_t got;

		if (fseek(file, p->data_start + from * size, SEEK_SET) != 0)
			break;
		got = fread(data, size, PEAK_FRAMES, file);
		pcm_block_read(block, 1, data, got, &p->format);
		for (size_t j = 0; j < got; j++) {
			float v = fabsf(block[j]);

			if (v > high)
				high = v;
		}
		p->peaks[i] = high * 255;
		p->peaks_ready = i + 1;
		fibril_yield();
	}
	if (file != NULL)
		(void) fclose(file);
	free(block);
	free(data);
}

static errno_t find_peaks(void *arg)
{
	player_t *p = arg;

	if (p->mp3 != NULL)
		find_mp3_peaks(p);
	else
		find_wav_peaks(p);
	fibril_mutex_lock(&p->lock);
	p->looking = false;
	fibril_condvar_broadcast(&p->changed);
	fibril_mutex_unlock(&p->lock);
	return EOK;
}

/** Read the next part.
 *
 * @param p The player
 * @param data Place for CHUNK frames
 * @return Number of frames, zero at the end
 */
static size_t player_read(player_t *p, void *data)
{
	size_t size = pcm_format_frame_size(&p->format);

	if (p->mp3 != NULL)
		return mp3_read(p->mp3, data, CHUNK);
	if (p->file != NULL) {
		size_t frames = CHUNK;

		if (p->frame >= p->length)
			return 0;
		if (frames > p->length - p->frame)
			frames = p->length - p->frame;
		if (fseek(p->file, p->data_start + p->frame * size,
		    SEEK_SET) != 0)
			return 0;
		return fread(data, size, frames, p->file);
	}

	size_t before = p->modplay->ord_idx;

	trackmod_modplay_get_samples(p->modplay, data, CHUNK * size);
	/* A module starts again by itself */
	return p->modplay->ord_idx < before ? 0 : CHUNK;
}

/** Remember samples for pictures. */
static void player_remember(player_t *p, const void *data, size_t frames)
{
	size_t size = pcm_format_frame_size(&p->format);

	for (size_t i = 0; i < frames; i++) {
		float v[2];

		pcm_block_read(v, 2, (const uint8_t *) data + i * size, 1,
		    &p->format);
		p->memory[(p->frame + i) % MEMORY] = (v[0] + v[1]) / 2;
	}
}

/** Is there something to play with? The library would wait for it. */
static bool have_server(void)
{
	service_id_t sid;

	return loc_service_get_id("audio/hound", &sid, 0) == EOK;
}

/** Connect to the sound server.
 *
 * @return Context or NULL if there is no sound
 */
static hound_context_t *player_connect(player_t *p)
{
	char *slash = str_rchr(p->name, '/');
	hound_context_t *hound;

	if (!have_server())
		return NULL;
	hound = hound_context_create_playback(slash != NULL ? slash + 1 :
	    p->name, p->format, pcm_format_frame_size(&p->format) *
	    (p->format.sampling_rate / AHEAD + CHUNK));
	if (hound != NULL && hound_context_connect_target(hound,
	    HOUND_DEFAULT_TARGET) != EOK) {
		hound_context_destroy(hound);
		hound = NULL;
	}
	return hound;
}

/** Play until the player is closed. */
static errno_t player_fibril(void *arg)
{
	player_t *p = arg;
	hound_context_t *hound = NULL;
	void *data = malloc(CHUNK * pcm_format_frame_size(&p->format));

	fibril_mutex_lock(&p->lock);
	while (!p->closed) {
		size_t frames;
		errno_t rc;

		if (p->seek >= 0) {
			p->frame = p->seek;
			if (p->mp3 != NULL)
				(void) mp3_seek(p->mp3, p->frame);
			p->started_at = p->frame;
			p->started = 0;
			p->seek = -1;
		}
		if (!p->playing) {
			/* The device can have a rest, but not between shots */
			if (hound != NULL && p->ended && p->seek < 0 &&
			    fibril_condvar_wait_timeout(&p->changed, &p->lock,
			    LINGER) != ETIMEOUT)
				continue;
			if (hound != NULL) {
				fibril_mutex_unlock(&p->lock);
				hound_context_destroy(hound);
				hound = NULL;
				fibril_mutex_lock(&p->lock);
				continue;
			}
			fibril_condvar_wait(&p->changed, &p->lock);
			continue;
		}
		if (hound == NULL) {
			fibril_mutex_unlock(&p->lock);
			hound = player_connect(p);
			fibril_mutex_lock(&p->lock);
			if (hound == NULL || data == NULL) {
				p->error = have_server() ? EBUSY : ENOENT;
				p->playing = false;
				continue;
			}
		}
		frames = player_read(p, data);
		if (frames == 0) {
			/* Let the rest be heard */
			fibril_condvar_wait_timeout(&p->changed, &p->lock,
			    1000000 / AHEAD);
			if (p->seek < 0 && p->playing) {
				p->playing = false;
				p->ended = true;
				p->started = 0;
				p->started_at = p->frame;
			}
			continue;
		}
		if (p->memory != NULL)
			player_remember(p, data, frames);
		if (p->started == 0) {
			p->started = now();
			p->started_at = p->frame;
		}
		p->frame += frames;
		fibril_mutex_unlock(&p->lock);
		/* This waits while the buffer is full */
		rc = hound_write_main_stream(hound, data, frames *
		    pcm_format_frame_size(&p->format));
		fibril_mutex_lock(&p->lock);
		if (rc != EOK) {
			p->error = rc;
			p->playing = false;
		}
	}
	while (p->looking)
		fibril_condvar_wait(&p->changed, &p->lock);
	fibril_mutex_unlock(&p->lock);

	if (hound != NULL)
		hound_context_destroy(hound);
	free(data);
	player_free(p);
	return EOK;
}

static player_t *check_player(lua_State *L)
{
	player_t **p = luaL_checkudata(L, 1, PLAYER);

	if (*p == NULL)
		luaL_error(L, "the player is closed");
	return *p;
}

/** Is it a tracker module by its name? */
static bool is_module(const char *path)
{
	const char *dot = str_rchr(path, '.');

	return dot != NULL && (str_casecmp(dot, ".xm") == 0 ||
	    str_casecmp(dot, ".mod") == 0);
}

/** Prepare playback of a module from the beginning. */
static errno_t module_start(player_t *p, trackmod_modplay_t **modplay)
{
	errno_t rc = trackmod_modplay_create(p->module, MODULE_RATE, modplay);

	return rc == EOK ? trackmod_modplay_set_channels(*modplay, 2) : rc;
}

/** open(path): player, or nil and an explanation */
static int audio_open(lua_State *L)
{
	const char *path = luaL_checkstring(L, 1);
	player_t **place = lua_newuserdatauv(L, sizeof(player_t *), 0);
	player_t *p = calloc(1, sizeof(player_t));
	errno_t rc = ENOMEM;
	fid_t fid = 0;

	*place = NULL;
	luaL_setmetatable(L, PLAYER);
	if (p == NULL)
		return luaL_error(L, "not enough memory");
	fibril_mutex_initialize(&p->lock);
	fibril_condvar_initialize(&p->changed);
	p->seek = -1;
	p->name = str_dup(path);
	if (p->name != NULL) {
		p->file = fopen(path, "rb");
		rc = p->file == NULL ? ENOENT : wav_open(p);
	}
	if (rc == ENOTSUP) {
		(void) fclose(p->file);
		p->file = NULL;
		/* Samples in modules can look like MP3 by chance */
		rc = is_module(path) ? ENOTSUP : mp3_start(p);
	}
	if (rc == ENOTSUP) {
		rc = trackmod_module_load(p->name, &p->module);
		p->format.channels = 2;
		p->format.sampling_rate = MODULE_RATE;
		p->format.sample_format = SAMPLES_HERE;
		if (rc == EOK)
			rc = module_start(p, &p->modplay);
		if (rc != EOK)
			rc = ENOTSUP;
	}
	if (rc == EOK) {
		fid = fibril_create(player_fibril, p);
		rc = fid != 0 ? EOK : ENOMEM;
	}
	if (rc != EOK) {
		player_free(p);
		lua_pushnil(L);
		lua_pushstring(L, rc == ENOTSUP ?
		    "This kind of file cannot be played" : str_error(rc));
		return 2;
	}
	*place = p;
	fibril_add_ready(fid);
	/* Lua does not know how much is in the old ones */
	(void) lua_gc(L, LUA_GCSTEP, 64);
	return 1;
}

/** play(), from the beginning if it has ended */
static int player_play(lua_State *L)
{
	player_t *p = check_player(L);

	fibril_mutex_lock(&p->lock);
	if (!p->playing) {
		if (p->ended && p->seek < 0)
			p->seek = 0;
		p->error = EOK;
		p->ended = false;
		p->playing = true;
		p->started = 0;
		fibril_condvar_broadcast(&p->changed);
	}
	fibril_mutex_unlock(&p->lock);
	return 0;
}

/** pause() */
static int player_pause(lua_State *L)
{
	player_t *p = check_player(L);

	fibril_mutex_lock(&p->lock);
	if (p->playing) {
		uint64_t frame = heard(p);

		p->playing = false;
		p->started = 0;
		p->started_at = frame;
		/* What was not heard yet is played again, if it is possible */
		if (p->module == NULL && p->seek < 0)
			p->seek = frame;
		fibril_condvar_broadcast(&p->changed);
	}
	fibril_mutex_unlock(&p->lock);
	return 0;
}

/** seek(seconds), modules can only start again */
static int player_seek(lua_State *L)
{
	player_t *p = check_player(L);
	double seconds = luaL_checknumber(L, 2);

	fibril_mutex_lock(&p->lock);
	p->ended = false;
	if (p->module == NULL) {
		double frame = seconds * p->format.sampling_rate;

		p->seek = frame < 0 ? 0 : frame > p->length ?
		    (int64_t) p->length : (int64_t) frame;
	} else if (seconds <= 0) {
		trackmod_modplay_t *modplay;

		if (module_start(p, &modplay) == EOK) {
			trackmod_modplay_destroy(p->modplay);
			p->modplay = modplay;
			p->seek = 0;
		}
	}
	if (p->seek >= 0) {
		p->started = 0;
		p->started_at = p->seek;
	}
	fibril_condvar_broadcast(&p->changed);
	fibril_mutex_unlock(&p->lock);
	return 0;
}

/** state(): { playing, ended, error, position, length, done, rate, channels,
 * module, title }
 *
 * The position and the length are in seconds, done is from 0 to 1. Modules do
 * not know their length.
 */
static int player_state(lua_State *L)
{
	player_t *p = check_player(L);
	uint64_t frame;

	fibril_mutex_lock(&p->lock);
	frame = heard(p);
	lua_createtable(L, 0, 8);
	lua_pushboolean(L, p->playing);
	lua_setfield(L, -2, "playing");
	lua_pushboolean(L, p->ended);
	lua_setfield(L, -2, "ended");
	if (p->error != EOK) {
		lua_pushstring(L, p->error == ENOENT ?
		    "There is no sound card" : p->error == EBUSY ?
		    "The sound card does not answer" : str_error(p->error));
		lua_setfield(L, -2, "error");
	}
	lua_pushnumber(L, (double) frame / p->format.sampling_rate);
	lua_setfield(L, -2, "position");
	if (p->title[0] != '\0') {
		lua_pushstring(L, p->title);
		lua_setfield(L, -2, "title");
	}
	if (p->module == NULL) {
		lua_pushnumber(L, (double) p->length /
		    p->format.sampling_rate);
		lua_setfield(L, -2, "length");
		lua_pushnumber(L, (double) frame / p->length);
	} else {
		lua_pushnumber(L, p->ended ? 1 : (double) p->modplay->ord_idx /
		    p->module->ord_list_len);
	}
	lua_setfield(L, -2, "done");
	lua_pushinteger(L, p->format.sampling_rate);
	lua_setfield(L, -2, "rate");
	lua_pushinteger(L, p->module != NULL ? p->module->channels :
	    p->format.channels);
	lua_setfield(L, -2, "channels");
	lua_pushboolean(L, p->module != NULL);
	lua_setfield(L, -2, "module");
	fibril_mutex_unlock(&p->lock);
	return 1;
}

/** spectrum(count): loudness of tones which are heard, from low to high
 *
 * Numbers are from 0 to 1. Tones are an equal part of an octave apart.
 */
static int player_spectrum(lua_State *L)
{
	player_t *p = check_player(L);
	lua_Integer count = luaL_checkinteger(L, 2);
	float samples[WINDOW];
	uint64_t frame;
	bool playing;
	double rate = p->format.sampling_rate;
	double high = fmin(rate * 0.45, 14000);

	luaL_argcheck(L, count >= 2 && count <= 64, 2, "2 to 64");
	fibril_mutex_lock(&p->lock);
	if (p->memory == NULL)
		p->memory = calloc(MEMORY, sizeof(float));
	playing = p->playing && p->memory != NULL;
	frame = heard(p);
	for (size_t i = 0; i < WINDOW; i++) {
		float v = playing && frame + i >= WINDOW ?
		    p->memory[(frame + i - WINDOW) % MEMORY] : 0;

		samples[i] = v * (0.5f - 0.5f * cosf(2 * M_PI * i / WINDOW));
	}
	fibril_mutex_unlock(&p->lock);

	lua_createtable(L, count, 0);
	for (lua_Integer i = 0; i < count; i++) {
		double tone = 50 * pow(high / 50, (double) i / (count - 1));
		float k = 2 * cosf(2 * M_PI * tone / rate);
		float a = 0, b = 0;
		double level = 0;

		for (size_t j = 0; playing && j < WINDOW; j++) {
			float c = samples[j] + k * a - b;

			b = a;
			a = c;
		}
		if (playing)
			level = sqrt(fabs(a * a + b * b - k * a * b)) * 4 /
			    WINDOW;
		/* 60 dB fit, high tones are always weaker */
		level = level > 0 ? 1 + log10(level * (1 + 3.0 * i / count)) /
		    2.6 : 0;
		lua_pushnumber(L, level < 0 ? 0 : level > 1 ? 1 : level);
		lua_rawseti(L, -2, i + 1);
	}
	return 1;
}

/** peaks(): the highest samples in the whole file from 0 to 1, it grows */
static int player_peaks(lua_State *L)
{
	player_t *p = check_player(L);

	if (p->module == NULL && p->peaks == NULL) {
		fid_t fid = fibril_create(find_peaks, p);

		p->peaks = calloc(PEAKS, 1);
		if (fid != 0 && p->peaks != NULL) {
			p->looking = true;
			fibril_add_ready(fid);
		} else if (fid != 0) {
			fibril_destroy(fid);
		}
	}
	lua_createtable(L, p->peaks_ready, 0);
	for (size_t i = 0; i < p->peaks_ready; i++) {
		lua_pushnumber(L, p->peaks[i] / 255.0);
		lua_rawseti(L, -2, i + 1);
	}
	lua_pushinteger(L, p->module == NULL ? PEAKS : 0);
	return 2;
}

/** close(), it is also done when nobody uses the player */
static int player_close(lua_State *L)
{
	player_t **p = luaL_checkudata(L, 1, PLAYER);

	if (*p != NULL) {
		fibril_mutex_lock(&(*p)->lock);
		(*p)->closed = true;
		fibril_condvar_broadcast(&(*p)->changed);
		fibril_mutex_unlock(&(*p)->lock);
		*p = NULL;
	}
	return 0;
}

static const luaL_Reg methods[] = {
	{ "play", player_play },
	{ "pause", player_pause },
	{ "seek", player_seek },
	{ "state", player_state },
	{ "spectrum", player_spectrum },
	{ "peaks", player_peaks },
	{ "close", player_close },
	{ "__gc", player_close },
	{ NULL, NULL }
};

static const luaL_Reg functions[] = {
	{ "open", audio_open },
	{ NULL, NULL }
};

/** Open module helenos.audio. */
int audio_module_open(lua_State *L)
{
	if (luaL_newmetatable(L, PLAYER)) {
		luaL_setfuncs(L, methods, 0);
		lua_pushvalue(L, -1);
		lua_setfield(L, -2, "__index");
	}
	lua_pop(L, 1);
	luaL_newlib(L, functions);
	return 1;
}

/** @}
 */
