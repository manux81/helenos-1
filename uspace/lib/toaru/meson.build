# HelenOS port of the ToaruOS graphics libraries, see LICENSE.toaru

deps = [ 'math', 'display', 'gfx', 'wndmgt', 'input', 'vgfx', 'gfximage', 'restart' ]
includes += include_directories('include', 'include/compat')

# Upstream code is kept as close to the original as possible, so relax
# the warnings it was not written against.
c_args = [
	'-DTOARU_HELENOS',
	'-fplan9-extensions',
	'-D_REALLY_WANT_STRING_H',
	'-Wno-deprecated-declarations',
	'-Wno-missing-prototypes',
	'-Wno-maybe-uninitialized',
	'-Wno-sign-compare',
	'-Wno-array-bounds',
	'-Wno-write-strings',
	'-Wno-unused-function',
	'-Wno-unused-but-set-variable',
	'-Wno-implicit-fallthrough',
]

src = files(
	'src/button.c',
	'src/decor-fancy.c',
	'src/decorations.c',
	'src/glyph.c',
	'src/graphics.c',
	'src/hashmap.c',
	'src/helenos.c',
	'src/hw.c',
	'src/icon_cache.c',
	'src/icons.c',
	'src/inflate.c',
	'src/label.c',
	'src/list.c',
	'src/markup.c',
	'src/markup_text.c',
	'src/menu.c',
	'src/pictures.c',
	'src/text.c',
	'src/theme.c',
	'src/yserver.c',
	'src/vector.c',
	'src/yutani.c',
)
