#pragma once
#include <toaru/helenos.h>
/* The only descriptor ever waited for is the compositor connection */
#define fswait2(n, fds, ms) ((void)(fds), toaru_wait(ms) ? 0 : (n))
