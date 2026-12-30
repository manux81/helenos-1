# libparserutils 0.2.6 (https://www.netsurf-browser.org/), see COPYING and ../netsurf/README.md

deps = [ 'nsport' ]
includes += include_directories('include')
private_includes += include_directories('src')
c_args = [ '-DWITHOUT_ICONV_FILTER', '-DNDEBUG', '-D_REALLY_WANT_STRING_H', '-include', 'helenos_port.h',
	'-Wno-missing-prototypes', '-Wno-unused-parameter', '-Wno-sign-compare',
	'-Wno-unused-variable', '-Wno-unused-but-set-variable',
	'-Wno-unused-function', '-Wno-deprecated-declarations' ]
src = files(
	'src/charset/aliases.c',
	'src/charset/codec.c',
	'src/charset/codecs/codec_8859.c',
	'src/charset/codecs/codec_ascii.c',
	'src/charset/codecs/codec_ext8.c',
	'src/charset/codecs/codec_utf16.c',
	'src/charset/codecs/codec_utf8.c',
	'src/charset/encodings/utf16.c',
	'src/charset/encodings/utf8.c',
	'src/input/filter.c',
	'src/input/inputstream.c',
	'src/utils/buffer.c',
	'src/utils/errors.c',
	'src/utils/stack.c',
	'src/utils/vector.c',
)
