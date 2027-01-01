/**
 * @file yserver.c
 * @brief Yutani protocol on top of the HelenOS display server.
 *
 * On ToaruOS the client library talks to the Yutani compositor. Here each
 * application contains this small stand-in for the compositor: it accepts
 * the same messages and turns them into calls to the HelenOS display
 * server, and it turns HelenOS input events into Yutani messages. Window
 * management and composition are done by the HelenOS display server.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <toaru/helenos.h>
#include <toaru/theme.h>
#include <toaru/yutani.h>
#include <toaru/yutani-internal.h>
#include "hw.h"
#include "yserver.h"

struct swin {
	struct swin * next;
	yutani_wid_t wid;
	int w, h;
	int x, y;
	unsigned zflags;
	uint32_t * buf;
	uint32_t * oldbuf;
	uint32_t bufid;
	char title[128];
	hw_win_t * hw;
	int pend_dx, pend_dy;
	int maximized;
	int tiled;
	int nx, ny, nw, nh; /* Rectangle before tiling */
	int cursor;
	char * menu; /* Menu shown by the desktop */
	int frame; /* Thickness of a frame with round corners */
};

struct qmsg {
	struct qmsg * next;
	yutani_msg_t * msg;
};

static struct swin * wins = NULL;
static struct qmsg * q_head = NULL;
static struct qmsg * q_tail = NULL;
static int next_wid = 1;
static uint32_t next_buf = 1;
static int scr_w, scr_h;

/* Pointer state */
static struct swin * hover = NULL;
static struct swin * grab = NULL;
static int moved, cx, cy, ox, oy;
static int buttons;
static unsigned long last_pos_id;

static void post(yutani_msg_t * msg) {
	/* Replace a pending pointer movement instead of queueing another */
	if (q_tail && msg->type == YUTANI_MSG_WINDOW_MOUSE_EVENT && q_tail->msg->type == msg->type) {
		struct yutani_msg_window_mouse_event * n = (void*)msg->data;
		struct yutani_msg_window_mouse_event * o = (void*)q_tail->msg->data;
		if (n->wid == o->wid && n->command == o->command && n->buttons == o->buttons &&
			!(n->buttons & (YUTANI_MOUSE_SCROLL_UP | YUTANI_MOUSE_SCROLL_DOWN)) &&
			(n->command == YUTANI_MOUSE_EVENT_MOVE || n->command == YUTANI_MOUSE_EVENT_DRAG)) {
			o->new_x = n->new_x;
			o->new_y = n->new_y;
			return;
		}
	}
	struct qmsg * q = malloc(sizeof(struct qmsg));
	q->next = NULL;
	q->msg = malloc(msg->size);
	memcpy(q->msg, msg, msg->size);
	if (q_tail) q_tail->next = q; else q_head = q;
	q_tail = q;
}

static struct swin * find(yutani_wid_t wid) {
	for (struct swin * w = wins; w; w = w->next) {
		if (w->wid == wid) return w;
	}
	return NULL;
}

static void sync_pos(struct swin * w);

/** Get position of a window, the user could have moved it */
bool toaru_window_pos(uint32_t wid, int * x, int * y) {
	struct swin * w = find(wid);
	if (!w || !w->hw) return false;
	sync_pos(w);
	*x = w->x;
	*y = w->y;
	return true;
}

/** Change the theme of the whole desktop, see THEME_MAKE() */
bool toaru_set_appearance(uint32_t appearance) {
	return hw_set_appearance(appearance);
}

bool toaru_window_set_menu(uint32_t wid, const char * text) {
	struct swin * w = find(wid);
	if (!w || !hw_has_menus()) return false;
	if (w->menu && !strcmp(w->menu, text)) return true;
	free(w->menu);
	w->menu = strdup(text);
	if (w->hw) hw_set_menu(w->hw, text);
	return true;
}

int toaru_drop(uint32_t wid, int x, int y, const char * text) {
	struct swin * w = find(wid);
	return w && w->hw && hw_drop(w->hw, x, y, text) ? 0 : -1;
}

static void post_mouse(struct swin * w, int x, int y, int px, int py, int command, unsigned mods) {
	yutani_msg_buildx_window_mouse_event_alloc(m);
	yutani_msg_buildx_window_mouse_event(m, w->wid, x, y, px, py, buttons, command, mods);
	post(m);
}

static void sync_pos(struct swin * w) {
	int x = w->x, y = w->y;
	hw_get_pos(w->hw, &x, &y);
	if (x != w->x || y != w->y) {
		w->x = x;
		w->y = y;
		yutani_msg_buildx_window_move_alloc(m);
		yutani_msg_buildx_window_move(m, w->wid, x, y);
		post(m);
	}
}

static void offer(struct swin * w, int width, int height) {
	yutani_msg_buildx_window_resize_alloc(m);
	yutani_msg_buildx_window_resize(m, YUTANI_MSG_RESIZE_OFFER, w->wid, width, height, 0,
		(w->maximized || w->tiled) ? YUTANI_RESIZE_TILED : 0);
	post(m);
}

static void post_close(struct swin * w) {
	yutani_msg_buildx_window_close_alloc(m);
	yutani_msg_buildx_window_close(m, w->wid);
	post(m);
}

/** Turn HelenOS event into Yutani messages. */
static void translate(hw_event_t * ev) {
	struct swin * w = ev->arg;

	switch (ev->type) {
		case hwe_wake:
			break;
		case hwe_wm:
		{
			yutani_msg_buildx_notify_alloc(m);
			yutani_msg_buildx_notify(m);
			post(m);
			break;
		}
		case hwe_close:
			post_close(w);
			break;
		case hwe_focus:
		case hwe_unfocus:
		{
			yutani_msg_buildx_window_focus_change_alloc(m);
			yutani_msg_buildx_window_focus_change(m, w->wid, ev->type == hwe_focus);
			post(m);
			break;
		}
		case hwe_key:
		{
			key_event_t ke;
			key_event_state_t ks;
			memset(&ke, 0, sizeof(ke));
			memset(&ks, 0, sizeof(ks));
			ke.keycode = hw_map_key(ev->key, ev->c);
			if (!ke.keycode) break;
			ke.modifiers = hw_map_mods(ev->mods);
			ke.action = ev->press ? KEY_ACTION_DOWN : KEY_ACTION_UP;
			ke.key = (ev->press && ke.keycode < 256) ? ke.keycode : 0;
			yutani_msg_buildx_key_event_alloc(m);
			yutani_msg_buildx_key_event(m, w->wid, &ke, &ks);
			post(m);
			break;
		}
		case hwe_wheel:
		{
			int held = buttons;
			int turn = (int) ev->btn;
			int steps = abs(turn);

			for (int i = 0; i < steps && i < 8; i++) {
				buttons = held | (turn > 0 ?
				    YUTANI_MOUSE_SCROLL_UP :
				    YUTANI_MOUSE_SCROLL_DOWN);
				post_mouse(w, ev->x, ev->y, -1, -1,
				    YUTANI_MOUSE_EVENT_MOVE, 0);
			}
			buttons = held;
			break;
		}
		case hwe_press:
			last_pos_id = ev->pos_id;
			sync_pos(w);
			if (ev->btn == 1) {
				buttons |= YUTANI_MOUSE_BUTTON_LEFT;
				grab = w;
				moved = 0;
				cx = ox = ev->x;
				cy = oy = ev->y;
				post_mouse(w, cx, cy, -1, -1, YUTANI_MOUSE_EVENT_DOWN, 0);
			} else if (ev->btn == 2) {
				buttons |= YUTANI_MOUSE_BUTTON_RIGHT;
				post_mouse(w, ev->x, ev->y, -1, -1, YUTANI_MOUSE_EVENT_MOVE, 0);
			}
			break;
		case hwe_release:
			if (ev->btn == 1 && (buttons & YUTANI_MOUSE_BUTTON_LEFT)) {
				if (grab && w != grab) break;
				buttons &= ~YUTANI_MOUSE_BUTTON_LEFT;
				if (grab) {
					struct swin * g = grab;
					grab = NULL;
					if (moved) {
						post_mouse(g, ev->x, ev->y, ox, oy, YUTANI_MOUSE_EVENT_RAISE, 0);
					} else {
						post_mouse(g, ev->x, ev->y, -1, -1, YUTANI_MOUSE_EVENT_CLICK, 0);
					}
				}
			} else if (ev->btn == 2) {
				buttons &= ~YUTANI_MOUSE_BUTTON_RIGHT;
			}
			break;
		case hwe_move:
		{
			int inside = ev->x >= 0 && ev->y >= 0 && ev->x < w->w && ev->y < w->h;

			if (grab) {
				if (w != grab) break;
				if (ev->x != cx || ev->y != cy) {
					int px = cx, py = cy;
					cx = ev->x;
					cy = ev->y;
					moved = 1;
					post_mouse(w, cx, cy, px, py, YUTANI_MOUSE_EVENT_DRAG, 0);
				}
				break;
			}

			if (!inside) {
				if (hover == w) {
					hover = NULL;
					post_mouse(w, ev->x, ev->y, -1, -1, YUTANI_MOUSE_EVENT_LEAVE, 0);
				}
				break;
			}
			if (hover != w) {
				if (hover) post_mouse(hover, -1, -1, -1, -1, YUTANI_MOUSE_EVENT_LEAVE, 0);
				hover = w;
				post_mouse(w, ev->x, ev->y, -1, -1, YUTANI_MOUSE_EVENT_ENTER, 0);
			}
			post_mouse(w, ev->x, ev->y, -1, -1, YUTANI_MOUSE_EVENT_MOVE, 0);
			break;
		}
		case hwe_theme:
			/* Libraries draw with new colors from now, the window is drawn after it gets the message */
			theme_apply(ev->appearance);
			offer(w, w->w, w->h);
			break;
		case hwe_menu:
		{
			char buf[sizeof(yutani_msg_t) + sizeof(struct yutani_msg_window_menu)];
			yutani_msg_t * m = (void *)buf;
			struct yutani_msg_window_menu * wm = (void *)m->data;
			m->magic = YUTANI_MSG__MAGIC;
			m->type = YUTANI_MSG_WINDOW_MENU;
			m->size = sizeof(buf);
			wm->wid = w->wid;
			wm->item = ev->item;
			post(m);
			break;
		}
		case hwe_resize:
			w->pend_dx = ev->x;
			w->pend_dy = ev->y;
			offer(w, ev->w, ev->h);
			break;
	}
}

static void move_window(struct swin * w, int x, int y);

static void show(struct swin * w) {
	w->hw = hw_create(w, w->title, w->x, w->y, w->w, w->h, w->zflags);
	if (!w->hw) {
		fprintf(stderr, "toaru: cannot create window\n");
		return;
	}
	if (w->menu) hw_set_menu(w->hw, w->menu);
	if (!w->zflags) {
		/* Do not cover windows by a panel or a dock */
		int x = 0, y = 0, width = 0, height = 0;
		hw_get_max_rect(w->hw, &x, &y, &width, &height);
		if (width > 0 && (w->x < x || w->y < y))
			move_window(w, w->x < x ? x : w->x, w->y < y ? y : w->y);
	}
	yutani_msg_buildx_window_move_alloc(m);
	yutani_msg_buildx_window_move(m, w->wid, w->x, w->y);
	post(m);
}

static void flip_window(struct swin * w, int x, int y, int width, int height) {
	if (!w->hw) {
		show(w);
		if (!w->hw) return;
		x = y = 0;
		width = w->w;
		height = w->h;
	}
	hw_flip(w->hw, w->buf, w->w, w->h, x, y, width, height, w->frame);
}

void yserver_set_frame(yutani_wid_t wid, int side) {
	struct swin * w = find(wid);
	if (w) w->frame = side;
}

static void move_window(struct swin * w, int x, int y) {
	w->x = x;
	w->y = y;
	if (w->hw) hw_move(w->hw, x, y);
}

static void set_rect(struct swin * w, int x, int y, int width, int height) {
	int px = w->x, py = w->y;
	hw_get_pos(w->hw, &px, &py);
	w->pend_dx = x - px;
	w->pend_dy = y - py;
	offer(w, width, height);
}

static void tile_window(struct swin * w, struct yutani_msg_window_tile * t) {
	int x = 0, y = 0, width = scr_w, height = scr_h;
	if (!w->hw || !t->columns || !t->rows) return;
	hw_get_max_rect(w->hw, &x, &y, &width, &height);
	w->tiled = 1;
	set_rect(w, x + (int)(width * t->column / t->columns), y + (int)(height * t->row / t->rows),
		width / t->columns, height / t->rows);
}

FILE * yserver_connect(void) {
	static int dummy;
	if (!hw_init(&scr_w, &scr_h)) return NULL;
	return (FILE *)&dummy; /* Never dereferenced */
}

/** Process message from the client library. */
int yserver_send(yutani_msg_t * msg) {
	struct swin * w;

	switch (msg->type) {
		case YUTANI_MSG_HELLO:
		{
			yutani_msg_buildx_welcome_alloc(m);
			yutani_msg_buildx_welcome(m, scr_w, scr_h);
			post(m);
			break;
		}
		case YUTANI_MSG_WINDOW_NEW_FLAGS:
		{
			struct yutani_msg_window_new_flags * n = (void*)msg->data;
			w = calloc(1, sizeof(struct swin));
			w->wid = next_wid++;
			w->w = n->width;
			w->h = n->height;
			w->bufid = next_buf++;
			w->buf = calloc(w->w * w->h, 4);
			strcpy(w->title, "ToaruOS");
			w->next = wins;
			wins = w;
			yutani_msg_buildx_window_init_alloc(m);
			yutani_msg_buildx_window_init(m, w->wid, w->w, w->h, w->bufid);
			post(m);
			break;
		}
		case YUTANI_MSG_FLIP:
			w = find(((struct yutani_msg_flip*)msg->data)->wid);
			if (w) flip_window(w, 0, 0, w->w, w->h);
			break;
		case YUTANI_MSG_FLIP_REGION:
		{
			struct yutani_msg_flip_region * r = (void*)msg->data;
			w = find(r->wid);
			if (w) flip_window(w, r->x, r->y, r->width, r->height);
			break;
		}
		case YUTANI_MSG_WINDOW_MOVE:
		{
			struct yutani_msg_window_move * wm = (void*)msg->data;
			w = find(wm->wid);
			if (w) move_window(w, wm->x, wm->y);
			break;
		}
		case YUTANI_MSG_WINDOW_MOVE_RELATIVE:
		{
			struct yutani_msg_window_move_relative * wm = (void*)msg->data;
			struct swin * base = find(wm->wid_base);
			w = find(wm->wid_to_move);
			if (!w || !base) break;
			int bx = base->x, by = base->y;
			if (base->hw) hw_get_pos(base->hw, &bx, &by);
			move_window(w, bx + wm->x, by + wm->y);
			break;
		}
		case YUTANI_MSG_WINDOW_CLOSE:
		{
			w = find(((struct yutani_msg_window_close*)msg->data)->wid);
			if (!w) break;
			struct swin ** p = &wins;
			while (*p != w) p = &(*p)->next;
			*p = w->next;
			if (hover == w) hover = NULL;
			if (grab == w) { grab = NULL; buttons = 0; }
			if (w->hw) hw_destroy(w->hw);
			free(w->menu);
			free(w->oldbuf);
			free(w->buf);
			free(w);
			break;
		}
		case YUTANI_MSG_WINDOW_STACK:
		{
			struct yutani_msg_window_stack * ws = (void*)msg->data;
			w = find(ws->wid);
			if (!w) break;
			if (ws->z == YUTANI_ZORDER_BOTTOM) {
				w->zflags = hwf_bottom | hwf_system | hwf_opaque;
			} else if (ws->z == YUTANI_ZORDER_DESKTOP) {
				w->zflags = hwf_bottom | hwf_system;
			} else if (ws->z == YUTANI_ZORDER_TOP) {
				w->zflags = hwf_topmost | hwf_system | hwf_nofocus | hwf_avoid;
			} else {
				w->zflags = hwf_topmost | hwf_system;
			}
			break;
		}
		case YUTANI_MSG_RESIZE_REQUEST:
		case YUTANI_MSG_RESIZE_OFFER:
		{
			struct yutani_msg_window_resize * r = (void*)msg->data;
			w = find(r->wid);
			if (w) offer(w, r->width, r->height);
			break;
		}
		case YUTANI_MSG_RESIZE_ACCEPT:
		{
			struct yutani_msg_window_resize * r = (void*)msg->data;
			w = find(r->wid);
			if (!w) break;
			free(w->oldbuf);
			w->oldbuf = w->buf;
			w->w = r->width;
			w->h = r->height;
			w->buf = calloc(w->w * w->h, 4);
			w->bufid = next_buf++;
			yutani_msg_buildx_window_resize_alloc(m);
			yutani_msg_buildx_window_resize(m, YUTANI_MSG_RESIZE_BUFID, w->wid, w->w, w->h, w->bufid, 0);
			post(m);
			break;
		}
		case YUTANI_MSG_RESIZE_DONE:
			w = find(((struct yutani_msg_window_resize*)msg->data)->wid);
			if (!w) break;
			free(w->oldbuf);
			w->oldbuf = NULL;
			if (w->hw) {
				hw_resize(w->hw, w->pend_dx, w->pend_dy, w->w, w->h);
				hw_flip(w->hw, w->buf, w->w, w->h, 0, 0, w->w, w->h, w->frame);
				sync_pos(w);
			}
			w->pend_dx = w->pend_dy = 0;
			break;
		case YUTANI_MSG_WINDOW_ADVERTISE:
		{
			struct yutani_msg_window_advertise * a = (void*)msg->data;
			w = find(a->wid);
			if (!w || !a->size) break;
			char title[128];
			snprintf(title, sizeof(title), "%s", a->strings);
			if (strcmp(title, w->title)) {
				strcpy(w->title, title);
				if (w->hw) hw_set_caption(w->hw, title);
			}
			break;
		}
		case YUTANI_MSG_WINDOW_DRAG_START:
			w = find(((struct yutani_msg_window_drag_start*)msg->data)->wid);
			if (!w || !w->hw || w->maximized || w->tiled) break;
			hw_start_move(w->hw, ox, oy, last_pos_id);
			grab = NULL;
			buttons = 0;
			break;
		case YUTANI_MSG_WINDOW_RESIZE_START:
		{
			static const unsigned dirs[] = {
				[SCALE_AUTO] = hwr_bottom | hwr_right,
				[SCALE_UP] = hwr_top, [SCALE_DOWN] = hwr_bottom,
				[SCALE_LEFT] = hwr_left, [SCALE_RIGHT] = hwr_right,
				[SCALE_UP_LEFT] = hwr_top | hwr_left, [SCALE_UP_RIGHT] = hwr_top | hwr_right,
				[SCALE_DOWN_LEFT] = hwr_bottom | hwr_left, [SCALE_DOWN_RIGHT] = hwr_bottom | hwr_right,
			};
			struct yutani_msg_window_resize_start * r = (void*)msg->data;
			w = find(r->wid);
			if (!w || !w->hw || w->maximized || r->direction >= SCALE_NONE) break;
			hw_start_resize(w->hw, dirs[r->direction], ox, oy, last_pos_id);
			grab = NULL;
			buttons = 0;
			break;
		}
		case YUTANI_MSG_WINDOW_TILE:
		{
			struct yutani_msg_window_tile * t = (void*)msg->data;
			w = find(t->wid);
			if (w && !w->maximized) {
				if (w->hw && !w->tiled) {
					hw_get_pos(w->hw, &w->nx, &w->ny);
					w->nw = w->w;
					w->nh = w->h;
				}
				tile_window(w, t);
			}
			break;
		}
		case YUTANI_MSG_WINDOW_SHOW_MOUSE:
		{
			struct yutani_msg_window_show_mouse * s = (void*)msg->data;
			w = find(s->wid);
			if (w && w->hw) hw_set_cursor(w->hw, s->show_mouse);
			break;
		}
		case YUTANI_MSG_SPECIAL_REQUEST:
		{
			struct yutani_msg_special_request * s = (void*)msg->data;
			w = find(s->wid);
			if (!w || !w->hw) break;
			if (s->request == YUTANI_SPECIAL_REQUEST_MAXIMIZE) {
				if (w->tiled) {
					w->tiled = 0;
					set_rect(w, w->nx, w->ny, w->nw, w->nh);
				} else {
					/* The display server moves the window, the new size is up to us */
					int mx = 0, my = 0, mw = w->w, mh = w->h;
					w->maximized = !w->maximized;
					if (w->maximized) {
						w->nw = w->w;
						w->nh = w->h;
						hw_get_max_rect(w->hw, &mx, &my, &mw, &mh);
					} else {
						mw = w->nw;
						mh = w->nh;
					}
					hw_maximize(w->hw, w->maximized);
					w->pend_dx = w->pend_dy = 0;
					offer(w, mw, mh);
				}
			} else if (s->request == YUTANI_SPECIAL_REQUEST_MINIMIZE) {
				hw_minimize(w->hw);
			} else if (s->request == YUTANI_SPECIAL_REQUEST_PLEASE_CLOSE) {
				post_close(w);
			}
			break;
		}
		default:
			/* Blur, rotation, shapes, key bindings: not supported */
			break;
	}
	return 0;
}

static void drain(void) {
	hw_event_t ev;
	while (hw_event_get(&ev, 0)) translate(&ev);
}

size_t yserver_query(void) {
	if (!q_head) drain();
	return q_head ? q_head->msg->size : 0;
}

size_t yserver_recv(char * out, size_t max) {
	while (!q_head) {
		hw_event_t ev;
		if (hw_event_get(&ev, -1)) translate(&ev);
	}

	struct qmsg * q = q_head;
	size_t size = q->msg->size;
	q_head = q->next;
	if (!q_head) q_tail = NULL;
	if (size > max) size = max;
	memcpy(out, q->msg, size);
	free(q->msg);
	free(q);
	return size;
}

void * yserver_buffer(uint32_t bufid) {
	for (struct swin * w = wins; w; w = w->next) {
		if (w->bufid == bufid) return w->buf;
	}
	return NULL;
}

/* End toaru_wait() which is running in another fibril */
void toaru_wake(void) {
	hw_wake();
}

int toaru_wait(int ms) {
	hw_event_t ev;
	if (yserver_query()) return 1;
	if (!hw_event_get(&ev, ms)) return 0;
	translate(&ev);
	return yserver_query() != 0;
}
