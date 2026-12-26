#pragma once
/**
 * @file toaru/theme.h
 * @brief Colors of the desktop, shared by libui, ToaruOS libraries and
 * applications which draw their own controls (0xRRGGBB).
 */

/* Windows */
#define THEME_FACE         0x0f1926
#define THEME_RAISED       0x162334
#define THEME_PAPER        0x0b131e
#define THEME_STRIPE       0x0f1a28
#define THEME_LINE         0x2a394e
#define THEME_BORDER       0x41536f
#define THEME_BORDER_DIM   0x2a384c
#define THEME_TITLE        0x132032
#define THEME_TITLE_DIM    0x101a28

/* Text and icons */
#define THEME_TEXT         0xdfe6f0
#define THEME_TEXT_DIM     0x93a1b5
#define THEME_TEXT_OFF     0x5d6b80
#define THEME_SELECT       0x274066
#define THEME_SELECT_TEXT  0xffffff
#define THEME_ACCENT       0xf0b95a

/* Buttons */
#define THEME_BUTTON_TOP     0x22334a
#define THEME_BUTTON_BOTTOM  0x1a2839
#define THEME_BUTTON_DOWN    0x111c2a
#define THEME_BUTTON_BORDER  0x3d4f69

/* Scroll bars */
#define THEME_THUMB        0x44566f
#define THEME_THUMB_HELD   0x6b7f9c

/** Color for functions of ToaruOS and libvgfx */
#define THEME_OPAQUE(c)    (0xff000000u | (c))
