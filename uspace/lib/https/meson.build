deps = [ 'mbedtls', 'inet' ]
c_args = [ '-DMBEDTLS_CONFIG_FILE="helenos_config.h"' ]
src = files(
	'src/body.c',
	'src/https.c',
	'src/random.c',
	'src/url.c',
)

test_src = files(
	'test/https.c',
	'test/main.c',
	'test/url.c',
)
