#pragma once
/**
 * @file toaru/theme.h
 * @brief The system theme, shared by libui, ToaruOS libraries, programs in Lua
 * and applications which draw their own controls. Colors are 0xRRGGBB.
 *
 * The user chooses the theme for the whole desktop, the display server tells
 * it to all programs. Libraries change these values and draw windows again,
 * therefore colors must not be copied to static data.
 */
#include <stdbool.h>
#include <stdint.h>

typedef struct {
	/** Windows */
	uint32_t face;
	/** Parts above the window, headers */
	uint32_t raised;
	/** Lists and fields */
	uint32_t paper;
	/** Every other row */
	uint32_t stripe;
	/** Separators */
	uint32_t line;
	/** Border of a window */
	uint32_t border;
	/** Border of an inactive window */
	uint32_t border_dim;
	/** Title bar */
	uint32_t title;
	/** Title bar of an inactive window */
	uint32_t title_dim;
	/** Bottom of panels, menus and the dock */
	uint32_t panel;
	/** Behind pages of documents */
	uint32_t view;
	/** Text and icons */
	uint32_t text;
	/** Less important text */
	uint32_t text_dim;
	/** Disabled text */
	uint32_t text_off;
	/** Selected items */
	uint32_t select;
	/** Text of selected items */
	uint32_t select_text;
	/** Top of buttons */
	uint32_t button_top;
	/** Bottom of buttons */
	uint32_t button_bottom;
	/** Pressed buttons */
	uint32_t button_down;
	/** Border of buttons and fields */
	uint32_t button_border;
	/** Scroll bars */
	uint32_t thumb;
	/** Scroll bar that is being moved */
	uint32_t thumb_held;
	/** Success */
	uint32_t good;
	/** Errors and danger */
	uint32_t bad;
	/** Links and progress */
	uint32_t info;
	/** Mixed with what is under the pointer */
	uint32_t hover;
	/** What should be noticed: active items, focus, marks */
	uint32_t accent;
	/** Top and bottom of the main button */
	uint32_t accent_top;
	uint32_t accent_bottom;
	/** Text and icons on the accent color */
	uint32_t accent_text;
} theme_t;

/** Sizes that are the same in all themes, in pixels */
enum {
	/** Corners of buttons, fields and lists */
	theme_radius = 6,
	theme_radius_small = 4,
	/** Corners of menus, the dock and widgets */
	theme_radius_large = 10,
	/** Space between controls and at sides of windows */
	theme_space = 14,
	theme_space_small = 8,
	/** Height of a button and of a text field */
	theme_button_h = 30,
	theme_field_h = 32,
	/** Sizes of texts */
	theme_font_small = 12,
	theme_font = 14,
	theme_font_title = 20
};

/*
 * Appearance of the desktop is one number, the display server keeps it:
 * light theme, arranging of widgets, and the accent color or zero for the
 * usual one.
 */
#define THEME_LIGHT            0x1u
#define THEME_ARRANGE          0x2u
/** Changes when the desktop has to read its configuration again */
#define THEME_REVISION         0xf0u
#define THEME_REVISION_STEP    0x10u
#define THEME_MAKE(light, rgb) ((light ? THEME_LIGHT : 0u) | \
    ((uint32_t) (rgb) & 0xffffffu) << 8)

/** Current colors */
extern theme_t theme_current;
/** It is different after every change of the theme */
extern unsigned theme_version;

extern bool theme_apply(uint32_t appearance);
extern uint32_t theme_appearance(void);
extern bool theme_is_light(void);
extern uint32_t theme_mix(uint32_t a, uint32_t b, unsigned part);

#define THEME_FACE           (theme_current.face)
#define THEME_RAISED         (theme_current.raised)
#define THEME_PAPER          (theme_current.paper)
#define THEME_STRIPE         (theme_current.stripe)
#define THEME_LINE           (theme_current.line)
#define THEME_BORDER         (theme_current.border)
#define THEME_BORDER_DIM     (theme_current.border_dim)
#define THEME_TITLE          (theme_current.title)
#define THEME_TITLE_DIM      (theme_current.title_dim)
#define THEME_PANEL          (theme_current.panel)
#define THEME_VIEW           (theme_current.view)
#define THEME_TEXT           (theme_current.text)
#define THEME_TEXT_DIM       (theme_current.text_dim)
#define THEME_TEXT_OFF       (theme_current.text_off)
#define THEME_SELECT         (theme_current.select)
#define THEME_SELECT_TEXT    (theme_current.select_text)
#define THEME_BUTTON_TOP     (theme_current.button_top)
#define THEME_BUTTON_BOTTOM  (theme_current.button_bottom)
#define THEME_BUTTON_DOWN    (theme_current.button_down)
#define THEME_BUTTON_BORDER  (theme_current.button_border)
#define THEME_THUMB          (theme_current.thumb)
#define THEME_THUMB_HELD     (theme_current.thumb_held)
#define THEME_GOOD           (theme_current.good)
#define THEME_BAD            (theme_current.bad)
#define THEME_INFO           (theme_current.info)
#define THEME_HOVER          (theme_current.hover)
#define THEME_ACCENT         (theme_current.accent)
#define THEME_ACCENT_TOP     (theme_current.accent_top)
#define THEME_ACCENT_BOTTOM  (theme_current.accent_bottom)
#define THEME_ACCENT_TEXT    (theme_current.accent_text)

/** Color for functions of ToaruOS and libvgfx */
#define THEME_OPAQUE(c)    (0xff000000u | (c))
/** The same with alpha from 0 to 255 */
#define THEME_ALPHA(c, a)  ((uint32_t) (a) << 24 | (c))
