#pragma once
#include <sys/types.h>
#include <time.h>
struct stat {
	mode_t st_mode;
	uid_t st_uid;
	unsigned long st_size;
	time_t st_mtime;
};
#define S_ISDIR(m) (((m) & 0170000) == 0040000)
#define S_ISLNK(m) (0)
extern int toaru_stat(const char *, struct stat *);
#define stat(p, s) toaru_stat(p, s)
#define lstat(p, s) toaru_stat(p, s)
