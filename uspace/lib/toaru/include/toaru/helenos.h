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
extern void toaru_wake(void);
extern void toaru_yield(void);
/** Start a program, does not wait for it. Zero on success. */
extern int toaru_spawn(char * const argv[]);
/** Split command line on spaces and start it (understands double quotes). */
extern int toaru_run(const char * cmd);
/** Drop text to the window of another program, position is relative to
 * window @a wid. Zero on success. */
extern bool toaru_window_pos(uint32_t wid, int * x, int * y);
/** Set menu shown by the panel of the desktop. False if nobody shows it, then
 * it has to be in the window. The number of the selected entry comes in message
 * YUTANI_MSG_WINDOW_MENU. */
extern bool toaru_window_set_menu(uint32_t wid, const char * text);
/** Say how to start this program again when the workspace is restored: its
 * directory and arguments with a null pointer at the end. Without arguments it
 * is not started. Programs which do not call it are started as they were. */
extern void toaru_set_restart(const char * cwd, const char * const * argv);
extern bool toaru_set_appearance(uint32_t appearance);
extern int toaru_drop(uint32_t wid, int x, int y, const char * text);

/* Window list, for panels */
struct toaru_wm_window {
	unsigned long id;
	int focused;
	int minimized;
	char title[64];
};
extern int toaru_wm_open(void);
extern int toaru_wm_changed(void);
extern int toaru_wm_list(struct toaru_wm_window * list, int max);
extern void toaru_wm_activate(unsigned long id);
extern void toaru_wm_close(unsigned long id);
extern void toaru_wm_minimize(unsigned long id);
/** Place windows on the top side by side. */
extern void toaru_wm_arrange(void);
/** Has the key for the prompt been pressed since the last call? */
extern bool toaru_wm_prompt(void);
/** Tell programs started from now if this one shows their menus. */
extern void toaru_wm_show_menus(bool show);
/** Menu of a window (see display_window_set_menu()), new string or NULL */
extern char * toaru_wm_menu(unsigned long id);
extern void toaru_wm_select(unsigned long id, unsigned item);

_End_C_Header
