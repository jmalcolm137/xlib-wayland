/* test_xfixes.c — exercise the libXfixes and libXcursor facades.
 *
 * Registers an XFixes selection-input interest and checks a
 * XFixesSelectionNotify arrives when the owner changes (what GDK uses to keep
 * the paste UI in sync), loads a themed cursor by shape and an image cursor
 * through libXcursor, then covers the rest of the XFixes surface: cursor
 * images and names, hide/show, window shape regions, region expansion,
 * pointer barriers and the client disconnect mode.
 */
#include "mw_safe.h"
#include <X11/Xlib.h>
#include <X11/Xatom.h>
#include <X11/cursorfont.h>
#include <X11/extensions/Xfixes.h>
#include <X11/extensions/shape.h>
#include <X11/Xcursor/Xcursor.h>

#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "harness.h"

static int region_is(Display *d, XserverRegion r, short x, short y,
                     unsigned short w, unsigned short h)
{
    int n = -1;
    XRectangle *__single rects = ((XRectangle *__single)(XFixesFetchRegion(d, r, &n)));
    if (!rects) return 0;
    int ok = n == 1 && rects[0].x == x && rects[0].y == y &&
             rects[0].width == w && rects[0].height == h;
    XFree(rects);
    return ok;
 }

int main(void)
{

    Display *__single d = ((Display *__single)(XOpenDisplay(NULL)));
    if (!d)
        return mw_no_display();

    int base = 0, eb = 0;
    CHECK(XFixesQueryExtension(d, &base, &eb));

    int scr = XDefaultScreen(d);
    Window w = XCreateSimpleWindow(d, XRootWindow(d, scr), 0, 0, 100, 100, 0, 0, 0);
    XSelectInput(d, w, StructureNotifyMask);
    XMapWindow(d, w);
    XFlush(d);

    /* A private selection, so this does not disturb the clipboard bridge. */
    Atom sel = XInternAtom(d, "_MW_XFIXES_TEST", False);
    XFixesSelectSelectionInput(d, w, sel,
                               XFixesSetSelectionOwnerNotifyMask |
                               XFixesSelectionWindowDestroyNotifyMask |
                               XFixesSelectionClientCloseNotifyMask);
    XSetSelectionOwner(d, sel, w, CurrentTime);
    XFlush(d);

    int got = 0;
    for (int i = 0; i < 200 && !got; i++) {
        while (XPending(d)) {
            XEvent e;
            XNextEvent(d, &e);
            if (e.type == base) {
                XFixesSelectionNotifyEvent *sn =
                    MW_FORGE_PTR(XFixesSelectionNotifyEvent *, &e);
                got = sn->selection == sel && sn->owner == w;
                NOTE("XFIXES:GOT sel=%lu owner=0x%lx subtype=%d",
                     (unsigned long)sn->selection, (unsigned long)sn->owner,
                     sn->subtype);
            }
        }
        if (!got) usleep(10000);
    }
    CHECK(got);

    /* Xcursor: settings, a themed cursor by shape, and an image cursor. */
    char *__null_terminated _Nullable theme = XcursorGetTheme(d);
    if (theme) free(MW_FORGE_PTR(char *, theme));
    XcursorSetDefaultSize(d, 32);
    XcursorSetTheme(d, "Adwaita");
    CHECK(XcursorGetDefaultSize(d) == 32);
    Cursor shape = XcursorShapeLoadCursor(d, XC_left_ptr);
    CHECK(shape != None);

    XcursorImage *__single _Nullable img_raw = XcursorImageCreate(4, 3);
    Cursor image = None;
    if (img_raw) {
        XcursorImage *img = MW_FORGE_PTR(XcursorImage *, img_raw);
        if (img->pixels) {
            XcursorPixel *pix = MW_FORGE_PTR(XcursorPixel *, img->pixels);
            for (size_t i = 0; i < 12; i++)
                *MW_AT(XcursorPixel, pix, i) = 0xff003000u + (unsigned)i;
        }
        img->xhot = 1; img->yhot = 2;
        image = XcursorImageLoadCursor(d, img);
        XcursorImageDestroy(img);
    }
    CHECK(image != None);
    /* tests/integration/extensions.sh greps these lines. */
    NOTE("XCURSOR: shape=%ld image=%ld", (long)shape, (long)image);

    /* XFixesGetCursorImage reports the cursor last defined, pixels and all. */
    XDefineCursor(d, w, image);
    XFixesCursorImage *__single _Nullable ci_raw = XFixesGetCursorImage(d);
    XFixesCursorImage *ci = ci_raw ? MW_FORGE_PTR(XFixesCursorImage *, ci_raw) : NULL;
    CHECK(ci && ci->width == 4 && ci->height == 3 && ci->xhot == 1 && ci->yhot == 2);
    CHECK(ci && *MW_AT(unsigned long, ci->pixels, 0) == 0xff003000ul &&
          *MW_AT(unsigned long, ci->pixels, 11) == 0xff00300bul);
    CHECK(ci && ci->cursor_serial == image);
    XFree(MW_FORGE_PTR(char *, ci));

    /* Names: set and read back; a theme cursor carries its theme name. */
    XFixesSetCursorName(d, image, "mw-test-cursor");
    Atom atom = None;
    const char *__null_terminated _Nullable name =
        XFixesGetCursorName(d, image, &atom);
    CHECK(name && !strcmp(name, "mw-test-cursor") &&
          atom == XInternAtom(d, "mw-test-cursor", True));
    if (name) free(MW_FORGE_PTR(char *, name));
    ci_raw = XFixesGetCursorImage(d);
    ci = ci_raw ? MW_FORGE_PTR(XFixesCursorImage *, ci_raw) : NULL;
    CHECK(ci && ci->name &&
          !strcmp(MW_FORGE_PTR(const char *__null_terminated, ci->name),
                  "mw-test-cursor"));
    XFree(MW_FORGE_PTR(char *, ci));

    XDefineCursor(d, w, shape);
    ci_raw = XFixesGetCursorImage(d);
    ci = ci_raw ? MW_FORGE_PTR(XFixesCursorImage *, ci_raw) : NULL;
    if (ci) {
        CHECK(ci->width > 0 && ci->height > 0 && ci->cursor_serial == shape);
        CHECK(ci->name &&
              !strcmp(MW_FORGE_PTR(const char *__null_terminated, ci->name),
                      "left_ptr"));
        unsigned long opaque = 0;
        for (int i = 0; i < ci->width * ci->height; i++)
            if (*MW_AT(unsigned long, ci->pixels, (size_t)i) >> 24) opaque++;
        CHECK(opaque > 0);
        XFree(MW_FORGE_PTR(char *, ci));
    } else {
        NOTE("no Xcursor file for the theme's left_ptr; theme image not checked");
    }

    /* XFixesChangeCursorByName points every cursor of that name at the image. */
    XFixesChangeCursorByName(d, image, "left_ptr");
    XDefineCursor(d, w, shape);
    ci_raw = XFixesGetCursorImage(d);
    ci = ci_raw ? MW_FORGE_PTR(XFixesCursorImage *, ci_raw) : NULL;
    CHECK(ci && ci->cursor_serial == image);
    XFree(MW_FORGE_PTR(char *, ci));

    /* Hide/show nest; the cursor image stays available while hidden. */
    XFixesHideCursor(d, w);
    XFixesHideCursor(d, w);
    XFixesShowCursor(d, w);
    ci_raw = XFixesGetCursorImage(d);
    ci = ci_raw ? MW_FORGE_PTR(XFixesCursorImage *, ci_raw) : NULL;
    CHECK(ci && ci->cursor_serial == image);
    XFree(MW_FORGE_PTR(char *, ci));
    XFixesShowCursor(d, w);
    XFixesShowCursor(d, w);              /* unmatched: ignored */
    XSync(d, False);

    /* Shape regions show up through the SHAPE API and back through XFixes. */
    XRectangle r1 = { 10, 10, 30, 20 };
    XserverRegion sr = XFixesCreateRegion(d, &r1, 1);
    XFixesSetWindowShapeRegion(d, w, ShapeBounding, 5, 5, sr);
    Bool bshaped = False, cshaped;
    int xb = 0, yb = 0, xc, yc;
    unsigned int wb = 0, hb = 0, wc, hc;
    XShapeQueryExtents(d, w, &bshaped, &xb, &yb, &wb, &hb, &cshaped, &xc, &yc,
                       &wc, &hc);
    CHECK(bshaped && xb == 15 && yb == 15 && wb == 30 && hb == 20);
    int n = 0, ordering;
    XRectangle *__single _Nullable sh_raw = XShapeGetRectangles(d, w, ShapeBounding, &n, &ordering);
    XRectangle *sh = sh_raw ? MW_FORGE_PTR(XRectangle *, sh_raw) : NULL;
    CHECK(n == 1 && sh && MW_AT(XRectangle, sh, 0)->x == 15 &&
          MW_AT(XRectangle, sh, 0)->width == 30);
    XFree(sh);
    XserverRegion wr = XFixesCreateRegionFromWindow(d, w, WindowRegionBounding);
    CHECK(region_is(d, wr, 15, 15, 30, 20));
    XFixesSetWindowShapeRegion(d, w, ShapeBounding, 0, 0, None);
    XShapeQueryExtents(d, w, &bshaped, &xb, &yb, &wb, &hb, &cshaped, &xc, &yc,
                       &wc, &hc);
    CHECK(!bshaped && wb == 100 && hb == 100);

    /* Expanding grows each rectangle by the given margins. */
    XserverRegion er = XFixesCreateRegion(d, NULL, 0);
    XFixesExpandRegion(d, er, sr, 1, 2, 3, 4);
    CHECK(region_is(d, er, 9, 7, 33, 27));

    /* A GC's clip rectangles. */
    GC gc = XCreateGC(d, w, 0, NULL);
    XSetClipRectangles(d, gc, 0, 0, &r1, 1, Unsorted);
    XserverRegion gr = XFixesCreateRegionFromGC(d, gc);
    CHECK(region_is(d, gr, 10, 10, 30, 20));
    XFreeGC(d, gc);

    /* Pointer barriers get distinct ids (they are not enforced). */
    PointerBarrier b1 = XFixesCreatePointerBarrier(d, w, 0, 0, 0, 50, 0, 0, NULL);
    PointerBarrier b2 = XFixesCreatePointerBarrier(d, w, 0, 0, 50, 0, 0, 0, NULL);
    CHECK(b1 != None && b2 != None && b1 != b2);
    XFixesDestroyPointerBarrier(d, b1);
    XFixesDestroyPointerBarrier(d, b2);

    CHECK(XFixesGetClientDisconnectMode(d) == XFixesClientDisconnectFlagDefault);
    XFixesSetClientDisconnectMode(d, XFixesClientDisconnectFlagTerminate);
    CHECK(XFixesGetClientDisconnectMode(d) == XFixesClientDisconnectFlagTerminate);

    XFixesDestroyRegion(d, sr);
    XFixesDestroyRegion(d, wr);
    XFixesDestroyRegion(d, er);
    XFixesDestroyRegion(d, gr);
    XSync(d, False);
    XCloseDisplay(d);
    return mw_test_done();
}
