#!/usr/bin/env python3
"""pixcheck.py — the pixel checks of the integration tests.

    pixcheck.py CHECK IMAGE [ARGS...]

Each check reads a screenshot written by the headless compositor and exits
0 (pass), 1 (fail) or 77 (skip: the capture is not the window the check
expects).  The integration scripts call it through pixcheck() in
tests/integration/lib.sh.
"""
import sys

from PIL import Image


def near(a, b, tol=6):
    """Two RGB(A) colours within tol per channel (alpha ignored)."""
    return all(abs(x - y) <= tol for x, y in zip(a[:3], b[:3]))


def ink(im, x0, x1, y0, y1, pred):
    """How many pixels in [x0,x1) x [y0,y1) satisfy pred (clipped)."""
    w, h = im.size
    return sum(1 for y in range(max(y0, 0), min(y1, h))
               for x in range(max(x0, 0), min(x1, w))
               if pred(im.getpixel((x, y))))


def dark(p):
    return sum(p[:3]) < 3 * 128


def need_size(im, size):
    """Skip (77) unless the capture is the window the check was written for."""
    if tuple(im.size) != tuple(size):
        print("SKIP: unexpected window size %dx%d (want %dx%d)" % (im.size + tuple(size)))
        sys.exit(77)


def check_xv(argv):
    im = Image.open(argv[1]).convert('RGB')
    W = im.size[0]
    row = [im.getpixel((x,120))[0] for x in range(0, min(W, 640), 4)]
    inc = sum(1 for i in range(1, len(row)) if row[i] >= row[i-1])
    print("  XV rendered a gradient: %d/%d monotonic red steps" % (inc, len(row)-1))
    sys.exit(0 if inc > len(row) * 0.9 else 1)


def check_xft(argv):
    im = Image.open(argv[1]).convert('RGB')
    w = im.size[0]
    def red(p):
        return p[0] > 150 and p[1] < 100 and p[2] < 100
    text = ink(im, 0, w, 0, 55, dark)
    redbox = ink(im, 0, w, 55, 85, red)
    inside = ink(im, 0, 150, 100, 175, dark)
    outside = ink(im, 150, w, 100, 175, dark)
    ok = text > 100 and redbox > 200 and inside > 500 and outside == 0
    print(("  ok   " if ok else "  FAIL ") +
          "Xft text, XftDrawRect and a Region-clipped triangle "
          "(text=%d red=%d inside=%d outside=%d)" %
          (text, redbox, inside, outside))
    sys.exit(0 if ok else 1)


def check_xim_position(argv):
    im = Image.open(argv[1]).convert('RGB')
    px = im.load(); w, h = im.size
    # The spot is (20,40); the shim paints the preedit string there.
    n = sum(1 for y in range(20, min(55, h)) for x in range(15, min(150, w))
            if sum(px[x, y]) < 720)
    print(("  ok   " if n > 20 else "  FAIL ") +
          "shim drew the preedit at the spot (%d non-white px)" % n)
    sys.exit(0 if n > 20 else 1)


def check_xm_resize(argv):
    im = Image.open(argv[1]).convert('RGB')
    w, h = im.size
    if (w, h) != (500, 400):
        print("  FAIL: surface is %dx%d, expected 500x400" % (w, h))
        sys.exit(1)
    px = [im.getpixel((x, y)) for y in range(0, h, 4) for x in range(0, w, 4)]
    dark = sum(1 for p in px if sum(p) < 150) / len(px)
    print(("  ok   " if dark < 0.05 else "  FAIL ") +
          "resized content repainted (dark fraction %.2f)" % dark)
    sys.exit(0 if dark < 0.05 else 1)


def check_xm_kbd(argv):
    im = Image.open(argv[1]).convert('RGB')
    # Sample the middle of the text field.  It must be the widget's light
    # background, not black: a stippled fill (Motif draws the text cursor that way)
    # used to paint the whole window with the GC foreground, turning every text
    # field black and flickering as the cursor blinked.
    got = im.getpixel((120, 50))
    light = sum(got) > 450
    print(("  ok   " if light else "  FAIL ") +
          "dialog text field is readable (bg %s)" % (got,))
    sys.exit(0 if light else 1)


def check_xm_backspace(argv):
    im = Image.open(argv[1]).convert('RGB')
    fx, fy, fw, fh = (int(a) for a in argv[2:6])
    # Look at the field interior, past the 2px border.  Four characters reach a
    # little past the text origin; with them deleted only the cursor remains at
    # the origin.  A character left behind by backspace would keep the rightmost
    # ink well out.  fx defaults match the test's fallback if it printed nothing.
    x0, x1 = fx + 5, min(fx + fw - 2, im.size[0])
    y0, y1 = fy + 6, min(fy + fh - 5, im.size[1])
    cols = [x for x in range(x0, x1)
            if any(sum(im.getpixel((x, y))) < 3 * 128 for y in range(y0, y1))]
    right = max(cols) if cols else 0
    ok = right < fx + 34
    print(("  ok   " if ok else "  FAIL ") +
          "field empty after deleting all typed characters (ink ends at x=%d)" % right)
    sys.exit(0 if ok else 1)


def check_nedit_cursor(argv):
    im = Image.open(argv[1]).convert('RGB')
    need_size(im, (747, 397))
    # The typed line sits at cell rows 61..75 with glyphs in 64..69.  Anything dark
    # on rows 61..63 is a leftover cursor bar (six characters produced ~19 px; a
    # correct erase leaves none).
    cols = [x for x in range(4, 120)
            if any(sum(im.getpixel((x, y))) < 3 * 128 for y in range(61, 64))]
    # Group contiguous columns.  One group is the text cursor blinking (3px wide);
    # leftovers from the old erase bug showed one group per typed character.
    groups = 0
    for i, x in enumerate(cols):
        if i == 0 or x != cols[i - 1] + 1:
            groups += 1
    ok = groups <= 1
    print(("  ok   " if ok else "  FAIL ") +
          "no cursor remains left behind (%d stray groups of %d px)" % (groups, len(cols)))
    sys.exit(0 if ok else 1)


def check_nedit_dragselect(argv):
    im = Image.open(argv[1]).convert('RGB')
    need_size(im, (747, 397))
    # The drag covers part of the first text line (roughly y=28..46 in the window).
    # NEdit's default selection background is rgb:cc/cc/cc against the widget's
    # lighter grey, so a completed drag leaves a band of those pixels there.  A
    # plain click paints none of them, and before the fix a drag painted none.
    sel = sum(1 for y in range(28, 46) for x in range(0, 120)
              if im.getpixel((x, y)) == (204, 204, 204))
    ok = sel > 100
    print(("  ok   " if ok else "  FAIL ") +
          "drag highlighted the selection (%d selection-coloured pixels)" % sel)
    sys.exit(0 if ok else 1)


def check_nedit_ctrl_keys(argv):
    im = Image.open(argv[1]).convert('RGB')
    need_size(im, (747, 397))
    # Select All covers both text lines; a single-line selection reaches only ~500
    # pixels, so requiring well over that proves the buffer-wide action ran.
    sel = sum(1 for y in range(28, 62) for x in range(0, 120)
              if im.getpixel((x, y)) == (204, 204, 204))
    ok = sel > 1500
    print(("  ok   " if ok else "  FAIL ") +
          "Ctrl+slash selected the whole buffer (%d selection-coloured pixels)" % sel)
    sys.exit(0 if ok else 1)


def check_nedit_cutpaste(argv):
    im = Image.open(argv[1]).convert('L')
    need_size(im, (747, 397))
    def ink(y0, y1):
        cols = [x for x in range(0, 300)
                if any(im.getpixel((x, y)) < 128 for y in range(y0, y1))]
        return max(cols) if cols else -1
    l1 = ink(28, 44)   # first text line
    l2 = ink(44, 60)   # second text line
    # Line 1 lost "ello" (its ink no longer reaches the five-glyph "hello" extent)
    # and line 2 gained it, so the clipboard really carried the cut text across.
    cut = l1 < 30
    pasted = l2 > 65
    print(("  ok   " if (cut and pasted) else "  FAIL ") +
          "cut text left line 1 and pasted into line 2 (ink ends at %d and %d)" % (l1, l2))
    sys.exit(0 if (cut and pasted) else 1)


def check_nedit_paste_wl(argv):
    im = Image.open(argv[1]).convert('L')
    need_size(im, (747, 397))
    cols = [x for x in range(0, 400)
            if any(im.getpixel((x, y)) < 128 for y in range(30, 46))]
    right = max(cols) if cols else 0
    ok = right > 150
    print(("  ok   " if ok else "  FAIL ") +
          "NEdit pasted the Wayland clipboard (line 1 ink ends at x=%d)" % right)
    sys.exit(0 if ok else 1)


def check_nedit_undo(argv):
    a = Image.open(argv[1]).convert('L')
    b = Image.open(argv[2]).convert('L')
    need_size(a, (747, 397))
    need_size(b, (747, 397))
    def ink(im):
        cols = [x for x in range(0, 400)
                if any(im.getpixel((x, y)) < 128 for y in range(30, 46))]
        return max(cols) if cols else 0
    typed, undone = ink(a), ink(b)
    ok = typed > 95 and undone < typed - 15
    print(("  ok   " if ok else "  FAIL ") +
          "Ctrl+Z undid the last insert (line 1 ink %d -> %d)" % (typed, undone))
    sys.exit(0 if ok else 1)


def check_draw(argv):
    im = Image.open(argv[1]).convert('RGBA')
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


def check_csd(argv):
    im = Image.open(argv[1]).convert('RGBA')
    w, h = im.size
    top = im.getpixel((5, 5))[:3]
    # The drawn titlebar is dark; the X content below it starts at y=24.
    body = im.getpixel((5, 100))[:3]
    ok = sum(top) < 200 and sum(body) >= 600
    print(("  ok   " if ok else "  FAIL ") +
          "client-side titlebar present: top=%s content=%s" % (top, body))
    sys.exit(0 if ok else 1)


def check_popup_paint(argv):
    """A posted menu (tests/test_popup.c), composited over its window: the
    menu sits below the menu bar, every item is painted, the item under the
    pointer is armed, and the window shows around it."""
    im = Image.open(argv[1]).convert('RGB')
    want = {
        "armed item 'Alpha'  (26,30)": ((26, 30), (48, 96, 160)),
        "item 'Beta'         (116,63)": ((116, 63), (216, 216, 208)),
        "item 'Quit'         (116,93)": ((116, 93), (216, 216, 208)),
        "menu background     (153,74)": ((153, 74), (240, 240, 232)),
        "menu bar            (100,10)": ((100, 10), (192, 192, 192)),
        "window beside menu  (200,150)": ((200, 150), (255, 255, 255)),
    }
    bad = 0
    for name, (pt, colour) in want.items():
        got = im.getpixel(pt)
        ok = near(got, colour)
        print(("  ok   " if ok else "  FAIL ") + name + " -> " + str(got))
        bad += 0 if ok else 1
    sys.exit(1 if bad else 0)


CHECKS = {
    'popup-paint': check_popup_paint,
    'draw': check_draw,
    'csd': check_csd,
    'xv': check_xv,
    'xft': check_xft,
    'xim-position': check_xim_position,
    'xm-resize': check_xm_resize,
    'xm-kbd': check_xm_kbd,
    'xm-backspace': check_xm_backspace,
    'nedit-cursor': check_nedit_cursor,
    'nedit-dragselect': check_nedit_dragselect,
    'nedit-ctrl-keys': check_nedit_ctrl_keys,
    'nedit-cutpaste': check_nedit_cutpaste,
    'nedit-paste-wl': check_nedit_paste_wl,
    'nedit-undo': check_nedit_undo,
}


def main():
    if len(sys.argv) < 2 or sys.argv[1] not in CHECKS:
        sys.stderr.write("usage: pixcheck.py CHECK IMAGE [ARGS...]\nchecks: %s\n"
                         % " ".join(sorted(CHECKS)))
        sys.exit(2)
    CHECKS[sys.argv[1]](sys.argv[1:])
    sys.exit(0)


if __name__ == '__main__':
    main()
