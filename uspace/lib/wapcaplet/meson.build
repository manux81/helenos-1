# libwapcaplet 0.4.4 (https://www.netsurf-browser.org/), see COPYING and ../netsurf/README.md

deps = [ 'nsport' ]
includes += include_directories('include')
private_includes += include_directories('src')
c_args = [ '-DNDEBUG', '-D_REALLY_WANT_STRING_H', '-include', 'helenos_port.h',
	'-Wno-missing-prototypes', '-Wno-unused-parameter', '-Wno-sign-compare',
	'-Wno-unused-variable', '-Wno-unused-but-set-variable',
	'-Wno-unused-function', '-Wno-deprecated-declarations' ]
src = files(
	'src/libwapcaplet.c',
)
