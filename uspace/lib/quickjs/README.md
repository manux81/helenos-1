# QuickJS for HelenOS

Interpreter of JavaScript, ECMAScript 2023 and parts of later editions.

- Source: https://github.com/quickjs-ng/quickjs, tag v0.19.0, commit
  1be9d97be830a174ac53ff64fa3d819d264c62df
- License: MIT, see LICENSE

Only the library is here, without its shell, `quickjs-libc`, compiler and
tests.

## Changes

- `cutils.h`: time, threads and size of memory blocks for HelenOS
- `quickjs.c`: places which expect parts of POSIX, and `JS_GetRefCount()`,
  with which the browser finds nodes no script uses any more
- `port_math.c`: functions of `math.h` which libmath does not have

Nobody has run test262 on HelenOS yet.
