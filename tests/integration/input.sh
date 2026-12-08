#!/usr/bin/env bash
# input.sh — integration tests: input: XInput2, XIM, the wheel and key repeat.
# Usage: input.sh TEST   (see tests/integration/lib.sh)
source "$(dirname -- "${BASH_SOURCE[0]}")/lib.sh"

t_xi2_touch() {
    say "XInput2 touch bridged from Wayland"
    # The seat advertises touch, so the shim exposes a touch device (with an
    # XITouchClassInfo) via XIQueryDevice and delivers XI_TouchBegin/Update/End
    # from a Wayland touch sequence to the window that selected them.
    XI_SOCK="mwxi$$"
    printf 'sleep 900\ntouch 100 50\nsleep 900\n' > "$WORK/xi2.input"
    XDG_RUNTIME_DIR="$RUNTIME" "$BUILD/headless-compositor" \
        --socket "$XI_SOCK" --size 200x200 --timeout 8 \
        --output "$WORK/xi2.png" --input "$WORK/xi2.input" \
        >"$WORK/xi2.ready" 2>"$WORK/xi2.hc" &
    XIHC=$!
    for _ in $(seq 1 100); do
        grep -q READY "$WORK/xi2.ready" 2>/dev/null && break; sleep 0.05
    done
    LD_LIBRARY_PATH="$LIBPATH:${LD_LIBRARY_PATH:-}" \
        XDG_RUNTIME_DIR="$RUNTIME" WAYLAND_DISPLAY="$XI_SOCK" \
        "$BUILD/xi2_touch_x" >"$WORK/xi2.out" 2>&1 && XIRC=0 || XIRC=$?
    kill "$XIHC" 2>/dev/null || true
    wait "$XIHC" 2>/dev/null || true
    if [ "$XIRC" = 0 ] \
       && grep -Eq 'XI2:devices=[0-9]+ touchdevice=[1-9][0-9]*' "$WORK/xi2.out" \
       && grep -q 'XI2:RESULT begin=1 update=1 end=1' "$WORK/xi2.out"; then
        echo "  ok   XInput2 touch device + XI_TouchBegin/Update/End from Wayland"
    else
        echo "  FAIL: XInput2 touch"
        sed 's/^/  /' "$WORK/xi2.out"
        exit 1
    fi
}

t_xi2_events() {
    say "XInput2 pointer and keyboard events from Wayland"
    XI2E_SOCK="mwxe$$"
    printf 'sleep 900\nmotion 100 50\nsleep 300\nbutton press left\nbutton release left\nsleep 300\nkey press 30\nkey release 30\nsleep 900\n' \
        > "$WORK/xi2e.input"
    XDG_RUNTIME_DIR="$RUNTIME" "$BUILD/headless-compositor" \
        --socket "$XI2E_SOCK" --size 200x200 --timeout 8 \
        --output "$WORK/xi2e.png" --input "$WORK/xi2e.input" \
        >"$WORK/xi2e.ready" 2>"$WORK/xi2e.hc" &
    XI2EHC=$!
    for _ in $(seq 1 100); do
        grep -q READY "$WORK/xi2e.ready" 2>/dev/null && break; sleep 0.05
    done
    LD_LIBRARY_PATH="$LIBPATH:${LD_LIBRARY_PATH:-}" \
        XDG_RUNTIME_DIR="$RUNTIME" WAYLAND_DISPLAY="$XI2E_SOCK" \
        timeout 8 "$BUILD/xi2_event_x" >"$WORK/xi2e.out" 2>&1 && XI2EC=0 || XI2EC=$?
    kill "$XI2EHC" 2>/dev/null || true
    wait "$XI2EHC" 2>/dev/null || true
    if [ "$XI2EC" = 0 ] && grep -q 'XI2EV:RESULT motion=1 button=1 release=1 key=1' \
       "$WORK/xi2e.out"; then
        echo "  ok   XI_Motion / Button / Key events delivered"
    else
        echo "  FAIL: XInput2 pointer/keyboard events"
        sed 's/^/  /' "$WORK/xi2e.out"
        exit 1
    fi
}

t_xim() {
    say "XIM bridge (zwp_text_input_v3 preedit + commit)"
    # The headless compositor's text-input server sends a canned preedit and then a
    # canned commit once the input context is focused; test_xim registers preedit
    # callbacks and reads the commit back through XmbLookupString.
    HC_TIMEOUT=6 run_headless xim mwxim 400x300 "$WORK/xim.png" "$BUILD/test_xim"
    sed 's/^/  /' "$WORK/xim.client" || true
    if grep -q '^XIM:COMMIT' "$WORK/xim.client" \
       && grep -q 'XIM:RESULT start=1 draw=1 done=1' "$WORK/xim.client"; then
        echo "  ok   preedit callbacks fired and the commit came back as UTF-8"
    else
        echo "  FAIL: XIM bridge did not deliver preedit and commit"
        exit 1
    fi
}

t_xim_position() {
    say "XIM over-the-spot preedit (XIMPreeditPosition)"
    need_pil
    # HC_IME_COMMIT="" makes the compositor hold the preedit so the shim's own
    # drawing of the composing string can be captured and checked.
    HC_IME_COMMIT= HC_TIMEOUT=6 run_headless xim-pos mwximpos 400x300 \
        "$WORK/xim-pos.png" "$BUILD/test_xim" position
    python3 - "$WORK/xim-pos.png" <<'PY'
import sys
from PIL import Image
im = Image.open(sys.argv[1]).convert('RGB')
px = im.load(); w, h = im.size
# The spot is (20,40); the shim paints the preedit string there.
n = sum(1 for y in range(20, min(55, h)) for x in range(15, min(150, w))
        if sum(px[x, y]) < 720)
print(("  ok   " if n > 20 else "  FAIL ") +
      "shim drew the preedit at the spot (%d non-white px)" % n)
sys.exit(0 if n > 20 else 1)
PY
}

t_wheel() {
    say "the mouse wheel maps to buttons 4/5 and 6/7"
    # Wayland delivers scroll on wl_pointer.axis; X clients expect the wheel
    # buttons instead (4/5 vertical, 6/7 horizontal).  The shim used to ignore the
    # sign, so every scroll went one way.  tests/wheel.input sends two detents
    # down, one up and one right.
    INPUT="$ROOT/tests/wheel.input" HC_TIMEOUT=6 \
        run_headless wheel mwwheel 400x300 "$WORK/wheel.png" "$BUILD/test_wheel"
    if grep -q 'all checks passed' "$WORK/wheel.client"; then
        echo "  ok   down/up/right became buttons 5/4/7"
    else
        echo "  FAIL: wheel buttons wrong"
        sed 's/^/  /' "$WORK/wheel.client" | head
        exit 1
    fi
}

t_repeat() {
    say "key repeat is paced by the fd the client waits on"
    # libXt waits in select() on ConnectionNumber(dpy) -- the macro, which reads
    # dpy->fd -- and only then calls into Xlib.  The shim points dpy->fd at a pipe
    # its helper thread signals at each repeat deadline; without that a held key
    # only repeated when unrelated Wayland traffic arrived (2-9 repeats instead of
    # the ~33 a 25/s rate over the 1.5s hold implies).
    INPUT="$ROOT/tests/repeat.input" HC_TIMEOUT=6 \
        run_headless repeat mwrepeat 400x300 "$WORK/repeat.png" "$BUILD/test_repeat"
    if grep -q 'all checks passed' "$WORK/repeat.client"; then
        echo "  ok   $(cat "$WORK/repeat.client")"
    else
        echo "  FAIL: key repeat not paced"
        sed 's/^/  /' "$WORK/repeat.client" | head
        exit 1
    fi
}

mw_main "$@"
