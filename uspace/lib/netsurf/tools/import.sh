#!/bin/sh
# Copy released sources of NetSurf and its libraries to the tree of HelenOS.
#
# usage: import.sh DIRECTORY-WITH-UPSTREAM DIRECTORY-WITH-HELENOS
#
# The first directory has a clone of every project at the release named in
# README.md, built once for the host with "make install PREFIX=.../host", so
# that files made by perl and gperf are there. They are copied too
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
    "$lib/netsurf/content/handlers/javascript/duktape" \
    "$lib/netsurf/content/handlers/javascript/WebIDL" \
    "$lib/netsurf/content/fs_backing_store.c" \
    "$lib/netsurf/content/fetchers/file/file.c" "$lib/netsurf/content/fetchers/file/"dirlist.[ch]
for f in bmp gif ico jpeg jpegxl nssprite png svg rsvg rsvg246 video webp; do
	rm -f "$lib/netsurf/content/handlers/image/$f".c
done

cd "$up/netsurf"
mkdir -p "$lib/netsurf/generated"
for f in default.css internal.css quirks.css adblock.css; do
	cp "resources/$f" "$lib/netsurf/generated/$f"
done
perl tools/split-messages.pl -l en -p any -f messages < resources/FatMessages \
    > "$lib/netsurf/generated/Messages"
cat <<'END'
Now apply lib/netsurf/patches/*.patch in uspace/lib and compare file lists in
meson.build with what was copied.
END
