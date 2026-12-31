/*
 * HelenOS side of the ToaruOS port: windows, input events, tasks, files.
 */

/** @addtogroup libtoaru
 * @{
 */
/** @file
 */

#include <adt/list.h>
#include <display.h>
#include <errno.h>
#include <fibril.h>
#include <fibril_synch.h>
#include <gfx/bitmap.h>
#include <gfx/render.h>
#include <io/keycode.h>
#include <mem.h>
#include <stdlib.h>
#include <str.h>
#include <task.h>
#include <time.h>
#include <vfs/vfs.h>
#include <wndmgt.h>
#include <loc.h>
#include <ipc/services.h>
#include <toaru/theme.h>
#include <types/display/wndparams.h>
#include "hw.h"

struct hw_win {
	display_window_t *dwindow;
	gfx_context_t *gc;
	gfx_bitmap_t *bitmap;
	gfx_bitmap_alloc_t alloc;
	int w;
	int h;
	void *arg;
};

typedef struct {
	link_t link;
	hw_event_t ev;
} hw_qent_t;

static display_t *display;
static LIST_INITIALIZE(events);
static FIBRIL_MUTEX_INITIALIZE(ev_lock);
static FIBRIL_CONDVAR_INITIALIZE(ev_cv);
static wndmgt_t *wndmgt;
/** Menus of windows are shown by the panel of the desktop */
static bool menus_shown;

static void event_put(hw_event_t *ev)
{
	hw_qent_t *q = calloc(1, sizeof(hw_qent_t));

	if (q == NULL)
		return;

	q->ev = *ev;
	fibril_mutex_lock(&ev_lock);

	/* Merge consecutive pointer movements */
	if (ev->type == hwe_move && !list_empty(&events)) {
		hw_qent_t *last = list_get_instance(list_last(&events),
		    hw_qent_t, link);
		if (last->ev.type == hwe_move && last->ev.arg == ev->arg) {
			last->ev = *ev;
			fibril_mutex_unlock(&ev_lock);
			free(q);
			return;
		}
	}

	list_append(&q->link, &events);
	fibril_condvar_broadcast(&ev_cv);
	fibril_mutex_unlock(&ev_lock);
}

/** Get event.
 *
 * @param ev Place to store event
 * @param ms Timeout in milliseconds, zero to poll, negative to wait forever
 * @return @c true iff there was an event
 */
bool hw_event_get(hw_event_t *ev, int ms)
{
	hw_qent_t *q;

	fibril_mutex_lock(&ev_lock);
	while (list_empty(&events)) {
		if (ms == 0) {
			fibril_mutex_unlock(&ev_lock);
			/* Let the connection fibril run */
			fibril_yield();
			fibril_mutex_lock(&ev_lock);
			if (list_empty(&events)) {
				fibril_mutex_unlock(&ev_lock);
				return false;
			}
			break;
		}

		if (ms < 0) {
			fibril_condvar_wait(&ev_cv, &ev_lock);
		} else if (fibril_condvar_wait_timeout(&ev_cv, &ev_lock,
		    (usec_t)ms * 1000) == ETIMEOUT) {
			if (!list_empty(&events))
				break;
			fibril_mutex_unlock(&ev_lock);
			return false;
		}
	}

	q = list_get_instance(list_first(&events), hw_qent_t, link);
	list_remove(&q->link);
	fibril_mutex_unlock(&ev_lock);
	*ev = q->ev;
	free(q);
	return true;
}

static void simple_event(void *arg, hw_ev_type_t type)
{
	hw_event_t ev = { .type = type, .arg = ((hw_win_t *)arg)->arg };
	event_put(&ev);
}

static void cb_close(void *arg)
{
	simple_event(arg, hwe_close);
}

static void cb_focus(void *arg, unsigned nfocus)
{
	simple_event(arg, hwe_focus);
}

static void cb_unfocus(void *arg, unsigned nfocus)
{
	if (nfocus == 0)
		simple_event(arg, hwe_unfocus);
}

static void cb_kbd(void *arg, kbd_event_t *event)
{
	hw_event_t ev = {
		.type = hwe_key,
		.arg = ((hw_win_t *)arg)->arg,
		.key = event->key,
		.mods = event->mods,
		.c = event->c,
		.press = event->type == KEY_PRESS
	};
	event_put(&ev);
}

static void cb_pos(void *arg, pos_event_t *event)
{
	hw_event_t ev = {
		.arg = ((hw_win_t *)arg)->arg,
		.x = (int)event->hpos,
		.y = (int)event->vpos,
		.btn = event->btn_num,
		.pos_id = event->pos_id
	};

	switch (event->type) {
	case POS_UPDATE:
		ev.type = hwe_move;
		break;
	case POS_PRESS:
		ev.type = hwe_press;
		break;
	case POS_RELEASE:
		ev.type = hwe_release;
		break;
	default:
		return;
	}

	event_put(&ev);
}

static void cb_wheel(void *arg, gfx_coord2_t *pos, int steps)
{
	hw_event_t ev = {
		.type = hwe_wheel,
		.arg = ((hw_win_t *)arg)->arg,
		.x = pos->x,
		.y = pos->y,
		.btn = steps
	};

	event_put(&ev);
}

static void cb_resize(void *arg, gfx_rect_t *rect)
{
	hw_event_t ev = {
		.type = hwe_resize,
		.arg = ((hw_win_t *)arg)->arg,
		.x = rect->p0.x,
		.y = rect->p0.y,
		.w = rect->p1.x - rect->p0.x,
		.h = rect->p1.y - rect->p0.y
	};
	event_put(&ev);
}

/** The theme is changed when the program takes the event */
static void cb_appearance(void *arg, uint32_t appearance)
{
	hw_event_t ev = {
		.type = hwe_theme,
		.arg = ((hw_win_t *)arg)->arg,
		.appearance = appearance
	};
	event_put(&ev);
}

static void cb_menu(void *arg, unsigned item)
{
	hw_event_t ev = {
		.type = hwe_menu,
		.arg = ((hw_win_t *)arg)->arg,
		.item = item
	};
	event_put(&ev);
}

static display_wnd_cb_t wnd_cb = {
	.close_event = cb_close,
	.focus_event = cb_focus,
	.kbd_event = cb_kbd,
	.pos_event = cb_pos,
	.resize_event = cb_resize,
	.unfocus_event = cb_unfocus,
	.appearance_event = cb_appearance,
	.menu_event = cb_menu,
	.wheel_event = cb_wheel
};

bool hw_init(int *w, int *h)
{
	display_info_t info;

	if (display == NULL && display_open(DISPLAY_DEFAULT, &display) != EOK)
		return false;

	if (display_get_info(display, &info) != EOK)
		return false;

	(void) theme_apply(info.appearance);
	menus_shown = info.menus;
	*w = info.rect.p1.x - info.rect.p0.x;
	*h = info.rect.p1.y - info.rect.p0.y;
	return true;
}

static bool win_bitmap_create(hw_win_t *win, int w, int h)
{
	gfx_bitmap_params_t params;

	gfx_bitmap_params_init(&params);
	params.rect.p1.x = w;
	params.rect.p1.y = h;

	if (gfx_bitmap_create(win->gc, &params, NULL, &win->bitmap) != EOK) {
		win->bitmap = NULL;
		return false;
	}

	if (gfx_bitmap_get_alloc(win->bitmap, &win->alloc) != EOK) {
		gfx_bitmap_destroy(win->bitmap);
		win->bitmap = NULL;
		return false;
	}

	win->w = w;
	win->h = h;
	return true;
}

hw_win_t *hw_create(void *arg, const char *title, int x, int y, int w, int h,
    unsigned flags)
{
	display_wnd_params_t params;
	hw_win_t *win;

	win = calloc(1, sizeof(hw_win_t));
	if (win == NULL)
		return NULL;

	win->arg = arg;

	display_wnd_params_init(&params);
	params.caption = title;
	params.rect.p1.x = w;
	params.rect.p1.y = h;
	params.min_size.x = 80;
	params.min_size.y = 60;
	params.pos.x = x;
	params.pos.y = y;
	params.flags = wndf_setpos;
	if ((flags & hwf_opaque) == 0)
		params.flags |= wndf_alpha;
	if ((flags & hwf_topmost) != 0)
		params.flags |= wndf_topmost;
	if ((flags & hwf_bottom) != 0)
		params.flags |= wndf_bottom;
	if ((flags & hwf_system) != 0)
		params.flags |= wndf_system;
	if ((flags & hwf_nofocus) != 0)
		params.flags |= wndf_nofocus;
	if ((flags & hwf_avoid) != 0)
		params.flags |= wndf_avoid;

	if (display_window_create(display, &params, &wnd_cb, win,
	    &win->dwindow) != EOK) {
		free(win);
		return NULL;
	}

	if (display_window_get_gc(win->dwindow, &win->gc) != EOK ||
	    !win_bitmap_create(win, w, h)) {
		display_window_destroy(win->dwindow);
		free(win);
		return NULL;
	}

	return win;
}

void hw_destroy(hw_win_t *win)
{
	if (win->bitmap != NULL)
		gfx_bitmap_destroy(win->bitmap);
	display_window_destroy(win->dwindow);

	/* Drop events that refer to the window */
	fibril_mutex_lock(&ev_lock);
	list_foreach_safe(events, cur, next) {
		hw_qent_t *q = list_get_instance(cur, hw_qent_t, link);
		if (q->ev.type != hwe_wm && q->ev.arg == win->arg) {
			list_remove(&q->link);
			free(q);
		}
	}
	fibril_mutex_unlock(&ev_lock);
	free(win);
}

/** Blend between two pixels with premultiplied alpha.
 *
 * @param d Pixel below
 * @param s Pixel above
 * @param cov Coverage (0 - 255)
 */
static uint32_t cover(uint32_t d, uint32_t s, unsigned cov)
{
	uint32_t res = 0;

	for (int shift = 0; shift < 32; shift += 8) {
		unsigned v = ((d >> shift) & 0xff) * (255 - cov) +
		    ((s >> shift) & 0xff) * cov + 127;

		res |= (uint32_t) (v / 255) << shift;
	}
	return res;
}

/** Get coverage of a pixel by a circle.
 *
 * @param dx Horizontal distance from the center in half pixels
 * @param dy Vertical distance from the center in half pixels
 * @param r Radius in pixels
 * @return Coverage (0 - 255)
 */
static unsigned circle(int dx, int dy, int r)
{
	int cov;

	if (dx <= 0 || dy <= 0)
		return 255;
	cov = 255 * (4 * r * r - dx * dx - dy * dy) / (8 * r) + 128;
	return cov < 0 ? 0 : cov > 255 ? 255 : cov;
}

/** Make bottom corners of a window round.
 *
 * The program draws a rectangle inside of the frame. Continue the outline and
 * the shadow of the frame there, only in the picture for the display.
 */
static void round_corners(hw_win_t *win, const uint32_t *src, int x, int y,
    int w, int h, int side)
{
	const int r = bmp_frame_radius;
	const int size = side - 1 + r;

	if (win->w <= 2 * size || win->h <= 2 * size)
		return;

	for (int py = win->h - size; py < win->h - side; py++) {
		uint32_t *row = (uint32_t *) ((uint8_t *) win->alloc.pixels +
		    py * win->alloc.pitch);

		if (py < y || py >= y + h)
			continue;
		for (int i = side; i < 2 * size - side; i++) {
			int px = i < size ? i : win->w - 1 - (i - size + side);
			int left = px < win->w - 1 - px ? px : win->w - 1 - px;
			int dx = 2 * (size - left) - 1;
			int dy = 2 * (size - (win->h - 1 - py)) - 1;
			unsigned inner = circle(dx, dy, r - 1);
			unsigned outer = 255;
			unsigned alpha = 0;

			if (px < x || px >= x + w || inner == 255)
				continue;

			/* The bottom border has the outline and then the shadow */
			const uint32_t *edge = src + (size_t) (win->h - side) *
			    win->w + win->w / 2;
			for (int k = side - 1; k > 0; k--) {
				unsigned cov = circle(dx, dy, r + k - 1);
				unsigned a = (edge[k * win->w] >> 24) *
				    (outer - cov) / 255;

				alpha += a * (255 - alpha) / 255;
				outer = cov;
			}
			row[px] = cover(cover((uint32_t) alpha << 24, edge[0],
			    outer), row[px], inner);
		}
	}
}

/** Show a part of a window.
 *
 * @param win Window
 * @param src Picture of the whole window
 * @param x Position of the part
 * @param y Position of the part
 * @param w Width of the part
 * @param h Height of the part
 * @param side Thickness of the frame if the window has round corners or zero
 */
void hw_flip(hw_win_t *win, const uint32_t *src, int sw, int sh, int x, int y,
    int w, int h, int side)
{
	gfx_rect_t rect;

	/*
	 * A program may already draw to its new buffer while the window still
	 * has the old size. All of it is shown when the resize is done.
	 */
	if (win->bitmap == NULL || src == NULL || sw != win->w || sh != win->h)
		return;

	if (x < 0) {
		w += x;
		x = 0;
	}
	if (y < 0) {
		h += y;
		y = 0;
	}
	if (x + w > win->w)
		w = win->w - x;
	if (y + h > win->h)
		h = win->h - y;
	if (w <= 0 || h <= 0)
		return;

	for (int i = y; i < y + h; i++) {
		memcpy((uint8_t *)win->alloc.pixels + i * win->alloc.pitch +
		    x * sizeof(uint32_t), src + i * win->w + x,
		    w * sizeof(uint32_t));
	}

	if (side > 0)
		round_corners(win, src, x, y, w, h, side);

	rect.p0.x = x;
	rect.p0.y = y;
	rect.p1.x = x + w;
	rect.p1.y = y + h;
	(void) gfx_bitmap_render(win->bitmap, &rect, NULL);
	(void) gfx_update(win->gc);
}

/** Resize window, moving its top left corner by @a dx, @a dy. */
bool hw_resize(hw_win_t *win, int dx, int dy, int w, int h)
{
	gfx_coord2_t offs = { dx, dy };
	gfx_rect_t rect = { { 0, 0 }, { w, h } };

	if (display_window_resize(win->dwindow, &offs, &rect) != EOK)
		return false;

	if (win->bitmap != NULL)
		gfx_bitmap_destroy(win->bitmap);
	return win_bitmap_create(win, w, h);
}

void hw_move(hw_win_t *win, int x, int y)
{
	gfx_coord2_t pos = { x, y };
	(void) display_window_move(win->dwindow, &pos);
}

void hw_get_pos(hw_win_t *win, int *x, int *y)
{
	gfx_coord2_t pos = { 0, 0 };
	if (display_window_get_pos(win->dwindow, &pos) == EOK) {
		*x = pos.x;
		*y = pos.y;
	}
}

void hw_get_max_rect(hw_win_t *win, int *x, int *y, int *w, int *h)
{
	gfx_rect_t rect;
	if (display_window_get_max_rect(win->dwindow, &rect) == EOK) {
		*x = rect.p0.x;
		*y = rect.p0.y;
		*w = rect.p1.x - rect.p0.x;
		*h = rect.p1.y - rect.p0.y;
	}
}

/** Change the theme of the whole desktop. */
bool hw_set_appearance(uint32_t appearance)
{
	return display != NULL &&
	    display_set_appearance(display, appearance) == EOK;
}

/** Drop text to the window of another program. */
bool hw_drop(hw_win_t *win, int x, int y, const char *text)
{
	gfx_coord2_t pos = { x, y };
	return display_window_drop(win->dwindow, &pos, text) == EOK;
}

void hw_start_move(hw_win_t *win, int x, int y, unsigned long pos_id)
{
	gfx_coord2_t pos = { x, y };
	(void) display_window_move_req(win->dwindow, &pos, pos_id);
}

void hw_start_resize(hw_win_t *win, unsigned dir, int x, int y,
    unsigned long pos_id)
{
	gfx_coord2_t pos = { x, y };
	(void) display_window_resize_req(win->dwindow,
	    (display_wnd_rsztype_t)dir, &pos, pos_id);
}

void hw_minimize(hw_win_t *win)
{
	(void) display_window_minimize(win->dwindow);
}

void hw_maximize(hw_win_t *win, bool maximize)
{
	if (maximize)
		(void) display_window_maximize(win->dwindow);
	else
		(void) display_window_unmaximize(win->dwindow);
}

void hw_set_caption(hw_win_t *win, const char *caption)
{
	(void) display_window_set_caption(win->dwindow, caption);
}

/** End waiting for an event. */
void hw_wake(void)
{
	hw_event_t ev = { .type = hwe_wake };

	event_put(&ev);
}

void hw_set_menu(hw_win_t *win, const char *text)
{
	(void) display_window_set_menu(win->dwindow, text);
}

bool hw_has_menus(void)
{
	return menus_shown;
}

void hw_set_cursor(hw_win_t *win, int cursor)
{
	static const display_stock_cursor_t map[] = {
		dcurs_arrow, dcurs_arrow, dcurs_arrow, dcurs_size_ud,
		dcurs_size_lr, dcurs_size_uldr, dcurs_size_urdl, dcurs_arrow,
		dcurs_ibeam
	};

	if (cursor < 0 || cursor >= (int)(sizeof(map) / sizeof(map[0])))
		cursor = 0;
	(void) display_window_set_cursor(win->dwindow, map[cursor]);
}

/** Convert to ToaruOS key code, see toaru/kbd.h */
unsigned hw_map_key(unsigned key, uint32_t c)
{
	switch (key) {
	case KC_ENTER:
	case KC_NENTER:
		return '\n';
	case KC_BACKSPACE:
		return 8;
	case KC_TAB:
		return '\t';
	case KC_ESCAPE:
		return 27;
	case KC_UP:
		return 257;
	case KC_DOWN:
		return 258;
	case KC_RIGHT:
		return 259;
	case KC_LEFT:
		return 260;
	case KC_LCTRL:
		return 1001;
	case KC_LSHIFT:
		return 1002;
	case KC_LALT:
		return 1003;
	case KC_LGUI:
		return 1004;
	case KC_RCTRL:
		return 1011;
	case KC_RSHIFT:
		return 1012;
	case KC_RALT:
		return 1013;
	case KC_RGUI:
		return 1014;
	case KC_PAGE_DOWN:
		return 2013;
	case KC_PAGE_UP:
		return 2014;
	case KC_HOME:
		return 2015;
	case KC_END:
		return 2016;
	case KC_DELETE:
		return 2017;
	case KC_INSERT:
		return 2018;
	default:
		break;
	}

	if (key >= KC_F1 && key <= KC_F12)
		return 2001 + key - KC_F1;
	if (c > 0 && c < 256)
		return c;

	/* Letters do not generate characters while Ctrl or Alt is held */
	static const struct {
		unsigned key;
		char c;
	} letters[] = {
		{ KC_A, 'a' }, { KC_B, 'b' }, { KC_C, 'c' }, { KC_D, 'd' },
		{ KC_E, 'e' }, { KC_F, 'f' }, { KC_G, 'g' }, { KC_H, 'h' },
		{ KC_I, 'i' }, { KC_J, 'j' }, { KC_K, 'k' }, { KC_L, 'l' },
		{ KC_M, 'm' }, { KC_N, 'n' }, { KC_O, 'o' }, { KC_P, 'p' },
		{ KC_Q, 'q' }, { KC_R, 'r' }, { KC_S, 's' }, { KC_T, 't' },
		{ KC_U, 'u' }, { KC_V, 'v' }, { KC_W, 'w' }, { KC_X, 'x' },
		{ KC_Y, 'y' }, { KC_Z, 'z' }
	};
	for (size_t i = 0; i < sizeof(letters) / sizeof(letters[0]); i++) {
		if (letters[i].key == key)
			return letters[i].c;
	}

	return 0;
}

/** Convert to ToaruOS key modifiers, see toaru/kbd.h */
unsigned hw_map_mods(unsigned mods)
{
	unsigned r = 0;

	if ((mods & KM_LCTRL) != 0)
		r |= 0x01;
	if ((mods & KM_LSHIFT) != 0)
		r |= 0x02;
	if ((mods & KM_LALT) != 0)
		r |= 0x04;
	if ((mods & KM_RCTRL) != 0)
		r |= 0x10;
	if ((mods & KM_RSHIFT) != 0)
		r |= 0x20;
	if ((mods & KM_RALT) != 0)
		r |= 0x40;
	if ((mods & KM_LGUI) != 0)
		r |= 0x08;
	if ((mods & KM_RGUI) != 0)
		r |= 0x80;
	return r;
}

/*
 * Window list
 */

struct toaru_wm_window {
	unsigned long id;
	int focused;
	int minimized;
	char title[64];
};

extern int toaru_wm_open(void);
extern int toaru_wm_changed(void);
extern int toaru_wm_list(struct toaru_wm_window *, int);
extern void toaru_wm_activate(unsigned long);
extern void toaru_wm_close(unsigned long);
extern void toaru_wm_minimize(unsigned long);
extern void toaru_wm_arrange(void);
extern bool toaru_wm_prompt(void);
extern void toaru_wm_show_menus(bool);
extern char *toaru_wm_menu(unsigned long);
extern void toaru_wm_select(unsigned long, unsigned);

static bool wm_changed;
static bool wm_prompt;

static void wm_event(void *arg, sysarg_t id)
{
	hw_event_t ev = { .type = hwe_wm };

	wm_changed = true;
	event_put(&ev);
}

static void wm_prompt_event(void *arg)
{
	hw_event_t ev = { .type = hwe_wm };

	wm_prompt = true;
	event_put(&ev);
}

static wndmgt_cb_t wm_cb = {
	.window_added = wm_event,
	.window_removed = wm_event,
	.window_changed = wm_event,
	.prompt = wm_prompt_event
};

int toaru_wm_open(void)
{
	return wndmgt_open(NULL, &wm_cb, NULL, &wndmgt) == EOK ? 0 : -1;
}

int toaru_wm_changed(void)
{
	bool r = wm_changed;

	wm_changed = false;
	return r;
}

bool toaru_wm_prompt(void)
{
	bool r = wm_prompt;

	wm_prompt = false;
	return r;
}

void toaru_wm_arrange(void)
{
	if (wndmgt != NULL)
		(void) wndmgt_arrange_windows(wndmgt);
}

/** Copy title of a window.
 *
 * Name of the program follows the name of its document. It is needed to know
 * what the window is, so the document is shortened if there is no space.
 */
static void copy_title(char *title, size_t size, const char *caption)
{
	const char *name = NULL;
	const char *next = caption;
	size_t length;

	while ((next = str_str(next, " - ")) != NULL)
		name = next++;

	if (str_size(caption) < size || name == NULL ||
	    str_size(name) >= size - 4) {
		str_cpy(title, size, caption);
		return;
	}
	length = str_size(name);
	str_cpy(title, size - length, caption);
	str_append(title, size, name);
}

int toaru_wm_list(struct toaru_wm_window *list, int max)
{
	wndmgt_window_list_t *wl;
	wndmgt_window_info_t *info;
	int n = 0;

	if (wndmgt == NULL || wndmgt_get_window_list(wndmgt, &wl) != EOK)
		return 0;

	for (size_t i = 0; i < wl->nwindows && n < max; i++) {
		if (wndmgt_get_window_info(wndmgt, wl->windows[i], &info) !=
		    EOK)
			continue;
		if ((info->flags & (wndf_popup | wndf_system)) == 0) {
			list[n].id = wl->windows[i];
			list[n].focused = info->nfocus != 0;
			list[n].minimized = (info->flags &
			    wndf_minimized) != 0;
			copy_title(list[n].title, sizeof(list[n].title),
			    info->caption);
			n++;
		}
		wndmgt_free_window_info(info);
	}

	wndmgt_free_window_list(wl);
	return n;
}

void toaru_wm_activate(unsigned long id)
{
	if (wndmgt != NULL)
		(void) wndmgt_activate_window(wndmgt, 0, id);
}

void toaru_wm_close(unsigned long id)
{
	if (wndmgt != NULL)
		(void) wndmgt_close_window(wndmgt, id);
}

void toaru_wm_minimize(unsigned long id)
{
	if (wndmgt != NULL)
		(void) wndmgt_minimize_window(wndmgt, id);
}

/** Tell programs started from now if this one shows their menus. */
void toaru_wm_show_menus(bool show)
{
	if (wndmgt != NULL && wndmgt_show_menus(wndmgt, show) == EOK)
		menus_shown = show;
}

/** Get menu of a window, new string or @c NULL */
char *toaru_wm_menu(unsigned long id)
{
	char *text;

	if (wndmgt == NULL || wndmgt_get_window_menu(wndmgt, id, &text) != EOK)
		return NULL;
	return text;
}

void toaru_wm_select(unsigned long id, unsigned item)
{
	if (wndmgt != NULL)
		(void) wndmgt_select_menu(wndmgt, id, item);
}

/*
 * Tasks, files and time
 */

extern void toaru_yield(void);
extern int toaru_spawn(char *const *);
extern int toaru_chdir(const char *);
extern char *toaru_getcwd(char *, size_t);
extern int toaru_fstat(const char *, unsigned long *, bool *);
extern void toaru_time(long *, long *);
extern void *toaru_localtime(const time_t *);

void toaru_yield(void)
{
	fibril_yield();
}

int toaru_spawn(char *const *argv)
{
	task_id_t id;

	return task_spawnv(&id, NULL, argv[0], (const char *const *)argv) ==
	    EOK ? 0 : -1;
}

int toaru_chdir(const char *path)
{
	return vfs_cwd_set(path) == EOK ? 0 : -1;
}

char *toaru_getcwd(char *buf, size_t size)
{
	return vfs_cwd_get(buf, size) == EOK ? buf : NULL;
}

int toaru_fstat(const char *path, unsigned long *size, bool *is_dir)
{
	vfs_stat_t st;

	if (vfs_stat_path(path, &st) != EOK)
		return -1;

	*size = st.size;
	*is_dir = st.is_directory;
	return 0;
}

void toaru_time(long *sec, long *usec)
{
	struct timespec ts;

	getrealtime(&ts);
	*sec = ts.tv_sec;
	*usec = ts.tv_nsec / 1000;
}

void *toaru_localtime(const time_t *t)
{
	static struct tm tm;

	if (time_local2tm(*t, &tm) != EOK)
		memset(&tm, 0, sizeof(tm));
	return &tm;
}

/** @}
 */
