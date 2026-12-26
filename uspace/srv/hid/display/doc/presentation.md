# Presentation of windows

How a window gets to the screen, why it used to be black for a while, and what
prevents it now.

## The defect

A new window was visible as a black rectangle, sometimes with its frame
already painted, before the application had drawn anything. The same happened
after resizing or maximizing, followed by a gray window without contents.

### Causes

There were four of them. Only the first two made something wrong visible, the
others made it last longer.

1. **The display server showed bitmaps without contents.**
   `ds_window_create()` allocated the bitmap, which is filled with zeros, and
   painted the display immediately. `ds_window_resize()` replaced the bitmap
   and did the same. Zero is black, and the inside of a window with
   `wndf_alpha_frame` is opaque regardless of alpha. Windows of ToaruOS
   applications have `wndf_alpha`, so their empty bitmap was transparent. That
   is why they were not affected.
2. **libui presented pictures that were not complete.**
   Every `gfx_update()` was a separate presentation. The frame was presented
   when the window was created or resized, then the background, then each of
   the controls. In addition, applications drew directly to the bitmap from
   which the server composes the screen, so that unfinished drawing could
   appear at any time, for example when the pointer moved over the window.
3. **Applications did slow things after creating the window.** Fonts and icons
   are loaded during `ui_window_create()`. Disk Utility read all disks before
   painting for the first time, which took several seconds.
4. **Drawing using libvgfx added updates.** Each round box was presented on
   its own and allocated a shared memory area. Repainting a window with 24
   buttons took almost three times longer than before.

### It is not a regression caused by the vector graphics

The first cause is in the original display server (776168b) as well. In the
version just before libvgfx was added (ac42476) UI Demo was black for 485 ms,
afterwards for 539 ms. The new code made the defect longer, not possible.

### What was examined and found correct

* Alpha is premultiplied everywhere (libvgfx, frames, display server). There
  is no conversion from straight alpha on the way.
* The shadow is a part of the frame bitmap. It was black only together with
  the empty inside of the window.
* The back buffer of the display was already composed entirely before being
  copied to the screen.
* Requests from applications are synchronous and are processed in order. No
  additional synchronization is needed.

## How it works now

### Display server

* A window has a bitmap, but it is not shown until the client presents the
  first picture (`ds_window_t.presented`). It does not get pointer events
  either. It is on the list of windows from the start, so that the taskbar
  reacts immediately.
* When a window is resized, the last picture stays on the screen at its
  position (`old_bitmap`, `old_rect`, `old_dpos`) until the client presents a
  picture of the new size. Contents, size and position change in one step.
* `ds_window_present()` is the only place where this happens.
* By default each drawing operation of the client is presented, as before. If
  the client sets `wndf_explicit_update`, operations are only accumulated and
  presented by `gfx_update()`. It is meant for clients that compose a picture
  of several operations on the server.
* Only the part of the display that changed is repainted. Creating, closing,
  moving and resizing used to repaint all of it.

### libui

* `CONFIG_WIN_DOUBLE_BUF` is enabled by default. The application draws to its
  own bitmap. Presenting copies the changed part to the bitmap of the window
  in one request.
* `ui_window_begin_paint()` and `ui_window_end_paint()` enclose a picture that
  consists of several parts. Paint and resize callbacks are enclosed
  automatically.
* Nothing is presented before the window is *valid*. It becomes valid when
  `ui_window_paint()` finishes or when something covers its entire application
  area at once. It stops being valid when its size changes.
* If an application does not paint its window at all, `ui_run()` does it.
  This is not a delay: windows are normally valid long before.

### Applications

No changes are necessary. An application that repaints parts of its window on
its own should use `ui_window_begin_paint()`, as Task Manager and Disk Utility
do. Something slow should be done after the window is painted.

## Limitations

* The screen is copied to the framebuffer row by row and HelenOS does not
  support page flipping or vertical synchronization. For a few milliseconds
  the upper part can be new and the lower part old. Copying is now up to three
  times faster if pixels do not need conversion, but it cannot be eliminated
  without support in the display driver.
* With server-side rendering (`CONFIG_UI_CS_RENDER=n`) `ui_window_begin_paint()`
  has no effect. The first picture might not be complete.
* An application that stops responding while its window is being resized keeps
  the old size on the screen.
* A window needs twice as much memory as before, about 1.4 MB more for
  700 x 500 pixels.

## Measurements

QEMU (TCG, 1024 x 768, 32 bits per pixel), average of 20 windows with 24
buttons, `wndbench`. All times are in milliseconds.

| | Before libvgfx | Before the fix | After the fix |
|---|---:|---:|---:|
| 300 x 260: first complete picture | 304 | 476 | 162 |
| 300 x 260: repaint | 52 | 142 | 51 |
| 300 x 260: resize | 125 | 225 | 49 |
| 300 x 260: close | 126 | 132 | 13 |
| 700 x 500: first complete picture | 352 | 575 | 210 |
| 700 x 500: repaint | 73 | 204 | 54 |
| 700 x 500: present without drawing | 35 | 33 | 10 |
| 700 x 500: resize | 182 | 337 | 93 |
| 700 x 500: close | 131 | 137 | 21 |

The clock has a resolution of 10 ms, only the averages are meaningful.

Frame by frame: the virtual machine was stopped, its screen saved, and it was
resumed for about 3 ms, hundreds of times (`tools/framecap`). A picture is
incomplete if some of the pixels of the window are neither the same as before
nor the same as at the end.

| | Incomplete before | Incomplete after | Black pixels before | After |
|---|---:|---:|---:|---:|
| Open UI Demo | 151 of 401 | 0 of 561 | 97695 | 0 |
| Open Task Manager | 162 of 401 | see below | 303225 | 0 |
| Enlarge window | 74 of 251 | 0 of 251 | 427297 | 0 |
| Shrink window | 52 of 251 | 1 of 251 | 288443 | 0 |
| Maximize | 105 of 251 | 1 of 251 | 732905 | 0 |
| Restore | 66 of 251 | 9 of 251 | 293282 | 0 |

Disk Utility was not even complete at the end of the first capture, because it
was still reading disks.

The remaining pictures show the copying of the screen described above, or a
change that is not a defect, such as the title bar becoming active or graphs in
Task Manager.

## Tests

* `test-srv_hid_display`: `first_frame`, `explicit_update`,
  `resize_keeps_picture`, `resize_corner_cases`. They compose windows to
  memory and look for black pixels after each change of the output.
* `test-libui`: `present_first`, `present_nested`, `present_direct`,
  `present_resize`.
* `test-libmemgfx`: `invalid_rect`.
