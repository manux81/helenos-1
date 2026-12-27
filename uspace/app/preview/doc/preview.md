# Preview

Preview shows PDF documents and pictures. It consists of these parts:

- `lib/pdf`: reads, draws and edits PDF documents by `lib/vgfx`,
- `lib/gfximage`: reads and writes pictures,
- `srv/preview`: process that has one open document,
- `lib/preview`: interface to that process and to the application,
- `app/preview`: the application.

Any program can use `lib/preview`. `preview_doc_open()` starts a process for
the document, `preview_doc_render()` draws a part of a page. If the document
is damaged so much that the process ends, the functions return an error. The
application is controlled by functions from `preview/control.h`.

## Files

| Format | Read | Written |
|--------|------|---------|
| PDF    | yes, also encrypted with a password | yes |
| PNG    | yes | yes |
| JPEG   | yes, also progressive and CMYK | yes, baseline |
| BMP    | yes | yes |
| TIFF   | yes, more pages, fax, LZW, Deflate, PackBits, JPEG | one page |
| GIF    | yes, frames are pages | no |
| TGA    | yes | no |

A file that is not among them is refused. The original file does not change
until it is saved under the same name. The new contents are written to a file
with `~` after its name first, so that at least one of them is always complete.

## Memory

Pages are drawn when they are visible, large ones in parts of 1024 x 1024
pixels. Drawn parts and miniatures take at most 64 MiB, the least recently used
ones are forgotten. Texts of 24 pages are remembered.

## Limitations

- SVG is not supported.
- Pictures in the JPEG 2000 and JBIG2 formats inside of PDF documents are
  shown as gray areas and the user gets a message.
- Fonts that are not embedded are replaced by DejaVu. Encodings of Chinese,
  Japanese and Korean fonts that are not in the file are not known.
- Forms, sound, video and scripts in PDF documents do not work, saved values of
  forms are shown.
- Text notes have characters of western European languages.
- Annotations that were already in the file are shown, but cannot be changed.
- A document that is saved loses its password.
- Text of printed PDF documents is converted to shapes.
- The clipboard of the system has only text, pictures cannot be copied.
- Animations in GIF files do not move.

## Tests

`/test/test-libpdf` in HelenOS.
