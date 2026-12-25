#pragma once
#include <getopt.h>
#include <sys/types.h>
#include <toaru/helenos.h>
extern int toaru_chdir(const char *);
extern char * toaru_getcwd(char *, size_t);
#define chdir(p) toaru_chdir(p)
#define getcwd(b, n) toaru_getcwd(b, n)
#define readlink(p, b, n) (-1)
