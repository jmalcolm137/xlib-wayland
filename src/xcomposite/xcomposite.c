/* xcomposite.c — a libXcomposite facade over the Wayland Xlib shim.
 *
 * Installed as libXcomposite.so.1.  Under Wayland there is no separate X
 * compositor to redirect windows into; the Wayland compositor blends our
 * surfaces.  The shim owns _NET_WM_CM_S0 so GDK takes its composited path for
 * RGBA windows, and the redirect/unredirect calls are therefore no-ops.
 */
#pragma GCC visibility push(default)
#include "mw_safe.h"
#include <X11/Xlib.h>
#include <X11/extensions/Xcomposite.h>
#include <X11/extensions/Xfixes.h>
#pragma GCC visibility pop
#include "mw_ext.h"

#include <string.h>

Bool XCompositeQueryExtension(Display *dpy, int *_Nullable event_base_return,
                              int *_Nullable error_base_return)
{
    (void)dpy;
    if (event_base_return) *event_base_return = 0;
    if (error_base_return) *error_base_return = 0;
    return True;
}

Status XCompositeQueryVersion(Display *dpy, int *_Nullable major_version_return,
                              int *_Nullable minor_version_return)
{
    (void)dpy;
    /* 0.4 so GDK's have_xcomposite test (major > 0 || minor >= 4) passes. */
    if (major_version_return) *major_version_return = 0;
    if (minor_version_return) *minor_version_return = 4;
    return 1;
}

int XCompositeVersion(void) { return XCOMPOSITE_VERSION; }

void XCompositeRedirectWindow(Display *dpy, Window window, int update)
{ (void)dpy; (void)window; (void)update; }

void XCompositeRedirectSubwindows(Display *dpy, Window window, int update)
{ (void)dpy; (void)window; (void)update; }

void XCompositeUnredirectWindow(Display *dpy, Window window, int update)
{ (void)dpy; (void)window; (void)update; }

void XCompositeUnredirectSubwindows(Display *dpy, Window window, int update)
{ (void)dpy; (void)window; (void)update; }

XserverRegion XCompositeCreateRegionFromBorderClip(Display *dpy, Window window)
{
    Window root; int x, y; unsigned int w, h, bw, depth;
    if (!XGetGeometry(dpy, window, &root, &x, &y, &w, &h, &bw, &depth))
        return None;
    /* Xwayland without a redirecting compositor reports an empty border
     * clip region for mapped top-level/override windows. */
    return (XserverRegion)mw_xfixes_new_region(dpy, NULL, 0);
}

Pixmap XCompositeNameWindowPixmap(Display *dpy, Window window)
{
    Window root = None;
    int x = 0, y = 0;
    unsigned int w = 0, h = 0, bw = 0, depth = 0;
    if (!XGetGeometry(dpy, window, &root, &x, &y, &w, &h, &bw, &depth) ||
        depth == 0)
        return None;
    Pixmap pm = XCreatePixmap(dpy, window, w, h, depth);
    if (pm == None) return None;
    GC gc = XCreateGC(dpy, window, 0, NULL);
    if (!gc) { XFreePixmap(dpy, pm); return None; }
    XSetGraphicsExposures(dpy, gc, False);
    XCopyArea(dpy, window, pm, gc, 0, 0, w, h, 0, 0);
    XFreeGC(dpy, gc);
    return pm;
}

/* The overlay window is where a compositor draws; GDK uses it for the XDND
 * drag window when composited.  Match Xwayland's lazy per-root override
 * redirect InputOutput overlay window (unmapped, screen sized). */
static Display *_Nullable overlay_dpy;
static Window overlay_root;
static Window overlay_win;

Window XCompositeGetOverlayWindow(Display *dpy, Window window)
{
    Window root = None;
    int x = 0, y = 0;
    unsigned int w = 0, h = 0, bw = 0, depth = 0;
    if (!XGetGeometry(dpy, window, &root, &x, &y, &w, &h, &bw, &depth))
        return window;
    if (overlay_win != None && overlay_dpy == dpy && overlay_root == root)
        return overlay_win;
    Window rr = None;
    int rx = 0, ry = 0;
    unsigned int rw = 0, rh = 0, rbw = 0, rd = 0;
    if (!XGetGeometry(dpy, root, &rr, &rx, &ry, &rw, &rh, &rbw, &rd))
        return window;
    XSetWindowAttributes attr;
    memset(&attr, 0, sizeof attr);
    attr.override_redirect = True;
    overlay_win = XCreateWindow(dpy, root, 0, 0, rw, rh,
                                0, CopyFromParent, InputOutput, CopyFromParent,
                                CWOverrideRedirect, &attr);
    overlay_dpy = dpy;
    overlay_root = root;
    return overlay_win != None ? overlay_win : window;
}

void XCompositeReleaseOverlayWindow(Display *dpy, Window window)
{ (void)dpy; (void)window; }
