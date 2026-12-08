#!/usr/bin/env bash
# xlib.sh — integration tests: core Xlib behaviour against the headless compositor.
# Usage: xlib.sh TEST   (see tests/integration/lib.sh)
source "$(dirname -- "${BASH_SOURCE[0]}")/lib.sh"

t_draw() {
    say "headless render test (Xlib) and its pixels"
    need_pil
    run_headless draw mwdraw 640x400 "$WORK/draw.png" "$BUILD/test_draw" 5
    grep -q 'captured' "$WORK/draw.err" && echo "  captured frame" || { echo "  FAIL: no frame"; exit 1; }
    python3 - "$WORK/draw.png" <<'PY'
import sys
from PIL import Image
im = Image.open(sys.argv[1]).convert('RGBA')
def near(a, b, tol=6): return all(abs(x-y) <= tol for x, y in zip(a[:3], b[:3]))
# If the compositor offers no server-side decorations, the shim draws a
# client-side titlebar and insets the X content below it.
csd = sum(im.getpixel((5,5))[:3]) < 200 and im.getpixel((5,5))[:3] != (255,255,255)
off = 24 if csd else 0
print("  client-side titlebar inset: %d" % off)
checks = {
    "white background  (460,150)": ((460,150+off), (255,255,255)),
    "red filled rect   (60,60)":   ((60,60+off),   (204,0,0)),
    "white (outside)   (160,60)":  ((160,60+off),  (255,255,255)),
    "blue filled arc   (265,75)":  ((265,75+off),  (0,0,204)),
    "green polygon     (405,100)": ((405,100+off), (0,136,0)),
    "XPutImage gradient(60,200)":  ((60,200+off),  (38,85,128)),
}
bad = 0
for name, (pt, want) in checks.items():
    got = im.getpixel(pt)
    ok = near(got, want)
    print(("  ok   " if ok else "  FAIL ") + name + " -> " + str(got))
    bad += 0 if ok else 1
# X pixel-grid: the drawn line must land exactly on content row 260
dark260 = sum(1 for x in range(40,480) if im.getpixel((x,260+off))[0] < 128)
print(("  ok   " if dark260 > 300 else "  FAIL ") + "line on pixel row y=260 (%d px)" % dark260)
bad += 0 if dark260 > 300 else 1
sys.exit(1 if bad else 0)
PY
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
        "$BUILD/session_x" >"$WORK/sess.out" 2>&1 &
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
        "$BUILD/xembed_x" >"$WORK/xembed.out" 2>&1 && XERC=0 || XERC=$?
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
    # drawing its own titlebar and insetting the X content below it.  HC_NO_DECO
    # makes the test compositor behave like one of those.
    HC_NO_DECO=1 run_headless draw-csd mwdrawcsd 640x400 "$WORK/draw-csd.png" \
        "$BUILD/test_draw" 5
    python3 - "$WORK/draw-csd.png" <<'PY'
import sys
from PIL import Image
im = Image.open(sys.argv[1]).convert('RGBA')
w, h = im.size
top = im.getpixel((5, 5))[:3]
# The drawn titlebar is dark; the X content below it starts at y=24.
body = im.getpixel((5, 100))[:3]
ok = sum(top) < 200 and sum(body) >= 600
print(("  ok   " if ok else "  FAIL ") +
      "client-side titlebar present: top=%s content=%s" % (top, body))
sys.exit(0 if ok else 1)
PY
}

mw_main "$@"
