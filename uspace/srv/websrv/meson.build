#
# Copyright (c) 2026 Manuele Conti
# All rights reserved.
#
# Redistribution and use in source and binary forms, with or without
# modification, are permitted provided that the following conditions
# are met:
#
# - Redistributions of source code must retain the above copyright
#   notice, this list of conditions and the following disclaimer.
# - Redistributions in binary form must reproduce the above copyright
#   notice, this list of conditions and the following disclaimer in the
#   documentation and/or other materials provided with the distribution.
# - The name of the author may not be used to endorse or promote products
#   derived from this software without specific prior written permission.
#
# THIS SOFTWARE IS PROVIDED BY THE AUTHOR ``AS IS'' AND ANY EXPRESS OR
# IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED WARRANTIES
# OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE DISCLAIMED.
# IN NO EVENT SHALL THE AUTHOR BE LIABLE FOR ANY DIRECT, INDIRECT,
# INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT
# NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
# DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY
# THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
# (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF
# THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
#


deps = [ 'brotli', 'netsurf', 'https', 'compress', 'webview', 'doc', 'gfximage', 'vgfx', 'json', 'math' ]
c_args += [ '-D_REALLY_WANT_STRING_H', '-Wno-missing-prototypes', '-Wno-sign-compare', '-include', 'helenos_port.h', '-Dnshelenos', '-DNDEBUG' ]
src = files(
	'cache.c',
	'download.c',
	'engine.c',
	'export.c',
	'http.c',
	'inspect.c',
	'ligature.c',
	'main.c',
	'picture.c',
	'paint.c',
	'plot.c',
	'socket.c',
	'svg.c',
	'trace.c',
	'view.c',
	'webfont.c',
	'woff2.c',
)

installed_data += [
	{ 'src': '../../lib/netsurf/generated/Messages', 'name': 'Messages', 'dir': '/usr/share/websrv' },
	{ 'src': '../../lib/netsurf/generated/default.css', 'name': 'default.css', 'dir': '/usr/share/websrv' },
	{ 'src': '../../lib/netsurf/generated/internal.css', 'name': 'internal.css', 'dir': '/usr/share/websrv' },
	{ 'src': '../../lib/netsurf/generated/quirks.css', 'name': 'quirks.css', 'dir': '/usr/share/websrv' },
	{ 'src': '../../lib/netsurf/generated/adblock.css', 'name': 'adblock.css', 'dir': '/usr/share/websrv' },
	{ 'src': '../../lib/netsurf/content/handlers/javascript/quickjs/web.js', 'name': 'web.js', 'dir': '/usr/share/websrv' },
	{ 'src': 'pages/credits.html', 'name': 'credits.html', 'dir': '/usr/share/websrv' },
	{ 'src': 'pages/netsurf.png', 'name': 'netsurf.png', 'dir': '/usr/share/websrv' },
	{ 'src': 'pages/licence.html', 'name': 'licence.html', 'dir': '/usr/share/websrv' },
	{ 'src': 'pages/welcome.html', 'name': 'welcome.html', 'dir': '/usr/share/websrv' },
	{ 'src': 'trackers.txt', 'name': 'trackers.txt', 'dir': '/usr/share/websrv' },
	{ 'src': 'support.txt', 'name': 'support.txt', 'dir': '/usr/share/websrv' },
]
