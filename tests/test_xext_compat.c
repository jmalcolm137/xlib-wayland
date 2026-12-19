/* test_xext_compat.c — libXext's API beyond SHM/Sync: XShape (in libXext, as
 * in Xorg, over libX11's window shape), the extension error handler, the
 * Generic Event Extension query, and the obsolete extensions, which must all
 * report themselves absent.  Needs a compositor (run by `meson test`). */
#include "mw_safe.h"
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/Xproto.h>
#include <X11/extensions/Xext.h>
#include <X11/extensions/extutil.h>
#include <X11/extensions/shape.h>
#include <X11/extensions/sync.h>
#include <X11/extensions/multibuf.h>
#include <X11/extensions/Xag.h>
#include <X11/extensions/Xcup.h>
#include <X11/extensions/XEVI.h>
#include <X11/extensions/XLbx.h>
#include <X11/extensions/Xge.h>
#include <X11/extensions/xtestext1.h>

#include <string.h>

#include "harness.h"

static int handler_calls;
static char handler_ext[64], handler_reason[64];

static void copy_bounded(size_t cap, char *__counted_by(cap) dst,
                         _Xconst char *__null_terminated src)
{
    const char *__bidi_indexable sv = __null_terminated_to_indexable(src);
    size_t i = 0;
    for (; i + 1 < cap; i++) {
        char c = sv[i];
        dst[i] = c;
        if (c == 0) return;
    }
    dst[i] = 0;
}

static int ext_handler(Display *d, _Xconst char *__null_terminated ext,
                       _Xconst char *__null_terminated reason)
{
    (void)d;
    handler_calls++;
    copy_bounded(sizeof handler_ext, handler_ext, ext);
    copy_bounded(sizeof handler_reason, handler_reason, reason);
    return 0;
}


/* XShapeGetRectangles returns a public XRectangle array plus count; restore
 * the counted view for this test walk. */
static XRectangle *__bidi_indexable
rect_array(XRectangle *r, int n)
{
    (void)n;
    __unsafe {
        return __unsafe_forge_bidi_indexable(XRectangle *, r, (size_t)n);
    }
}

static void check_shape(Display *d, Window w)
{

    int ev = 0, err = 0, maj = 0, min = 0;
    CHECK(XShapeQueryExtension(d, &ev, &err));
    CHECK(XShapeQueryVersion(d, &maj, &min) && maj == 1);

    XRectangle r[2] = { { 0, 0, 10, 10 }, { 20, 0, 10, 10 } };
    XShapeCombineRectangles(d, w, ShapeBounding, 0, 0, r, 2, ShapeSet, Unsorted);
    int n = 0, ord = 0;
    XRectangle *__single _Nullable got =
        XShapeGetRectangles(d, w, ShapeBounding, &n, &ord);
    if (got && n == 2) {
        XRectangle *__bidi_indexable gv = rect_array(got, n);
        CHECK(gv[1].x == 20 && gv[1].width == 10);
    } else CHECK(0);
    if (got) XFree(got);

    XShapeOffsetShape(d, w, ShapeBounding, 5, 0);
    Bool bs = False, cs = True;
    int xb = 0, yb = 0, xc, yc;
    unsigned wb = 0, hb = 0, wc, hc;
    CHECK(XShapeQueryExtents(d, w, &bs, &xb, &yb, &wb, &hb, &cs, &xc, &yc, &wc, &hc));
    CHECK(bs && xb == 5 && wb == 30 && hb == 10 && !cs);

    Region reg = XCreateRegion();
    XRectangle box = { 0, 0, 4, 4 };
    XUnionRectWithRegion(&box, reg, reg);
    XShapeCombineRegion(d, w, ShapeBounding, 1, 1, reg, ShapeSet);
    XDestroyRegion(reg);
    got = XShapeGetRectangles(d, w, ShapeBounding, &n, &ord);
    if (got && n == 1) {
        XRectangle *__bidi_indexable gv = rect_array(got, n);
        CHECK(gv[0].x == 1 && gv[0].width == 4);
    } else CHECK(0);
    if (got) XFree(got);

    /* Shaping with a real 1-bit bitmap applies its set pixels with offset. */
    static const char bits[4] = {
        0x0f, /* row 0: bits 0..3 (x=0..3) */
        0x0f, /* row 1: bits 0..3 (x=0..3) */
        0x30, /* row 2: bits 4..5 (x=4..5) */
        0x30, /* row 3: bits 4..5 (x=4..5) */
    };
    Pixmap mask = XCreateBitmapFromData(d, w, bits, 8, 4);
    CHECK(mask != None);
    XShapeCombineMask(d, w, ShapeBounding, 10, 20, mask, ShapeSet);
    CHECK(XShapeQueryExtents(d, w, &bs, &xb, &yb, &wb, &hb, &cs, &xc, &yc, &wc, &hc));
    CHECK(bs && xb == 10 && yb == 20 && wb == 6 && hb == 4);
    got = XShapeGetRectangles(d, w, ShapeBounding, &n, &ord);
    if (got && n == 2) {
        XRectangle *__bidi_indexable gv = rect_array(got, n);
        CHECK(gv[0].x == 10 && gv[0].y == 20 &&
              gv[0].width == 4 && gv[0].height == 2 &&
              gv[1].x == 14 && gv[1].y == 22 &&
              gv[1].width == 2 && gv[1].height == 2);
    } else CHECK(0);
    if (got) XFree(got);
    XFreePixmap(d, mask);

    /* Unsetting the bounding shape (a None mask) restores the full window. */
    XShapeCombineMask(d, w, ShapeBounding, 0, 0, None, ShapeSet);
    CHECK(XShapeQueryExtents(d, w, &bs, &xb, &yb, &wb, &hb, &cs, &xc, &yc, &wc, &hc));
    CHECK(!bs && wb == 50);
}


static void check_extutil(Display *d)
{

    /* XMissingExtension goes through the handler, which can be replaced and
     * restored; passing NULL reinstates the default. */
    XextErrorHandler old = XSetExtensionErrorHandler(ext_handler);
    CHECK(old != NULL);
    XMissingExtension(d, "NO-SUCH-EXTENSION");
    CHECK(handler_calls == 1 && strcmp(handler_ext, "NO-SUCH-EXTENSION") == 0 &&
          strcmp(handler_reason, X_EXTENSION_MISSING) == 0);
    CHECK(XSetExtensionErrorHandler(NULL) == ext_handler);
    CHECK(XSetExtensionErrorHandler(old) != ext_handler);

    /* GE is reported exactly when the extension table has it. */
    int op, ev, err, gev, gerr;
    CHECK(XGEQueryExtension(d, &gev, &gerr) ==
          XQueryExtension(d, "Generic Event Extension", &op, &ev, &err));

    int prio = -1;
    CHECK(XSyncGetPriority(d, None, &prio) && prio == 0);
}


static void check_obsolete(Display *d, Window w)
{

    int a = 1, b = 1, c = 1;
    CHECK(!XmbufQueryExtension(d, &a, &b));
    Multibuffer bufs[2];
    CHECK(XmbufCreateBuffers(d, w, 2, MultibufferUpdateActionUndefined,
                             MultibufferUpdateHintFrequent, bufs) == 0);
    CHECK(!XagQueryVersion(d, &a, &b));
    XAppGroup g = 1;
    CHECK(!XagCreateNonembeddedApplicationGroup(d, &g) && g == None);
    CHECK(!XcupQueryVersion(d, &a, &b));
    XColor *__single _Nullable cols = NULL;
    CHECK(!XcupGetReservedColormapEntries(d, 0, &cols, &a) && !cols && a == 0);
    CHECK(!XeviQueryExtension(d));
    CHECK(!XLbxQueryExtension(d, &a, &b, &c));
    CHECK(XLbxGetEventBase(d) == -1);
    unsigned long sz = 1;
    CHECK(XTestQueryInputSize(d, &sz) == -1);
    CHECK(XTestFlush(d) == -1);
}


int main(void)
{

    Display *__single d = ((Display *__single)(XOpenDisplay(NULL)));
    if (!d)
        return mw_no_display();
    Window w = XCreateSimpleWindow(d, XDefaultRootWindow(d), 0, 0, 50, 40, 0, 0, 0);

    check_shape(d, w);
    check_extutil(d);
    check_obsolete(d, w);

    XDestroyWindow(d, w);
    XCloseDisplay(d);
    return mw_test_done();
 }
