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
extern void toaru_vec_frame(gfx_context_t * ctx, int top, int side, int active, int maximized);
/** Draw title bar button, see frame.h for its kind */
extern void toaru_vec_button(gfx_context_t * ctx, int kind, float x, float y, int active, int pressed, int maximized);
/** Draw background of a menu with an arrow at the top */
extern void toaru_vec_bubble(gfx_context_t * ctx, float tail);

_End_C_Header
