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

# Start a temporary real Xorg server (Xvfb or Xwayland on headless-compositor)
# strictly as a test-only reference oracle when no X display is provided.
start_xorg_oracle() {
    local dnum=""
    local base=$((50 + ($$ % 40)))
    for n in $(seq "$base" $((base + 40))); do
        if [ ! -e "/tmp/.X11-unix/X$n" ] && [ ! -e "/tmp/.X$n-lock" ]; then
            dnum="$n"
            break
        fi
    done
    [ -n "$dnum" ] || return 1

    if command -v Xvfb >/dev/null 2>&1; then
        Xvfb ":$dnum" -ac -noreset >"$WORK/xorg-oracle.log" 2>&1 &
        XORG_ORACLE_PID=$!
    elif command -v Xwayland >/dev/null 2>&1 && [ -x "$BUILD/headless-compositor" ]; then
        local hc_sock="mw-xorg-oracle-$$"
        local hc_rdir="$WORK/oracle-rt"
        mkdir -p "$hc_rdir"
        chmod 700 "$hc_rdir"
        XDG_RUNTIME_DIR="$hc_rdir" "$BUILD/headless-compositor" \
            --socket "$hc_sock" --size 640x480 --timeout 600 \
            --output "$hc_rdir/frame.png" >"$hc_rdir/ready" 2>"$WORK/oracle-hc.log" &
        XORG_ORACLE_HC_PID=$!
        for _ in $(seq 1 100); do
            grep -q READY "$hc_rdir/ready" 2>/dev/null && break
            kill -0 "$XORG_ORACLE_HC_PID" 2>/dev/null || return 1
            sleep 0.05
        done
        grep -q READY "$hc_rdir/ready" 2>/dev/null || return 1
        XDG_RUNTIME_DIR="$hc_rdir" WAYLAND_DISPLAY="$hc_sock" \
            Xwayland ":$dnum" -ac -noreset >"$WORK/xorg-oracle.log" 2>&1 &
        XORG_ORACLE_PID=$!
    else
        return 1
    fi

    for _ in $(seq 1 10); do
        if [ -S "/tmp/.X11-unix/X$dnum" ]; then
            XORG_DISPLAY=":$dnum"
            return 0
        fi
        kill -0 "$XORG_ORACLE_PID" 2>/dev/null || return 1
        sleep 0.05
    done
    # Abstract-only Unix socket environments (e.g. restricted /tmp/.X11-unix):
    # if the server is still alive after startup, let clients connect via :$dnum.
    if kill -0 "$XORG_ORACLE_PID" 2>/dev/null; then
        XORG_DISPLAY=":$dnum"
        return 0
    fi
    return 1
}

stop_xorg_oracle() {
    [ -n "${XORG_ORACLE_PID:-}" ] && kill "$XORG_ORACLE_PID" 2>/dev/null || true
    [ -n "${XORG_ORACLE_HC_PID:-}" ] && kill "$XORG_ORACLE_HC_PID" 2>/dev/null || true
    XORG_ORACLE_PID=""
    XORG_ORACLE_HC_PID=""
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
    XORG_ORACLE_PID=""
    XORG_ORACLE_HC_PID=""
    if [ -z "$XORG_DISPLAY" ]; then
        start_xorg_oracle || skip "no Xorg server available (set MW_XORG_DISPLAY or install Xvfb/Xwayland)"
    fi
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
        stop_xorg_oracle
        fail "real Xorg libX11 display probe failed"
    fi
    stop_xorg_oracle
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
extensions)
    need_cc
    XORG_ORACLE_PID=""
    XORG_ORACLE_HC_PID=""
    if [ -z "$XORG_DISPLAY" ]; then
        start_xorg_oracle || skip "no Xorg server available (set MW_XORG_DISPLAY or install Xvfb/Xwayland)"
    fi
    xft_cflags="$(pkg-config --cflags xft 2>/dev/null || true)"
    ext_libs="-lXft -lXrender -lXfixes -lXext -lXrandr -lXinerama -lXcomposite -lXdamage -lX11"
    real="$WORK/diff-ext-real"
    shim="$WORK/diff-ext-shim"
    # shellcheck disable=SC2086
    cc -O2 -Wall -Wextra $xft_cflags "$ROOT/tests/test_differential_extensions.c" \
        $ext_libs -o "$real"
    # shellcheck disable=SC2086
    cc -O2 -Wall -Wextra $xft_cflags "$ROOT/tests/test_differential_extensions.c" \
        -L"$BUILD" -Wl,-rpath,"$BUILD" $ext_libs -o "$shim"
    if ! env -u LD_LIBRARY_PATH -u WAYLAND_DISPLAY DISPLAY="$XORG_DISPLAY" \
        "$real" >"$WORK/ext.real" 2>"$WORK/ext.real.err"; then
        sed 's/^/  real: /' "$WORK/ext.real.err" >&2
        stop_xorg_oracle
        fail "real Xorg extensions probe failed"
    fi
    stop_xorg_oracle
    if ! "$ROOT/tests/with-compositor.sh" "$BUILD/headless-compositor" \
        env LD_LIBRARY_PATH="$LIBPATH" "$shim" \
        >"$WORK/ext.shim" 2>"$WORK/ext.shim.err"; then
        sed 's/^/  shim: /' "$WORK/ext.shim.err" >&2
        fail "xlib-wayland extensions probe failed"
    fi
    if ! diff -u "$WORK/ext.real" "$WORK/ext.shim"; then
        fail "xlib-wayland differs from Xorg (extensions)"
    fi
    echo "extensions differential: identical ($(wc -l < "$WORK/ext.real") lines)"
    ;;
core-extra)
    need_cc
    XORG_ORACLE_PID=""
    XORG_ORACLE_HC_PID=""
    if [ -z "$XORG_DISPLAY" ]; then
        start_xorg_oracle || skip "no Xorg server available (set MW_XORG_DISPLAY or install Xvfb/Xwayland)"
    fi
    real="$WORK/diff-core-extra-real"
    shim="$WORK/diff-core-extra-shim"
    cc -O2 -Wall -Wextra "$ROOT/tests/test_differential_core_extra.c" \
        -lX11 -o "$real"
    cc -O2 -Wall -Wextra "$ROOT/tests/test_differential_core_extra.c" \
        -L"$BUILD" -Wl,-rpath,"$BUILD" -lX11 -o "$shim"
    if ! env -u LD_LIBRARY_PATH -u WAYLAND_DISPLAY DISPLAY="$XORG_DISPLAY" \
        "$real" >"$WORK/core_extra.real" 2>"$WORK/core_extra.real.err"; then
        sed 's/^/  real: /' "$WORK/core_extra.real.err" >&2
        stop_xorg_oracle
        fail "real Xorg core-extra probe failed"
    fi
    stop_xorg_oracle
    if ! "$ROOT/tests/with-compositor.sh" "$BUILD/headless-compositor" \
        env LD_LIBRARY_PATH="$LIBPATH" "$shim" \
        >"$WORK/core_extra.shim" 2>"$WORK/core_extra.shim.err"; then
        sed 's/^/  shim: /' "$WORK/core_extra.shim.err" >&2
        fail "xlib-wayland core-extra probe failed"
    fi
    if ! diff -u "$WORK/core_extra.real" "$WORK/core_extra.shim"; then
        fail "xlib-wayland differs from Xorg (core-extra)"
    fi
    echo "core-extra differential: identical ($(wc -l < "$WORK/core_extra.real") lines)"
    ;;
xkb)
    need_cc
    XORG_ORACLE_PID=""
    XORG_ORACLE_HC_PID=""
    if [ -z "$XORG_DISPLAY" ]; then
        start_xorg_oracle || skip "no Xorg server available (set MW_XORG_DISPLAY or install Xvfb/Xwayland)"
    fi
    real="$WORK/diff-xkb-real"
    shim="$WORK/diff-xkb-shim"
    cc -O2 -Wall -Wextra "$ROOT/tests/test_differential_xkb.c" \
        -lX11 -o "$real"
    cc -O2 -Wall -Wextra "$ROOT/tests/test_differential_xkb.c" \
        -L"$BUILD" -Wl,-rpath,"$BUILD" -lX11 -o "$shim"
    if ! env -u LD_LIBRARY_PATH -u WAYLAND_DISPLAY DISPLAY="$XORG_DISPLAY" \
        "$real" >"$WORK/xkb.real" 2>"$WORK/xkb.real.err"; then
        sed 's/^/  real: /' "$WORK/xkb.real.err" >&2
        stop_xorg_oracle
        fail "real Xorg xkb probe failed"
    fi
    stop_xorg_oracle
    if ! "$ROOT/tests/with-compositor.sh" "$BUILD/headless-compositor" \
        env LD_LIBRARY_PATH="$LIBPATH" "$shim" \
        >"$WORK/xkb.shim" 2>"$WORK/xkb.shim.err"; then
        sed 's/^/  shim: /' "$WORK/xkb.shim.err" >&2
        fail "xlib-wayland xkb probe failed"
    fi
    if ! diff -u "$WORK/xkb.real" "$WORK/xkb.shim"; then
        fail "xlib-wayland differs from Xorg (xkb)"
    fi
    echo "xkb differential: identical ($(wc -l < "$WORK/xkb.real") lines)"
    ;;
core-more)
    need_cc
    XORG_ORACLE_PID=""
    XORG_ORACLE_HC_PID=""
    if [ -z "$XORG_DISPLAY" ]; then
        start_xorg_oracle || skip "no Xorg server available (set MW_XORG_DISPLAY or install Xvfb/Xwayland)"
    fi
    real="$WORK/diff-core-more-real"
    shim="$WORK/diff-core-more-shim"
    cc -O2 -Wall -Wextra "$ROOT/tests/test_differential_core_more.c" \
        -lX11 -o "$real"
    cc -O2 -Wall -Wextra "$ROOT/tests/test_differential_core_more.c" \
        -L"$BUILD" -Wl,-rpath,"$BUILD" -lX11 -o "$shim"
    if ! env -u LD_LIBRARY_PATH -u WAYLAND_DISPLAY DISPLAY="$XORG_DISPLAY" \
        "$real" >"$WORK/core_more.real" 2>"$WORK/core_more.real.err"; then
        sed 's/^/  real: /' "$WORK/core_more.real.err" >&2
        stop_xorg_oracle
        fail "real Xorg core-more probe failed"
    fi
    stop_xorg_oracle
    if ! "$ROOT/tests/with-compositor.sh" "$BUILD/headless-compositor" \
        env LD_LIBRARY_PATH="$LIBPATH" "$shim" \
        >"$WORK/core_more.shim" 2>"$WORK/core_more.shim.err"; then
        sed 's/^/  shim: /' "$WORK/core_more.shim.err" >&2
        fail "xlib-wayland core-more probe failed"
    fi
    if ! diff -u "$WORK/core_more.real" "$WORK/core_more.shim"; then
        fail "xlib-wayland differs from Xorg (core-more)"
    fi
    echo "core-more differential: identical ($(wc -l < "$WORK/core_more.real") lines)"
    ;;
*)
    echo "usage: differential.sh {offline|display|extensions|core-extra|xkb|core-more}" >&2
    exit 2
    ;;
esac
