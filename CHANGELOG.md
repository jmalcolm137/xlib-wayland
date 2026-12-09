# Changelog

All notable changes to `xlib-wayland` are documented in this file.

## [Unreleased]

### Added
- Global pointer observation via `ext-input-observation-v1` and `serenity-window`
  so unmodified `XQueryPointer` clients (such as `xeyes`) track the cursor across
  the entire desktop on SDE, with end-to-end `global-pointer` integration test.
- Six X11 behavioral conformance suites (`test_conformance_core`,
  `test_conformance_input_draw`, `test_conformance_ext`, `test_conformance_x11_core`,
  `test_conformance_render_xim`, `test_conformance_xkb_misc`) plus Motif DnD and
  `xlibint` wire-helper unit tests, lifting line coverage above 81%.
- Controlled ABI for `libX11.so.6` (`-fvisibility=hidden` + `src/xlib/libX11.map`)
  and all 9 extension facades (`libXft`, `libXrandr`, `libXfixes`, `libXcursor`,
  `libXext`, `libXdamage`, `libXcomposite`, `libXinerama`, `libX11-xcb`), verified
  by `meson test --suite abi` (`exports-*` and Xorg parity `xorg-*`).
- Unified extension dispatch table (`src/xlib/extension.c`), shared UTF-8 codec
  (`src/xlib/utf8.h`), shared state-file helpers (`mw_state_open`/`mw_state_read`),
  `MW_GROW` overflow-safe growth macro, and `mw_prop_get` property helper.
- Unified `MwEventSource` auxiliary event-loop registry (`src/wayland/wl.c`) and
  isolated CDE desktop hooks (`src/xlib/cde.c`).
- Per-display recursive mutex (`XInitThreads`/`XLockDisplay`/`XUnlockDisplay`),
  thread-safe `Xrm` quark table, `pthread_once` initialisation for RGB/FreeType/Xrm,
  atomic error/IO handler pointers, and expanded `BadWindow`/`BadGC`/`BadAlloc`
  X error delivery.
- Modular internal headers (`mw_ext.h`, `wl_internal.h`, `input_internal.h`,
  `render_internal.h`, `cde.h`, `xlibint_decls.h`) and standalone `src/xrandr/`
  and `src/x11xcb/` facades.
- Feature compatibility matrix ([docs/STATUS.md](docs/STATUS.md)), table
  generators (`scripts/gen-rgb-table.py`, `scripts/gen-keysym-table.py`), and
  launcher wrapper (`scripts/xlib-wayland-run`).

### Changed
- Split oversized source files (`input.c` + `keyboard.c`, `surface.c` + `decor.c`,
  `compat.c` + `context.c` + `extension.c`, `headless-compositor.c` + `hc_*.c`).
- Collapsed `wayland-scanner` targets in `meson.build` into `foreach` loops and
  fixed `.pc` generation (removed invalid `subdirs: 'X11'`).
- Achieved zero warnings across all 10 libraries under
  `-Wall -Wextra -Wmissing-prototypes -Wshadow -Werror` (enforced in `meson.build`).
- Fixed shutdown-order race between `broker_thread` and `wake_thread`, atomic fd
  handling in `broker.c`/`wakeup.c`/`session.c`, XI2 OOM wire-builder guard and
  touch class count, Render glyph OOM loop, Xft OOM handling, and error-queue
  copy-by-value delivery.
- Implemented real 1-bit bitmap shaping in `XShapeCombineMask`, deduplicated the
  Xcursor reader into `src/xlib/xcursor_io.h`, closed all remaining public `libXft`
  and `libXcursor` Xorg ABI gaps, added `-Dcde` and `-Dfuzz` build options, and
  added TSan + lint CI jobs.

## [0.1.0] - 2026-12

- Initial Wayland-native `libX11` implementation capable of running Xlib, Athena,
  libXt, OpenMotif, NEdit, XV, GIMP 2.10 (GTK2), and Firefox (GTK3 X11 backend)
  without Xwayland.
