# Lua interpreter with windows

deps = [ 'clipboard', 'clui', 'lua', 'toaru', 'vgfx', 'doc', 'print',
    'pdf', 'preview',
    'deskcfg' ]
c_args = [ '-D_REALLY_WANT_STRING_H', '-fplan9-extensions', '-Wno-write-strings' ]
src = files(
	'core.c',
	'desktop.c',
	'main.c',
	'preview.c',
	'print.c',
	'style.c',
	'system.c',
)

installed_data += [
	{ 'src': 'share/ui.lua', 'name': 'ui.lua', 'dir': '/usr/share/lua' },
	{ 'src': 'share/ui.txt', 'name': 'ui.txt', 'dir': '/usr/share/lua' },
	{ 'src': 'share/app-ai.lua', 'name': 'app-ai.lua', 'dir': '/usr/share/lua' },
	{ 'src': 'share/app-library.lua', 'name': 'app-library.lua', 'dir': '/usr/share/lua' },
	{ 'src': 'share/app-versions.lua', 'name': 'app-versions.lua', 'dir': '/usr/share/lua' },
	{ 'src': 'share/commands.txt', 'name': 'commands.txt', 'dir': '/usr/share/lua' },
	{ 'src': 'share/history.lua', 'name': 'history.lua', 'dir': '/usr/share/lua' },
	{ 'src': 'share/json.lua', 'name': 'json.lua', 'dir': '/usr/share/lua' },
	{ 'src': 'share/ipc.lua', 'name': 'ipc.lua', 'dir': '/usr/share/lua' },
	{ 'src': 'share/print.lua', 'name': 'print.lua', 'dir': '/usr/share/lua/helenos' },
	{ 'src': 'share/preview.txt', 'name': 'preview.txt', 'dir': '/usr/share/lua' },
	{ 'src': 'share/print.txt', 'name': 'print.txt', 'dir': '/usr/share/lua' },
	{ 'src': 'share/print-file.lua', 'name': 'print-file.lua', 'dir': '/usr/share/lua' },
	{ 'src': 'share/printers.lua', 'name': 'printers.lua', 'dir': '/usr/share/lua' },
	{ 'src': 'share/system-report.lua', 'name': 'system-report.lua', 'dir': '/usr/share/lua' },
	{ 'src': 'share/startup-ask.lua', 'name': 'startup-ask.lua', 'dir': '/usr/share/lua' },
	{ 'src': 'share/settings.lua', 'name': 'settings.lua', 'dir': '/usr/share/lua' },
	{ 'src': 'share/editor.lua', 'name': 'editor.lua', 'dir': '/usr/share/lua' },
	{ 'src': 'share/widgets/clock.lua', 'name': 'clock.lua', 'dir': '/usr/share/lua/widgets' },
	{ 'src': 'share/widgets/monitor.lua', 'name': 'monitor.lua', 'dir': '/usr/share/lua/widgets' },
	{ 'src': 'share/widgets/stocks.lua', 'name': 'stocks.lua', 'dir': '/usr/share/lua/widgets' },
	{ 'src': 'share/widgets/weather.lua', 'name': 'weather.lua', 'dir': '/usr/share/lua/widgets' },
	{ 'src': 'share/examples/calculator.lua', 'name': 'calculator.lua', 'dir': '/usr/share/lua/examples' },
	{ 'src': 'share/examples/clock.lua', 'name': 'clock.lua', 'dir': '/usr/share/lua/examples' },
	{ 'src': 'share/examples/hello.lua', 'name': 'hello.lua', 'dir': '/usr/share/lua/examples' },
	{ 'src': 'share/examples/notepad.lua', 'name': 'notepad.lua', 'dir': '/usr/share/lua/examples' },
	{ 'src': 'share/examples/paint.lua', 'name': 'paint.lua', 'dir': '/usr/share/lua/examples' },
	{ 'src': 'share/examples/report.lua', 'name': 'report.lua', 'dir': '/usr/share/lua/examples' },
	{ 'src': 'share/examples/shopping.lua', 'name': 'shopping.lua', 'dir': '/usr/share/lua/examples' },
]
