#!/usr/bin/env bash
# dnd.sh — integration tests: XDND <-> Wayland drag and drop.
# Usage: dnd.sh TEST   (see tests/integration/lib.sh)
source "$(dirname -- "${BASH_SOURCE[0]}")/lib.sh"

t_xdnd_wl_to_x() {
    say "XDND: a Wayland drag drops onto an X XDND target"
    # The drag source (clip_wl) starts a Wayland drag; the target is a real X client
    # advertising XdndAware.  The shim presents the drag as XDND (Enter/Position/
    # Drop), serves XdndSelection from the dragged bytes, and the target prints what
    # it received.  The compositor's input script moves over the target and releases
    # to drop; it gates the script on the target's window, so wait for that.
    XDNDSOCK="mwxdnd$$"
    printf 'sleep 1500\nmotion 100 50\nsleep 800\nbutton press left\nbutton release left\nsleep 1500\n' \
        > "$WORK/xdnd.input"
    XDG_RUNTIME_DIR="$RUNTIME" "$BUILD/headless-compositor" --trace \
        --socket "$XDNDSOCK" --size 400x300 --timeout 8 \
        --output "$WORK/xdnd.png" --input "$WORK/xdnd.input" \
        >"$WORK/xdnd.ready" 2>"$WORK/xdnd.hc" &
    XDNDHC=$!
    for _ in $(seq 1 100); do
        grep -q READY "$WORK/xdnd.ready" 2>/dev/null && break; sleep 0.05
    done
    XDG_RUNTIME_DIR="$RUNTIME" WAYLAND_DISPLAY="$XDNDSOCK" \
        LD_LIBRARY_PATH="$LIBPATH:${LD_LIBRARY_PATH:-}" \
        "$BUILD/xdnd_target_x" >"$WORK/xdnd.target" 2>&1 &
    XDNDTX=$!
    for _ in $(seq 1 200); do
        grep -q 'HC: script start' "$WORK/xdnd.hc" 2>/dev/null && break; sleep 0.05
    done
    XDG_RUNTIME_DIR="$RUNTIME" WAYLAND_DISPLAY="$XDNDSOCK" \
        LD_LIBRARY_PATH="$LIBPATH:${LD_LIBRARY_PATH:-}" \
        "$BUILD/clip_wl" drag text/uri-list "file:///tmp/xdnd-target" >"$WORK/xdnd.wl" 2>&1 &
    XDNDWL=$!
    for _ in $(seq 1 200); do
        grep -q 'XDND:GOT\|XDND:NONE' "$WORK/xdnd.target" 2>/dev/null && break; sleep 0.05
    done
    kill "$XDNDTX" "$XDNDWL" "$XDNDHC" 2>/dev/null || true
    wait "$XDNDHC" 2>/dev/null || true
    if grep -q 'XDND:GOT file:///tmp/xdnd-target' "$WORK/xdnd.target"; then
        echo "  ok   the X XDND target received the Wayland drag's data"
    else
        echo "  FAIL: XDND drop did not deliver"
        sed 's/^/  /' "$WORK/xdnd.target"
        exit 1
    fi
}

t_xdnd_x_to_wl() {
    say "XDND: an X drag drops onto a Wayland target"
    # The reverse direction.  A raw-Xlib client owns XdndSelection (which is what
    # GDK does when a drag starts) and serves a target; the shim notices, asks for
    # the target list, drives a Wayland drag, and serves the data by converting
    # XdndSelection.  A Wayland drop target receives it.  Start the target second so
    # it is the most recently mapped toplevel (what the compositor routes to).
    XSRCSOCK="mwxsrc$$"
    printf 'sleep 2500\nmotion 100 50\nsleep 800\nbutton press left\nbutton release left\nsleep 1500\n' \
        > "$WORK/xsrc.input"
    XDG_RUNTIME_DIR="$RUNTIME" "$BUILD/headless-compositor" --trace \
        --socket "$XSRCSOCK" --size 400x300 --timeout 8 \
        --output "$WORK/xsrc.png" --input "$WORK/xsrc.input" \
        >"$WORK/xsrc.ready" 2>"$WORK/xsrc.hc" &
    XSRCHC=$!
    for _ in $(seq 1 100); do
        grep -q READY "$WORK/xsrc.ready" 2>/dev/null && break; sleep 0.05
    done
    XDG_RUNTIME_DIR="$RUNTIME" WAYLAND_DISPLAY="$XSRCSOCK" \
        LD_LIBRARY_PATH="$LIBPATH:${LD_LIBRARY_PATH:-}" \
        "$BUILD/xdnd_source_x" >"$WORK/xsrc.src" 2>&1 &
    XSRC=$!
    # The source's window must be up before the target's, which the
    # compositor then treats as the window under the pointer.
    wait_for_line "$WORK/xsrc.hc" 'HC: script start'
    XDG_RUNTIME_DIR="$RUNTIME" WAYLAND_DISPLAY="$XSRCSOCK" \
        LD_LIBRARY_PATH="$LIBPATH:${LD_LIBRARY_PATH:-}" \
        "$BUILD/dnd_target_wl" >"$WORK/xsrc.tgt" 2>&1 &
    XSRCT=$!
    for _ in $(seq 1 300); do
        grep -q 'WLDRAG:GOT\|WLDRAG:NONE\|WLDRAG:TIMEOUT' "$WORK/xsrc.tgt" 2>/dev/null && break; sleep 0.05
    done
    kill "$XSRC" "$XSRCT" "$XSRCHC" 2>/dev/null || true
    wait "$XSRCHC" 2>/dev/null || true
    if grep -q 'WLDRAG:GOT file:///tmp/from-x' "$WORK/xsrc.tgt"; then
        echo "  ok   the Wayland target received the X drag's data"
    else
        echo "  FAIL: X->Wayland XDND drop did not deliver"
        sed 's/^/  /' "$WORK/xsrc.tgt"
        exit 1
    fi
}

mw_main "$@"
