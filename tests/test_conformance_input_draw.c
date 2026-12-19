/* test_conformance_input_draw.c — X11 behavioral conformance tests for XKB,
 * Xmb/Xwc/Xutf8 FontSets, core Drawing/GC pixel semantics, Selections, and
 * Event queue ordering. */
#include "mw_safe.h"
#include "mw_event.h"
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/Xatom.h>
#include <X11/XKBlib.h>
#include <X11/keysym.h>

#include <locale.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdbool.h>
#include <wchar.h>

#include "harness.h"

extern Bool XkbTranslateKey(Display *, KeyCode, unsigned int, unsigned int *, KeySym *);

/* --------------------------------------------------------------------- XKB */

static void check_xkb(Display *d, Window w)
{
    int maj = XkbMajorVersion, min = XkbMinorVersion;
    CHECK(XkbLibraryVersion(&maj, &min));

    int op = 0, ev = 0, err = 0;
    CHECK(XkbQueryExtension(d, &op, &ev, &err, &maj, &min));
    CHECK(XkbUseExtension(d, &maj, &min));

    XkbDescPtr desc = XkbGetKeyboard(d, XkbAllComponentsMask, XkbUseCoreKbd);
    CHECK(desc != NULL);
    if (desc) {
        CHECK(XkbGetNames(d, XkbAllNamesMask, desc) == Success);
        CHECK(XkbGetControls(d, XkbAllControlsMask, desc) == Success);
        CHECK(XkbGetIndicatorMap(d, XkbAllIndicatorsMask, desc) == Success);
        unsigned int rmods = 0;
        CHECK(XkbVirtualModsToReal(desc, 0xffff, &rmods));
        XkbFreeKeyboard(desc, XkbAllComponentsMask, True);
    }

    XkbDescPtr map = XkbGetMap(d, XkbAllClientInfoMask, XkbUseCoreKbd);
    CHECK(map != NULL);
    if (map) {
        CHECK(XkbGetUpdatedMap(d, XkbAllClientInfoMask, map) == Success);
        XkbFreeKeyboard(map, XkbAllComponentsMask, True);
    }

    XkbDescPtr allocd = XkbAllocKeyboard();
    CHECK(allocd != NULL);
    if (allocd) XkbFreeKeyboard(allocd, XkbAllComponentsMask, True);

    /* State, groups, modifiers, indicators */
    XkbStateRec st;
    memset(&st, 0, sizeof st);
    CHECK(XkbGetState(d, XkbUseCoreKbd, &st) == Success);
    CHECK(XkbLockGroup(d, XkbUseCoreKbd, 0));
    CHECK(XkbLatchGroup(d, XkbUseCoreKbd, 0));
    CHECK(XkbLockModifiers(d, XkbUseCoreKbd, LockMask, 0));
    CHECK(XkbLatchModifiers(d, XkbUseCoreKbd, ShiftMask, 0));

    unsigned int istate = 0;
    CHECK(XkbGetIndicatorState(d, XkbUseCoreKbd, &istate) == Success);
    Atom caps = XInternAtom(d, "Caps Lock", False);
    int idx = -1;
    Bool is_on = False;
    XkbGetNamedIndicator(d, caps, &idx, &is_on, NULL, NULL);

    /* Keysym translation */
    KeyCode kc_a = XKeysymToKeycode(d, XK_a);
    CHECK(kc_a != 0);
    if (kc_a) {
        KeySym ks = XkbKeycodeToKeysym(d, kc_a, 0, 0);
        CHECK(ks == XK_a || ks == XK_A);
        KeySym ks_shift = XkbKeycodeToKeysym(d, kc_a, 0, 1);
        CHECK(ks_shift == XK_A);

        unsigned int consumed = 0;
        KeySym out_ks = NoSymbol;
        CHECK(XkbLookupKeySym(d, kc_a, ShiftMask, &consumed, &out_ks));
        CHECK(out_ks == XK_A);

        out_ks = NoSymbol;
        CHECK(XkbTranslateKey(d, kc_a, ShiftMask, &consumed, &out_ks));
        CHECK(out_ks == XK_A);

        char buf[16] = "";
        int extra = 0;
        KeySym sym_a = XK_a;
        int n = XkbTranslateKeySym(d, &sym_a, 0, buf, sizeof buf, &extra);
        CHECK(n == 1 && buf[0] == 'a');

        sym_a = XK_a;
        n = XkbTranslateKeySym(d, &sym_a, ControlMask, buf, sizeof buf, &extra);
        CHECK(n == 1 && buf[0] == 1); /* Ctrl+A == 0x01 */
    }

    /* Detectable auto-repeat & bell */
    Bool supported = False;
    CHECK(XkbSetDetectableAutoRepeat(d, True, &supported));
    CHECK(XkbBell(d, w, 0, None));
    CHECK(XkbForceBell(d, 0));
    CHECK(XkbSelectEvents(d, XkbUseCoreKbd, XkbStateNotifyMask, XkbStateNotifyMask));
    CHECK(XkbSelectEventDetails(d, XkbUseCoreKbd, XkbStateNotify,
                                XkbAllStateComponentsMask, XkbAllStateComponentsMask));
}

/* ----------------------------------------------------------- Xmb / Xwc / Xutf8 */

static void check_xmb_fontset(Display *d, Drawable dr, GC gc)
{
    mw_setlocale(LC_CTYPE, "");
    char **__single _Nullable missing = NULL;
    int nmissing = 0;
    char *__single _Nullable defstr = NULL;
    XFontSet fs = XCreateFontSet(d, "-misc-fixed-medium-r-*-*-14-*-*-*-*-*-*-*,*",
                                 &missing, &nmissing, &defstr);
    CHECK(fs != NULL);
    if (missing)
        XFreeStringList(mw_xlib_strlist(missing));
    if (!fs) return;

    XFontStruct **__single _Nullable fonts = NULL;
    char **__single _Nullable names = NULL;
    int nf = XFontsOfFontSet(fs, &fonts, &names);
    CHECK(nf >= 1 && fonts != NULL && names != NULL);
    CHECK(XBaseFontNameListOfFontSet(fs) != NULL);
    CHECK(XLocaleOfFontSet(fs) != NULL);

    XFontSetExtents *__single _Nullable ext = XExtentsOfFontSet(fs);
    CHECK(ext != NULL && ext->max_logical_extent.height > 0);
    if (!ext) return;

    const char *__null_terminated hello = "Hello";
    int esc_mb = XmbTextEscapement(fs, hello, 5);
    int esc_u8 = Xutf8TextEscapement(fs, hello, 5);
    CHECK(esc_mb > 0 && esc_mb == esc_u8);

    XRectangle ink, log;
    int adv = XmbTextExtents(fs, hello, 5, &ink, &log);
    CHECK(adv == esc_mb && log.width > 0 && log.height > 0);
    int adv_u8 = Xutf8TextExtents(fs, hello, 5, &ink, &log);
    CHECK(adv_u8 == esc_u8 && log.width > 0);

    XRectangle ink_arr[8], log_arr[8];
    int nchars = 0;
    XRectangle overall_ink, overall_log;
    CHECK(XmbTextPerCharExtents(fs, hello, 5, ink_arr, log_arr, 8, &nchars,
                                &overall_ink, &overall_log) != 0);
    CHECK(nchars == 5 && overall_log.width > 0);

    /* Wide char APIs */
    const wchar_t whello[] = L"Hello";
    int esc_wc = XwcTextEscapement(fs, whello, 5);
    CHECK(esc_wc > 0);
    int adv_wc = XwcTextExtents(fs, whello, 5, &ink, &log);
    CHECK(adv_wc == esc_wc && log.width > 0);

    /* Draw variants */
    XmbDrawString(d, dr, fs, gc, 4, 20, hello, 5);
    Xutf8DrawString(d, dr, fs, gc, 4, 36, "Caf\xc3\xa9", 5);
    XmbDrawImageString(d, dr, fs, gc, 4, 52, hello, 5);
    Xutf8DrawImageString(d, dr, fs, gc, 4, 68, hello, 5);
    XwcDrawString(d, dr, fs, gc, 4, 84, whello, 5);
    XwcDrawImageString(d, dr, fs, gc, 4, 100, whello, 5);

    /* XwcTextListToTextProperty round-trip */
    wchar_t w1[] = L"Wide1";
    wchar_t w2[] = L"Wide2";
    wchar_t *wlist[2] = { w1, w2 };
    XTextProperty tp;
    memset(&tp, 0, sizeof tp);
    CHECK(XwcTextListToTextProperty(d, wlist, 2, XStdICCTextStyle, &tp) == Success);
    wchar_t **__single _Nullable got_w = NULL;
    int ngot = 0;
    CHECK(XwcTextPropertyToTextList(d, &tp, &got_w, &ngot) == Success);
    CHECK(ngot == 2 && got_w != NULL);
    if (got_w && ngot == 2) {
        wchar_t **__bidi_indexable wv =
            mw_xlib_wcs_list_view(got_w, (size_t)ngot);
        const wchar_t *__bidi_indexable g0 = mw_xlib_wcs_view(wv[0]);
        const wchar_t *__bidi_indexable g1 = mw_xlib_wcs_view(wv[1]);
        const wchar_t *__bidi_indexable e0 = mw_xlib_wcs_view(w1);
        const wchar_t *__bidi_indexable e1 = mw_xlib_wcs_view(w2);
        bool ok = false;
        if (g0 && g1 && e0 && e1) {
            ok = true;
            for (size_t i = 0; ok; i++) {
                if (g0[i] != e0[i]) ok = false;
                if (!g0[i]) break;
            }
            for (size_t i = 0; ok; i++) {
                if (g1[i] != e1[i]) ok = false;
                if (!g1[i]) break;
            }
        }
        CHECK(ok);
    }
    if (got_w)
        XwcFreeStringList(mw_xlib_wcslist(got_w));
    XFree(tp.value);

    XFreeFontSet(d, fs);
}

/* ----------------------------------------------------- Drawing & GC pixels */

static void check_drawing_and_gc(Display *d, Window w)
{
    Pixmap pm = XCreatePixmap(d, w, 64, 64, 24);
    CHECK(pm != None);
    GC gc = XCreateGC(d, pm, 0, NULL);
    CHECK(gc != NULL);

    /* Clear to black */
    XSetForeground(d, gc, 0x000000UL);
    XFillRectangle(d, pm, gc, 0, 0, 64, 64);

    /* Points, lines, segments, rectangles, arcs, polygon */
    XSetForeground(d, gc, 0xff0000UL);
    XDrawPoint(d, pm, gc, 2, 2);
    XPoint pts[2] = { { 4, 2 }, { 6, 2 } };
    XDrawPoints(d, pm, gc, pts, 2, CoordModeOrigin);

    XSetForeground(d, gc, 0x00ff00UL);
    XPoint poly[3] = { { 10, 10 }, { 20, 0 }, { 0, 20 } };
    XDrawLines(d, pm, gc, poly, 3, CoordModePrevious);

    XSegment segs[2] = { { 0, 40, 20, 40 }, { 0, 42, 20, 42 } };
    XDrawSegments(d, pm, gc, segs, 2);

    XSetForeground(d, gc, 0x0000ffUL);
    XFillArc(d, pm, gc, 32, 32, 24, 24, 0, 360 * 64);
    XDrawArc(d, pm, gc, 32, 4, 20, 20, 0, 180 * 64);
    XArc arcs[1] = { { 4, 48, 12, 12, 0, 360 * 64 } };
    XDrawArcs(d, pm, gc, arcs, 1);
    XFillArcs(d, pm, gc, arcs, 1);

    XPoint tri[3] = { { 2, 20 }, { 14, 20 }, { 8, 32 } };
    XFillPolygon(d, pm, gc, tri, 3, Convex, CoordModeOrigin);

    /* Dashes & stipple */
    const char dashes[2] = { 4, 2 };
    XSetLineAttributes(d, gc, 2, LineOnOffDash, CapButt, JoinMiter);
    XSetDashes(d, gc, 0, dashes, 2);
    XDrawLine(d, pm, gc, 0, 58, 60, 58);

    static const char stip_bits[2] = { 0x05, 0x0a };
    Pixmap stip = XCreateBitmapFromData(d, w, stip_bits, 4, 2);
    CHECK(stip != None);
    XSetStipple(d, gc, stip);
    XSetTSOrigin(d, gc, 0, 0);
    XSetFillStyle(d, gc, FillStippled);
    XFillRectangle(d, pm, gc, 20, 48, 8, 8);
    XSetFillStyle(d, gc, FillSolid);

    /* XCopyPlane from 1-bit bitmap -> verify foreground/background pixels */
    static const char plane_bits[2] = { 0x03, 0x00 }; /* row 0: x=0,1 set */
    Pixmap bmp = XCreateBitmapFromData(d, w, plane_bits, 4, 2);
    XSetForeground(d, gc, 0x00abcdefUL);
    XSetBackground(d, gc, 0x00123456UL);
    XCopyPlane(d, bmp, pm, gc, 0, 0, 4, 2, 50, 0, 1);

    XImage *__single img = ((XImage *__single)(XGetImage(d, pm, 0, 0, 64, 64, AllPlanes, ZPixmap)));
    CHECK(img != NULL);
    if (img) {
        CHECK((XGetPixel(img, 2, 2) & 0xffffffUL) == 0xff0000UL);
        CHECK((XGetPixel(img, 44, 44) & 0xffffffUL) == 0x0000ffUL);
        CHECK((XGetPixel(img, 50, 0) & 0xffffffUL) == 0x00abcdefUL);
        CHECK((XGetPixel(img, 52, 0) & 0xffffffUL) == 0x00123456UL);
        XDestroyImage(img);
    }

    /* XGetGCValues & XCopyGC */
    XGCValues v;
    memset(&v, 0, sizeof v);
    CHECK(XGetGCValues(d, gc, GCForeground | GCBackground | GCLineWidth, &v) != 0);
    CHECK(v.foreground == 0x00abcdefUL && v.background == 0x00123456UL &&
          v.line_width == 2);

    GC gc2 = XCreateGC(d, pm, 0, NULL);
    CHECK(XCopyGC(d, gc, GCForeground | GCLineWidth | GCDashList, gc2) != 0);
    memset(&v, 0, sizeof v);
    CHECK(XGetGCValues(d, gc2, GCForeground | GCLineWidth, &v) != 0);
    CHECK(v.foreground == 0x00abcdefUL && v.line_width == 2);

    /* Window clear */
    CHECK(XClearArea(d, w, 0, 0, 10, 10, False) != 0);
    CHECK(XClearWindow(d, w) != 0);

    XFreeGC(d, gc2);
    XFreeGC(d, gc);
    XFreePixmap(d, bmp);
    XFreePixmap(d, stip);
    XFreePixmap(d, pm);
}

/* --------------------------------------------------- Selections & Events */

static Bool match_client_msg(Display *d, XEvent *e, XPointer arg)
{
    (void)d;
    const long *__bidi_indexable av = mw_xlib_long_view(arg, 1);
    Atom want = (Atom)av[0];
    const XClientMessageEvent *ce = mw_event_client_const(e);
    return ce->type == ClientMessage && ce->message_type == want;
}

static Atom client_msg_type(const XEvent *e)
{
    const XClientMessageEvent *ce = mw_event_client_const(e);
    return ce->message_type;
}

static void check_selections_and_events(Display *d, Window w)
{
    /* In-process selection ownership & conversion */
    Atom sel = XInternAtom(d, "MW_CONF_SEL", False);
    Atom tgt = XInternAtom(d, "STRING", False);
    Atom prp = XInternAtom(d, "MW_CONF_SEL_PROP", False);
    XSetSelectionOwner(d, sel, w, CurrentTime);
    CHECK(XGetSelectionOwner(d, sel) == w);
    XConvertSelection(d, sel, tgt, prp, w, CurrentTime);

    XEvent ev;
    CHECK(XCheckTypedWindowEvent(d, w, SelectionRequest, &ev));
    const XSelectionRequestEvent *sr =
        mw_event_selection_request_const(&ev);
    CHECK(sr->selection == sel && sr->target == tgt && sr->property == prp);

    /* Unsetting selection owner -> None */
    XSetSelectionOwner(d, sel, None, CurrentTime);
    CHECK(XGetSelectionOwner(d, sel) == None);

    /* Event queue: XPutBackEvent LIFO + XPeekEvent + XPeekIfEvent + XCheckIfEvent */
    Atom a1 = XInternAtom(d, "MW_EV_1", False);
    Atom a2 = XInternAtom(d, "MW_EV_2", False);
    XEvent e1, e2;
    memset(&e1, 0, sizeof e1);
    memset(&e2, 0, sizeof e2);
    XClientMessageEvent *c1 = mw_event_client(&e1);
    XClientMessageEvent *c2 = mw_event_client(&e2);
    c1->type = ClientMessage; c1->window = w; c1->message_type = a1; c1->format = 32;
    c2->type = ClientMessage; c2->window = w; c2->message_type = a2; c2->format = 32;

    XPutBackEvent(d, &e1);
    XPutBackEvent(d, &e2);
    CHECK(XEventsQueued(d, QueuedAlready) >= 2);
    CHECK(XEventsQueued(d, QueuedAfterFlush) >= 2);
    CHECK(XEventsQueued(d, QueuedAfterReading) >= 2);

    XEvent peek;
    CHECK(XPeekEvent(d, &peek) != 0 && client_msg_type(&peek) == a2);

    XEvent found;
    /* Real libX11's XPeekIfEvent returns 0 after copying the match. */
    CHECK(XPeekIfEvent(d, &found, match_client_msg, (XPointer)&a1) == 0);
    CHECK(client_msg_type(&found) == a1);
    CHECK(XCheckIfEvent(d, &found, match_client_msg, (XPointer)&a1));
    CHECK(client_msg_type(&found) == a1);
    CHECK(!XCheckIfEvent(d, &found, match_client_msg, (XPointer)&a1));
    CHECK(XCheckIfEvent(d, &found, match_client_msg, (XPointer)&a2));
    CHECK(client_msg_type(&found) == a2);
}

int main(void)
{
    Display *__single d = ((Display *__single)(XOpenDisplay(NULL)));
    if (!d) return mw_no_display();
    Window w = XCreateSimpleWindow(d, XDefaultRootWindow(d), 0, 0, 120, 120, 0, 0, 0);
    Pixmap dr = XCreatePixmap(d, w, 120, 120, 24);
    GC gc = XCreateGC(d, dr, 0, NULL);
    if (!gc) return 1;

    check_xkb(d, w);
    check_xmb_fontset(d, dr, gc);
    check_drawing_and_gc(d, w);
    check_selections_and_events(d, w);

    XFreeGC(d, gc);
    XFreePixmap(d, dr);
    XDestroyWindow(d, w);
    XCloseDisplay(d);
    return mw_test_done();
}
