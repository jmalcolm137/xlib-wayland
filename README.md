# Xlib for Wayland

A Wayland-native, ABI-compatible implementation of `libX11` (Xlib).

The motivation for this project is to run the Motif text editor NEdit natively on Wayland.

NEdit -> OpenMotif -> libXt -> Xlib -> Wayland

libXt (from Xorg) builds and runs unmodified on Xlib (for Wayland).

OpenMotif builds and runs without modification on libXt.

NEdit builds and runs unmodified on OpenMotif.

This is not the same as Xwayland. NEdit run this way is a real native Wayland app. No X11 protocol is involved.

See [DESIGN.md](DESIGN.md) for the full rationale.

Compatibility is good enough to run applications built with Xlib, the Athena Toolkit, the Xt Toolkit,
CDE / OpenMotif, GIMP 2.10 over GTK2, and Firefox 157 over GTK3 (X11 back-end).

## Building

### Dependencies

The libraries:

* `meson` (0.60 or later), `ninja`, a C11 compiler, `pkg-config`
* `wayland-client`, `wayland-cursor`, `wayland-scanner`, and `wayland-protocols`
  recent enough to include `staging/pointer-warp` (1.50 is known to work)
* `xkbcommon`, `cairo`, `pixman-1`, `freetype2`, `fontconfig`
* `xcb` and `xrender`
* The X11 development headers (`xorgproto`, and the `libX11`, `libXft`, `libXext`,
  `libXfixes`, `libXrandr`, `libXrender`, `libXi` development packages). The shim
  compiles against the system's headers; it installs none of its own.

The test compositor and tests (on by default; `-Dtools=false` / `-Dtests=false`
turn them off) also need `wayland-server`, `libpng`, `xft` and `xi`.

`scripts/run-tests.sh` additionally needs Python 3 with Pillow, and builds
libXt, Open Motif, XV and NEdit, which need `make`, `cmake`, `autoconf`,
`automake`, `libtool`, `bison`/`byacc` and `flex`/`lex`.

### Build and install

```sh
meson setup build --prefix="$HOME/.local/xlib-wayland"
meson compile -C build
meson install -C build
```

Install into a private prefix. Installing into `/usr` would replace the
distribution's `libX11.so.6`, `libXft.so.2`, `libXext.so.6` and the other
libraries listed below (and their `.pc` files), which is not supported.

## Running applications on the shim

The shim installs drop-in replacements under the libraries' real names
(`libX11.so.6`, `libX11-xcb.so.1`, `libXft.so.2`, `libXext.so.6`, `libXfixes.so.3`,
`libXrandr.so.2`, `libXcursor.so.1`, `libXdamage.so.1`, `libXcomposite.so.1`,
`libXinerama.so.1`). An unmodified X11 program uses them when the dynamic linker
finds them first:

```sh
# Either: point the dynamic linker at the prefix
LD_LIBRARY_PATH="$HOME/.local/xlib-wayland/lib" xterm

# Or: link the program (or the toolkit it uses) with an rpath
cc ... -Wl,-rpath,"$HOME/.local/xlib-wayland/lib"
```

`scripts/build-stack.sh` builds libXt and Open Motif against the shim with an
rpath this way. The program connects to the Wayland compositor named by
`WAYLAND_DISPLAY`; `DISPLAY` is not used. Setuid and setgid programs ignore
`LD_LIBRARY_PATH`.

Set `MW_TRACE=1` for a trace of what the shim is doing on standard error;
`src/xlib/trace.h` lists the other trace variables.

## Testing

```sh
meson test -C build           # unit, internal, security, render, ext, broker
scripts/run-tests.sh          # the full suite: the above plus ~40 integration
                              # scenarios (Xt, Motif, NEdit, XV, clipboard, DnD,
                              # IME, menus) and real X clients
```

Every test runs against a private headless compositor (`tools/headless-compositor.c`,
started by `tests/with-compositor.sh`), never the desktop session's, so no
display is needed.

There is no drop-in conformance suite for an in-process `libX11`: the X Test
Suite exercises the X wire protocol (which this shim does not speak), and libX11
ships no tests of its own. The effective substitute is to run real, widely used
X clients and see what they need:

```sh
scripts/run-x11-clients.sh        # or a subset: ... xterm xclock
```

## Repository layout

```
src/xlib/       the Xlib implementation (display, window, GC and drawing, image,
                font, event, input, atoms and properties, selections, cursor,
                Xrm, region, XIM, XKB, XInput2, Render, XShape, XSync, and
                xlibint.c: the internal ABI libXext/libXrender/libXi rely on),
                plus xrandr.c and x11xcb.c, built as libXrandr and libX11-xcb
src/wayland/    Wayland connection, surfaces, clipboard bridge, wakeup thread
src/raster/     raster interface (raster.h) and its cairo backend
src/xft/        libXft, drawing through the shim's own font path
src/xext/ src/xfixes/ src/xdamage/ src/xcomposite/ src/xinerama/ src/xcursor/
                the extension client libraries (facades over state in libX11)
protocols/      vendored Wayland protocol XML not yet in wayland-protocols
tools/          headless-compositor.c (the test compositor), mw-session.c
tests/          meson tests (test_core, test_internal, test_security,
                test_render, test_ext, test_broker) and the integration test
                programs driven by scripts/run-tests.sh
scripts/        run-tests.sh, run-x11-clients.sh, build-stack.sh (libXt + Motif),
                build-xv.sh, build-nedit.sh, Firefox helpers
docs/           design notes, per-feature status, reviews
data/           rgb.txt (the source of the colour-name table)
```

## Licence

MIT; see [LICENSE](LICENSE).
