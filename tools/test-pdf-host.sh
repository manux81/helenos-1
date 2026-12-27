#!/bin/sh
# Test libdoc and the PDF backend of libvgfx on the host.
# It is quick, but it does not replace tests in HelenOS. Needs qpdf and Python
# with PyMuPDF. Fonts have to be in /usr/share/fonts/default like in HelenOS,
# for example as symbolic links to uspace/app/toarudesk/data/fonts.
set -eu
ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
DIR=$(mktemp -d)
trap 'rm -rf "$DIR"' EXIT HUP INT TERM
OUT=${1:-"$DIR/demo.pdf"}
CC=${CC:-cc}
PYTHON=${PYTHON:-python3}
INC="$DIR/include"
LIB="$ROOT/uspace/lib"
mkdir -p "$INC/types" "$INC/vfs"
# Only what the libraries use from the C library of HelenOS.
cat > "$INC/errno.h" <<'SHIM'
#include_next <errno.h>
#ifndef HOST_ERRNO
#define HOST_ERRNO
typedef int errno_t;
#define EOK 0
#define ELIMIT EOVERFLOW
#endif
SHIM
cat > "$INC/time.h" <<'SHIM'
#include_next <time.h>
#ifndef HOST_TIME
#define HOST_TIME
#define time_local2tm(t, tm) (localtime_r(&(time_t) { t }, tm) ? 0 : EIO)
#endif
SHIM
cat > "$INC/fibril_synch.h" <<'SHIM'
typedef int fibril_mutex_t;
#define fibril_mutex_initialize(m) (*(m) = 0)
#define fibril_mutex_lock(m) ((void) (m))
#define fibril_mutex_unlock(m) ((void) (m))
SHIM
cat > "$INC/str.h" <<'SHIM'
#ifndef HOST_STR
#define HOST_STR
#include <stdint.h>
#include <string.h>
#include <strings.h>
#include <uchar.h>
#define STR_NO_LIMIT SIZE_MAX
#define str_size strlen
#define str_dup strdup
#define str_cmp strcmp
#define str_lcmp strncmp
#define str_chr strchr
#define str_casecmp strcasecmp
static inline char32_t str_decode(const char *s, size_t *off, size_t size)
{
	unsigned char b;
	char32_t c;
	int n;
	if (*off >= size)
		return 0;
	b = s[(*off)++];
	if (b < 0x80)
		return b;
	n = b >= 0xf0 ? 3 : b >= 0xe0 ? 2 : 1;
	c = b & (0x3f >> n);
	while (n-- > 0 && *off < size && (s[*off] & 0xc0) == 0x80)
		c = (c << 6) | (s[(*off)++] & 0x3f);
	return c;
}
static inline size_t str_length(const char *s)
{
	size_t n = 0;
	for (; *s; s++)
		n += (*s & 0xc0) != 0x80;
	return n;
}
#endif
SHIM
echo '#include <string.h>' > "$INC/mem.h"
echo '#include <sys/types.h>' | tee "$INC/offset.h" > "$INC/types/common.h"
printf '#define _Begin_C_Header\n#define _End_C_Header\n' > "$INC/_cheader.h"
printf '#include <unistd.h>\n#define vfs_unlink_path unlink\n' > "$INC/vfs/vfs.h"
case $(uname -s) in
Darwin) LINK=-Wl,-dead_strip ;;
*) LINK=-Wl,--gc-sections ;;
esac
FLAGS="-std=gnu11 -D_GNU_SOURCE -g -fsanitize=address,undefined -I$INC
    -I$LIB/vgfx/include -I$LIB/toaru/include -I$LIB/doc/include"
VGFX="$LIB/vgfx/src"
# shellcheck disable=SC2086
"$CC" $FLAGS -w -DTOARU_HELENOS -ffunction-sections -fdata-sections \
    -c "$LIB/toaru/src/text.c" -o "$DIR/text.o"
# shellcheck disable=SC2086
"$CC" $FLAGS -Wall "$ROOT/tools/test-doc-host.c" "$LIB"/doc/src/*.c \
    "$VGFX/bitmap.c" "$VGFX/context.c" "$VGFX/fix.c" "$VGFX/flatten.c" \
    "$VGFX/font.c" "$VGFX/matrix.c" "$VGFX/path.c" "$VGFX/pdf.c" \
    "$VGFX/raster.c" "$VGFX/record.c" "$VGFX/sfnt.c" "$VGFX/stroke.c" \
    "$DIR/text.o" $LINK -lm -o "$DIR/test"
ASAN_OPTIONS=detect_leaks=0 "$DIR/test" "$OUT"
cmp "$OUT" "$OUT.copy"
rm "$OUT.copy"
qpdf --check "$OUT"
"$PYTHON" - "$OUT" <<'PY'
import sys
import pymupdf
with pymupdf.open(sys.argv[1]) as doc:
    text = ''.join(page.get_text() for page in doc)
    assert doc.metadata['title'] == 'Relazione, qualità'
    assert 'Unicode: qualità, Ω, €' in text
    assert f'Page 1 of {len(doc)}' in text
    assert any(page.get_images() for page in doc)
    fonts = {f[3] for page in doc for f in page.get_fonts()}
    assert all('+DejaVu' in f for f in fonts), fonts
    print('PDF verified:', len(doc), 'pages, fonts', ', '.join(sorted(fonts)))
PY
