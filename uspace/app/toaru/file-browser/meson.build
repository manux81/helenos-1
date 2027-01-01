# Ported from ToaruOS, see lib/toaru/LICENSE.toaru

deps = [ 'ui', 'toaru', 'math', 'clipboard', 'futil' ]
c_args = [
	'-D_REALLY_WANT_STRING_H',
	'-fplan9-extensions',
	'-Wno-array-bounds',
	'-Wno-deprecated-declarations',
	'-Wno-format-truncation',
	'-Wno-format-overflow',
	'-Wno-implicit-fallthrough',
	'-Wno-maybe-uninitialized',
	'-Wno-missing-prototypes',
	'-Wno-sign-compare',
	'-Wno-unused-but-set-variable',
	'-Wno-unused-function',
	'-Wno-unused-variable',
	'-Wno-write-strings',
]
src = files('main.c', 'paste.c')
