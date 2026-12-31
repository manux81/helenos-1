/*
 * HelenOS side of the ToaruOS port. This interface uses only basic types,
 * because ToaruOS and HelenOS headers define conflicting names (list_t,
 * gfx_context_t) and cannot be included together.
 */
#ifndef TOARU_HW_H
#define TOARU_HW_H

#include <stdbool.h>
#include <stdint.h>

typedef struct hw_win hw_win_t;

typedef enum {
	hwe_close,
	hwe_focus,
	hwe_unfocus,
	hwe_key,
	hwe_move,
	hwe_press,
	hwe_release,
	hwe_resize,
	hwe_theme,
	hwe_menu,
	/** Steps of the wheel are in btn */
	hwe_wheel,
	hwe_wake,
	hwe_wm
} hw_ev_type_t;

typedef struct {
	hw_ev_type_t type;
	void *arg;
	int x;
	int y;
	int w;
	int h;
	unsigned btn;
	unsigned long pos_id;
	unsigned key;
	unsigned mods;
	uint32_t c;
	bool press;
	uint32_t appearance;
	unsigned item;
} hw_event_t;

enum {
	hwf_topmost = 1,
	hwf_bottom = 2,
	hwf_system = 4,
	hwf_nofocus = 8,
	hwf_avoid = 16,
	hwf_opaque = 32
};

/* Resize directions, may be combined */
enum {
	hwr_top = 1,
	hwr_left = 2,
	hwr_bottom = 4,
	hwr_right = 8
};

extern bool hw_init(int *, int *);
extern bool hw_set_appearance(uint32_t);
extern hw_win_t *hw_create(void *, const char *, int, int, int, int, unsigned);
extern void hw_destroy(hw_win_t *);
extern void hw_flip(hw_win_t *, const uint32_t *, int, int, int, int, int, int,
    int);
extern bool hw_resize(hw_win_t *, int, int, int, int);
extern void hw_move(hw_win_t *, int, int);
extern void hw_get_pos(hw_win_t *, int *, int *);
extern void hw_get_max_rect(hw_win_t *, int *, int *, int *, int *);
extern bool hw_drop(hw_win_t *, int, int, const char *);
extern void hw_start_move(hw_win_t *, int, int, unsigned long);
extern void hw_start_resize(hw_win_t *, unsigned, int, int, unsigned long);
extern void hw_minimize(hw_win_t *);
extern void hw_maximize(hw_win_t *, bool);
extern void hw_set_caption(hw_win_t *, const char *);
extern void hw_set_menu(hw_win_t *, const char *);
extern bool hw_has_menus(void);
extern void hw_set_cursor(hw_win_t *, int);
extern void hw_wake(void);
extern bool hw_event_get(hw_event_t *, int);
extern unsigned hw_map_key(unsigned, uint32_t);
extern unsigned hw_map_mods(unsigned);

#endif
