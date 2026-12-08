#!/usr/bin/env bash
# clients.sh — integration tests: real X11 programs (xev, xdpyinfo, xinput,
# setxkbmap, XV, an Xt program and the client matrix).  Each is skipped when
# the program is not installed (or, for Xt, when MW_APPS_PREFIX has no libXt).
# Usage: clients.sh TEST   (see tests/integration/lib.sh)
source "$(dirname -- "${BASH_SOURCE[0]}")/lib.sh"

# A client from the apps prefix if it has one, else the system's.
find_client() { # name
    local p="${APPS:+$APPS/bin/$1}"
    if [ -n "$p" ] && [ -x "$p" ]; then echo "$p"; else command -v "$1" || true; fi
}

t_xev() {
    say "xev reports the events it selects"
    # xev exists to print every event it receives, so it is a direct check that
    # the shim delivers what a real X server would for a map/enter/motion/
    # button/key sequence -- including the KeymapNotify that X follows a FocusIn
    # with, and the LeaveNotify when the pointer leaves.
    local xev; xev="$(find_client xev)"
    [ -n "$xev" ] || skip "xev is not installed"
    printf 'sleep 1500\nmotion 90 90\nsleep 300\nbutton press left\nsleep 150\nbutton release left\nsleep 200\nkey press 38\nsleep 120\nkey release 38\nsleep 200\nmotion 380 280\nsleep 300\nmotion 20 20\nsleep 1200\n' > "$WORK/xev.input"
    INPUT="$WORK/xev.input" HC_TIMEOUT=8 \
        run_headless xev mwxev 400x300 "$WORK/xev.png" "$xev"
    local missing= e
    for e in Expose PropertyNotify FocusIn KeymapNotify EnterNotify LeaveNotify \
             MotionNotify ButtonPress ButtonRelease KeyPress KeyRelease; do
        grep -q "^$e event" "$WORK/xev.client" || missing="$missing $e"
    done
    if [ -n "$missing" ]; then
        sed 's/^/  /' "$WORK/xev.client" | head -20
        fail "xev never saw:$missing"
    fi
    echo "  ok   expose, focus, keymap, crossing, motion, button and key events"
}

t_xdpyinfo() {
    say "xdpyinfo queries the shim"
    # xdpyinfo drives the display/screen/visual and extension queries through
    # libX11 (and pulls in libXtst for XTest), so it is the broadest API query
    # client we run.  It opens no window: check the report is complete instead.
    local xdpy; xdpy="$(find_client xdpyinfo)"
    [ -n "$xdpy" ] || skip "xdpyinfo is not installed"
    run_headless xdpyinfo mwxdpy 640x480 "$WORK/xdpyinfo.png" "$xdpy"
    local missing= line
    for line in "version number" "vendor string:" "maximum request size" \
                "motion buffer size" "keycode range" "number of extensions" \
                "default screen number" "number of screens" "dimensions" \
                "depth of root window" "default visual id" \
                "red, green, blue masks"; do
        grep -q "$line" "$WORK/xdpyinfo.client" || missing="$missing '$line'"
    done
    if [ -n "$missing" ]; then
        sed 's/^/  /' "$WORK/xdpyinfo.client" | head -20
        fail "xdpyinfo output lacked:$missing"
    fi
    echo "  ok   display, screen, visual and extension queries all answered"
}

t_xinput() {
    say "xinput enumerates the (virtual) input devices"
    # xinput drives the XInput2 query path through libXi: extension version,
    # XIQueryVersion and XIQueryDevice.  The shim answers those from a synthetic
    # device set (a master pointer/keyboard pair plus XTEST slaves).
    local xinput; xinput="$(find_client xinput)"
    [ -n "$xinput" ] || skip "xinput is not installed"
    run_headless xinput mwxi 400x300 "$WORK/xinput.png" "$xinput" list
    if ! grep -q 'Virtual core' "$WORK/xinput.client"; then
        sed 's/^/  /' "$WORK/xinput.client" | head -10
        fail "xinput could not enumerate the devices"
    fi
    echo "  ok   XIQueryVersion/XIQueryDevice answered (devices listed)"
}

t_setxkbmap() {
    say "setxkbmap reads the layout names"
    # setxkbmap opens the display through XkbOpenDisplay and reads the layout
    # from the _XKB_RULES_NAMES root property, so it exercises both the XKB
    # entry point and the property the shim publishes there.
    local setxkb; setxkb="$(find_client setxkbmap)"
    [ -n "$setxkb" ] || skip "setxkbmap is not installed"
    run_headless setxkbmap mwskb 400x300 "$WORK/setxkbmap.png" "$setxkb" -query
    local missing= line
    for line in "rules:" "model:" "layout:"; do
        grep -q "$line" "$WORK/setxkbmap.client" || missing="$missing '$line'"
    done
    if [ -n "$missing" ]; then
        sed 's/^/  /' "$WORK/setxkbmap.client" | head
        fail "setxkbmap output lacked:$missing"
    fi
    echo "  ok   rules/model/layout read back from _XKB_RULES_NAMES"
}

t_xt() {
    say "headless render test (Xt Intrinsics)"
    build_xt test_xt
    run_headless xt mwxt 500x300 "$WORK/xt.png" "$WORK/test_xt"
    grep -q 'captured' "$WORK/xt.err" || fail "the Xt program produced no frame"
    echo "  ok   captured frame"
}

t_xv() {
    say "XV smoke test"
    need_pil
    local xv_bin="${XV_BIN:-$MW_SRC/xv-build/src/xv}" xv_pic="${XV_PIC:-$MW_SRC/testpic.png}"
    [ -x "$xv_bin" ] && [ -f "$xv_pic" ] || skip "XV is not built at $xv_bin (scripts/build-xv.sh)"
    run_headless xv mwxv 640x480 "$WORK/xv.png" "$xv_bin" "$xv_pic"
    python3 - "$WORK/xv.png" <<'PY'
import sys
from PIL import Image
im = Image.open(sys.argv[1]).convert('RGB')
W = im.size[0]
row = [im.getpixel((x,120))[0] for x in range(0, min(W, 640), 4)]
inc = sum(1 for i in range(1, len(row)) if row[i] >= row[i-1])
print("  XV rendered a gradient: %d/%d monotonic red steps" % (inc, len(row)-1))
sys.exit(0 if inc > len(row) * 0.9 else 1)
PY
}

t_x11_clients() {
    say "real X11 client matrix"
    # Running actual X11 programs is the most effective verification we have;
    # see scripts/run-x11-clients.sh for why a conformance suite does not apply
    # here.  Known gaps are reported but do not fail; a crash always does.
    # Only the shim is swapped in: the clients keep the system's libXt and
    # libXaw (the apps prefix's libXt would look for their app-defaults there).
    MW_BUILD="$BUILD" MW_PREFIX="${APPS:-$WORK/no-prefix}" MW_LIBPATH="$BUILD" \
        MW_RUNTIME="$RUNTIME" "$ROOT/scripts/run-x11-clients.sh"
}

mw_main "$@"
