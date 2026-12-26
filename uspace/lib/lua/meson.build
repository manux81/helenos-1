# Lua 5.4.8, files in include and src are not changed, see LICENSE

deps = [ 'math' ]
c_args += [
	'-D_REALLY_WANT_STRING_H',
	'-include', meson.current_source_dir() / 'port' / 'helenos.h',
]
includes += include_directories('include')
private_includes += include_directories('port', 'port/include')
src = files(
	'port/locale.c',
	'port/number.c',
	'port/task.c',
	'port/time.c',
	'src/lapi.c',
	'src/lauxlib.c',
	'src/lbaselib.c',
	'src/lcode.c',
	'src/lcorolib.c',
	'src/lctype.c',
	'src/ldblib.c',
	'src/ldebug.c',
	'src/ldo.c',
	'src/ldump.c',
	'src/lfunc.c',
	'src/lgc.c',
	'src/linit.c',
	'src/liolib.c',
	'src/llex.c',
	'src/lmathlib.c',
	'src/lmem.c',
	'src/loadlib.c',
	'src/lobject.c',
	'src/lopcodes.c',
	'src/loslib.c',
	'src/lparser.c',
	'src/lstate.c',
	'src/lstring.c',
	'src/lstrlib.c',
	'src/ltable.c',
	'src/ltablib.c',
	'src/ltm.c',
	'src/lundump.c',
	'src/lutf8lib.c',
	'src/lvm.c',
	'src/lzio.c',
)
