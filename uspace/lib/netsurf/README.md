# NetSurf for HelenOS

The web engine of the system. These are released sources from
https://github.com/netsurf-browser, not changed except for the patches in
`patches/`. The first ones are general and can be sent upstream. The others
add newer parts of CSS, they use a few functions from `netsurf_port.h`.

| Directory in uspace/lib | Project | Release | License |
| --- | --- | --- | --- |
| netsurf | NetSurf | 3.13 | GPL 2 |
| nsdom | LibDOM | 0.5.0 | MIT |
| nscss | LibCSS | 0.9.3 | MIT |
| hubbub | LibHubbub | 0.4.0 | MIT |
| parserutils | LibParserUtils | 0.2.6 | MIT |
| wapcaplet | LibWapcaplet | 0.4.4 | MIT |
| nsutils | LibNSUtils | 0.1.2 | MIT |
| quickjs | QuickJS-ng | 0.19.0 | MIT |

`nsport` has what these libraries expect from libc and it does not have.
`netsurf/port` has the same for NetSurf itself. LibNSGIF, LibNSBMP, libcurl,
OpenSSL and libpng are not needed, because libgfximage and libhttps do it.

**License:** NetSurf itself is under GPL 2, so the program that contains it,
`/srv/websrv`, can be distributed only under its conditions, with sources.
Other programs use `libwebview`, which has the license of HelenOS and only
talks to that process. Do not link `libnetsurf` to anything else.

## Parts

    application, Lua     win:webview, module web (app/lua/share/web.txt)
          |
    lib/webview          client, one session is one process
          | IPC, shared memory with pixels
    srv/websrv           frontend: drawing with libvgfx, requests with
          |              libhttps, pictures with libgfximage, PDF, inspection
    lib/netsurf ...      layout, DOM, CSS, scripts

What is supported and what was tried is in `srv/websrv/support.txt`.

## New release

`tools/import.sh` copies sources and files which are made by perl and gperf, so
that HelenOS can be built without these tools.

## Scripts

Scripts are run by QuickJS instead of Duktape, which comes with NetSurf and
knows only ECMAScript 5. The binding is new, it is in
`content/handlers/javascript/quickjs`:

| File | What it has |
| --- | --- |
| engine.c | The functions of `js.h` for the rest of NetSurf |
| runtime.c | Context of a page, timers, modules, storage, events |
| dom.c, select.c, markup.c | Nodes of LibDOM, selectors, `innerHTML` |
| request.c | Requests with CORS, redirects and cookies |
| web.js | All interfaces that pages see, written in JavaScript |

Functions of C are only visible to `web.js`, never to the page. When a script
changes the document, `content/handlers/html/rebuild.c` makes the boxes again.
