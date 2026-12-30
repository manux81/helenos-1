#pragma once
/**
 * @file toaru/vector.h
 * @brief Parts of the desktop drawn by libvgfx (HelenOS only).
 *
 * Colors are 0xAARRGGBB and are not multiplied by alpha.
 */
#include <_cheader.h>
#include <stdint.h>
#include <toaru/graphics.h>

_Begin_C_Header

/** Fill rounded rectangle with vertical gradient */
extern void toaru_vec_box(gfx_context_t * ctx, float x, float y, float w, float h, float r, uint32_t top, uint32_t bottom);
/** Draw outline of rounded rectangle */
extern void toaru_vec_outline(gfx_context_t * ctx, float x, float y, float w, float h, float r, float width, uint32_t color);
/** Draw window frame with sides of given size, its inside is not touched */
/** Radius of corners of windows, the display server has the same one */
#define TOARU_FRAME_RADIUS 9

extern void toaru_vec_frame(gfx_context_t * ctx, int top, int side, int active, int maximized);
/** Draw title bar button, see frame.h for its kind */
extern void toaru_vec_button(gfx_context_t * ctx, int kind, float x, float y, int active, int pressed, int maximized);
/** Draw background of a menu with an arrow at the top */
extern void toaru_vec_bubble(gfx_context_t * ctx, float tail);
/** Draw line icon, color 0 is the usual color of the icon. Returns 0 if there is no such icon. */
extern int toaru_vec_has_icon(const char * name);
extern int toaru_vec_icon(gfx_context_t * ctx, const char * name, float x, float y, float size, uint32_t color);
/** Create sprite with line icon, NULL if there is no such icon */
extern sprite_t * toaru_icon_sprite(const char * name, int size);

_End_C_Header
