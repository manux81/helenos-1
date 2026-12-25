#pragma once
/**
 * @file toaru/frame.h
 * @brief ToaruOS window frame for HelenOS applications (used by libui).
 *
 * Uses only basic types, so that it can be included together with HelenOS
 * headers.
 */
#include <_cheader.h>
#include <stdint.h>

_Begin_C_Header

enum {
	toaru_btn_close,
	toaru_btn_maximize,
	toaru_btn_minimize,
	toaru_btn_menu,
	toaru_btn_count
};

struct toaru_frame {
	uint32_t * pixels;
	int width;
	int height;
	int stride; /* Bytes per line */
	const char * title;
	int active;
	int maximized;
	/* Text is centered in the window if it fits between these positions */
	int text_x0;
	int text_x1;
	struct {
		int present;
		int pressed;
		int x; /* Center of the button */
		int y;
	} buttons[toaru_btn_count];
};

/** Nonzero if the theme is installed */
extern int toaru_frame_available(void);
/** Draw 26 pixels of title bar at the top and 4 pixels on other sides. */
extern void toaru_frame_draw(struct toaru_frame * frame);
/** Name of the icon for a window with the given title */
extern const char * toaru_icon_for_title(const char * title);

enum {
	toaru_font_sans,
	toaru_font_mono,
	toaru_font_count
};

struct toaru_glyph {
	int advance;
	/* Position of the image relative to the pen */
	int x;
	int y;
	int width;
	int height;
	/* One byte per pixel, stays valid */
	const uint8_t * coverage;
};

/** Get antialiased TrueType glyph, NULL if there is none */
extern const struct toaru_glyph * toaru_glyph_get(int font, float size, uint32_t codepoint);

_End_C_Header
