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

/** @addtogroup libtoaru
 * @{
 */
/**
 * @file The system theme
 */

#include <toaru/theme.h>

static const theme_t dark = {
	.face = 0x0f1926,
	.raised = 0x162334,
	.paper = 0x0b131e,
	.stripe = 0x0f1a28,
	.line = 0x2a394e,
	.border = 0x41536f,
	.border_dim = 0x2a384c,
	.title = 0x132032,
	.title_dim = 0x101a28,
	.panel = 0x0d1622,
	.view = 0x070d15,
	.text = 0xdfe6f0,
	.text_dim = 0x93a1b5,
	.text_off = 0x5d6b80,
	.select = 0x274066,
	.select_text = 0xfffffe,
	.button_top = 0x22334a,
	.button_bottom = 0x1a2839,
	.button_down = 0x111c2a,
	.button_border = 0x3d4f69,
	.thumb = 0x44566f,
	.thumb_held = 0x6b7f9c,
	.good = 0x62d26f,
	.bad = 0xff7b7b,
	.info = 0x72aefc,
	.hover = 0xffffff,
	.accent = 0xf0b95a
};

/* All colors are different, programs in Lua are recognizing them */
static const theme_t light = {
	.face = 0xf1f4f8,
	.raised = 0xfdfdfe,
	.paper = 0xfefefe,
	.stripe = 0xf5f8fb,
	.line = 0xd8dfe8,
	.border = 0xaebaca,
	.border_dim = 0xccd5e0,
	.title = 0xe4eaf2,
	.title_dim = 0xeef1f6,
	.panel = 0xeef2f7,
	.view = 0xc6ceda,
	.text = 0x1b2531,
	.text_dim = 0x586779,
	.text_off = 0x98a5b6,
	.select = 0xc9dcf8,
	.select_text = 0x0e2038,
	.button_top = 0xfcfdfe,
	.button_bottom = 0xecf0f6,
	.button_down = 0xdce4ee,
	.button_border = 0xbdc8d6,
	.thumb = 0xb1bdcc,
	.thumb_held = 0x8897ad,
	.good = 0x1c8f40,
	.bad = 0xc9333b,
	.info = 0x2060cc,
	.hover = 0x203040,
	.accent = 0xb8720a
};

/* Programs without a display have the dark theme */
theme_t theme_current = {
	.face = 0x0f1926,
	.raised = 0x162334,
	.paper = 0x0b131e,
	.stripe = 0x0f1a28,
	.line = 0x2a394e,
	.border = 0x41536f,
	.border_dim = 0x2a384c,
	.title = 0x132032,
	.title_dim = 0x101a28,
	.panel = 0x0d1622,
	.view = 0x070d15,
	.text = 0xdfe6f0,
	.text_dim = 0x93a1b5,
	.text_off = 0x5d6b80,
	.select = 0x274066,
	.select_text = 0xfffffe,
	.button_top = 0x22334a,
	.button_bottom = 0x1a2839,
	.button_down = 0x111c2a,
	.button_border = 0x3d4f69,
	.thumb = 0x44566f,
	.thumb_held = 0x6b7f9c,
	.good = 0x62d26f,
	.bad = 0xff7b7b,
	.info = 0x72aefc,
	.hover = 0xffffff,
	.accent = 0xf0b95a,
	.accent_top = 0xf6cd80,
	.accent_bottom = 0xe0a848,
	.accent_text = 0x1a1206
};

unsigned theme_version;

static uint32_t current;

/** Mix two colors.
 *
 * @param part How much of @a b is in the result, from 0 to 256
 */
uint32_t theme_mix(uint32_t a, uint32_t b, unsigned part)
{
	uint32_t res = 0;

	for (int shift = 0; shift < 24; shift += 8) {
		uint32_t from = a >> shift & 0xff;
		uint32_t to = b >> shift & 0xff;

		res |= ((from * (256 - part) + to * part) >> 8) << shift;
	}
	return res;
}

static unsigned brightness(uint32_t c)
{
	return ((c >> 16 & 0xff) * 77 + (c >> 8 & 0xff) * 150 +
	    (c & 0xff) * 29) >> 8;
}

/** Use another theme in this program.
 *
 * It is called by libraries when the display server announces a change.
 *
 * @param appearance Appearance of the desktop, see THEME_MAKE
 * @return true if something has changed
 */
bool theme_apply(uint32_t appearance)
{
	uint32_t accent = appearance >> 8;

	if (appearance == current)
		return false;
	current = appearance;
	theme_version++;

	theme_current = (appearance & THEME_LIGHT) != 0 ? light : dark;
	if (accent != 0)
		theme_current.accent = accent;
	accent = theme_current.accent;
	theme_current.accent_top = theme_mix(accent, 0xffffff, 64);
	theme_current.accent_bottom = theme_mix(accent, 0x000000, 20);
	theme_current.accent_text = brightness(accent) > 130 ? 0x14100a :
	    0xffffff;
	return true;
}

/** Get appearance of the desktop. */
uint32_t theme_appearance(void)
{
	return current;
}

bool theme_is_light(void)
{
	return (current & THEME_LIGHT) != 0;
}

/** @}
 */
