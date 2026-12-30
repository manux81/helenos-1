deps = [ 'imagefx', 'json', 'port', 'clipboard', 'https', 'inet', 'lua', 'math', 'toaru', 'pdf',
    'preview', 'deskcfg', 'settings' ]
c_args = [ '-D_REALLY_WANT_STRING_H', '-fplan9-extensions', '-Wno-write-strings' ]
src = files(
	'accounts.c',
	'api.c',
	'apps.c',
	'chat.c',
	'control.c',
	'desktop.c',
	'document.c',
	'login.c',
	'main.c',
	'picture.c',
	'search.c',
	'service.c',
	'settings.c',
	'sheet.c',
	'tools.c',
	'ui.c',
)

test_src = files(
	'test/agents.c',
)

installed_data += { 'name': 'ca.pem', 'dir': '/cfg/ssl' }
