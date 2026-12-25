/**
 * @file helenos.c
 * @brief Replacements for ToaruOS system functions.
 */
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <toaru/helenos.h>

extern int toaru_fstat(const char *, unsigned long *, bool *);
extern void toaru_time(long *, long *);

int toaru_file_exists(const char * path) {
	FILE * f = fopen(path, "r");
	if (!f) return 0;
	fclose(f);
	return 1;
}

int toaru_stat(const char * path, struct stat * st) {
	unsigned long size;
	bool dir;
	memset(st, 0, sizeof(struct stat));
	if (toaru_fstat(path, &size, &dir)) return -1;
	st->st_mode = dir ? 0040755 : 0100644;
	st->st_size = size;
	return 0;
}

int toaru_gettimeofday(struct timeval * tv) {
	long s, us;
	toaru_time(&s, &us);
	tv->tv_sec = s;
	tv->tv_usec = us;
	return 0;
}

int toaru_run(const char * cmd) {
	char * argv[32];
	int argc = 0;
	char * buf = strdup(cmd);
	char * c = buf;

	while (*c && argc < 31) {
		while (*c == ' ') c++;
		if (!*c) break;
		char end = ' ';
		if (*c == '"') {
			end = '"';
			c++;
		}
		argv[argc++] = c;
		while (*c && *c != end) c++;
		if (*c) *c++ = '\0';
	}
	argv[argc] = NULL;
	int r = argc ? toaru_spawn(argv) : -1;
	free(buf);
	return r;
}
