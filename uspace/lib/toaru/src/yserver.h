#ifndef TOARU_YSERVER_H
#define TOARU_YSERVER_H
#include <stddef.h>
#include <stdio.h>
#include <toaru/yutani.h>

extern FILE * yserver_connect(void);
extern int yserver_send(yutani_msg_t *);
extern size_t yserver_recv(char *, size_t);
extern size_t yserver_query(void);
extern void yserver_set_frame(yutani_wid_t wid, int side);
extern void * yserver_buffer(uint32_t bufid);
#endif
