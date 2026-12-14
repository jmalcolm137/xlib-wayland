# Xlib for Wayland

A Wayland-native, ABI-compatible implementation of `libX11` (Xlib).

The motivation for this project is to run the Motif text editor NEdit natively on Wayland.

NEdit -> OpenMotif -> libXt -> Xlib -> Wayland

libXt (from Xorg) builds and runs unmodified on Xlib (for Wayland).

OpenMotif builds and runs without modification on libXt.

NEdit builds and runs unmodified on OpenMotif.

This is not the same as Xwayland. NEdit run this way is a real native Wayland app. No X11 protocol is involved.

See [DESIGN.md](DESIGN.md) for the full rationale and [docs/STATUS.md](docs/STATUS.md) for the feature compatibility matrix.

Compatibility is good enough to run applications built with Xlib, the Athena Toolkit, the Xt Toolkit,
CDE / OpenMotif, GIMP 2.10 over GTK2, and Firefox 157 over GTK3 (X11 back-end).

See [CDE on Wayland](https://github.com/jmalcolm137/cde-wayland) as an example.

## Building

### Dependencies

The libraries:

* `meson` (0.60 or later), `ninja`, a C11 compiler, `pkg-config`
* `wayland-client`, `wayland-cursor`, `wayland-scanner`, and `wayland-protocols`
  recent enough to include `staging/pointer-warp` (1.50 is known to work)
* `xkbcommon`, `cairo`, `pixman-1`, `freetype2`, `fontconfig`
* `xcb` and `xrender`
* The X11 development headers (`xorgproto`, and the `libX11`, `libXau`, `libXft`,
  `libXext`, `libXfixes`, `libXrandr`, `libXrender`, `libXi`, `libXcursor`,
  `libXdamage`, `libXcomposite`, `libXinerama` development packages). The shim
  compiles against the system's headers, without linking those libraries; it
  installs no headers of its own.

The test compositor and tests (on by default; `-Dtools=false` / `-Dtests=false`
turn them off) also need `wayland-server`, `libpng`, `xft` and `xi`.

The integration tests' pixel checks need Python 3 with Pillow. Building libXt,
Open Motif, XV and NEdit for the `motif` and `nedit` suites needs `make`,
`cmake`, `autoconf`, `automake`, `libtool`, `bison`/`byacc` and `flex`/`lex`.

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
# Either: use the helper wrapper
scripts/xlib-wayland-run xterm

# Or: point the dynamic linker at the prefix directly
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
meson test -C build                       # everything that can run here
meson test -C build --suite integration   # one suite
meson test -C build popup-remap           # one test
scripts/run-tests.sh                      # build, install, then meson test
```

Every test runs against its own private headless compositor
(`tools/headless-compositor.c`), never the desktop session's, so no display is
needed and the tests run in parallel. The suites:

| Suite | What | Needs |
|---|---|---|
| `unit` | the C test programs (TAP: each check is reported) | |
| `abi` | each library's exports match `tests/abi/*.symbols`, and differ from the Xorg library's (`tests/abi/xorg/`) only by the listed gaps | |
| `integration` | scenarios with scripted input, pixel checks and Wayland peers (`tests/integration/*.sh`) | Python 3 + Pillow for the pixel checks |
| `motif` | real Open Motif programs | `MW_APPS_PREFIX`: libXt + Motif built against the shim (`scripts/build-stack.sh`) |
| `nedit` | NEdit end to end | NEdit built under `MW_SRC` |
| `clients` | real X clients (xev, xdpyinfo, xterm, ...) and the client matrix | the clients installed |

A test whose requirements are missing is skipped, not failed. An export change
is deliberate only when the symbol lists are regenerated with
`MW_UPDATE_EXPORTS=1 meson test -C build --suite abi` and the diff committed;
that also rewrites the `tests/abi/xorg/*.gaps` lists of Xorg exports not yet
provided.

Continuous integration (`.github/workflows/ci.yml`) runs `scripts/ci.sh` in an
Arch Linux container: gcc and clang builds, a sanitizer build, a coverage
report and, nightly, the Motif suite on a freshly built stack. The same jobs
run locally:

```sh
podman run --rm -v "$PWD:/src:Z" -w /src archlinux:latest \
    bash -c 'scripts/ci.sh deps && scripts/ci.sh test gcc'
```

Writing a test: a C program includes `tests/harness.h` (`CHECK`, `NOTE`,
`return mw_test_done();`) and is registered in `meson.build`; a scenario is a
`t_<name>` function in a `tests/integration/<area>.sh` file, listed in
`tests/integration/meson.build`; pixel checks go in `tests/pixcheck.py`.
Synchronise on events, not time: compositor `--input` scripts wait for the
client (`wait popup`, `wait nopopup`, `wait mapped`, ...) and can `mark` a
point that a shell script waits for with `wait_for_line`; peers print a
readiness line; C clients block with `mw_test_wait()` (`tests/mw_wait.h`).
`headless-compositor --help` lists the commands and options.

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
                font, event, input, keyboard, keymap, atoms and properties,
                selections, context, extension, cde, cursor, Xrm, region, XIM,
                XKB, XInput2, Render, XShape, XSync, and xlibint.c: the internal
                ABI libXext/libXrender/libXi rely on), plus subsystem headers
                (mw_ext.h, wl_internal.h, input_internal.h, render_internal.h,
                cde.h, utf8.h, xlibint_decls.h) and libX11.map
src/wayland/    Wayland connection, surfaces, decorations (decor.c), clipboard
                bridge, wakeup thread
src/raster/     raster interface (raster.h) and its cairo backend
src/xft/        libXft, drawing through the shim's own font path
src/xrandr/ src/x11xcb/ src/xext/ src/xfixes/ src/xdamage/ src/xcomposite/
src/xinerama/ src/xcursor/
                the extension client libraries (facades over mw_ext.h / libX11)
protocols/      vendored Wayland protocol XML not yet in wayland-protocols
tools/          headless-compositor.c + hc_*.c (the test compositor), mw-session.c
tests/          C test programs and harness.h; integration/ (the scenario
                suites), abi/ (exported-symbol & Xorg parity lists), *.input scripts
scripts/        xlib-wayland-run, run-tests.sh, ci.sh, run-x11-clients.sh,
                build-stack.sh (libXt + Motif), build-xv.sh, build-nedit.sh,
                gen-rgb-table.py, gen-keysym-table.py, Firefox helpers
docs/           STATUS.md compatibility matrix, per-feature status notes, reviews
data/           rgb.txt (the source of the colour-name table)
```

## Licence

MIT; see [LICENSE](LICENSE).
