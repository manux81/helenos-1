#!/bin/sh
# Compile the actual libvgfx PDF and Toaru font sources on the host.
# This is a focused format check, not a substitute for the HelenOS QEMU test.
set -eu
ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
cd "$ROOT"
DIR=$(mktemp -d)
trap 'rm -rf "$DIR"' EXIT HUP INT TERM
OUT=${1:-"$DIR/demo.pdf"}
CC=${CC:-clang}
PYTHON=${PYTHON:-python3}
mkdir -p "$DIR/include/types"
cat > "$DIR/include/errno.h" <<'SHIM'
#include_next <errno.h>
#ifndef HELENOS_HOST_ERRNO
#define HELENOS_HOST_ERRNO
typedef int errno_t;
#define EOK 0
#define ELIMIT EOVERFLOW
#endif
SHIM
printf '#include <sys/types.h>\n' > "$DIR/include/offset.h"
printf '#include <string.h>\n' > "$DIR/include/mem.h"
printf '#include <string.h>\n#define str_size strlen\n' > "$DIR/include/str.h"
printf '#include <sys/types.h>\n' > "$DIR/include/types/common.h"
printf '#define _Begin_C_Header\n#define _End_C_Header\n' > "$DIR/include/_cheader.h"
case $(uname -s) in
  Darwin) LINK=-Wl,-dead_strip ; VIS=-Wno-unsupported-visibility ;;
  *) LINK=-Wl,--gc-sections ; VIS= ;;
esac
# The host shim substitutes libc platform types only. Font parsing and all
# document bytes come from the production HelenOS sources.
for src in pdf context path stroke matrix fix flatten; do
  "$CC" -std=c11 -Wall -Wextra -Werror -I "$DIR/include" \
    -I uspace/lib/vgfx/include -c "uspace/lib/vgfx/src/$src.c" -o "$DIR/$src.o"
done
"$CC" -std=gnu11 -DTOARU_HELENOS $VIS -ffunction-sections -fdata-sections \
  -I "$DIR/include" -I uspace/lib/vgfx/include -I uspace/lib/toaru/include \
  -c uspace/lib/toaru/src/text.c -o "$DIR/tt.o"
"$CC" -std=c11 -Wall -Wextra -Werror -I "$DIR/include" \
  -I uspace/lib/vgfx/include -I uspace/lib/toaru/include \
  -c uspace/app/pdfdemo/pdfdemo.c -o "$DIR/demo.o"
"$CC" "$LINK" "$DIR"/*.o -lm -o "$DIR/demo"
"$CC" -std=c11 -Wall -Wextra -Werror -I "$DIR/include" \
  -I uspace/lib/vgfx/include tools/test-pdf-errors.c \
  "$DIR/pdf.o" "$DIR/context.o" "$DIR/path.o" "$DIR/stroke.o" \
  "$DIR/matrix.o" "$DIR/fix.o" "$DIR/flatten.o" -o "$DIR/errors"
"$DIR/errors"
"$DIR/demo" "$OUT" uspace/app/toarudesk/data/fonts/DejaVuSans.ttf
qpdf --check "$OUT"
"$PYTHON" - "$OUT" <<'PY'
import sys
import pymupdf
with pymupdf.open(sys.argv[1]) as doc:
    assert len(doc) == 2
    assert doc.metadata['title'] == 'HelenOS document report'
    assert doc[0].rect.width < doc[0].rect.height
    assert doc[1].rect.width > doc[1].rect.height
    for page in doc:
        assert 'qualità, Ω, €' in page.get_text()
        assert len(page.get_drawings()) >= 3
        assert page.get_images()
        assert any(doc.extract_font(f[0])[3] for f in page.get_fonts())
        pix = page.get_pixmap()
        for x, y, expected in ((45, 325, (255,0,0)), (85, 325, (0,255,0)),
                               (45, 365, (0,0,255))):
            assert pix.pixel(x,y)[:3] == expected
        print(f'Page {page.number + 1}: rendered, Unicode text and embedded font verified')
PY
