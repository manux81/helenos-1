#!/bin/sh
# Copy released sources of NetSurf and its libraries to the tree of HelenOS.
#
# usage: import.sh DIRECTORY-WITH-UPSTREAM DIRECTORY-WITH-HELENOS
#
# The first directory has a clone of every project at the release named in
# README.md, built once for the host with "make install PREFIX=.../host", so
# that files made by perl, gperf and nsgenbind are there. They are copied too
# and HelenOS can be built without these tools.
set -e
up=$1
lib=$2/uspace/lib

copy() {
	name=$1; to=$lib/$2; shift 2
	mkdir -p "$to"
	cp "$up/$name/COPYING" "$to/COPYING"
	(cd "$up/$name" && find "$@" -type f \( -name '*.[ch]' -o \
	    -name '*.inc' \) ! -name 'css_property_parser_gen.c' \
	    ! -path '*/xml/*' | tar cf - -T -) | tar xf - -C "$to"
}

copy libwapcaplet wapcaplet src include
copy libparserutils parserutils src include
copy libhubbub hubbub src include
copy libcss nscss src include
copy libdom nsdom src include bindings/hubbub
mkdir -p "$lib/nsdom/include/dom/bindings/hubbub"
cp "$lib/nsdom/bindings/hubbub/parser.h" "$lib/nsdom/bindings/hubbub/errors.h" \
    "$lib/nsdom/include/dom/bindings/hubbub"
copy libnsutils nsutils src include
copy netsurf netsurf content desktop utils include
rm -rf "$lib/nsutils/src/unistd.c" "$lib/nsutils/src/time.c" "$lib/nsutils/include/nsutils/unistd.h" \
    "$lib/netsurf/content/fetchers/curl.c" \
    "$lib/netsurf/content/handlers/javascript/none" \
    "$lib/netsurf/content/fs_backing_store.c" \
    "$lib/netsurf/content/fetchers/file/file.c" "$lib/netsurf/content/fetchers/file/"dirlist.[ch]
for f in bmp gif ico jpeg jpegxl nssprite png svg rsvg rsvg246 video webp; do
	rm -f "$lib/netsurf/content/handlers/image/$f".c
done

js=$lib/netsurf/generated/duktape
rm -rf "$js"
mkdir -p "$js"
cd "$up/netsurf"
"$up/host/bin/nsgenbind" -I content/handlers/javascript/WebIDL \
    content/handlers/javascript/duktape/netsurf.bnd "$js" >/dev/null 2>&1
rm -f "$js"/Makefile "$js"/*.dot
# Timers of pages can be slowed down
sed -i 's/guit->misc->schedule(/port_schedule_script(/;1i #include <netsurf_port.h>' \
    "$js/window.c"
for f in generics polyfill; do
	{
		echo "unsigned char ${f}_js[] = {"
		od -An -v -tx1 content/handlers/javascript/duktape/$f.js |
		    sed 's/ \(..\)/0x\1,/g'
		echo "};"
		echo "unsigned int ${f}_js_len = sizeof(${f}_js);"
	} > "$js/$f.js.inc"
done
for f in default.css internal.css quirks.css adblock.css; do
	cp "resources/$f" "$lib/netsurf/generated/$f"
done
perl tools/split-messages.pl -l en -p any -f messages < resources/FatMessages \
    > "$lib/netsurf/generated/Messages"
cat <<'END'
Now apply lib/netsurf/patches/*.patch in uspace/lib and compare file lists in
meson.build with what was copied.
END
