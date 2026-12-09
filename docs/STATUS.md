# Feature Compatibility Matrix

Summary of implemented X11/Wayland subsystems and links to the detailed per-feature notes in `docs/`.

| Subsystem | Status | Implementation | Details |
|---|---|---|---|
| **Core Xlib & ABI** | Working | `src/xlib/`, `src/xlib/libX11.map`, `tests/abi/` | [DESIGN.md](../DESIGN.md) |
| **Clipboard & PRIMARY** | Working (incl. `INCR`, cross-process broker) | `src/wayland/clipboard.c`, `src/xlib/selection.c`, `src/xlib/broker.c` | [CLIPBOARD-STATUS.md](CLIPBOARD-STATUS.md) |
| **Composite & Damage** | Working (depth-32 ARGB, `_NET_WM_CM_S0`) | `src/xcomposite/`, `src/xdamage/`, `src/xlib/xdamage.c` | [COMPOSITE-STATUS.md](COMPOSITE-STATUS.md) |
| **XIM / Input Methods** | Working (`zwp_text_input_v3` preedit + commit) | `src/xlib/xim.c` | [IME-STATUS.md](IME-STATUS.md) |
| **Render (`libXrender`)** | Working (pictures, glyphs, trapezoids, transforms) | `src/xlib/render.c` | [RENDER-STATUS.md](RENDER-STATUS.md) |
| **Session Management** | Working (`WM_SAVE_YOURSELF` / `WM_DELETE_WINDOW` relay) | `src/xlib/session.c`, `src/xlib/smprops.c`, `tools/mw-session.c` | [SESSION-STATUS.md](SESSION-STATUS.md) |
| **Drag & Drop (XDND / Motif)** | Working (Wayland ↔ X bidirectional) | `src/xlib/xdnd.c`, `src/xlib/dnd.c` | [XDND-STATUS.md](XDND-STATUS.md) |
| **XEmbed** | Working (same-process reparent + `_XEMBED`) | `src/xlib/window.c`, `tests/test_xembed.c` | [XEMBED-STATUS.md](XEMBED-STATUS.md) |
| **Xext (SHAPE / MIT-SHM / Sync)** | Working (`extutil` + SHAPE/SHM/Sync) | `src/xext/`, `src/xlib/xshape.c`, `src/xlib/xsync.c` | [XEXT-STATUS.md](XEXT-STATUS.md) |
| **XFixes** | Working (selection notify, regions, cursor hide) | `src/xfixes/`, `src/xlib/xfixes.c` | [XFIXES-STATUS.md](XFIXES-STATUS.md) |
| **XInput2 (`libXi`)** | Working (pointer, keyboard, touch cookies) | `src/xlib/xi2.c` | [XI2-STATUS.md](XI2-STATUS.md) |
| **XSETTINGS** | Working (live config file reload) | `src/xlib/xsettings.c` | [XSETTINGS-STATUS.md](XSETTINGS-STATUS.md) |
| **Xft (`libXft`)** | Full Xorg ABI parity (0 gaps) | `src/xft/xft.c`, `src/xlib/xftbridge.c` | [tests/abi/xorg/libXft.gaps](../tests/abi/xorg/libXft.gaps) |
| **XRandR (`libXrandr`)** | Full Xorg ABI parity (0 gaps, RandR 1.4) | `src/xrandr/xrandr.c`, `src/xlib/xinerama.c` | [tests/abi/xorg/libXrandr.gaps](../tests/abi/xorg/libXrandr.gaps) |
| **Xinerama (`libXinerama`)** | Full Xorg ABI parity (0 gaps) | `src/xinerama/xinerama.c`, `src/xlib/xinerama.c` | [tests/abi/xorg/libXinerama.gaps](../tests/abi/xorg/libXinerama.gaps) |
| **Xcursor (`libXcursor`)** | Working (file/theme I/O, ARGB, MD5 hash) | `src/xcursor/xcursor.c`, `src/xlib/xcursor_io.h` | [tests/abi/xorg/libXcursor.gaps](../tests/abi/xorg/libXcursor.gaps) |
| **Xlib-XCB (`libX11-xcb`)** | Full Xorg ABI parity (0 gaps) | `src/x11xcb/x11xcb.c` | [tests/abi/xorg/libX11-xcb.gaps](../tests/abi/xorg/libX11-xcb.gaps) |
| **Firefox (GTK3 X11)** | Running (software / Skia path) | Full stack + `libX11-xcb` | [FIREFOX-STATUS.md](FIREFOX-STATUS.md) |
