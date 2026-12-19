# shellcheck shell=bash
# lib.sh — shared setup and helpers for the integration tests.  Sourced by the
# area scripts in this directory; each of those runs exactly one test, named
# on its command line, and exits 0 (pass), 1 (fail) or 77 (skip), so meson can
# run every scenario as its own test, in parallel.
#
# Environment (meson sets the first two):
#   MW_BUILD        the shim's build directory (libraries and test programs)
#   MW_SRCROOT      the source tree
#   MW_APPS_PREFIX  a prefix with libXt and Open Motif built against the shim
#                   (scripts/build-stack.sh), plus any X clients to run; the
#                   tests that need it are skipped without it
#   MW_SRC          reference trees for the XV and NEdit tests
#                   (default ${TMPDIR:-/tmp}/xlib-wayland)
set -euo pipefail

BUILD="${MW_BUILD:?MW_BUILD must name the build directory}"
ROOT="${MW_SRCROOT:?MW_SRCROOT must name the source tree}"
APPS="${MW_APPS_PREFIX:-}"
MW_SRC="${MW_SRC:-${TMPDIR:-/tmp}/xlib-wayland}"

# The shim libraries come from the build tree; Motif and Xt, when present,
# from the apps prefix.  LD_LIBRARY_PATH outranks the prefix's RUNPATH, so a
# stack built against an installed shim still runs on this build.
LIBPATH="$BUILD${APPS:+:$APPS/lib}"

# Everything a test creates lives in its own directory, including the Wayland
# runtime dir: compositor sockets and the shim's shared state files (atoms,
# selection broker, session sockets) then never collide between tests running
# in parallel, or with the desktop session.
WORK="$(mktemp -d)"
RUNTIME="$WORK/runtime"
mkdir -m 700 "$RUNTIME" "$WORK/home"

# Stop whatever the test left running (compositors, peers) and keep the test's
# own exit status: under set -e a failing kill or wait here would replace it.
mw_cleanup() {
    local rc=$? pids
    set +e
    pids="$(jobs -p)"
    [ -n "$pids" ] && kill $pids 2>/dev/null
    wait 2>/dev/null
    [ -n "${MW_KEEP_WORK:-}" ] && echo "kept $WORK" >&2 || rm -rf "$WORK"
    exit "$rc"
}
trap mw_cleanup EXIT
trap 'exit 130' INT TERM

# Same hermetic environment as tests/with-compositor.sh: the user's resource
# files and XLIB_WAYLAND_* settings must not change what a test sees, and a
# host X server must never be mistaken for the transport under test.
unset DISPLAY XENVIRONMENT XLIB_WAYLAND_SHARE_PROPERTIES \
      XLIB_WAYLAND_SHARE_SELECTIONS XLIB_WAYLAND_SESSION \
      XLIB_WAYLAND_XSETTINGS XLIB_WAYLAND_ATOMS XLIB_WAYLAND_KEYBOARD
export HOME="$WORK/home" XDG_CONFIG_HOME="$WORK/home/.config"

say() { printf '=== %s ===\n' "$*"; }
skip() { echo "SKIP: $*"; exit 77; }
fail() { echo "  FAIL: $*"; exit 1; }

need_pil() {
    python3 -c 'import PIL' 2>/dev/null || skip "python3 with Pillow is required"
}
# pixcheck CHECK IMAGE [ARGS...]: a pixel check from tests/pixcheck.py; its
# exit status (0 pass, 1 fail, 77 skip) becomes the test's.
pixcheck() {
    python3 "$ROOT/tests/pixcheck.py" "$@"
}

need_apps() {
    [ -n "$APPS" ] && [ -f "$APPS/lib/libXm.so.4" ] && [ -f "$APPS/lib/libXt.so" ] \
        || skip "set MW_APPS_PREFIX to a prefix with Motif and Xt (scripts/build-stack.sh)"
}

# Build a Motif/Xt test program against the apps prefix, into $WORK.  The
# prefix libraries' dependencies (libXext, libX11) resolve to this build at link
# time too (-rpath-link), not to whatever copy the prefix's RUNPATH holds.
build_motif() { # name
    local name="$1"
    need_apps
    [ -x "$WORK/$name" ] && return 0
    cc -o "$WORK/$name" "$ROOT/tests/$name.c" -I"$ROOT/src/xlib" -I"$ROOT/vendor/safec" -I"$APPS/include" \
        -L"$BUILD" -L"$APPS/lib" -Wl,-rpath-link,"$BUILD" -lXm -lXt -lX11 ${CFLAGS:-}
}
build_xt() { # name
    local name="$1"
    [ -n "$APPS" ] && [ -f "$APPS/lib/libXt.so" ] \
        || skip "set MW_APPS_PREFIX to a prefix with libXt"
    [ -x "$WORK/$name" ] && return 0
    cc -o "$WORK/$name" "$ROOT/tests/$name.c" -I"$ROOT/src/xlib" -I"$ROOT/vendor/safec" -I"$APPS/include" \
        -L"$BUILD" -L"$APPS/lib" -Wl,-rpath-link,"$BUILD" -lXt -lX11 ${CFLAGS:-}
}

# wait_for_line FILE REGEX [SECONDS]: until a line matching REGEX (grep -E)
# appears in FILE -- a peer's readiness line, or a compositor "HC: mark" --
# instead of sleeping a fixed time.  Fails the test on timeout.
wait_for_line() {
    local file="$1" re="$2" secs="${3:-10}"
    for _ in $(seq 1 $((secs * 20))); do
        grep -Eq "$re" "$file" 2>/dev/null && return 0
        sleep 0.05
    done
    fail "timed out waiting for '$re' in $(basename "$file")"
}

wait_ready() { # file
    for _ in $(seq 1 100); do
        grep -q READY "$1" 2>/dev/null && return 0
        sleep 0.05
    done
    return 1
}

# A client that died on a signal is a failure even if it printed its success
# line first.  timeout(1) reports 124 when it stops the client itself.
check_client() { # name rc
    local name="$1" rc="$2"
    if [ "$rc" -gt 128 ] && [ "$rc" -ne 143 ]; then
        echo "  FAIL: $name: the client died on signal $((rc - 128))"
        sed 's/^/  /' "$WORK/$name.client" | tail -20
        exit 1
    fi
}
# The compositor exits 2 for a bad input script, 3 for a "wait" step that timed
# out and 4 for scripted input with no window to send it to; see
# tools/headless-compositor.c.
check_compositor() { # name rc
    local name="$1" rc="$2" why=
    case "$rc" in
        2) why="the input script could not be read or parsed" ;;
        3) why="a wait step in the input script timed out" ;;
        4) why="the script had input to send but no window was ever mapped" ;;
        *) return 0 ;;
    esac
    echo "  FAIL: $name: $why"
    sed 's/^/  /' "$WORK/$name.err" | tail -20
    exit 1
}

# run_headless NAME SOCKET SIZE OUTPUT CLIENT [ARGS...]
#   Start a headless compositor (input script from $INPUT, timeout from
#   $HC_TIMEOUT, extra options such as --no-decoration from $HC_OPTS), run the
#   client against it, and wait for the compositor to take its screenshot.
#   Output goes to $WORK/NAME.{client,err,ready}.
run_headless() {
    local name="$1" sock="$2" size="$3" out="$4"; shift 4
    local ready="$WORK/$name.ready" input_args=() rc=0 hcrc=0
    [ -n "${INPUT:-}" ] && input_args=(--input "$INPUT")
    # shellcheck disable=SC2086  # HC_OPTS is a list of words
    XDG_RUNTIME_DIR="$RUNTIME" "$BUILD/headless-compositor" \
        --socket "$sock" --size "$size" --timeout "${HC_TIMEOUT:-2}" \
        --output "$out" ${HC_OPTS:-} \
        "${input_args[@]}" \
        >"$ready" 2>"$WORK/$name.err" &
    local hc=$!
    wait_ready "$ready" || true
    XDG_RUNTIME_DIR="$RUNTIME" WAYLAND_DISPLAY="$sock" \
        LD_LIBRARY_PATH="$LIBPATH:${LD_LIBRARY_PATH:-}" \
        timeout 20 "$@" >"$WORK/$name.client" 2>&1 || rc=$?
    wait "$hc" 2>/dev/null || hcrc=$?
    check_client "$name" "$rc"
    check_compositor "$name" "$hcrc"
}

# One client is a plain Wayland peer (the "mousepad/Konsole" side), the other
# an X client using the shim; both run against the same compositor.
run_clip_case() { # name, timeout, server-cmd, client-cmd, expected
    local name="$1" tmo="$2" server="$3" client="$4" expect="$5"
    local sock="mwclip$name"
    XDG_RUNTIME_DIR="$RUNTIME" "$BUILD/headless-compositor" \
        --socket "$sock" --size 400x300 --timeout "$tmo" \
        --output "$WORK/$name.png" \
        >"$WORK/$name.ready" 2>"$WORK/$name.hc" &
    local hc=$!
    wait_ready "$WORK/$name.ready" || true
    XDG_RUNTIME_DIR="$RUNTIME" WAYLAND_DISPLAY="$sock" \
        LD_LIBRARY_PATH="$LIBPATH:${LD_LIBRARY_PATH:-}" \
        eval "$server" >"$WORK/$name.server" 2>&1 &
    local sp=$!
    wait_for_line "$WORK/$name.server" '^(OWNING|OFFERED)$'
    XDG_RUNTIME_DIR="$RUNTIME" WAYLAND_DISPLAY="$sock" \
        LD_LIBRARY_PATH="$LIBPATH:${LD_LIBRARY_PATH:-}" \
        eval "$client" >"$WORK/$name.client" 2>&1 || true
    wait "$sp" 2>/dev/null || true
    wait "$hc" 2>/dev/null || true
    grep -q "$expect" "$WORK/$name.client"
}

# Run the test named on the command line: t_<name>, with - mapped to _.
mw_main() {
    [ $# -eq 1 ] || { echo "usage: $0 TEST" >&2; exit 2; }
    local fn="t_${1//-/_}"
    declare -F "$fn" >/dev/null || { echo "$0: no test '$1'" >&2; exit 2; }
    "$fn"
}
