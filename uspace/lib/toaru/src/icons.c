/**
 * @file lib/icons.c
 * @brief Line icons drawn by libvgfx (HelenOS only).
 *
 * An icon is a list of paths in a square of 24x24 units. Letters stand for
 * M x y, L x y, C x1 y1 x2 y2 x y (curve), Z (close), O x y r (circle) and
 * R x y w h r (rounded rectangle). Paths before | are filled lightly when
 * the icon is large.
 *
 * Copyright (c) 2026 Manuele Conti
 * This file is released under the same terms as the rest of the library,
 * see LICENSE.toaru.
 */
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <toaru/theme.h>
#include <toaru/vector.h>
#include <vgfx/bitmap.h>
#include <vgfx/context.h>
#include <vgfx/path.h>
#include <vgfx/stroke.h>

#define FX(v) ((vgfx_fix_t)((v) * 65536.0f))

#define FILE_SHAPE "M6 3 L13.5 3 L18.5 8 L18.5 21 L6 21 Z | M13.5 3 L13.5 8 L18.5 8"
#define BOX_SHAPE "M12 3 L20 7.4 L20 16.6 L12 21 L4 16.6 L4 7.4 Z | M4 7.4 L12 12 L20 7.4 M12 12 L12 21"

/* It is replaced by the accent color of the theme */
#define ICON_ACCENT 0x1000000

static const struct {
	const char * name;
	const char * shape;
	uint32_t color; /* Color of a large icon, 0 if the same as of text */
} icons[] = {
	{ "logo", "M12 2.5 L20.2 7.2 L20.2 16.8 L12 21.5 L3.8 16.8 L3.8 7.2 Z | M12 7.5 L15.9 9.7 L15.9 14.3 L12 16.5 L8.1 14.3 L8.1 9.7 Z", ICON_ACCENT },
	{ "folder", "M3 7 C3 5.9 3.6 5.3 4.7 5.3 L9 5.3 L11.3 7.8 L19.3 7.8 C20.4 7.8 21 8.4 21 9.5 L21 17.3 C21 18.4 20.4 19 19.3 19 L4.7 19 C3.6 19 3 18.4 3 17.3 Z |", ICON_ACCENT },
	{ "file", FILE_SHAPE " M9 12.5 L15.5 12.5 M9 16.5 L13.5 16.5", 0 },
	{ "code", "| M8 6.5 L2.5 12 L8 17.5 M16 6.5 L21.5 12 L16 17.5 M13.6 5 L10.4 19", 0 },
	{ "c", FILE_SHAPE " M10.5 12 L8.5 14.5 L10.5 17 M14 12 L16 14.5 L14 17", 0x7fb4f5 },
	{ "h", FILE_SHAPE " M10.5 12 L8.5 14.5 L10.5 17 M14 12 L16 14.5 L14 17", 0xc9a0f0 },
	{ "py", FILE_SHAPE " M10.5 12 L8.5 14.5 L10.5 17 M14 12 L16 14.5 L14 17", 0x7fb4f5 },
	{ "krk", FILE_SHAPE " M10.5 12 L8.5 14.5 L10.5 17 M14 12 L16 14.5 L14 17", 0x7fb4f5 },
	{ "develop", "M13.7 9.2 L5.5 17.4 C4.0 18.9 6.3 21.2 7.8 19.7 L16.0 11.5 M14.0 1.9 L21.1 8.9 C22.8 10.6 22.5 12.9 21.4 14.9 C20.8 13.2 20.0 12.3 17.4 12.9 L10.2 5.7 Z |", 0 },
	{ "sh", FILE_SHAPE " M9 11.5 L11.5 14 L9 16.5 M12.7 17 L15.7 17", 0x6fe08a },
	{ "so", FILE_SHAPE " O12.2 14.5 2.4 M12.2 11 L12.2 12 M12.2 17 L12.2 18 M8.7 14.5 L9.7 14.5 M14.7 14.5 L15.7 14.5", 0 },
	{ "pdf", FILE_SHAPE " M9 12.5 L15.5 12.5 M9 16.5 L13.5 16.5", 0xff8f8f },
	{ "utilities-terminal", "R3 4.5 18 15 2.5 | M7 9.3 L10 12 L7 14.7 M12.3 15 L16.8 15", 0 },
	{ "config", "| G12 12 O12 12 3.1", 0 },
	{ "gears", "| G12 12 O12 12 3.1", 0 },
	{ "calculator", "R5 3 14 18 2.2 | M8.5 7.5 L15.5 7.5 O8.8 12 .5 O12 12 .5 O15.2 12 .5 O8.8 16.5 .5 O12 16.5 .5 O15.2 16.5 .5", 0 },
	{ "system-monitor", "R3 4 18 13 2.2 | M6 11.5 L8.7 11.5 L10.7 7.5 L13.3 14 L15 10.5 L18 10.5 M9 20.5 L15 20.5", 0 },
	{ "drive-harddisk", "R3 6 18 12.5 2.4 | M3 13.5 L21 13.5 M16.3 16 L17.7 16 M6.3 16 L10 16", 0 },
	{ "image", "R3 4.5 18 15 2.4 | O8.3 9.3 1.6 M3.4 17.2 L9 12.6 L12.4 15.4 L15.6 12 L20.6 16.6", 0 },
	{ "wallpaper-picker", "R3 4.5 18 15 2.4 | O8.3 9.3 1.6 M3.4 17.2 L9 12.6 L12.4 15.4 L15.6 12 L20.6 16.6", 0 },
	{ "exit", "| M12 3 L12 11.5 M7.3 6 C1.7 9.6 2 17 7.3 19.4 C10.3 21 13.7 21 16.7 19.4 C22 17 22.3 9.6 16.7 6", 0 },
	{ "star", "M12 2.8 C12.8 8.5 15.5 11.2 21.2 12 C15.5 12.8 12.8 15.5 12 21.2 C11.2 15.5 8.5 12.8 2.8 12 C8.5 11.2 11.2 8.5 12 2.8 Z |", ICON_ACCENT },
	{ "font", "| M4.5 19 L11.5 4.5 L12.5 4.5 L19.5 19 M7.3 13.8 L16.7 13.8", 0 },
	{ "applications-painting", "O8.2 8.2 4.7 R11.5 11.5 9 9 1.8 | M3.5 20.5 L8.2 15.5", 0 },
	{ "applications-generic", "R3.5 4 17 16 2.4 | M3.5 9 L20.5 9 M6.7 6.5 L7.4 6.5 M9.6 6.5 L10.3 6.5", 0 },
	{ "mines", "M7 7 L17 7 C22.5 7 23.5 18 19.8 18 C17.8 18 17 15 15.2 15 L8.8 15 C7 15 6.2 18 4.2 18 C.5 18 1.5 7 7 7 Z | M6.2 11 L9.6 11 M7.9 9.3 L7.9 12.7 O15 12 .4 O17.3 10 .4", 0 },
	{ "julia", "O12 12 9 | M12 3 C17.5 4.5 17.5 11 12 12 C6.5 13 6.5 19.5 12 21 O12 7.7 .7 O12 16.3 .7", 0 },
	{ "mandelbrot", "O12 12 9 | M12 3 C17.5 4.5 17.5 11 12 12 C6.5 13 6.5 19.5 12 21 O12 7.7 .7 O12 16.3 .7", 0 },
	{ "polygons", "M12 3.2 L20.7 9.6 L17.4 19.8 L6.6 19.8 L3.3 9.6 Z |", 0 },
	{ "drawlines", "| M3.5 18 L20.5 6 M4 6 L14.5 20 M10 4 L20.5 17", 0 },
	{ "plasma", "| M3 7 C6 3.5 9 3.5 12 7 C15 10.5 18 10.5 21 7 M3 12 C6 8.5 9 8.5 12 12 C15 15.5 18 15.5 21 12 M3 17 C6 13.5 9 13.5 12 17 C15 20.5 18 20.5 21 17", 0 },
	{ "clock", "O12 12 9 | M12 6.8 L12 12 L15.7 14.2", 0 },
	{ "cd", "O12 12 9 | O12 12 2.4", 0 },
	{ "home", "M5.5 10 L12 4 L18.5 10 L18.5 20 L5.5 20 Z | M3.2 12 L12 4 L20.8 12 M10 20 L10 14.5 L14 14.5 L14 20", ICON_ACCENT },
	{ "help", "O12 12 9 | M9.3 9.5 C9.3 6 14.7 6 14.7 9.5 C14.7 11.7 12 11.6 12 14 M12 16.9 L12 17.1", 0 },
	{ "lock", "R5 10.5 14 10 2 | M8 10.5 L8 7.5 C8 2.5 16 2.5 16 7.5 L16 10.5", 0 },
	{ "package", BOX_SHAPE, 0 }, { "package_a", BOX_SHAPE, 0 },
	{ "package_tar", BOX_SHAPE, 0 }, { "package_targz", BOX_SHAPE, 0 },
	{ "package_zip", BOX_SHAPE, 0 }, { "package-uninstalled", BOX_SHAPE, 0 },
	{ "back", "| M14.8 5.5 L8.3 12 L14.8 18.5", 0 },
	{ "search", "| O10 10 6.6 M15 15 L21 21", 0 },
	{ "download", "| M12 3 L12 15 M7 10 L12 15 L17 10 M4 16 L4 20 L20 20 L20 16", 0 },
	{ "grid", "R4 4 6 6 1 R14 4 6 6 1 R4 14 6 6 1 R14 14 6 6 1 |", 0 },
	{ "rows", "| M4 6 L5 6 M9 6 L20 6 M4 12 L5 12 M9 12 L20 12 M4 18 L5 18 M9 18 L20 18", 0 },
	{ "forward", "| M9.2 5.5 L15.7 12 L9.2 18.5", 0 },
	{ "up", "| M5.5 14.8 L12 8.3 L18.5 14.8", 0 },
	{ "down", "| M5.5 9.2 L12 15.7 L18.5 9.2", 0 },
	{ "menu-tick", "| M9.5 6.5 L15 12 L9.5 17.5", 0 },
	{ "check", "| M4.5 12.5 L9.5 17.5 L19.5 6.5", 0 },
	{ "close", "| M6 6 L18 18 M18 6 L6 18", 0 },
	{ "new", FILE_SHAPE " M12.2 11.5 L12.2 17.5 M9.2 14.5 L15.2 14.5", 0 },
	{ "open", "M3 7 C3 5.9 3.6 5.3 4.7 5.3 L9 5.3 L11.3 7.8 L19.3 7.8 C20.4 7.8 21 8.4 21 9.5 L21 17.3 C21 18.4 20.4 19 19.3 19 L4.7 19 C3.6 19 3 18.4 3 17.3 Z |", ICON_ACCENT },
	{ "save", "M4 4 L16.5 4 L20 7.5 L20 20 L4 20 Z | M8 4 L8 9 L15 9 L15 4 M7.5 20 L7.5 14 L16.5 14 L16.5 20", 0 },
	{ "refresh", "| M20 5 L20 10 L15 10 M19.6 9.6 C17 3.5 8 3 5 8.5 C2 14.5 6.5 20.5 12 20.5 C16 20.5 19 18 20 14.5", 0 },
	{ "ipc", "O5.5 12 2.6 O18 5.5 2.6 O18 18.5 2.6 | M7.9 10.8 L15.6 6.8 M7.9 13.2 L15.6 17.2 M18 8.4 L18 15.6", 0 },
	{ "print", "R3.5 8.5 17 8.5 2 | M7 8.5 L7 3.5 L17 3.5 L17 8.5 M7 13.5 L17 13.5 L17 20.5 L7 20.5 Z M16.8 11 L17.4 11", 0 },
	{ "send", "M3 11 L21 3 L13.5 21 L10.8 13.2 Z | M10.8 13.2 L21 3", 0 },
	{ "stop", "O12 12 9 | R9 9 6 6 1", 0 },
	{ "cart", "M3 4 L5.5 4 L8 15 L18.5 15 L20.5 7 L6.3 7 | O9.5 19 1.4 O17 19 1.4", 0 },
	{ "list", "R4 3.5 16 17 2.2 | M8 8.5 L16 8.5 M8 12 L16 12 M8 15.5 L13 15.5", 0 },
	{ "chart", "| M4 4 L4 20 L20 20 M8 16 L8 12 M12 16 L12 7 M16 16 L16 10", 0 },
	{ "screen", "R3 4 18 12 2 | M9 20 L15 20 M12 16 L12 20", 0 },
	{ "power", "| M12 3.5 L12 11 M7.2 6.6 C3 10 3.4 16.6 8 19.2 C12.6 21.6 18.6 19 19.6 13.8 C20.1 11 19 8.3 16.8 6.6", 0 },
	{ "widgets", "R3.5 3.5 7 9 1.6 R13.5 3.5 7 5 1.6 R3.5 15.5 7 5 1.6 R13.5 11.5 7 9 1.6", 0 },
	{ "sun", "O12 12 4.2 | M12 2.6 L12 4.6 M12 19.4 L12 21.4 M2.6 12 L4.6 12 M19.4 12 L21.4 12 M5.4 5.4 L6.8 6.8 M17.2 17.2 L18.6 18.6 M5.4 18.6 L6.8 17.2 M17.2 6.8 L18.6 5.4", 0xf5b942 },
	{ "moon", "M19.5 14.6 C18.3 15.2 17 15.5 15.6 15.5 C11.4 15.5 8 12.3 8 8.2 C8 6.7 8.4 5.3 9.2 4.1 C5.8 5.2 3.4 8.3 3.4 12 C3.4 16.7 7.2 20.4 12 20.4 C15.4 20.4 18.3 18 19.5 14.6 Z", 0xb9c6ee },
	{ "cloud", "M7 18 C4.4 18 2.8 16.4 2.8 14.2 C2.8 12.2 4.2 10.6 6.2 10.4 C6.8 7.6 9 5.8 11.8 5.8 C14.8 5.8 17 7.8 17.4 10.6 C19.8 10.8 21.2 12.3 21.2 14.3 C21.2 16.5 19.6 18 17.4 18 Z", 0xa9bbd2 },
	{ "rain", "M7 14.8 C4.4 14.8 2.8 13.2 2.8 11.0 C2.8 9.0 4.2 7.4 6.2 7.2 C6.8 4.4 9 2.6 11.8 2.6 C14.8 2.6 17 4.6 17.4 7.4 C19.8 7.6 21.2 9.1 21.2 11.1 C21.2 13.3 19.6 14.8 17.4 14.8 Z | M8 17.8 L7 20.8 M12.2 17.8 L11.2 20.8 M16.4 17.8 L15.4 20.8", 0x6aa9f0 },
	{ "snow", "M7 14.8 C4.4 14.8 2.8 13.2 2.8 11.0 C2.8 9.0 4.2 7.4 6.2 7.2 C6.8 4.4 9 2.6 11.8 2.6 C14.8 2.6 17 4.6 17.4 7.4 C19.8 7.6 21.2 9.1 21.2 11.1 C21.2 13.3 19.6 14.8 17.4 14.8 Z | M8 18 L8 18.2 M12 18 L12 18.2 M16 18 L16 18.2 M10 21 L10 21.2 M14 21 L14 21.2", 0xb6dcf5 },
	{ "storm", "M7 14.8 C4.4 14.8 2.8 13.2 2.8 11.0 C2.8 9.0 4.2 7.4 6.2 7.2 C6.8 4.4 9 2.6 11.8 2.6 C14.8 2.6 17 4.6 17.4 7.4 C19.8 7.6 21.2 9.1 21.2 11.1 C21.2 13.3 19.6 14.8 17.4 14.8 Z | M12.6 16.4 L10 19.4 L13 19.4 L10.8 22", 0xf0c24a },
	{ "fog", "M7 14.8 C4.4 14.8 2.8 13.2 2.8 11.0 C2.8 9.0 4.2 7.4 6.2 7.2 C6.8 4.4 9 2.6 11.8 2.6 C14.8 2.6 17 4.6 17.4 7.4 C19.8 7.6 21.2 9.1 21.2 11.1 C21.2 13.3 19.6 14.8 17.4 14.8 Z | M5 18 L19 18 M7 21 L17 21", 0xa9bbd2 },
	{ "calendar", "R4 5 16 15.5 2.2 | M4 10 L20 10 M8.5 3 L8.5 7 M15.5 3 L15.5 7", 0 },
	{ "heart", "M12 20 C4 14.5 3 11 3 8.7 C3 4 9.5 3 12 7.3 C14.5 3 21 4 21 8.7 C21 11 20 14.5 12 20 Z", 0 },
	{ "bookmark", "M6.5 3.5 L17.5 3.5 L17.5 20.5 L12 16 L6.5 20.5 Z |", 0 },
	{ "network", "O12 12 9 | M3 12 L21 12 M12 3 C7.2 7.5 7.2 16.5 12 21 C16.8 16.5 16.8 7.5 12 3", 0 },
	{ "keyboard", "R2.5 6 19 12 2.2 | M6 10 L6.2 10 M10 10 L10.2 10 M14 10 L14.2 10 M18 10 L18.2 10 M8 14.2 L16 14.2", 0 },
	{ "mouse", "R6.5 3 11 18 5.5 | M12 7 L12 10.5", 0 },
	{ "sound", "M3.5 9.5 L7 9.5 L12 5 L12 19 L7 14.5 L3.5 14.5 Z | M15.2 9 C16.8 10.6 16.8 13.4 15.2 15 M18 6.3 C21.2 9.5 21.2 14.5 18 17.7", 0 },
	{ "mute", "M3.5 9.5 L7 9.5 L12 5 L12 19 L7 14.5 L3.5 14.5 Z | M15.8 9.5 L20.8 14.5 M20.8 9.5 L15.8 14.5", 0 },
	{ "music", "O7 17.5 2.7 O17 15.5 2.7 | M9.7 17.5 L9.7 6.5 L19.7 4.5 L19.7 15.5 M9.7 9.5 L19.7 7.5", 0 },
	{ "play", "M7.5 4.8 L19 12 L7.5 19.2 Z |", ICON_ACCENT },
	{ "pause", "R6.5 5 3.8 14 1 R13.7 5 3.8 14 1 |", ICON_ACCENT },
	{ "gamepad", "M7.5 7 L16.5 7 C20.5 7 22 12 22 15.5 C22 19 18.5 19.5 16.8 17 L15.5 15.2 L8.5 15.2 L7.2 17 C5.5 19.5 2 19 2 15.5 C2 12 3.5 7 7.5 7 Z | M8 9.3 L8 12.7 M6.3 11 L9.7 11 M15.2 11.8 L15.4 11.8 M17.4 10 L17.6 10", 0 },
	{ "person", "O12 8 4 | M4.5 20.5 C4.5 12.5 19.5 12.5 19.5 20.5", 0 },
	{ "shield", "M12 3 L19.5 5.8 L19.5 11.5 C19.5 16 16.5 19.3 12 21 C7.5 19.3 4.5 16 4.5 11.5 L4.5 5.8 Z | M8.8 11.8 L11.2 14.2 L15.4 9.6", 0 },
	{ "info", "O12 12 9 | M12 11 L12 16.8 M12 7.4 L12 7.6", 0 },
	{ "windows", "R3 4 12.5 10 2 | M18 9.5 L19 9.5 C20.3 9.5 21 10.2 21 11.5 L21 18 C21 19.3 20.3 20 19 20 L10.5 20 C9.2 20 8.5 19.3 8.5 18 L8.5 16.7", 0 },
	{ "desktop", "R3 4 18 16 2.2 | M3 8 L21 8 M9 17 L15 17", 0 },
	{ "palette", "M12 3 C6.5 3 3 7 3 12 C3 17 7 21 11.5 21 C14 21 13.6 19.4 13.2 18 C12.7 16 14 15 16 15 L18 15 C20 15 21 13.8 21 11.5 C21 6.5 17 3 12 3 Z | O7.5 11.5 .6 O10.5 7.5 .6 O15.5 7.8 .6", 0 },
};

/** Read a decimal number (always with a dot, whatever the locale is). */
static float number(const char ** s) {
	float v = 0, unit = 0;
	while (**s == ' ') ++*s;
	for (; (**s >= '0' && **s <= '9') || **s == '.'; ++*s) {
		if (**s == '.') {
			unit = 1;
		} else if (unit > 0) {
			unit /= 10;
			v += (**s - '0') * unit;
		} else {
			v = v * 10 + (**s - '0');
		}
	}
	return v;
}

/** Outline of a gear with eight teeth around given point. */
static void gear(vgfx_path_t * p, float x, float y) {
	/* One eighth of the outline, other parts are its rotations */
	static const float part[4][2] = { { -2.1f, -7.2f }, { -1.4f, -9.6f }, { 1.4f, -9.6f }, { 2.1f, -7.2f } };
	float c = 1, s = 0;
	for (int i = 0; i < 8; ++i) {
		for (int j = 0; j < 4; ++j) {
			vgfx_fix_t px = FX(x + part[j][0] * c - part[j][1] * s);
			vgfx_fix_t py = FX(y + part[j][0] * s + part[j][1] * c);
			if (i == 0 && j == 0) (void) vgfx_path_move_to(p, px, py);
			else (void) vgfx_path_line_to(p, px, py);
		}
		const float h = 0.70710678f, n = (c - s) * h;
		s = (c + s) * h;
		c = n;
	}
	(void) vgfx_path_close(p);
}

/** Add shape to path until its end or until the next part. */
static const char * add_shape(vgfx_path_t * p, const char * s) {
	float v[6];
	while (*s && *s != '|') {
		const char op = *s++;
		const int count = op == 'M' || op == 'L' || op == 'G' ? 2 : op == 'O' ? 3 : op == 'R' ? 5 : op == 'C' ? 6 : 0;
		for (int i = 0; i < count; ++i) v[i] = number(&s);
		switch (op) {
			case 'M': (void) vgfx_path_move_to(p, FX(v[0]), FX(v[1])); break;
			case 'L': (void) vgfx_path_line_to(p, FX(v[0]), FX(v[1])); break;
			case 'C': (void) vgfx_path_curve_to(p, FX(v[0]), FX(v[1]), FX(v[2]), FX(v[3]), FX(v[4]), FX(v[5])); break;
			case 'O': (void) vgfx_path_round_rect(p, FX(v[0] - v[2]), FX(v[1] - v[2]), FX(2 * v[2]), FX(2 * v[2]), FX(v[2])); break;
			case 'R': (void) vgfx_path_round_rect(p, FX(v[0]), FX(v[1]), FX(v[2]), FX(v[3]), FX(v[4])); break;
			case 'G': gear(p, v[0], v[1]); break;
			case 'Z': (void) vgfx_path_close(p); break;
		}
	}
	return *s ? s + 1 : s;
}

int toaru_vec_has_icon(const char * name) {
	for (size_t i = 0; i < sizeof(icons) / sizeof(icons[0]); ++i) {
		if (!strcmp(icons[i].name, name)) return 1;
	}
	return 0;
}

int toaru_vec_icon(gfx_context_t * ctx, const char * name, float x, float y, float size, uint32_t color) {
	vgfx_surface_t surface = { (uint32_t *)ctx->backbuffer, ctx->width, ctx->height, ctx->stride / 4 };
	vgfx_context_t * vg;
	vgfx_path_t * path;
	size_t i;

	for (i = 0; i < sizeof(icons) / sizeof(icons[0]); ++i) {
		if (!strcmp(icons[i].name, name)) break;
	}
	if (i == sizeof(icons) / sizeof(icons[0])) return 0;
	if (color == 0) {
		color = THEME_TEXT;
		if (size > 20 && icons[i].color == ICON_ACCENT)
			color = THEME_ACCENT;
		else if (size > 20 && icons[i].color)
			color = theme_mix(icons[i].color, 0, theme_is_light() ? 90 : 0);
		color = THEME_OPAQUE(color);
	}

	if (vgfx_bitmap_context_create(&surface, NULL, &vg) != EOK) return 0;
	if (vgfx_path_create(&path) != EOK) {
		vgfx_context_destroy(vg);
		return 0;
	}

	(void) vgfx_translate(vg, FX(x), FX(y));
	(void) vgfx_scale(vg, FX(size / 24), FX(size / 24));

	const char * rest = add_shape(path, icons[i].shape);
	if (size > 30) {
		vgfx_set_fill_color(vg, (color & 0xffffff) | 0x26000000);
		(void) vgfx_fill(vg, path, vgfx_fill_nonzero);
	}
	(void) add_shape(path, rest);

	/* Lines of small icons are not thinner than a pixel and a bit */
	vgfx_stroke_style_t style;
	vgfx_stroke_style_init(&style);
	style.width = FX(size > 30 ? 1.1f : size > 20 ? 1.45f : 1.9f);
	style.cap = vgfx_cap_round;
	style.join = vgfx_join_round;
	(void) vgfx_set_stroke_style(vg, &style);
	vgfx_set_stroke_color(vg, color);
	(void) vgfx_stroke(vg, path);

	vgfx_path_destroy(path);
	vgfx_context_destroy(vg);
	return 1;
}

sprite_t * toaru_icon_sprite(const char * name, int size) {
	sprite_t * sprite = create_sprite(size, size, ALPHA_EMBEDDED);
	gfx_context_t * ctx = init_graphics_sprite(sprite);
	int found;

	draw_fill(ctx, rgba(0,0,0,0));
	found = toaru_vec_icon(ctx, name, 0, 0, size, 0);
	free(ctx);
	if (!found) {
		sprite_free(sprite);
		return NULL;
	}
	return sprite;
}
