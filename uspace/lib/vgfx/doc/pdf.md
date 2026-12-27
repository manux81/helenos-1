# Native PDF graphics context (printing phase 1)

The PDF backend implements `vgfx_backend_ops_t`. Applications draw with existing
`vgfx_fill`, `vgfx_stroke`, `vgfx_clip`, `vgfx_draw_image` and CTM/state operations.
One point is 1/72 inch, origin at the top-left. The same vector paths can be drawn
into the existing bitmap and canvas backends; there is no new rasterizer.

## API

```c
FILE *out = fopen("/vol/DATA/report.pdf", "wb");
vgfx_pdf_t *pdf;
vgfx_context_t *page;
vgfx_fix_t w, h;
/* Check every return value; destroy on errors and discard incomplete output. */
vgfx_pdf_create(out, "Report", &pdf);
vgfx_pdf_paper_size(vgfx_paper_a4, false, &w, &h);
vgfx_pdf_begin_page(pdf, w, h, &page);
/* Use the normal vgfx drawing API here. */
vgfx_pdf_end_page(pdf);
vgfx_pdf_finish(pdf);
vgfx_pdf_destroy(pdf);
fclose(out);
```

The caller owns the FILE stream (empty, binary output, no simultaneous writes).
The page graphics context is borrowed and must not be destroyed by the caller.
Begin and end each physical page, including empty pages. A4, A3, Letter and
custom fixed-point dimensions are supported; portrait and landscape are page
sizes. Margins use existing clip paths and transforms. The API is not thread-safe.

For text include `toaru/pdf.h`. Open a trusted TrueType file with
`tt_pdf_font_open(pdf, "/usr/share/fonts/default/sans-serif", "DejaVuSans", &font)`
and draw a line with `tt_pdf_text(font, VGFX_FIX(40), VGFX_FIX(60),
VGFX_FIX(24), "Unicode: qualità, Ω, €")`. Close the wrapper with
`tt_pdf_font_close(font)` before destroying the document. Font mapping, advance
metrics and basic embedding-permission checks come from the existing TrueType
parser. The PDF backend embeds the full TrueType file as FontFile2, generates a
CID-to-GID map and a UTF-16 ToUnicode CMap. Font files must be trusted, licensed,
non-collection TrueType outlines; no fallback or advanced shaping yet.

## Validation

On the host (macOS/Linux with Clang, qpdf, Python/PyMuPDF):

```
PYTHON=python3 tools/test-pdf-host.sh /tmp/helenos-print-demo.pdf
```

This builds production C backend and TrueType parser with a small host libc
shim. Checks lifecycle, rejected operations, PDF syntax, portrait/landscape,
Unicode extraction, embedded fonts, vector drawing and rendered image orientation.
It does not build the HelenOS target.

In the configured HelenOS build environment, rebuild the ISO and boot in QEMU.
Run `pdfdemo /vol/DATA/helenos-print-demo.pdf` from the guest terminal; then export
the file and run `qpdf --check` and the same rendering checks. Preserve the user's
existing data disk by using a copy for guest validation.

## Limitations and phase gates

- Solid fills and strokes, curves, dash styles, clipping, affine transforms,
  per-draw opacity and premultiplied images (soft masks) are native PDF features.
- Unsupported gradients and non-source-over compositing return `ENOTSUP` and
  prevent finalization. PDF streams are uncompressed. Title metadata is ASCII.
- Text currently uses a PDF-specific adapter to the common TrueType parser;
  the shared retained document/layout model, multi-backend glyph run and complex
  shaping are not implemented. This must precede identical raster preview.
- Stores one page's vector commands and per-document resources in memory. Image
  streams are written in small chunks; no full-page raster buffer is allocated.
- Host PDF tests pass. A native build and guest QEMU smoke test remain the gate
  before print preview, print service/spooler, IPP/PWG Raster, printer settings
  and Lua/application integrations. No printer operation or status is simulated.
