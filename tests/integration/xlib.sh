#!/usr/bin/env bash
# xlib.sh — integration tests: core Xlib behaviour against the headless compositor.
# Usage: xlib.sh TEST   (see tests/integration/lib.sh)
source "$(dirname -- "${BASH_SOURCE[0]}")/lib.sh"

t_draw() {
    say "headless render test (Xlib) and its pixels"
    need_pil
    run_headless draw mwdraw 640x400 "$WORK/draw.png" "$BUILD/test_draw" 5
    grep -q 'captured' "$WORK/draw.err" && echo "  captured frame" || { echo "  FAIL: no frame"; exit 1; }
    pixcheck draw "$WORK/draw.png"
}

t_session() {
    say "X11 session protocol relayed across shim processes"
    # A client opts into WM_SAVE_YOURSELF / WM_DELETE_WINDOW via WM_PROTOCOLS; a
    # session manager in another process relays "save"/"close" over the shim's
    # session socket and the client receives the ClientMessages.
    SSOCK="mwss$$"
    XDG_RUNTIME_DIR="$RUNTIME" "$BUILD/headless-compositor" \
        --socket "$SSOCK" --size 200x200 --timeout 10 \
        --output "$WORK/sess.png" >"$WORK/sess.ready" 2>"$WORK/sess.hc" &
    SSHC=$!
    for _ in $(seq 1 100); do
        grep -q READY "$WORK/sess.ready" 2>/dev/null && break; sleep 0.05
    done
    XLIB_WAYLAND_SESSION=1 LD_LIBRARY_PATH="$LIBPATH:${LD_LIBRARY_PATH:-}" \
        XDG_RUNTIME_DIR="$RUNTIME" WAYLAND_DISPLAY="$SSOCK" \
        "$BUILD/test_session" >"$WORK/sess.out" 2>&1 &
    SSP=$!
    for _ in $(seq 1 100); do
        grep -q SESSION:READY "$WORK/sess.out" 2>/dev/null && break; sleep 0.05
    done
    XDG_RUNTIME_DIR="$RUNTIME" "$BUILD/mw-session" save >>"$WORK/sess.out" 2>&1
    for _ in $(seq 1 100); do
        grep -q SESSION:SAVE "$WORK/sess.out" 2>/dev/null && break; sleep 0.05
    done
    XDG_RUNTIME_DIR="$RUNTIME" "$BUILD/mw-session" close >>"$WORK/sess.out" 2>&1
    for _ in $(seq 1 100); do
        grep -q SESSION:RESULT "$WORK/sess.out" 2>/dev/null && break; sleep 0.05
    done
    kill "$SSP" "$SSHC" 2>/dev/null || true
    wait "$SSHC" 2>/dev/null || true
    if grep -q 'SESSION:RESULT save=1 close=1' "$WORK/sess.out"; then
        echo "  ok   WM_SAVE_YOURSELF and WM_DELETE_WINDOW relayed across processes"
    else
        echo "  FAIL: session protocol"
        sed 's/^/  /' "$WORK/sess.out"
        exit 1
    fi
}

t_xembed() {
    say "XEmbed primitives (reparent + _XEMBED message)"
    # Cross-process XEmbed is impossible under Wayland (no cross-client surface
    # embedding); this exercises the same-process primitives: XReparentWindow moves
    # the plug into the socket and emits ReparentNotify, and XSendEvent delivers the
    # _XEMBED ClientMessage.
    XE_SOCK="mwxe$$"
    XDG_RUNTIME_DIR="$RUNTIME" "$BUILD/headless-compositor" \
        --socket "$XE_SOCK" --size 200x200 --timeout 8 \
        --output "$WORK/xembed.png" >"$WORK/xembed.ready" 2>"$WORK/xembed.hc" &
    XEHC=$!
    for _ in $(seq 1 100); do
        grep -q READY "$WORK/xembed.ready" 2>/dev/null && break; sleep 0.05
    done
    LD_LIBRARY_PATH="$LIBPATH:${LD_LIBRARY_PATH:-}" \
        XDG_RUNTIME_DIR="$RUNTIME" WAYLAND_DISPLAY="$XE_SOCK" \
        "$BUILD/test_xembed" >"$WORK/xembed.out" 2>&1 && XERC=0 || XERC=$?
    kill "$XEHC" 2>/dev/null || true
    wait "$XEHC" 2>/dev/null || true
    if [ "$XERC" = 0 ] \
       && grep -q 'XEMBED:reparent=1 geometry=1 message=1 info=1' "$WORK/xembed.out"; then
        echo "  ok   reparent + ReparentNotify, _XEMBED message, _XEMBED_INFO"
    else
        echo "  FAIL: XEmbed primitives"
        sed 's/^/  /' "$WORK/xembed.out"
        exit 1
    fi
}

t_csd() {
    say "client-side decoration fallback (compositor without xdg-decoration)"
    need_pil
    # GNOME/Mutter has no xdg-decoration support, so the shim has to fall back to
    # drawing its own titlebar and insetting the X content below it.  --no-decoration
    # makes the test compositor behave like one of those.
    HC_OPTS="--no-decoration" run_headless draw-csd mwdrawcsd 640x400 "$WORK/draw-csd.png" \
        "$BUILD/test_draw" 5
    pixcheck csd "$WORK/draw-csd.png"
}

mw_main "$@"
