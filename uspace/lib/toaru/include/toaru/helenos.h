#pragma once
/**
 * @file toaru/helenos.h
 * @brief Functions specific to the HelenOS port of the ToaruOS
 *        graphics libraries.
 */
#include <stdbool.h>
#include <_cheader.h>
#include <stddef.h>
#include <stdint.h>

_Begin_C_Header

struct MenuList;

extern int toaru_file_exists(const char * path);
/** Wait for a message at most @a ms milliseconds. Nonzero if there is one. */
extern int toaru_wait(int ms);
extern void toaru_yield(void);
/** Start a program, does not wait for it. Zero on success. */
extern int toaru_spawn(char * const argv[]);
/** Split command line on spaces and start it (understands double quotes). */
extern int toaru_run(const char * cmd);
/** Drop text to the window of another program, position is relative to
 * window @a wid. Zero on success. */
extern bool toaru_window_pos(uint32_t wid, int * x, int * y);
extern bool toaru_set_appearance(uint32_t appearance);
extern int toaru_drop(uint32_t wid, int x, int y, const char * text);

/* Window list, for panels */
struct toaru_wm_window {
	unsigned long id;
	int focused;
	char title[64];
};
extern int toaru_wm_open(void);
extern int toaru_wm_changed(void);
extern int toaru_wm_list(struct toaru_wm_window * list, int max);
extern void toaru_wm_activate(unsigned long id);
extern void toaru_wm_close(unsigned long id);

_End_C_Header
