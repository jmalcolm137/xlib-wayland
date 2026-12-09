#!/usr/bin/env bash
# clipboard.sh — integration tests: the X <-> Wayland clipboard and PRIMARY selection bridges.
# Usage: clipboard.sh TEST   (see tests/integration/lib.sh)
source "$(dirname -- "${BASH_SOURCE[0]}")/lib.sh"

t_clip_x_to_wl() {
    say "clipboard bridge: X selection -> Wayland client"
    if run_clip_case xtowl 8 "$BUILD/clip_x own hello-from-x" \
            "$BUILD/clip_wl receive" "GOT:hello-from-x"; then
        echo "  ok   a Wayland client received the text an X client put on CLIPBOARD"
    else
        echo "  FAIL: Wayland peer did not get the X selection"
        cat "$WORK/xtowl.client"
        exit 1
    fi
}

t_clip_incr() {
    say "clipboard bridge: a large X selection (INCR) -> Wayland client"
    # Over the maximum request size an X owner sends the selection in chunks
    # (ICCCM INCR).  The bridge used to forward the INCR announcement as an
    # empty paste.
    if run_clip_case xtowlincr 10 "$BUILD/clip_x own-incr 300000" \
            "$BUILD/clip_wl receive-check" "GOT-BYTES:300000 OK"; then
        echo "  ok   a Wayland client received all 300000 bytes of an INCR transfer"
    else
        echo "  FAIL: INCR selection did not arrive whole"
        cat "$WORK/xtowlincr.client"
        exit 1
    fi
}

t_clip_wl_to_x() {
    say "clipboard bridge: Wayland clipboard -> X client"
    if run_clip_case wltox 8 "$BUILD/clip_wl offer hello-from-wayland" \
            "$BUILD/clip_x convert" "GOT:hello-from-wayland"; then
        echo "  ok   an X client converted the compositor clipboard to STRING"
    else
        echo "  FAIL: X client did not get the Wayland clipboard"
        cat "$WORK/wltox.client"
        exit 1
    fi
}

t_clip_stale_owner() {
    say "clipboard bridge: Wayland -> X after the X client already owned it"
    # The sequence a real desktop actually produces: cut in NEdit (Motif takes
    # CLIPBOARD and records that it owns it), copy in a Wayland application, then
    # paste in NEdit.  Motif's WeOwnSelection() compares the owner it recorded
    # against the real one, so unless the shim takes the selection back from that
    # now-stale owner NEdit keeps pasting its own old text and never asks us.
    STALESOCK="mwstale$$"
    XDG_RUNTIME_DIR="$RUNTIME" "$BUILD/headless-compositor" --socket "$STALESOCK" \
        --size 400x300 --timeout 10 --output "$WORK/stale.png" \
        >"$WORK/stale.ready" 2>"$WORK/stale.hc" &
    STALEHC=$!
    for _ in $(seq 1 100); do
        grep -q READY "$WORK/stale.ready" 2>/dev/null && break; sleep 0.05
    done
    XDG_RUNTIME_DIR="$RUNTIME" WAYLAND_DISPLAY="$STALESOCK" \
        LD_LIBRARY_PATH="$LIBPATH:${LD_LIBRARY_PATH:-}" \
        "$BUILD/clip_x" own-then-convert stale-x-text >"$WORK/stale.x" 2>&1 &
    STALEXP=$!
    wait_for_line "$WORK/stale.x" '^OWNING$'
    XDG_RUNTIME_DIR="$RUNTIME" WAYLAND_DISPLAY="$STALESOCK" \
        LD_LIBRARY_PATH="$LIBPATH:${LD_LIBRARY_PATH:-}" \
        "$BUILD/clip_wl" offer fresh-wayland-text >"$WORK/stale.wl" 2>&1
    wait "$STALEXP" 2>/dev/null || true
    wait "$STALEHC" 2>/dev/null || true
    if grep -q 'GOT:fresh-wayland-text' "$WORK/stale.x"; then
        echo "  ok   stale X selection owner ceded the clipboard to Wayland"
    else
        echo "  FAIL: X kept serving its own stale clipboard"
        cat "$WORK/stale.x"
        exit 1
    fi
}

t_clip_png_wl_to_x() {
    say "clipboard bridge: non-text (image/png), Wayland -> X"
    # The offer carries more than text: an X client converts the mime atom directly
    # and gets the bytes back unchanged.
    if run_clip_case binwltox 8 "$BUILD/clip_wl offer-mime image/png PNGDATA-wayland-42" \
            "$BUILD/clip_x convert-target image/png" "GOT:PNGDATA-wayland-42"; then
        echo "  ok   an X client received the compositor's image/png"
    else
        echo "  FAIL: X client did not get the non-text clipboard"
        cat "$WORK/binwltox.client"
        exit 1
    fi
}

t_clip_png_x_to_wl() {
    say "clipboard bridge: non-text (image/png), X -> Wayland"
    if run_clip_case binxtowl 8 "$BUILD/clip_x own-mime image/png PNGDATA-x11-7" \
            "$BUILD/clip_wl receive-mime image/png" "GOT:PNGDATA-x11-7"; then
        echo "  ok   a Wayland client received the X owner's image/png"
    else
        echo "  FAIL: Wayland peer did not get the X non-text selection"
        cat "$WORK/binxtowl.client"
        exit 1
    fi
}

t_primary_png_wl_to_x() {
    say "primary selection: non-text (image/png), Wayland -> X"
    if run_clip_case primwltox 8 "$BUILD/clip_wl primary-offer-mime image/png PRIMDATA-wl-9" \
            "$BUILD/clip_x primary-convert image/png" "GOT:PRIMDATA-wl-9"; then
        echo "  ok   an X client received the compositor's PRIMARY image/png"
    else
        echo "  FAIL: X client did not get the Wayland PRIMARY"
        cat "$WORK/primwltox.client"
        exit 1
    fi
}

t_primary_text_x_to_wl() {
    say "primary selection: text, X -> Wayland"
    if run_clip_case primtxt 8 "$BUILD/clip_x primary-own-mime STRING x-primary-text" \
            "$BUILD/clip_wl primary-receive" "GOT:x-primary-text"; then
        echo "  ok   a Wayland client received the X PRIMARY text"
    else
        echo "  FAIL: Wayland peer did not get the X PRIMARY text"
        cat "$WORK/primtxt.client"
        exit 1
    fi
}

mw_main "$@"
