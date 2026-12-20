#!/usr/bin/env bash
# differential.sh — compare behaviour against the system Xorg libX11.
#
# Builds the same public-API probe against the system libX11 and this tree's
# libX11, runs both without a server dependency, and requires byte-identical
# output.  Display-backed comparison is added separately where a real X
# server is available.
set -euo pipefail

XORG_DISPLAY="${MW_XORG_DISPLAY:-${DISPLAY:-}}"
. "$(dirname "$0")/lib.sh"

need_cc() {
    command -v cc >/dev/null 2>&1 || skip "a C compiler is required"
}

case "${1:-}" in
offline)
    need_cc
    real="$WORK/diff-offline-real"
    shim="$WORK/diff-offline-shim"
    cc -O2 -Wall -Wextra "$ROOT/tests/test_differential_offline.c" \
        -lX11 -o "$real"
    cc -O2 -Wall -Wextra "$ROOT/tests/test_differential_offline.c" \
        -L"$BUILD" -Wl,-rpath,"$BUILD" -lX11 -o "$shim"
    if ! env -u LD_LIBRARY_PATH "$real" >"$WORK/offline.real" 2>"$WORK/offline.real.err"; then
        sed 's/^/  real: /' "$WORK/offline.real.err" >&2
        fail "real Xorg libX11 offline probe failed"
    fi
    if ! LD_LIBRARY_PATH="$LIBPATH" "$shim" >"$WORK/offline.shim" 2>"$WORK/offline.shim.err"; then
        sed 's/^/  shim: /' "$WORK/offline.shim.err" >&2
        fail "xlib-wayland offline probe failed"
    fi
    if ! diff -u "$WORK/offline.real" "$WORK/offline.shim"; then
        fail "xlib-wayland differs from Xorg libX11 (offline)"
    fi
    echo "offline differential: identical ($(wc -l < "$WORK/offline.real") lines)"
    ;;
display)
    need_cc
    [ -n "$XORG_DISPLAY" ] || skip "set MW_XORG_DISPLAY or DISPLAY to a real X server"
    real="$WORK/diff-display-real"
    shim="$WORK/diff-display-shim"
    xlibs="-lX11 -lXfixes -lXrandr -lXrender -lXext -lXdamage -lXcomposite -lXinerama -lXcursor -lXft -lXi"
    xft_cflags="$(pkg-config --cflags xft 2>/dev/null || true)"
    cc -O2 -Wall -Wextra $xft_cflags "$ROOT/tests/test_differential_display.c" \
        $xlibs -o "$real"
    cc -O2 -Wall -Wextra $xft_cflags "$ROOT/tests/test_differential_display.c" \
        -L"$BUILD" -Wl,-rpath,"$BUILD" $xlibs -o "$shim"
    if ! env -u LD_LIBRARY_PATH -u WAYLAND_DISPLAY DISPLAY="$XORG_DISPLAY" \
        "$real" >"$WORK/display.real" 2>"$WORK/display.real.err"; then
        sed 's/^/  real: /' "$WORK/display.real.err" >&2
        fail "real Xorg libX11 display probe failed"
    fi
    if ! "$ROOT/tests/with-compositor.sh" "$BUILD/headless-compositor" \
        env LD_LIBRARY_PATH="$LIBPATH" "$shim" \
        >"$WORK/display.shim" 2>"$WORK/display.shim.err"; then
        sed 's/^/  shim: /' "$WORK/display.shim.err" >&2
        fail "xlib-wayland display probe failed"
    fi
    if ! diff -u "$WORK/display.real" "$WORK/display.shim"; then
        fail "xlib-wayland differs from Xorg libX11 (display)"
    fi
    echo "display differential: identical ($(wc -l < "$WORK/display.real") lines)"
    ;;
*)
    echo "usage: differential.sh offline" >&2
    exit 2
    ;;
esac
