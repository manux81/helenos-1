# libnsutils 0.1.2 (https://www.netsurf-browser.org/), see COPYING and ../netsurf/README.md

# From https://github.com/quickjs-ng/quickjs, tag v0.19.0, see README
deps = [ 'nsport', 'math' ]
includes += include_directories('include')
private_includes += include_directories('src')
c_args = [ '-DNDEBUG', '-Dalloca=__builtin_alloca', '-Dstrtod=quickjs_strtod', '-DQJS_DISABLE_OS_CLOCK', '-D_GNU_SOURCE',
	'-D_REALLY_WANT_STRING_H', '-include', 'helenos_port.h',
	'-Wno-missing-prototypes', '-Wno-unused-parameter', '-Wno-sign-compare',
	'-Wno-unused-variable', '-Wno-unused-but-set-variable',
	'-Wno-unused-function', '-Wno-implicit-fallthrough',
	'-Wno-array-bounds', '-Wno-format-truncation', '-Wno-write-strings',
	'-Wno-maybe-uninitialized', '-Wno-infinite-recursion' ]
src = files(
	'src/dtoa.c',
	'src/libregexp.c',
	'src/libunicode.c',
	'src/port_math.c',
	'src/quickjs.c',
)
