/* test_xrandr.c — the libXrandr facade: the extension query, and screen
 * resources, outputs, CRTCs and monitors describing the Wayland output.
 * Needs a compositor (run by `meson test` through tests/with-compositor.sh,
 * whose compositor configures 640x480). */
#include <X11/Xlib.h>
#include <X11/extensions/Xrandr.h>

#include <string.h>

#include "harness.h"

int main(void)
{
    Display *d = XOpenDisplay(NULL);
    if (!d)
        return mw_no_display();
    Window root = DefaultRootWindow(d);

    int ev = 0, er = 0, major = 0, minor = 0;
    CHECK(XRRQueryExtension(d, &ev, &er));
    CHECK(XRRQueryVersion(d, &major, &minor) && major == 1 && minor >= 2);
    CHECK(XRRRootToScreen(d, root) == DefaultScreen(d));

    int minw = 0, minh = 0, maxw = 0, maxh = 0;
    CHECK(XRRGetScreenSizeRange(d, root, &minw, &minh, &maxw, &maxh));
    CHECK(minw > 0 && maxw >= minw && maxh >= minh);

    XRRScreenResources *res = XRRGetScreenResources(d, root);
    CHECK(res && res->noutput >= 1 && res->ncrtc >= 1 && res->nmode >= 1);
    if (res && res->noutput >= 1) {
        XRROutputInfo *out = XRRGetOutputInfo(d, res, res->outputs[0]);
        CHECK(out && out->connection == RR_Connected && out->crtc != None);
        CHECK(out && out->name && out->nameLen == (int)strlen(out->name));
        CHECK(out && out->mm_width > 0 && out->mm_height > 0);
        if (out && out->crtc) {
            XRRCrtcInfo *crtc = XRRGetCrtcInfo(d, res, out->crtc);
            CHECK(crtc && crtc->width == (unsigned)DisplayWidth(d, 0) &&
                  crtc->height == (unsigned)DisplayHeight(d, 0));
            CHECK(crtc && crtc->noutput == 1 && crtc->outputs[0] == res->outputs[0]);
            CHECK(crtc && crtc->mode == res->modes[0].id);
            if (crtc) XRRFreeCrtcInfo(crtc);
        }
        CHECK(res->modes[0].width == (unsigned)DisplayWidth(d, 0) &&
              res->modes[0].name && res->modes[0].nameLength > 0);
        CHECK(XRRGetOutputPrimary(d, root) == res->outputs[0]);
        if (out) XRRFreeOutputInfo(out);
    }
    if (res) XRRFreeScreenResources(res);

    XRRScreenResources *cur = XRRGetScreenResourcesCurrent(d, root);
    CHECK(cur && cur->noutput >= 1);
    if (cur) XRRFreeScreenResources(cur);

    int nmon = 0;
    XRRMonitorInfo *mon = XRRGetMonitors(d, root, True, &nmon);
    CHECK(mon && nmon == 1 && mon[0].primary &&
          mon[0].width == DisplayWidth(d, 0) && mon[0].height == DisplayHeight(d, 0));
    if (mon) XRRFreeMonitors(mon);

    /* Selecting RandR events is accepted (the output does not change here). */
    XRRSelectInput(d, root, RRScreenChangeNotifyMask);
    XSync(d, False);

    XCloseDisplay(d);
    return mw_test_done();
}
