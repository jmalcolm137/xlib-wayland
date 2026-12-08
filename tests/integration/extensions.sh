#!/usr/bin/env bash
# extensions.sh — integration tests: the extension facades (XFIXES, Xext, Composite, Render, Xft, Xinerama).
# Usage: extensions.sh TEST   (see tests/integration/lib.sh)
source "$(dirname -- "${BASH_SOURCE[0]}")/lib.sh"

t_xfixes() {
    say "XFIXES owner-change notification and Xcursor facades"
    # GDK links libXfixes/libXcursor; the shim supplies its own facades (installed
    # over the host's sonames).  A raw-Xlib client exercises both: registering for
    # a selection's owner changes must yield an XFixesSelectionNotify (which GDK
    # turns into a clipboard owner-change), and the themed/image cursor loads must
    # return real X cursors.
    XFSOCK="mwfx$$"
    XDG_RUNTIME_DIR="$RUNTIME" "$BUILD/headless-compositor" \
        --socket "$XFSOCK" --size 200x200 --timeout 6 \
        --output "$WORK/xfixes.png" >"$WORK/xfixes.ready" 2>"$WORK/xfixes.hc" &
    XFHC=$!
    for _ in $(seq 1 100); do
        grep -q READY "$WORK/xfixes.ready" 2>/dev/null && break; sleep 0.05
    done
    XDG_RUNTIME_DIR="$RUNTIME" WAYLAND_DISPLAY="$XFSOCK" \
        LD_LIBRARY_PATH="$LIBPATH:${LD_LIBRARY_PATH:-}" \
        "$BUILD/xfixes_x" >"$WORK/xfixes.out" 2>&1 && XF=0 || XF=$?
    kill "$XFHC" 2>/dev/null || true
    wait "$XFHC" 2>/dev/null || true
    if [ "$XF" = 0 ] && grep -q 'XFIXES:GOT' "$WORK/xfixes.out" \
       && grep -Eq 'XCURSOR:.* shape=[1-9][0-9]* image=[1-9][0-9]*' "$WORK/xfixes.out"; then
        echo "  ok   XFIXES reported the owner change; Xcursor loaded cursors"
    else
        echo "  FAIL: XFIXES/Xcursor facades"
        sed 's/^/  /' "$WORK/xfixes.out"
        exit 1
    fi
}

t_xext() {
    say "libXext facade: MIT-SHM blit, Sync, and XShape"
    # The shim installs its own libXext.so.6: SHM/Sync come from the facade, XShape
    # resolves through to the shim's libX11.  extutil must stay faithful for the
    # libXi/libXtst clients the matrix runs (xinput, xdpyinfo).
    XE_SOCK="mwext$$"
    XDG_RUNTIME_DIR="$RUNTIME" "$BUILD/headless-compositor" \
        --socket "$XE_SOCK" --size 200x200 --timeout 6 \
        --output "$WORK/xext.png" >"$WORK/xext.ready" 2>"$WORK/xext.hc" &
    XEHC=$!
    for _ in $(seq 1 100); do
        grep -q READY "$WORK/xext.ready" 2>/dev/null && break; sleep 0.05
    done
    LD_LIBRARY_PATH="$LIBPATH:${LD_LIBRARY_PATH:-}" \
        XDG_RUNTIME_DIR="$RUNTIME" WAYLAND_DISPLAY="$XE_SOCK" \
        "$BUILD/xext_x" >"$WORK/xext.out" 2>&1 && XE=0 || XE=$?
    kill "$XEHC" 2>/dev/null || true
    wait "$XEHC" 2>/dev/null || true
    if [ "$XE" = 0 ] && grep -Eq \
       'XEXT:shm=1 ver=[0-9.]+ pixmaps=[01] put=1 sync=1 sver=[0-9.]+ shape=1' \
       "$WORK/xext.out"; then
        echo "  ok   libXext: SHM round trip, Sync present, XShape via libX11"
    else
        echo "  FAIL: libXext facade"
        sed 's/^/  /' "$WORK/xext.out"
        exit 1
    fi
}

t_composite() {
    say "compositing: depth-32 ARGB visual, _NET_WM_CM_S0, XComposite/XDamage"
    # The shim owns _NET_WM_CM_S0 so GDK considers the screen composited, exposes a
    # depth-32 ARGB visual so GTK can request RGBA windows, preserves alpha through
    # drawing, and provides XComposite/XDamage (redirect no-op, damage from the
    # shim's own damage).
    CP_SOCK="mwcp$$"
    XDG_RUNTIME_DIR="$RUNTIME" "$BUILD/headless-compositor" \
        --socket "$CP_SOCK" --size 200x200 --timeout 6 \
        --output "$WORK/composite.png" >"$WORK/composite.ready" 2>"$WORK/composite.hc" &
    CPHC=$!
    for _ in $(seq 1 100); do
        grep -q READY "$WORK/composite.ready" 2>/dev/null && break; sleep 0.05
    done
    LD_LIBRARY_PATH="$LIBPATH:${LD_LIBRARY_PATH:-}" \
        XDG_RUNTIME_DIR="$RUNTIME" WAYLAND_DISPLAY="$CP_SOCK" \
        "$BUILD/composite_x" >"$WORK/composite.out" 2>&1 && CP=0 || CP=$?
    kill "$CPHC" 2>/dev/null || true
    wait "$CPHC" 2>/dev/null || true
    if [ "$CP" = 0 ] && grep -Eq \
       'COMPOSITE:rgba=1 cm=1 composite=1 xcomp=0.4 damage=1 renderfmt=1 alpha=[0-9a-e][0-9a-f] notify=1' \
       "$WORK/composite.out"; then
        echo "  ok   depth-32 visual, composited screen, alpha preserved, damage delivered"
    else
        echo "  FAIL: compositing path"
        sed 's/^/  /' "$WORK/composite.out"
        exit 1
    fi
}

t_xft_render() {
    say "Xft Render-level entry points draw through a Picture"
    XFR_SOCK="mwfr$$"
    XDG_RUNTIME_DIR="$RUNTIME" "$BUILD/headless-compositor" \
        --socket "$XFR_SOCK" --size 200x200 --timeout 6 \
        --output "$WORK/xftrender.png" >"$WORK/xftrender.ready" 2>"$WORK/xftrender.hc" &
    XFRHC=$!
    for _ in $(seq 1 100); do
        grep -q READY "$WORK/xftrender.ready" 2>/dev/null && break; sleep 0.05
    done
    LD_LIBRARY_PATH="$LIBPATH:${LD_LIBRARY_PATH:-}" \
        XDG_RUNTIME_DIR="$RUNTIME" WAYLAND_DISPLAY="$XFR_SOCK" \
        timeout 8 "$BUILD/xftrender_x" >"$WORK/xftrender.out" 2>&1 && XFRC=0 || XFRC=$?
    kill "$XFRHC" 2>/dev/null || true
    wait "$XFRHC" 2>/dev/null || true
    if [ "$XFRC" = 0 ] && grep -q 'XFT:glyph=[1-9][0-9]* red=1' "$WORK/xftrender.out"; then
        echo "  ok   XftGlyphSpecRender drew through the destination Picture"
    else
        echo "  FAIL: Xft Render entry points"
        sed 's/^/  /' "$WORK/xftrender.out"
        exit 1
    fi
}

t_xinerama() {
    say "Xinerama reports the Wayland output"
    XIN_SOCK="mwin$$"
    XDG_RUNTIME_DIR="$RUNTIME" "$BUILD/headless-compositor" \
        --socket "$XIN_SOCK" --size 200x200 --timeout 6 \
        --output "$WORK/xinerama.png" >"$WORK/xinerama.ready" 2>"$WORK/xinerama.hc" &
    XINHC=$!
    for _ in $(seq 1 100); do
        grep -q READY "$WORK/xinerama.ready" 2>/dev/null && break; sleep 0.05
    done
    LD_LIBRARY_PATH="$LIBPATH:${LD_LIBRARY_PATH:-}" \
        XDG_RUNTIME_DIR="$RUNTIME" WAYLAND_DISPLAY="$XIN_SOCK" \
        timeout 8 "$BUILD/xinerama_x" >"$WORK/xinerama.out" 2>&1 && XINC=0 || XINC=$?
    kill "$XINHC" 2>/dev/null || true
    wait "$XINHC" 2>/dev/null || true
    if [ "$XINC" = 0 ] && grep -q 'XINERAMA:ext=1 ver=1.1 active=1 n=1 screen0=200x200+0+0 root=200x200' \
       "$WORK/xinerama.out"; then
        echo "  ok   XineramaQueryScreens reports the output"
    else
        echo "  FAIL: Xinerama"
        sed 's/^/  /' "$WORK/xinerama.out"
        exit 1
    fi
}

t_render_extra() {
    say "clip masks, a transformed masked composite, and XIGetSelectedEvents"
    RX_SOCK="mwrx$$"
    XDG_RUNTIME_DIR="$RUNTIME" "$BUILD/headless-compositor" \
        --socket "$RX_SOCK" --size 200x200 --timeout 8 \
        --output "$WORK/rx.png" >"$WORK/rx.ready" 2>"$WORK/rx.hc" &
    RXHC=$!
    for _ in $(seq 1 100); do
        grep -q READY "$WORK/rx.ready" 2>/dev/null && break; sleep 0.05
    done
    LD_LIBRARY_PATH="$LIBPATH:${LD_LIBRARY_PATH:-}" \
        XDG_RUNTIME_DIR="$RUNTIME" WAYLAND_DISPLAY="$RX_SOCK" \
        timeout 8 "$BUILD/render_extra_x" >"$WORK/rx.out" 2>&1 && RXC=0 || RXC=$?
    kill "$RXHC" 2>/dev/null || true
    wait "$RXHC" 2>/dev/null || true
    if [ "$RXC" = 0 ] && \
       grep -q 'RENDERX:RESULT clipcore=1 cliprender=1 dstxform=1 xisel=1 xftrender=1' "$WORK/rx.out"; then
        echo "  ok   clip masks, transformed masked composite, Xft Render-level glyphs and XIGetSelectedEvents"
    else
        echo "  FAIL: Render clip masks / destination transform / XI2 selection"
        sed 's/^/  /' "$WORK/rx.out"
        exit 1
    fi
}

t_xft() {
    say "Xft text, pictures and Region clipping"
    need_pil
    # The matrix only reaches Xft through xclock's face.  This covers Xft text
    # (glyph sets; upstream libXft picks its source from XRenderQueryVersion, which
    # only arrives through Xlib's async reply handler), XftDrawRect, and
    # XftDrawPicture/XftDrawSrcPicture + XRenderSetPictureClipRegion (libXrender
    # reads the private Region layout as BOX, so a mirror stored as XRectangle gave
    # a degenerate clip and blanked the drawing).
    HC_TIMEOUT=4 run_headless xft mwxft 360x260 "$WORK/xft.png" "$BUILD/test_xft"
    python3 - "$WORK/xft.png" <<'PY'
import sys
from PIL import Image
im = Image.open(sys.argv[1]).convert('RGB')
w, h = im.size
dark = lambda p: sum(p) < 3 * 128
red  = lambda p: p[0] > 150 and p[1] < 100 and p[2] < 100
def ink(x0, x1, y0, y1, pred):
    return sum(1 for y in range(y0, min(y1, h)) for x in range(x0, min(x1, w))
               if pred(im.getpixel((x, y))))
text = ink(0, w, 0, 55, dark)
redbox = ink(0, w, 55, 85, red)
inside = ink(0, 150, 100, 175, dark)
outside = ink(150, w, 100, 175, dark)
ok = text > 100 and redbox > 200 and inside > 500 and outside == 0
print(("  ok   " if ok else "  FAIL ") +
      "Xft text, XftDrawRect and a Region-clipped triangle "
      "(text=%d red=%d inside=%d outside=%d)" %
      (text, redbox, inside, outside))
sys.exit(0 if ok else 1)
PY
}

mw_main "$@"
