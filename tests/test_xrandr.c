/* test_xrandr.c — the libXrandr facade: the extension query, and screen
 * resources, outputs, CRTCs and monitors describing the Wayland output.
 * Needs a compositor (run by `meson test` through tests/with-compositor.sh,
 * whose compositor configures 640x480). */
#include "mw_safe.h"
#include <X11/Xlib.h>
#include <X11/extensions/Xrandr.h>

#include <string.h>

#include "harness.h"

int main(void)
{

    Display *__single d = ((Display *__single)(XOpenDisplay(NULL)));
    if (!d)
        return mw_no_display();
    Window root = XDefaultRootWindow(d);

    int ev = 0, er = 0, major = 0, minor = 0;
    CHECK(XRRQueryExtension(d, &ev, &er));
    CHECK(XRRQueryVersion(d, &major, &minor) && major == 1 && minor >= 2);
    CHECK(XRRRootToScreen(d, root) == XDefaultScreen(d));

    int minw = 0, minh = 0, maxw = 0, maxh = 0;
    CHECK(XRRGetScreenSizeRange(d, root, &minw, &minh, &maxw, &maxh));
    CHECK(minw > 0 && maxw >= minw && maxh >= minh);

    XRRScreenResources *__single res = ((XRRScreenResources *__single)(XRRGetScreenResources(d, root)));
    CHECK(res && res->noutput >= 1 && res->ncrtc >= 1 && res->nmode >= 1);
    if (res && res->noutput >= 1) {
        XRROutputInfo *out = XRRGetOutputInfo(d, res, *MW_AT(RROutput, res->outputs, 0));
        CHECK(out && out->connection == RR_Connected && out->crtc != None);
        CHECK(out && out->name &&
              out->nameLen == (int)strlen(MW_FORGE_PTR(const char *__null_terminated, out->name)));
        CHECK(out && out->mm_width > 0 && out->mm_height > 0);
        if (out && out->crtc) {
            XRRCrtcInfo *__single crtc = XRRGetCrtcInfo(d, res, out->crtc);
            CHECK(crtc && crtc->width == (unsigned)XDisplayWidth(d, 0) &&
                  crtc->height == (unsigned)XDisplayHeight(d, 0));
            CHECK(crtc && crtc->noutput == 1 && crtc->outputs[0] == res->outputs[0]);
            CHECK(crtc && crtc->mode == res->modes[0].id);
            if (crtc) XRRFreeCrtcInfo(crtc);
        }
        CHECK(res->modes[0].width == (unsigned)XDisplayWidth(d, 0) &&
              res->modes[0].name && res->modes[0].nameLength > 0);
        CHECK(XRRGetOutputPrimary(d, root) == res->outputs[0]);
        if (out) XRRFreeOutputInfo(out);
    }
    if (res) XRRFreeScreenResources(res);

    XRRScreenResources *__single cur = ((XRRScreenResources *__single)(XRRGetScreenResourcesCurrent(d, root)));
    CHECK(cur && cur->noutput >= 1);
    if (cur) XRRFreeScreenResources(cur);

    int nmon = 0;
    XRRMonitorInfo *__single mon = ((XRRMonitorInfo *__single)(XRRGetMonitors(d, root, True, &nmon)));
    CHECK(mon && nmon == 1 && mon[0].primary &&
          mon[0].width == XDisplayWidth(d, 0) && mon[0].height == XDisplayHeight(d, 0));
    if (mon) XRRFreeMonitors(mon);

    XRRMonitorInfo *__single am = ((XRRMonitorInfo *__single)(XRRAllocateMonitor(d, 3)));
    CHECK(am && am->noutput == 3 && am->outputs);
    if (am) {
        *MW_AT(RROutput, am->outputs, 2) = 3;
        XRRFreeMonitors(am);
    }

    XRRModeInfo *__single mi = ((XRRModeInfo *__single)(XRRAllocModeInfo("800x600", 7)));
    CHECK(mi && mi->nameLength == 7 &&
          strcmp(MW_FORGE_PTR(const char *__null_terminated, mi->name),
                 "800x600") == 0);
    CHECK(mi && XRRCreateMode(d, root, mi) == None);
    if (mi) XRRFreeModeInfo(mi);

    /* The RandR 1.0 screen configuration: the output as the only size. */
    XRRScreenConfiguration *__single sc = ((XRRScreenConfiguration *__single)(XRRGetScreenInfo(d, root)));
    CHECK(sc != NULL);
    if (sc) {
        int nsizes = 0, nrates = 0;
        Rotation rot = 0;
        XRRScreenSize *__single sizes = ((XRRScreenSize *__single)(XRRConfigSizes(sc, &nsizes)));
        CHECK(sizes && nsizes == 1 && sizes[0].width == XDisplayWidth(d, 0) &&
              sizes[0].height == XDisplayHeight(d, 0) && sizes[0].mwidth > 0);
        CHECK(XRRConfigCurrentConfiguration(sc, &rot) == 0 && rot == RR_Rotate_0);
        CHECK(XRRConfigRotations(sc, &rot) == RR_Rotate_0 && rot == RR_Rotate_0);
        short rate = XRRConfigCurrentRate(sc);
        short *__single rates = ((short *__single)(XRRConfigRates(sc, 0, &nrates)));
        CHECK(rate > 0 && rates && nrates == 1 && rates[0] == rate);
        CHECK(XRRConfigRates(sc, 1, &nrates) == NULL && nrates == 0);
        Time ct = 0;
        CHECK(XRRConfigTimes(sc, &ct) != 0 && ct != 0);
        CHECK(XRRSetScreenConfig(d, sc, root, 0, RR_Rotate_0, CurrentTime) ==
              RRSetConfigSuccess);
        CHECK(XRRSetScreenConfigAndRate(d, sc, root, 0, RR_Rotate_0, rate,
                                        CurrentTime) == RRSetConfigSuccess);
        CHECK(XRRSetScreenConfig(d, sc, root, 1, RR_Rotate_0, CurrentTime) ==
              RRSetConfigFailed);
        CHECK(XRRSetScreenConfig(d, sc, root, 0, RR_Rotate_90, CurrentTime) ==
              RRSetConfigFailed);
        CHECK(XRRSetScreenConfigAndRate(d, sc, root, 0, RR_Rotate_0,
                                        (short)(rate + 7), CurrentTime) ==
              RRSetConfigFailed);
        XRRFreeScreenConfigInfo(sc);
    }
    int nsz = 0, nrt = 0;
    XRRScreenSize *__single sz = ((XRRScreenSize *__single)(XRRSizes(d, 0, &nsz)));
    CHECK(sz && nsz == 1 && sz[0].width == XDisplayWidth(d, 0));
    CHECK(XRRRates(d, 0, 0, &nrt) && nrt == 1);

    /* Transform, panning and properties of the single CRTC and output. */
    XRRScreenResources *__single r2 = ((XRRScreenResources *__single)(XRRGetScreenResources(d, root)));
    if (r2 && r2->ncrtc >= 1) {
        RRCrtc crtc = *MW_AT(RRCrtc, r2->crtcs, 0);
        XRRCrtcTransformAttributes *__single ta = ((XRRCrtcTransformAttributes *__single)(NULL));
        CHECK(XRRGetCrtcTransform(d, crtc, &ta) && ta);
        if (ta) {
            int identity = 1;
            XFixed *matrix = MW_FORGE_PTR(XFixed *, &ta->currentTransform.matrix);
            for (int i = 0; i < 3; i++)
                for (int j = 0; j < 3; j++)
                    if (*MW_AT(XFixed, matrix, (size_t)(i * 3 + j)) !=
                        (i == j ? XDoubleToFixed(1) : 0))
                        identity = 0;
            CHECK(identity && ta->currentFilter && ta->currentNparams == 0);
            XFree(MW_FORGE_PTR(char *, ta));
        }
        CHECK(XRRGetCrtcGammaSize(d, crtc) == 256);
        XRRCrtcGamma *__single gam = ((XRRCrtcGamma *__single)(XRRGetCrtcGamma(d, crtc)));
        CHECK(gam && gam->size == 256 && *MW_AT(unsigned short, gam->red, 0) == 0 &&
              *MW_AT(unsigned short, gam->green, 255) == 65535 &&
              *MW_AT(unsigned short, gam->blue, 128) > 32000);
        if (gam) XRRFreeGamma(gam);
        XRRPanning *__single pan = ((XRRPanning *__single)(XRRGetPanning(d, r2, crtc)));
        CHECK(pan && pan->width == 0 && pan->height == 0 &&
              pan->track_width == 0 && pan->border_left == 0);
        if (pan) {
            CHECK(XRRSetPanning(d, r2, crtc, pan) == RRSetConfigSuccess);
            pan->width = 2 * (unsigned)XDisplayWidth(d, 0);
            pan->height = (unsigned)XDisplayHeight(d, 0);
            CHECK(XRRSetPanning(d, r2, crtc, pan) == RRSetConfigFailed);
            XRRFreePanning(pan);
        }
        int nprop = -1;
        Atom *props = XRRListOutputProperties(d, *MW_AT(RROutput, r2->outputs, 0), &nprop);
        CHECK(nprop == 0);
        if (props) XFree(props);
        CHECK(XRRQueryOutputProperty(d, r2->outputs[0],
                                     XInternAtom(d, "EDID", False)) == NULL);
    }
    if (r2) XRRFreeScreenResources(r2);

    /* Selecting RandR events is accepted (the output does not change here). */
    XRRSelectInput(d, root, RRScreenChangeNotifyMask);
    XSync(d, False);

    XCloseDisplay(d);
    return mw_test_done();
}
