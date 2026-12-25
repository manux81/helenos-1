#pragma once
#include <time.h>
#ifndef TOARU_TIMEVAL
#define TOARU_TIMEVAL
typedef long suseconds_t;
struct timeval {
	time_t tv_sec;
	suseconds_t tv_usec;
};
#endif
extern int toaru_gettimeofday(struct timeval *);
#define gettimeofday(tv, tz) toaru_gettimeofday(tv)
#define localtime(t) toaru_localtime(t)
extern struct tm * toaru_localtime(const time_t *);
