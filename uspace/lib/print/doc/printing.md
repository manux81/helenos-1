# Printing

    application -> libdoc (pages) -> print dialog -> /srv/print -> driver
                                          |                          |
                                      PDF file              IPP printer, directory

## For applications

    print_source_t source;
    bool printed;

    print_source_story(story, &source);            /* see doc/story.h */
    print_dialog_run(&source, NULL, &printed);     /* print/dialog.h */

Programs with their own `ui_t` use `print_dialog_create()`, which does not wait.
`print_open()` and `print_submit_doc()` (print/print.h) print without a dialog.
They return when the service has the document, `print_get_job()` says what
happened with it.

## Service

`/srv/print` keeps printers and jobs in the directory `Print` of the first
volume to which it can write, or in `/tmp` if there is none. Jobs are saved by
`doc_save()`, so PDF or raster is made only when it is known what the printer
wants. Each printer has its own fibril.

- A job is `Completed` only if the printer said so.
- If a printer is not available, its jobs wait and are tried every 20 seconds.
- After a restart of the service waiting jobs continue. A job which the printer
  already has is not sent again, only its result is found out.
- If the result cannot be found out, the job is `Failed` with an explanation.

A driver has three functions, see `backend_t` in srv/print/print.h.

## Printers

Any printer with IPP (IPP Everywhere, AirPrint) and queues of CUPS servers:

    print -f                                      find printers
    print -a ipp://192.168.1.20/ipp/print Name    add printer
    print -a ipps://server.local:631/printers/x   the same with encryption
    print -a file:/vol/DATA/Printed Name          save jobs as PDF files
    print file.txt                                print
    print -l                                      printers and jobs

The printer gets PDF if it supports it, otherwise PWG Raster, which is drawn in
bands of 64 lines and sent while it is being drawn.

Certificates are always verified. If a printer has its own certificate, put it
or its authority (PEM) to the file `Print/ca.pem` on the volume. It is used
instead of the certificates of the system.

## Limitations

- Printers which want a password are not supported.
- `ipp` without encryption works only with private addresses.
- Printers are searched with IPv4. The network has to deliver multicast, which
  the user network of QEMU does not do. Printers can be added by address there.
- PDF files are sent as they are, they cannot be printed on printers which
  support only raster.
- There is no choice of trays, print quality or kinds of paper.
- USB printers are not supported.

## Tests

`/test/test-print_print` (messages of IPP), `/test/test-libdoc` and
`/test/test-libvgfx` in HelenOS. End to end with programs of CUPS on the host:

    ippeveprinter -k -d /tmp/spool -f image/pwg-raster "Test Printer"
