# libXext (SHAPE, MIT-SHM, Sync, extutil)

The shim installs its own **`libXext.so.6`** (with `xext.pc`), shadowing the
host library the same way it already does for `libXrandr`, `libXft`,
`libXfixes` and `libXcursor`.  It carries two quite different things:

1. **extutil** — the machinery every other client extension library
   (`libXi`, `libXtst`, `libXv`, `libXRes`, …) uses to find its per-display
   info.  It must be faithful: if `XextAddDisplay` returned `NULL`, those
   libraries would treat their extension as missing and refuse to run.
2. **Extensions** — SHAPE, MIT-SHM, Sync, and (stubbed) the rest.

## extutil

`XextCreateExtension`, `XextDestroyExtension`, `XextAddDisplay`,
`XextRemoveDisplay`, `XextFindDisplay` implement the standard list of
`XExtDisplayInfo` blocks (from `<X11/extensions/extutil.h>`), and
`XMissingExtension` is a no-op stub.  `XextAddDisplay` calls the shim's
`XInitExtension` (libX11) to get the extension's codes, so a library whose
extension the shim does not advertise gets `NULL` and degrades exactly as it
would against the host library.

This is what keeps `xinput` (libXi) and `xdpyinfo` (libXtst) working with our
libXext loaded — both are in `scripts/run-tests.sh`.

## MIT-SHM

GDK only uses MIT-SHM for `GdkImage`/drawing, and holds no server reference, so
the implementation is client-side over the shim:

* `XShmCreateImage` builds an `XImage` whose `data` is the caller's segment
  (the buffer `XCreateImage` would have allocated is released), and installs a
  destroy hook that frees only the struct — the caller `shmdt`s the segment.
* `XShmAttach`/`XShmDetach` succeed; `XShmPutImage` blits through `XPutImage`;
  `XShmGetImage` copies through `XGetImage`.
* `XShmQueryVersion` reports **no** shm pixmaps, so GDK always takes the
  `XShmPutImage` path (which we service) rather than a server-side pixmap that
  could not track the segment.

## Sync

`XSyncQueryExtension`/`XSyncInitialize` report present (3.1); the full
`XSyncValue` arithmetic is implemented, and `XSyncCreateCounter` hands out ids
(the shim's `mw_xsync_new_counter`).  There is no server clock, so
`XSyncCreateCounter`/`SetCounter`/`ChangeCounter`/`QueryCounter`/`DestroyCounter`,
`XSyncCreateAlarm`/`ChangeAlarm`/`QueryAlarm`/`DestroyAlarm`, and
`XSyncCreateFence`/`TriggerFence`/`ResetFence`/`QueryFence`/`DestroyFence`
maintain real per-display state (cleaned up via `XESetCloseDisplay`).

## SHAPE

`XShape*` is exported by `libXext.so.6` (`src/xext/xext.c`, delegating to
`src/xlib/xshape.c` via `mw_ext.h`), matching real Xorg ABI. It tracks full
1-bit bitmap and rectangle bounding/clip regions (`XShapeCombineMask`,
`XShapeCombineRectangles`, `XShapeCombineShape`, etc.) and reports SHAPE via
`XShapeQueryExtension`.

## Stubbed extensions

DPMS, Xdbe, Xmbuf, MIT-SUNDRY and XSecurity are provided as stubs whose
`QueryExtension` reports the extension missing, so clients that probe them
(`xdpyinfo` lists them all) skip them cleanly instead of failing to link.

## Test

`tests/test_xext.c` (`meson test -C build xext`) and `tests/test_conformance_ext.c`
(`meson test -C build conformance-ext`) verify SHM, Sync counters/alarms/fences,
and all SHAPE operations.
