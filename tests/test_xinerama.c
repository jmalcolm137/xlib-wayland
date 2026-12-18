/* test_xinerama.c — the libXinerama facade reports the Wayland output.
 *
 * Xinerama is the pre-RandR multi-monitor extension: clients enumerate monitors
 * with XineramaQueryScreens().  This checks the extension is present and that
 * the single screen matches the root window, through both APIs.
 */
#include "mw_safe.h"
#include <X11/Xlib.h>
#include <X11/extensions/Xinerama.h>
#include <X11/extensions/panoramiXext.h>

#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

int main(void)
{

    Display *__single d = ((Display *__single)(XOpenDisplay(NULL)));
    if (!d) { fprintf(stderr, "test_xinerama: no display\n"); return 77;  /* skipped: no display */ }

    int eb = 0, er = 0;
    Bool ext = XineramaQueryExtension(d, &eb, &er);
    int maj = 0, min = 0;
    Status ver = XineramaQueryVersion(d, &maj, &min);
    Bool active = XineramaIsActive(d);

    int n = 0;
    XineramaScreenInfo *__single s = ((XineramaScreenInfo *__single)(XineramaQueryScreens(d, &n)));
    int rw = XDisplayWidth(d, XDefaultScreen(d));
    int rh = XDisplayHeight(d, XDefaultScreen(d));

    XineramaScreenInfo *s0 = s ? MW_AT(XineramaScreenInfo, s, 0) : NULL;
    int ok = ext && ver && active && n >= 1 && s0 &&
             s0->width == rw && s0->height == rh &&
             s0->x_org == 0 && s0->y_org == 0;

    /* The older PanoramiX calls describe the same screen. */
    Window root = XDefaultRootWindow(d);
    XPanoramiXInfo *__single _Nullable pi_raw = XPanoramiXAllocInfo();
    XPanoramiXInfo *pi = pi_raw ? MW_FORGE_PTR(XPanoramiXInfo *, pi_raw) : NULL;
    ok = ok && pi && XPanoramiXQueryExtension(d, &eb, &er) &&
         XPanoramiXGetState(d, root, pi) && pi->State &&
         XPanoramiXGetScreenCount(d, root, pi) && pi->ScreenCount == n &&
         XPanoramiXGetScreenSize(d, root, 0, pi) && pi->width == rw &&
         pi->height == rh && !XPanoramiXGetScreenSize(d, root, n, pi);
    free(pi);

    printf("XINERAMA:ext=%d ver=%d.%d active=%d n=%d screen0=%dx%d+%d+%d root=%dx%d\n",
           ext, maj, min, active, n,
           s0 ? s0->width : 0, s0 ? s0->height : 0,
           s0 ? s0->x_org : 0, s0 ? s0->y_org : 0, rw, rh);
    if (s) XFree(s);
    return ok ? 0 : 1;
}
