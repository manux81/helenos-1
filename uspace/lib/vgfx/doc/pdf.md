# Documents and PDF

Drawing of a page is recorded and can be repeated with any backend of libvgfx:

    doc_story_t   what is in the document: text, tables, charts, images
        | doc_story_layout(paper, margins, scale)
    doc_t         pages with recorded operations (vgfx_record_t)
        | doc_make_sheets()
    doc_t         the same pages as they are on paper
        |-- vgfx_bitmap_context_create()   preview, printers without PDF
        |-- doc_export_pdf()               PDF
        `-- doc_save(), doc_load()         file for the print service

The preview and the output use the same sheets, so there is no second layout
that could be different. One unit is one point (1/72 inch), the origin is the
top left corner.

## Drawing

`vgfx_record_context()` gives a common graphics context, `vgfx_record_replay()`
repeats what was drawn to it. Text is drawn by `vgfx_draw_text()` or
`vgfx_draw_glyphs()`. Backends which know fonts get glyphs, others get their
outlines, widths come from the font in both cases. Fonts are opened by
`tt_vgfx_font_open()` from libtoaru or `doc_font_get()` from libdoc.

## PDF

- Paths, strokes, dashes, clipping, opacity and gradients stay vectors.
- Fonts are embedded with the used glyphs only, unless their license forbids
  it. Text can be searched and copied.
- An image that is used more than once is stored once.
- Blend modes are supported. Other operators than drawing over and gradients
  with different opacity of their colors return `ENOTSUP`, such a document
  cannot be finished.
- Pages and images are compressed.

## Limitations

- Fonts are DejaVu Sans, DejaVu Sans Bold and a monospace font. Characters
  that they do not have are shown as U+FFFD. There is no italic, no shaping of
  complex scripts and no text from right to left.
- Files made by `doc_save()` refer to the standard fonts by name.

## Tests

`/test/test-libvgfx` and `/test/test-libdoc` in HelenOS, `tools/test-pdf-host.sh`
on the host. `pdfdemo` shows the print dialog, `pdfdemo file.pdf` saves a file.
