deps = [ 'clipboard', 'https', 'inet', 'math', 'toaru' ]
c_args = [ '-D_REALLY_WANT_STRING_H', '-fplan9-extensions', '-Wno-write-strings' ]
src = files(
	'accounts.c',
	'api.c',
	'chat.c',
	'json.c',
	'login.c',
	'main.c',
	'service.c',
	'strbuf.c',
	'tools.c',
	'ui.c',
)

test_src = files(
	'json.c',
	'strbuf.c',
	'test/agents.c',
)

installed_data += { 'name': 'ca.pem', 'dir': '/cfg/ssl' }
