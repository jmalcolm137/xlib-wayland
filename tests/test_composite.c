/* test_composite.c — the compositing/transparency path:
 * a depth-32 ARGB visual, the _NET_WM_CM_Sn claim GDK uses to decide the screen
 * is composited, alpha-preserving drawing, and the XComposite/XDamage facades.
 */
#include "mw_safe.h"
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/extensions/Xcomposite.h>
#include <X11/extensions/Xdamage.h>
#include <X11/extensions/Xrender.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

int main(void)
{

    Display *__single d = ((Display *__single)(XOpenDisplay(NULL)));
    if (!d) { fprintf(stderr, "test_composite: no display\n"); return 77;  /* skipped: no display */ }

    /* The ARGB visual GTK needs (depth 32, RGB masks 0xff0000/0xff00/0xff). */
    XVisualInfo tmpl;
    memset(&tmpl, 0, sizeof tmpl);
    tmpl.depth = 32;
    int n = 0;
    XVisualInfo *__single _Nullable list_raw =
        XGetVisualInfo(d, VisualDepthMask, &tmpl, &n);
    XVisualInfo *list = list_raw ? MW_FORGE_PTR(XVisualInfo *, list_raw) : NULL;
    XVisualInfo *vi = (list && n >= 1) ? MW_AT(XVisualInfo, list, 0) : NULL;
    int rgba_ok = vi &&
                  vi->red_mask == 0xff0000 &&
                  vi->green_mask == 0x00ff00 &&
                  vi->blue_mask == 0x0000ff;

    if (!vi) { fprintf(stderr, "test_composite: no depth-32 visual\n"); return 1; }

    /* The shim owns _NET_WM_CM_S0, so gdk_screen_is_composited() is true. */
    Atom cm = XInternAtom(d, "_NET_WM_CM_S0", False);
    int comp_ok = XGetSelectionOwner(d, cm) != None;

    int eb2 = 0, erb2 = 0;
    Bool composite = XCompositeQueryExtension(d, &eb2, &erb2);
    int cmaj = 0, cmin = 0;
    if (composite) XCompositeQueryVersion(d, &cmaj, &cmin);
    int deb = 0, derb = 0;
    Bool damage = XDamageQueryExtension(d, &deb, &derb);

    /* libXrender resolves visual ids through Xlib's _XVIDtoVisual and matches
     * the pointer, so the 32-bit visual must be recognised there too. */
    int renderfmt = list && XRenderFindVisualFormat(d, vi->visual) != NULL;

    Window root = XDefaultRootWindow(d);
    Colormap cmap = XCreateColormap(d, root, vi->visual, AllocNone);
    XSetWindowAttributes a;
    memset(&a, 0, sizeof a);
    a.colormap = cmap;
    a.background_pixel = 0;
    a.event_mask = ExposureMask;
    Window w = XCreateWindow(d, root, 0, 0, 32, 32, 0, 32, InputOutput,
                             vi->visual, CWColormap | CWBackPixel | CWEventMask,
                             &a);
    XMapWindow(d, w);
    for (;;) {
        XEvent e;
        XNextEvent(d, &e);
        if (e.type == Expose) break;
    }

    /* Registered for its side effect: damage reporting must not disturb the
     * ARGB path being checked. */
    Damage dm = damage ? XDamageCreate(d, w, XDamageReportBoundingBox) : None;
    (void)dm;

    XImage *img = XCreateImage(d, vi->visual, 32, ZPixmap, 0,
                               calloc(32 * 32, 4), 32, 32, 32, 0);
    if (img) {
        unsigned int *mpix = MW_FORGE_PTR(unsigned int *, img->data);
        for (int i = 0; i < 32 * 32; i++)
            *MW_AT(unsigned int, mpix, (size_t)i) = 0x80ff0000u;   /* half-alpha red */
    }
    GC gc = XCreateGC(d, w, 0, NULL);
    XPutImage(d, w, gc, img, 0, 0, 0, 0, 32, 32);
    XFlush(d);

    XImage *__single back = ((XImage *__single)(XGetImage(d, w, 0, 0, 32, 32, AllPlanes, ZPixmap)));
    unsigned int *bpix = back ? MW_FORGE_PTR(unsigned int *, back->data) : NULL;
    int alpha = bpix ? (int)(*MW_AT(unsigned int, bpix, 0) >> 24) : 0xff;

    int got = 0;
    for (int i = 0; i < 100 && !got; i++) {
        while (XPending(d)) {
            XEvent e;
            XNextEvent(d, &e);
            if (e.type == deb) got = 1;
        }
        if (!got) usleep(10000);
    }

    /* Pixmap drawing must also emit XDamageNotify when tracked by a Damage. */
    int got_pm = 0;
    if (damage) {
        Pixmap pm = XCreatePixmap(d, root, 16, 16, 24);
        GC pgc = XCreateGC(d, pm, 0, NULL);
        Damage pdm = XDamageCreate(d, pm, XDamageReportNonEmpty);
        XSync(d, True);
        XFillRectangle(d, pm, pgc, 0, 0, 8, 8);
        XSync(d, False);
        while (XPending(d)) {
            XEvent e;
            XNextEvent(d, &e);
            if (e.type == deb) got_pm = 1;
        }
        XDamageDestroy(d, pdm);
        XFreeGC(d, pgc);
        XFreePixmap(d, pm);
    }

    printf("COMPOSITE:rgba=%d cm=%d composite=%d xcomp=%d.%d damage=%d renderfmt=%d alpha=%02x notify=%d pm_notify=%d\n",
           rgba_ok, comp_ok, composite, cmaj, cmin, damage, renderfmt, alpha, got, got_pm);

    return (rgba_ok && comp_ok && composite && damage && renderfmt &&
            alpha < 0xff && got && got_pm) ? 0 : 1;
}
