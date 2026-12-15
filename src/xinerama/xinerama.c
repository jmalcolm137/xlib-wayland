/* xinerama.c — a libXinerama facade over the Wayland Xlib shim.
 *
 * Installed as libXinerama.so.1.  Xinerama is the pre-RandR multi-monitor
 * extension: clients enumerate monitors with XineramaQueryScreens().  The shim
 * derives the monitor list from the Wayland output(s) (src/xlib/xinerama.c),
 * so this just wraps it in the XineramaScreenInfo shape.
 */
#pragma GCC visibility push(default)
#include "mw_safe.h"
#include <X11/Xlib.h>
#include <X11/extensions/Xinerama.h>
#include <X11/extensions/panoramiXext.h>
#pragma GCC visibility pop

#include <stdlib.h>

#include "mw_ext.h"

Bool XineramaQueryExtension(Display *dpy, int *_Nullable event_base,
                            int *_Nullable error_base)
{
    (void)dpy;
    if (event_base) *event_base = 0;
    if (error_base) *error_base = 0;
    return True;
}

Status XineramaQueryVersion(Display *dpy, int *_Nullable major,
                            int *_Nullable minor)
{
    (void)dpy;
    if (major) *major = 1;
    if (minor) *minor = 1;
    return 1;
}

Bool XineramaIsActive(Display *dpy)
{
    return mw_xinerama_count(dpy) > 0;
}

XineramaScreenInfo *_Nullable XineramaQueryScreens(Display *dpy,
                                                     int *_Nullable number)
{
    int n = mw_xinerama_count(dpy);
    if (number) *number = 0;
    if (n <= 0) return NULL;
    XineramaScreenInfo *s = calloc((size_t)n, sizeof *s);
    if (!s) return NULL;
    for (int i = 0; i < n; i++) {
        int x = 0, y = 0, w = 0, h = 0;
        mw_xinerama_screen(dpy, i, &x, &y, &w, &h);
        s[i].screen_number = i;
        s[i].x_org  = (short)x;
        s[i].y_org  = (short)y;
        s[i].width  = (short)w;
        s[i].height = (short)h;
    }
    if (number) *number = n;
    return s;
}

/* The older PanoramiX API, over the same monitor list. */
Bool XPanoramiXQueryExtension(Display *dpy, int *event_base, int *error_base)
{ return XineramaQueryExtension(dpy, event_base, error_base); }

Status XPanoramiXQueryVersion(Display *dpy, int *major, int *minor)
{ return XineramaQueryVersion(dpy, major, minor); }

XPanoramiXInfo *_Nullable XPanoramiXAllocInfo(void)
{ return calloc(1, sizeof(XPanoramiXInfo)); }

Status XPanoramiXGetState(Display *dpy, Drawable drawable, XPanoramiXInfo *_Nullable info)
{
    if (!info) return 0;
    info->window = drawable;
    info->State = XineramaIsActive(dpy);
    return 1;
}

Status XPanoramiXGetScreenCount(Display *dpy, Drawable drawable,
                                XPanoramiXInfo *_Nullable info)
{
    if (!info) return 0;
    info->window = drawable;
    info->ScreenCount = mw_xinerama_count(dpy);
    return 1;
}

Status XPanoramiXGetScreenSize(Display *dpy, Drawable drawable, int screen,
                               XPanoramiXInfo *_Nullable info)
{
    if (!info || screen < 0 || screen >= mw_xinerama_count(dpy)) return 0;
    int x = 0, y = 0, w = 0, h = 0;
    mw_xinerama_screen(dpy, screen, &x, &y, &w, &h);
    info->window = drawable;
    info->screen = screen;
    info->width = w;
    info->height = h;
    return 1;
}
