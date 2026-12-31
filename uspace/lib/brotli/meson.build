# From https://github.com/google/brotli, see README.md
includes += include_directories('include')
private_includes += include_directories('src')
deps = [ 'nsport' ]
c_args = [ '-D_REALLY_WANT_STRING_H', '-include', 'helenos_port.h', '-Wno-unused-parameter', '-Wno-sign-compare', '-Wno-missing-prototypes', '-Wno-implicit-fallthrough' ]
src = files(
	'src/common/constants.c',
	'src/common/context.c',
	'src/common/dictionary.c',
	'src/common/platform.c',
	'src/common/shared_dictionary.c',
	'src/common/transform.c',
	'src/dec/bit_reader.c',
	'src/dec/decode.c',
	'src/dec/huffman.c',
	'src/dec/state.c',
)
