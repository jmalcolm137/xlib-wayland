#!/usr/bin/env bash
# menus.sh — integration tests: override-redirect menus and xdg_popup (Motif-free).
# Usage: menus.sh TEST   (see tests/integration/lib.sh)
source "$(dirname -- "${BASH_SOURCE[0]}")/lib.sh"

t_popup() {
    say "menu interaction test (override-redirect popup + grab)"
    # A Motif menu popup is an override-redirect window parented to the app's
    # toplevel shell plus an XGrabPointer with owner_events.  test_popup.c
    # reproduces that without needing libXt/libXm, and popup.input replays the
    # clicks: open the menu, move onto item 1, click it.
    INPUT="$ROOT/tests/popup.input" \
        run_headless popup mwpop 400x300 "$WORK/popup.png" "$BUILD/test_popup" 8
    sed 's/^/  /' "$WORK/popup.client" || true
    grep -q '^MENU:Beta$' "$WORK/popup.client" || {
        echo "  FAIL: menu item was not selected (expected 'MENU:Beta')"
        exit 1
    }
    grep -q '^ARM:1$' "$WORK/popup.client" || {
        echo "  FAIL: item 1 never armed (no EnterNotify while grabbed)"
        exit 1
    }
    grep -q '^ITEM:1 ' "$WORK/popup.client" || {
        echo "  FAIL: press was not delivered to the item window"
        exit 1
    }
    echo "  ok   menu posted, item armed, press routed to item, selection fired"

}

t_popup_remap() {
    say "menu re-map test (unmap then re-map the same popup surface)"
    # xdg-shell: committing a NULL buffer puts a surface into the "newly
    # unmapped" state, which requires a fresh commit + configure + ack before
    # the next buffer may be attached.  The headless compositor enforces this
    # (as KWin does) and kills the client with "attached a buffer before
    # configure event" otherwise.  Motif dismisses a menu with XUnmapWindow
    # and re-posts it with XMapWindow, so this is the path a real menu takes.
    # --kwin-remap makes the compositor behave like KWin, which does NOT send
    # a second xdg_popup.configure when an already-configured popup is mapped
    # again.  A shim that waits for one renders nothing on the re-post: the
    # window is there and clicks reach it, but nothing is ever painted, so no
    # menu appears to drop down.
    HC_OPTS="--kwin-remap" MW_TRACE=1 HC_TIMEOUT=8 INPUT="$ROOT/tests/popup-remap.input" \
        run_headless popup-remap mwpop 400x300 "$WORK/remap.png" \
            "$BUILD/test_popup" 12 3
    sed 's/^/  /' "$WORK/popup-remap.client" || true
    if grep -q 'configure event' "$WORK/popup-remap.err" \
       || grep -q 'configure event' "$WORK/popup-remap.client"; then
        echo "  FAIL: buffer attached before configure event"
        exit 1
    fi
    grep -q '^MENU:UNPOSTED$' "$WORK/popup-remap.client" || {
        echo "  FAIL: menu was never dismissed (no NULL-buffer commit)"
        exit 1
    }
    n_post=$(grep -c '^MENU:POSTED$' "$WORK/popup-remap.client" || true)
    n_sel=$(grep -c '^MENU:Beta$' "$WORK/popup-remap.client" || true)
    if [ "$n_post" -lt 3 ] || [ "$n_sel" -lt 3 ]; then
        echo "  FAIL: expected 3 post/select cycles, got $n_post posts, $n_sel selections"
        exit 1
    fi
    # Every posting must have been configured and painted.  Counting renders
    # (rather than just selections) is what catches an invisible re-post.  The
    # popup window id is read from the client rather than hard-coded: the shim's
    # init-time allocation shifts it.
    n_cfg=$(grep -c 'popup configure placed' "$WORK/popup-remap.client" || true)
    popup_id=$(sed -n 's/^POPUP:0x\([0-9a-f]*\).*/\1/p' "$WORK/popup-remap.client" | head -1)
    n_render=0
    [ -n "$popup_id" ] && \
        n_render=$(grep -c "render 0x$popup_id" "$WORK/popup-remap.client" || true)
    if [ -z "$popup_id" ] || [ "$n_cfg" -lt "$n_post" ] || [ "$n_render" -lt "$n_post" ]; then
        echo "  FAIL: re-posted menu was not rendered" \
             "($n_cfg configures, $n_render renders of 0x${popup_id:-?} for $n_post postings)"
        exit 1
    fi
    echo "  ok   re-mapped the same popup $n_post times" \
         "($n_cfg configures, $n_render renders)"
}

t_popup_dismiss() {
    say "menu dismissal test (compositor popup_done, then re-post)"
    # A dismissed xdg_popup is inert, so the menu has to be rebuilt when it is
    # posted again -- and anchored to a real toplevel, not to the previous
    # menu shell.  Getting that wrong made every menu after the first one
    # refuse to drop down.
    HC_TIMEOUT=8 MW_TRACE=1 INPUT="$ROOT/tests/popup-dismiss.input" \
        run_headless popup-dismiss mwpop 400x300 "$WORK/dismiss.png" \
            "$BUILD/test_popup"
    sed 's/^/  /' "$WORK/popup-dismiss.client" || true
    # A popup that failed to anchor would silently become a plain toplevel;
    # the functional checks below catch that, since such a window cannot be
    # clicked as a menu at all.
    grep -q '^MENU:DISMISSED$' "$WORK/popup-dismiss.client" || {
        echo "  FAIL: popup_done never reached the client"
        exit 1
    }
    n_post=$(grep -c '^MENU:POSTED$' "$WORK/popup-dismiss.client" || true)
    if [ "$n_post" -lt 2 ]; then
        echo "  FAIL: menu was not re-posted after dismissal ($n_post posts)"
        exit 1
    fi
    grep -q '^MENU:Beta$' "$WORK/popup-dismiss.client" || {
        echo "  FAIL: item could not be selected from the re-posted menu"
        exit 1
    }
    echo "  ok   dismissed popup rebuilt and re-anchored, second menu worked"
}

t_popup_paint() {
    say "a posted menu is painted, and composited over its window"
    # Mapping a window inside an unmapped one must not expose it then, but
    # when the outer window is mapped: the menu items are children of the
    # menu shell, and exposing them at the wrong time left them unpainted.
    # The screenshot draws the open popup over its parent, as a user sees it.
    need_pil
    printf 'motion 40 12\nbutton press left\nbutton release left\nwait popup\nsleep 500\nscreenshot\n' \
        > "$WORK/paint.input"
    INPUT="$WORK/paint.input" HC_TIMEOUT=6 \
        run_headless paint mwpaint 400x300 "$WORK/paint.png" "$BUILD/test_popup" 8
    pixcheck popup-paint "$WORK/paint.png"
}

mw_main "$@"
