#pragma once
#include <stddef.h>
#include <offset.h>
#include <types/common.h>
#ifndef TOARU_TYPES
#define TOARU_TYPES
typedef long toaru_off_t;
#define off_t toaru_off_t
typedef long pid_t;
typedef int uid_t;
typedef unsigned mode_t;
#endif
