#!/usr/bin/env bash
# nedit.sh — integration tests: NEdit end to end (need NEdit built under MW_SRC).
# Usage: nedit.sh TEST   (see tests/integration/lib.sh)
source "$(dirname -- "${BASH_SOURCE[0]}")/lib.sh"

t_nedit_cursor() {
    say "XDrawImageString erase extent (NEdit's main text cursor)"
    need_pil
    NEDIT_BIN="${NEDIT_SRC:-$MW_SRC/nedit}/source/nedit"
    [ -x "$NEDIT_BIN" ] || skip "NEdit is not built at $NEDIT_BIN"
    # Motif paints the editor text with XDrawImageString, which fills the
    # string's *pixel* extent with the background before drawing the glyphs and
    # is what erases the old text cursor.  Using the byte count as the width
    # under-filled badly, so typing left the cursor's remains behind as the
    # insertion point advanced.
    {
        printf 'sleep 3500\nmotion 300 100\nsleep 400\n'
        printf 'button press left\nbutton release left\nsleep 800\n'
        for _ in 1 2 3 4 5 6; do printf 'key press 30\nkey release 30\nsleep 400\n'; done
        printf 'sleep 2500\n'
    } > "$WORK/maintype.input"
    printf 'hello\nworld\n' > "$WORK/maintype.txt"
    HC_OPTS="--capture-smallest" HC_TIMEOUT=11 INPUT="$WORK/maintype.input" \
        run_headless maintype mwmt 1400x900 "$WORK/maintype.png" \
            "$NEDIT_BIN" "$WORK/maintype.txt"
    pixcheck nedit-cursor "$WORK/maintype.png"
}

t_nedit_dragselect() {
    say "mouse drag selects text (primary selection highlight)"
    need_pil
    NEDIT_BIN="${NEDIT_SRC:-$MW_SRC/nedit}/source/nedit"
    [ -x "$NEDIT_BIN" ] || skip "NEdit is not built at $NEDIT_BIN"
    # NEdit extends a drag with "Button1~Ctrl<MotionNotify>: extend_adjust()".
    # The shim built the pointer state mask as 1 << (button - 1), which for
    # button 1 is ShiftMask, so the motion events never carried Button1Mask and
    # the translation could not match: dragging only moved the insertion point
    # and selected nothing.  Button1Mask lives at 1 << 8.
    {
        printf 'sleep 3500\nmotion 10 36\nsleep 400\nbutton press left\nsleep 200\n'
        printf 'motion 30 36\nsleep 130\nmotion 50 36\nsleep 130\nmotion 80 36\nsleep 200\n'
        printf 'button release left\nsleep 2500\n'
    } > "$WORK/dragselect.input"
    printf 'hello\nworld\n' > "$WORK/dragselect.txt"
    HC_OPTS="--capture-smallest" HC_TIMEOUT=11 INPUT="$WORK/dragselect.input" \
        run_headless dragselect mwds 1400x900 "$WORK/dragselect.png" \
            "$NEDIT_BIN" "$WORK/dragselect.txt"
    pixcheck nedit-dragselect "$WORK/dragselect.png"

}

t_nedit_ctrl_keys() {
    say "Ctrl+key translations match the modifier map"
    need_pil
    NEDIT_BIN="${NEDIT_SRC:-$MW_SRC/nedit}/source/nedit"
    [ -x "$NEDIT_BIN" ] || skip "NEdit is not built at $NEDIT_BIN"
    # Xt turns an event's ControlMask back into keycodes through
    # XGetModifierMapping when it matches "Ctrl<Key>x".  The shim picked an
    # arbitrary keycode for the Control modifier (KP_Multiply), so no Ctrl+key
    # binding could ever fire.  NEdit binds select_all() to Ctrl+slash, so after
    # it the entire buffer must be highlighted.
    {
        printf 'sleep 3500\nmotion 200 36\nsleep 400\nbutton press left\nbutton release left\nsleep 500\n'
        printf 'key press 29\nsleep 80\nkey press 53\nkey release 53\nsleep 80\nkey release 29\nsleep 2500\n'
    } > "$WORK/ctrlall.input"
    printf 'hello\nworld\n' > "$WORK/ctrlall.txt"
    HC_OPTS="--capture-smallest" HC_TIMEOUT=11 INPUT="$WORK/ctrlall.input" \
        run_headless ctrlall mwca 1400x900 "$WORK/ctrlall.png" \
            "$NEDIT_BIN" "$WORK/ctrlall.txt"
    pixcheck nedit-ctrl-keys "$WORK/ctrlall.png"

}

t_nedit_cutpaste() {
    say "cut and paste round trip (clipboard lock and format-32 data)"
    need_pil
    NEDIT_BIN="${NEDIT_SRC:-$MW_SRC/nedit}/source/nedit"
    [ -x "$NEDIT_BIN" ] || skip "NEdit is not built at $NEDIT_BIN"
    # The full path: drag-select, Cut (Shift+Delete), then paste elsewhere.
    # Motif locks the clipboard through a root-window property whose record is
    # {Window windowId; long lockLevel;} -- format-32 data is a long array, and
    # it takes a timestamp by appending to a root property and waiting for the
    # resulting PropertyNotify.  Getting either wrong froze or aborted Cut.
    {
        printf 'sleep 3500\nmotion 10 36\nsleep 400\nbutton press left\nsleep 150\n'
        printf 'motion 30 36\nsleep 120\nmotion 60 36\nsleep 120\nmotion 85 36\nsleep 200\n'
        printf 'button release left\nsleep 800\n'
        printf 'key press 42\nsleep 100\nkey press 111\nkey release 111\nsleep 150\nkey release 42\nsleep 900\n'
        printf 'motion 250 48\nsleep 400\nbutton press left\nbutton release left\nsleep 400\n'
        printf 'key press 42\nsleep 100\nkey press 110\nkey release 110\nsleep 150\nkey release 42\nsleep 2200\n'
    } > "$WORK/cutpaste.input"
    printf 'hello\nworld\n' > "$WORK/cutpaste.txt"
    HC_OPTS="--capture-smallest" HC_TIMEOUT=13 INPUT="$WORK/cutpaste.input" \
        run_headless cutpaste mwcp 1400x900 "$WORK/cutpaste.png" \
            "$NEDIT_BIN" "$WORK/cutpaste.txt"
    pixcheck nedit-cutpaste "$WORK/cutpaste.png"

}

t_nedit_clip_to_wl() {
    say "clipboard bridge: NEdit -> Wayland client"
    need_pil
    NEDIT_BIN="${NEDIT_SRC:-$MW_SRC/nedit}/source/nedit"
    [ -x "$NEDIT_BIN" ] || skip "NEdit is not built at $NEDIT_BIN"
    # The real application on the X side: select text, Cut (Shift+Delete), and a
    # plain Wayland client must be able to read it back off the compositor.
    {
        printf 'sleep 3500\nmotion 10 36\nsleep 400\nbutton press left\nsleep 150\n'
        printf 'motion 30 36\nsleep 120\nmotion 60 36\nsleep 120\nmotion 85 36\nsleep 200\n'
        printf 'button release left\nsleep 700\n'
        printf 'key press 42\nsleep 100\nkey press 111\nkey release 111\nsleep 150\nkey release 42\n'
        printf 'sleep 6000\n'
    } > "$WORK/neclip.input"
    printf 'hello\nworld\n' > "$WORK/neclip.txt"
    NESOCK="mwneclip$$"
    XDG_RUNTIME_DIR="$RUNTIME" "$BUILD/headless-compositor" \
        --socket "$NESOCK" --size 1400x900 --timeout 12 \
        --output "$WORK/neclip.png" --input "$WORK/neclip.input" \
        >"$WORK/neclip.ready" 2>"$WORK/neclip.hc" &
    NEHC=$!
    for _ in $(seq 1 100); do
        grep -q READY "$WORK/neclip.ready" 2>/dev/null && break; sleep 0.05
    done
    XDG_RUNTIME_DIR="$RUNTIME" WAYLAND_DISPLAY="$NESOCK" \
        LD_LIBRARY_PATH="$LIBPATH:${LD_LIBRARY_PATH:-}" \
        "$NEDIT_BIN" "$WORK/neclip.txt" >"$WORK/neclip.ne" 2>&1 &
    NEPID=$!
    sleep 7
    XDG_RUNTIME_DIR="$RUNTIME" WAYLAND_DISPLAY="$NESOCK" \
        LD_LIBRARY_PATH="$LIBPATH:${LD_LIBRARY_PATH:-}" \
        "$BUILD/clip_wl" receive >"$WORK/neclip.peer" 2>&1
    kill -9 "$NEPID" 2>/dev/null || true
    wait "$NEPID" 2>/dev/null || true
    wait "$NEHC" 2>/dev/null || true
    if grep -q 'GOT:ello' "$WORK/neclip.peer"; then
        echo "  ok   NEdit's cut reached a Wayland client ($(cat "$WORK/neclip.peer"))"
    else
        echo "  FAIL: Wayland client did not receive NEdit's selection"
        cat "$WORK/neclip.peer"
        exit 1
    fi

}

t_nedit_paste_wl() {
    say "clipboard bridge: NEdit pastes a Wayland clipboard it used to own"
    need_pil
    NEDIT_BIN="${NEDIT_SRC:-$MW_SRC/nedit}/source/nedit"
    [ -x "$NEDIT_BIN" ] || skip "NEdit is not built at $NEDIT_BIN"
    # The sequence that actually failed on a desktop: NEdit copies (so Motif
    # owns CLIPBOARD and libXt has a selection context for it), then another
    # application copies, then NEdit pastes.  libXt answers a paste locally
    # while it still believes it owns the selection, and it only learns
    # otherwise from a SelectionClear whose serial is not older than the one it
    # recorded -- ours carried serial 0, so Motif kept serving its own stale
    # clipboard and the Wayland text never arrived.
    {
        printf 'sleep 3500\nmotion 100 36\nsleep 300\nbutton press left\nbutton release left\nsleep 400\n'
        printf 'key press 29\nkey press 53\nkey release 53\nkey release 29\nsleep 600\n'
        printf 'key press 29\nkey press 46\nkey release 46\nkey release 29\nsleep 600\n'
        printf 'sleep 6000\n'
        printf 'motion 250 36\nsleep 400\nbutton press left\nbutton release left\nsleep 500\n'
        printf 'key press 42\nsleep 100\nkey press 110\nkey release 110\nsleep 150\nkey release 42\n'
        printf 'sleep 3000\n'
    } > "$WORK/nepaste.input"
    printf 'hello\nworld\n' > "$WORK/nepaste.txt"
    NPSOCK="mwnepaste$$"
    XDG_RUNTIME_DIR="$RUNTIME" "$BUILD/headless-compositor" --trace \
        --socket "$NPSOCK" --size 1400x900 --timeout 20 \
        --output "$WORK/nepaste.png" --input "$WORK/nepaste.input" \
        >"$WORK/nepaste.ready" 2>"$WORK/nepaste.hc" &
    NPHC=$!
    for _ in $(seq 1 100); do
        grep -q READY "$WORK/nepaste.ready" 2>/dev/null && break; sleep 0.05
    done
    XDG_RUNTIME_DIR="$RUNTIME" WAYLAND_DISPLAY="$NPSOCK" \
        LD_LIBRARY_PATH="$LIBPATH:${LD_LIBRARY_PATH:-}" \
        "$NEDIT_BIN" "$WORK/nepaste.txt" >"$WORK/nepaste.ne" 2>&1 &
    NPPID=$!
    # The compositor gates the input script on the first window appearing, so
    # NEdit's Ctrl+C lands ~4.8s after *that*, not after a fixed wall time.
    # Offer the Wayland clipboard just after the copy (from the recorded script
    # start) so the test really exercises "NEdit owned, another client copied";
    # otherwise NEdit's own copy can win the race and it rightly pastes its own
    # text.
    for _ in $(seq 1 400); do
        grep -q 'HC: script start' "$WORK/nepaste.hc" 2>/dev/null && break
        sleep 0.05
    done
    sleep 6.5
    XDG_RUNTIME_DIR="$RUNTIME" WAYLAND_DISPLAY="$NPSOCK" \
        LD_LIBRARY_PATH="$LIBPATH:${LD_LIBRARY_PATH:-}" \
        "$BUILD/clip_wl" offer 0123456789ABCDEFGHIJ >"$WORK/nepaste.wl" 2>&1
    wait "$NPPID" 2>/dev/null || true
    wait "$NPHC" 2>/dev/null || true
    pixcheck nedit-paste-wl "$WORK/nepaste.png"

}

t_nedit_undo() {
    say "menu accelerators fire (Ctrl+Z undo)"
    need_pil
    NEDIT_BIN="${NEDIT_SRC:-$MW_SRC/nedit}/source/nedit"
    [ -x "$NEDIT_BIN" ] || skip "NEdit is not built at $NEDIT_BIN"
    # Motif registers menu accelerators -- undo, select-all, ... -- with
    # XtGrabKey on the top manager, where its keyboard handler listens.  The
    # shim recorded the passive key grab but never honoured it, so the key went
    # to the focused text widget and its "<KeyPress>: self_insert()"
    # translation ran instead: Ctrl+Z did nothing and Ctrl+A typed an "a".
    printf 'line one\n' > "$WORK/undo.txt"
    for variant in typed undo; do
        {
            printf 'sleep 3500\nmotion 250 36\nsleep 400\nbutton press left\nbutton release left\nsleep 500\n'
            printf 'key press 30\nkey release 30\nsleep 300\n'
            printf 'key press 48\nkey release 48\nsleep 300\n'
            printf 'key press 46\nkey release 46\nsleep 800\n'
            if [ "$variant" = undo ]; then
                printf 'key press 29\nkey press 44\nkey release 44\nkey release 29\n'
            fi
            printf 'sleep 2000\n'
        } > "$WORK/undo-$variant.input"
        HC_OPTS="--capture-smallest" HC_TIMEOUT=11 INPUT="$WORK/undo-$variant.input" \
            run_headless "undo$variant" "mwundo$variant" 1400x900 \
                "$WORK/undo-$variant.png" "$NEDIT_BIN" "$WORK/undo.txt"
    done
    pixcheck nedit-undo "$WORK/undo-typed.png" "$WORK/undo-undo.png"
}

mw_main "$@"
