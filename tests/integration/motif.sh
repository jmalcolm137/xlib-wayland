#!/usr/bin/env bash
# motif.sh — integration tests: real Open Motif programs (need MW_APPS_PREFIX).
# Usage: motif.sh TEST   (see tests/integration/lib.sh)
source "$(dirname -- "${BASH_SOURCE[0]}")/lib.sh"

t_xm_filesel() {
    say "Xm file selection dialog (NEdit's File -> Open path)"
    # NEdit builds its Open dialog with XmCreateFileSelectionDialog and
    # XmDIALOG_FULL_APPLICATION_MODAL, then busy-waits in a nested
    # XtAppProcessEvent loop until the cancel callback flips a flag.  An
    # XmDialogShell that never receives the ConfigureNotify for the size it
    # asked for stays at the 1x1 it was created with, so the FileSelectionBox
    # children -- Cancel among them -- are laid out outside the window and can
    # never be clicked.  The test prints the real geometry so the input script
    # can aim at Cancel, and reports whether the loop ever exited.
    build_motif test_xm_filesel
    # Aim at the Cancel button from the geometry the test prints rather than a
    # fixed point.  The dialog is laid out from the font metrics, so Cancel
    # moves when fonts change, and the old hardcoded click (216,435) had become
    # stale: it landed below the now-318x400 dialog and the callback never
    # fired.  The probe run only lets the test report GEO:CANCEL; the real run
    # then clicks its centre.
    FSB_PROBE=mwfsbprobe
    XDG_RUNTIME_DIR="$RUNTIME" "$BUILD/headless-compositor" \
        --socket "$FSB_PROBE" --size 900x700 --timeout 2 \
        --output "$WORK/filesel-probe.png" \
        >"$WORK/filesel-probe.ready" 2>/dev/null &
    FSB_HC=$!
    for _ in $(seq 1 100); do
        grep -q READY "$WORK/filesel-probe.ready" 2>/dev/null && break; sleep 0.05
    done
    XDG_RUNTIME_DIR="$RUNTIME" WAYLAND_DISPLAY="$FSB_PROBE" \
        LD_LIBRARY_PATH="$LIBPATH:${LD_LIBRARY_PATH:-}" \
        timeout 3 "$WORK/test_xm_filesel" >"$WORK/filesel-probe.client" 2>&1 || true
    wait "$FSB_HC" 2>/dev/null || true
    # GEO:CANCEL w=74 h=43 rel=159,346  ->  centre 196,367
    read -r FSB_X FSB_Y < <(awk -F'[ =,]+' '/^GEO:CANCEL /{printf "%d %d\n", $7+$3/2, $8+$5/2}' \
        "$WORK/filesel-probe.client")
    if [ -z "${FSB_X:-}" ]; then
        echo "  FAIL: the dialog never reported Cancel's geometry"
        sed 's/^/  /' "$WORK/filesel-probe.client" | head
        exit 1
    fi
    printf 'sleep 900\nmotion %d %d\nsleep 200\nbutton press left\nbutton release left\nsleep 800\nscreenshot\n' \
        "$FSB_X" "$FSB_Y" > "$WORK/filesel.input"
    INPUT="$WORK/filesel.input" HC_TIMEOUT=8 \
        run_headless filesel mwfsb 900x700 "$WORK/filesel.png" \
            "$WORK/test_xm_filesel"
    sed 's/^/  /' "$WORK/filesel.client" || true
    if grep -q 'GEO:DIALOG.*size=1x1' "$WORK/filesel.client"; then
        echo "  FAIL: dialog shell stayed at its 1x1 creation size"
        exit 1
    fi
    grep -q '^FSB:CANCEL$' "$WORK/filesel.client" || {
        echo "  FAIL: the Cancel button never fired"
        exit 1
    }
    grep -q '^FSB:DONE$' "$WORK/filesel.client" || {
        echo "  FAIL: the dialog event loop never exited (app wedged)"
        exit 1
    }
    echo "  ok   dialog sized, Cancel fired, event loop exited"

}

t_xm_menubar() {
    say "Motif menu bar: second cascade after the first has been used"
    # A menu posted after another menu has been used and dismissed is the case
    # that stopped working on a real session.  Each cascade produces its own
    # popup, so this covers the re-post and re-anchor path with real Motif.
    build_motif test_xm_menubar
    INPUT="$ROOT/tests/menubar.input" HC_TIMEOUT=12 \
        run_headless menubar mwmb 500x400 "$WORK/menubar.png" \
            "$WORK/test_xm_menubar"
    sed 's/^/  /' "$WORK/menubar.client" || true
    grep -q '^MENU:Alpha$' "$WORK/menubar.client" || {
        echo "  FAIL: the first cascade produced no selection"
        exit 1
    }
    grep -q '^MENU:Gamma$' "$WORK/menubar.client" || {
        echo "  FAIL: the second cascade never dropped down"
        exit 1
    }
    echo "  ok   both cascades opened and fired"

}

t_xm_resize() {
    say "compositor-driven resize (server-side decorations)"
    need_pil
    build_motif test_xm_menubar
    # The compositor sends a new size; the X window must adopt it, the client
    # must be told (ConfigureNotify) so it re-lays out, and the newly exposed
    # area must be painted rather than left black.
    INPUT="$ROOT/tests/resize.input" HC_TIMEOUT=8 MW_TRACE=1 \
        run_headless resize mwrs 700x600 "$WORK/resize.png" \
            "$WORK/test_xm_menubar"
    # The work area is the 500x400 window less the menu bar, and the bar's
    # height follows the font, so derive it from what the test reports rather
    # than hardcoding 362 (the bar was 38px once, now 33px, which makes the
    # work area 500x367).
    MENUBAR_H=$(awk -F'[ =]+' '/^SIZE:menubar /{print $3; exit}' "$WORK/resize.client")
    if [ -z "${MENUBAR_H:-}" ]; then
        sed 's/^/  /' "$WORK/resize.client"
        echo "  FAIL: the test never reported the menu bar height"
        exit 1
    fi
    grep -q "xwindow=500x$((400 - MENUBAR_H))" "$WORK/resize.client" || {
        sed 's/^/  /' "$WORK/resize.client"
        echo "  FAIL: the X window did not adopt the compositor's size"
        exit 1
    }
    # Repaints must be coalesced.  Compositing and uploading a whole window once
    # per drawing step made an interactive resize crawl, so the poll paths cap
    # themselves to roughly one frame per display refresh and defer the rest.
    n_render=$(grep -c 'MW: render' "$WORK/resize.client" || true)
    if [ "$n_render" -gt 12 ]; then
        echo "  FAIL: resize repainted $n_render times (frames must be coalesced)"
        exit 1
    fi
    echo "  ok   resize repaints coalesced ($n_render frames)"
    pixcheck xm-resize "$WORK/resize.png"

}

t_xm_flow() {
    say "Motif flow: menu -> modal dialog -> menu again"
    # NEdit's File menu opens a modal file selection dialog; the menu has to
    # work again once the dialog is gone.  This is the reported symptom.
    build_motif test_xm_flow
    # The dialog's OK button moves with the font, so probe the geometry the
    # test prints once the dialog is up and click the button's centre instead
    # of a hardcoded point (the old dialog-local 52,435 went stale and OK was
    # never pressed, wedging the nested loop).  The menu steps around it are
    # stable.
    FLOW_OPEN='sleep 1500\nmotion 31 19\nsleep 400\nbutton press left\nwait popup\nmotion 26 15\nsleep 400\nbutton release left\nsleep 2000\n'
    printf "$FLOW_OPEN"'sleep 4000\n' > "$WORK/flow-probe.input"
    FLOW_PROBE=mwflowprobe
    XDG_RUNTIME_DIR="$RUNTIME" "$BUILD/headless-compositor" \
        --socket "$FLOW_PROBE" --size 500x400 --timeout 6 \
        --output "$WORK/flow-probe.png" --input "$WORK/flow-probe.input" \
        >"$WORK/flow-probe.ready" 2>/dev/null &
    FLOW_HC=$!
    for _ in $(seq 1 100); do
        grep -q READY "$WORK/flow-probe.ready" 2>/dev/null && break; sleep 0.05
    done
    XDG_RUNTIME_DIR="$RUNTIME" WAYLAND_DISPLAY="$FLOW_PROBE" \
        LD_LIBRARY_PATH="$LIBPATH:${LD_LIBRARY_PATH:-}" \
        timeout 8 "$WORK/test_xm_flow" >"$WORK/flow-probe.client" 2>&1 || true
    wait "$FLOW_HC" 2>/dev/null || true
    # GEO:OK w=74 h=43 rel=11,346  ->  centre 48,367
    read -r OKX OKY < <(awk -F'[ =,]+' '/^GEO:OK /{printf "%d %d\n", $7+$3/2, $8+$5/2}' \
        "$WORK/flow-probe.client")
    if [ -z "${OKX:-}" ]; then
        echo "  FAIL: the dialog never reported OK's geometry"
        sed 's/^/  /' "$WORK/flow-probe.client" | head
        exit 1
    fi
    {
        printf "$FLOW_OPEN"
        printf 'motion %d %d\nsleep 500\nbutton press left\nsleep 300\nbutton release left\nsleep 2000\n' \
            "$OKX" "$OKY"
        printf 'motion 31 19\nsleep 500\nbutton press left\nwait popup\nmotion 26 36\nsleep 400\nbutton release left\nsleep 2000\n'
    } > "$WORK/flow.input"
    INPUT="$WORK/flow.input" HC_TIMEOUT=12 \
        run_headless flow mwflow 500x400 "$WORK/flow.png" \
            "$WORK/test_xm_flow"
    sed 's/^/  /' "$WORK/flow.client" || true
    grep -q '^MENU:OPEN ' "$WORK/flow.client" || {
        echo "  FAIL: File -> Open did not open the dialog"
        exit 1
    }
    grep -q '^FSB:SHOWN ' "$WORK/flow.client" || {
        echo "  FAIL: the dialog was not shown"
        exit 1
    }
    grep -q '^FSB:DONE ' "$WORK/flow.client" || {
        echo "  FAIL: OK did not complete the dialog"
        exit 1
    }
    grep -q '^MENU:QUIT ' "$WORK/flow.client" || {
        echo "  FAIL: the menu after the dialog never dropped down"
        exit 1
    }
    echo "  ok   menu worked again after the dialog was dismissed"

}

t_xm_msg() {
    say "modal dialog buttons (NEdit's File -> Exit shape)"
    # Motif's _XmGetPointVisibility() translates the widget's position to root
    # coordinates and requires the event's x_root/y_root to fall inside it.
    # Reporting top-level-relative root coordinates made every dialog button
    # arm and then do nothing.  NEdit centres dialogs on the pointer (XtNx/
    # XtNy), so the test positions its dialog off-origin too.
    build_motif test_xm_msg
    printf 'sleep 2500\nmotion 52 81\nsleep 500\nbutton press left\nsleep 300\nbutton release left\nsleep 1500\n' \
        > "$WORK/msg.input"
    INPUT="$WORK/msg.input" HC_TIMEOUT=8 \
        run_headless msgdialog mwmsg 800x600 "$WORK/msg.png" \
            "$WORK/test_xm_msg"
    sed 's/^/  /' "$WORK/msgdialog.client" || true
    grep -q '^RESULT:1$' "$WORK/msgdialog.client" || {
        echo "  FAIL: the dialog's OK button never fired"
        exit 1
    }
    echo "  ok   off-origin dialog button fired"

}

t_xm_kbd() {
    say "keyboard input into a dialog's text field"
    need_pil
    build_motif test_xm_kbd
    printf 'sleep 1600\nmotion 134 54\nsleep 400\nbutton press left\nbutton release left\nsleep 600\nkey press 48\nkey release 48\nkey press 48\nkey release 48\nsleep 1500\n' \
        > "$WORK/kbd.input"
    # --capture-smallest captures the dialog; its text field is at rel=(11,35) 246x38.
    # No compositor input method: its canned commit would fill the field.
    HC_OPTS="--no-text-input --capture-smallest" INPUT="$WORK/kbd.input" HC_TIMEOUT=8 \
        run_headless kbd mwkbd 800x600 "$WORK/kbd.png" "$WORK/test_xm_kbd"
    sed 's/^/  /' "$WORK/kbd.client" || true
    grep -q '^DLG:' "$WORK/kbd.client" || {
        echo "  FAIL: typing never reached the dialog's text field"
        exit 1
    }
    pixcheck xm-kbd "$WORK/kbd.png"
    echo "  ok   dialog text field received typed characters"

}

t_xm_backspace() {
    say "backspace in a dialog text field leaves nothing behind"
    need_pil
    build_motif test_xm_kbd
    # Motif places the text cursor and its erase boxes from XTextWidth(), so the
    # renderer must advance by the same width.  When it let cairo lay out the
    # string itself the two drifted apart and a deleted character stayed on
    # screen.  Type four characters, delete them all, and the field must be
    # empty apart from the cursor.
    {
        printf 'sleep 2500\nmotion 120 46\nsleep 400\nbutton press left\nbutton release left\nsleep 800\n'
        for k in 30 48 46 32; do printf 'key press %s\nkey release %s\nsleep 400\n' "$k" "$k"; done
        printf 'sleep 800\n'
        for _ in 1 2 3 4; do printf 'key press 14\nkey release 14\nsleep 900\n'; done
        printf 'sleep 2500\n'
    } > "$WORK/backspace.input"
    # No compositor input method: its canned commit would fill the field.
    HC_OPTS="--no-text-input --capture-smallest" HC_TIMEOUT=12 \
        INPUT="$WORK/backspace.input" \
        run_headless backspace mwbs 800x600 "$WORK/backspace.png" "$WORK/test_xm_kbd"
    # The field moves and shrinks with the font, so take its geometry from the
    # test (GEO:DLGTEXT) and clamp to the captured image.  The old fixed
    # 16..250 scan indexed off the end of the now-244px-wide dialog.
    read -r DTX DTY DTW DTH < <(awk -F'[ =,]+' \
        '/^GEO:DLGTEXT /{printf "%d %d %d %d\n", $7, $8, $3, $5; exit}' \
        "$WORK/backspace.client")
    pixcheck xm-backspace "$WORK/backspace.png" "${DTX:-11}" "${DTY:-30}" "${DTW:-222}" "${DTH:-33}"
}

t_xm_hello() {
    say "a Motif application realizes, paints and exits cleanly"
    # The whole Xlib -> Xt -> Xm stack in one small program: a shell with a
    # push button, realized, painted, and closed by its own timer.
    build_motif test_xm
    # The compositor fails the run (exit 3) unless the window maps -- that is,
    # a painted buffer is committed -- within 4 s; the client quits at 3 s.
    printf 'wait mapped 4000\n' > "$WORK/xmhello.input"
    INPUT="$WORK/xmhello.input" HC_TIMEOUT=5 \
        run_headless xmhello mwxmh 400x300 "$WORK/xmhello.png" "$WORK/test_xm"
    grep -q '^Xm realize OK' "$WORK/xmhello.client" || {
        sed 's/^/  /' "$WORK/xmhello.client" | tail
        fail "the Motif shell was never realized"
    }
    grep -q '^Xm done' "$WORK/xmhello.client" || fail "the Motif main loop did not finish"
    echo "  ok   realized, painted and exited"
}

t_xm_dnd() {
    say "Motif drag and drop: a Wayland drag drops text into an XmText"
    # The Motif drop protocol (_MOTIF_DRAG_* atoms, the drop-site database
    # and the DRAG_AND_DROP ClientMessages) is bridged from the Wayland data
    # device in src/xlib/dnd.c.  clip_wl starts a Wayland drag; the
    # compositor's script moves over the XmText and releases; the text widget
    # then holds the dropped string.
    build_motif test_xm_dnd
    printf 'sleep 1500\nmotion 50 15\nsleep 800\nmotion 60 18\nsleep 400\nbutton release left\nsleep 2000\n' \
        > "$WORK/xmdnd.input"
    # No compositor input method: its canned commit would fill the field.
    XDG_RUNTIME_DIR="$RUNTIME" "$BUILD/headless-compositor" --no-text-input \
        --socket mwxmdnd --size 400x300 --timeout 10 \
        --output "$WORK/xmdnd.png" --input "$WORK/xmdnd.input" \
        >"$WORK/xmdnd.ready" 2>"$WORK/xmdnd.err" &
    wait_ready "$WORK/xmdnd.ready" || fail "the compositor did not start"
    XDG_RUNTIME_DIR="$RUNTIME" WAYLAND_DISPLAY=mwxmdnd \
        LD_LIBRARY_PATH="$LIBPATH:${LD_LIBRARY_PATH:-}" \
        "$WORK/test_xm_dnd" >"$WORK/xmdnd.target" 2>&1 &
    for _ in $(seq 1 100); do
        grep -q '^READY' "$WORK/xmdnd.target" 2>/dev/null && break; sleep 0.05
    done
    XDG_RUNTIME_DIR="$RUNTIME" WAYLAND_DISPLAY=mwxmdnd \
        "$BUILD/clip_wl" drag 'text/plain;charset=utf-8' MOTIF-DND-HELLO \
        >"$WORK/xmdnd.wl" 2>&1 &
    for _ in $(seq 1 200); do
        grep -q '^GOT:.*MOTIF-DND-HELLO' "$WORK/xmdnd.target" 2>/dev/null && break
        sleep 0.05
    done
    if ! grep -q '^GOT:.*MOTIF-DND-HELLO' "$WORK/xmdnd.target"; then
        sed 's/^/  /' "$WORK/xmdnd.target" | tail
        fail "the dropped text never reached the XmText"
    fi
    echo "  ok   the XmText received the Wayland drag's text"
}

mw_main "$@"
