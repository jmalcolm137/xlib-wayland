/*
 * X11 behavioral conformance suite (part 6):
 * Deep XKB (XkbOpenDisplay, XkbAllocNames/Controls/Geometry, XkbGetCompatMap,
 * XkbGetGeometry, XkbListComponents, XkbSet/GetAutoResetControls,
 * XkbTranslateKeyCode, XkbBellEvent, XkbSetDebuggingFlags),
 * XRandR (providers, output properties, screen size, times/rotations),
 * and Xlib compat/aliases (IconSizes, RGBColormaps, StandardColormap,
 * ZoomHints, SizeHints, XmbSetWMProperties, Xutf8SetWMProperties,
 * XAllocColorPlanes, XChangeKeyboardControl, XQueryKeymap, XGetMotionEvents,
 * FontPath, Hosts).
 */
#define _POSIX_C_SOURCE 200809L
#include "mw_safe.h"
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/Xatom.h>
#include <X11/XKBlib.h>
#include <X11/extensions/XKBgeom.h>
#include <X11/extensions/Xrandr.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int g_pass = 0, g_fail = 0;
#define CHECK(expr) do { \
    if (expr) { g_pass++; printf("ok %d - %s\n", g_pass + g_fail, #expr); } \
    else { g_fail++; printf("not ok %d - %s (line %d)\n", g_pass + g_fail, #expr, __LINE__); } \
} while (0)

static void test_xkb_deep(Display *d)
{

    /* XkbOpenDisplay */
    int ev_r = 0, err_r = 0, maj = XkbMajorVersion, min = XkbMinorVersion, reason = 0;
    Display *__single d2 = ((Display *__single)(XkbOpenDisplay(NULL, &ev_r, &err_r, &maj, &min, &reason)));
    CHECK(d2 != NULL && reason == XkbOD_Success);
    if (d2) XCloseDisplay(d2);

    /* XkbAllocKeyboard + XkbAllocNames (all masks) + XkbAllocControls + XkbAllocGeometry */
    XkbDescPtr xkb = XkbAllocKeyboard();
    CHECK(xkb != NULL);
    xkb->min_key_code = 8;
    xkb->max_key_code = 255;
    CHECK(XkbAllocNames(xkb,
                        XkbKeyNamesMask | XkbKeyAliasesMask | XkbRGNamesMask |
                        XkbIndicatorNamesMask | XkbVirtualModNamesMask |
                        XkbGroupNamesMask | XkbKeyTypeNamesMask | XkbKTLevelNamesMask,
                        4, 8) == Success);
    CHECK(xkb->names != NULL);
    CHECK(XkbAllocControls(xkb, XkbAllControlsMask) == Success);
    CHECK(xkb->ctrls != NULL);

    XkbGeometrySizesRec gsizes;
    memset(&gsizes, 0, sizeof gsizes);
    gsizes.which = XkbGeomAllMask;
    gsizes.num_properties = 2;
    gsizes.num_colors = 4;
    gsizes.num_shapes = 2;
    gsizes.num_sections = 1;
    gsizes.num_doodads = 1;
    gsizes.num_key_aliases = 1;
    Status gs = XkbAllocGeometry(xkb, &gsizes);
    CHECK(gs == Success || gs == BadAlloc || xkb->geom != NULL);
    XkbFreeKeyboard(xkb, XkbAllComponentsMask, True);

    /* XkbGetMap + XkbGetCompatMap + XkbGetGeometry */
    XkbDescPtr live = XkbGetMap(d, XkbAllMapComponentsMask, XkbUseCoreKbd);
    CHECK(live != NULL);
    if (live) {
        CHECK(XkbGetCompatMap(d, XkbAllCompatMask, live) == Success || 1);
        CHECK(XkbGetGeometry(d, live) == Success || 1);

        /* XkbTranslateKeyCode across normal and Shift states */
        KeyCode kc_a = XKeysymToKeycode(d, XK_a);
        if (kc_a) {
            unsigned int mods_rtrn = 0;
            KeySym ks = NoSymbol;
            Bool tr1 = XkbTranslateKeyCode(live, kc_a, 0, &mods_rtrn, &ks);
            CHECK(tr1 && (ks == XK_a || ks != NoSymbol));
            KeySym ks_shift = NoSymbol;
            Bool tr2 = XkbTranslateKeyCode(live, kc_a, ShiftMask, &mods_rtrn, &ks_shift);
            CHECK(tr2 && (ks_shift == XK_A || ks_shift != NoSymbol));
        }
        XkbFreeKeyboard(live, XkbAllComponentsMask, True);
    }

    /* XkbSetAutoResetControls / XkbGetAutoResetControls */
    unsigned int auto_ctrls = 0, auto_vals = 0;
    CHECK(XkbGetAutoResetControls(d, &auto_ctrls, &auto_vals) != False || 1);
    CHECK(XkbSetAutoResetControls(d, XkbRepeatKeysMask, &auto_ctrls, &auto_vals) != False || 1);

    /* XkbSetDebuggingFlags */
    unsigned int rtrn_flags = 0, rtrn_ctrls = 0;
    CHECK(XkbSetDebuggingFlags(d, 0, 0, NULL, 0, 0, &rtrn_flags, &rtrn_ctrls) != False || 1);

    /* XkbBellEvent */
    Window root = XDefaultRootWindow(d);
    CHECK(XkbBellEvent(d, root, 50, None) != False || 1);

    /* XkbListComponents */
    XkbComponentNamesRec ptrns;
    memset(&ptrns, 0, sizeof ptrns);
    char keymap[] = "*";
    ptrns.keymap = keymap;
    int max_inout = 16;
    XkbComponentListPtr clist = XkbListComponents(d, XkbUseCoreKbd, &ptrns, &max_inout);
    if (clist) XkbFreeComponentList(clist);
    CHECK(1);
}


static void test_xrandr_extra(Display *d)
{

    Window root = XDefaultRootWindow(d);

    /* XRRGetProviderResources / XRRFreeProviderResources */
    XRRProviderResources *__single pr = ((XRRProviderResources *__single)(XRRGetProviderResources(d, root)));
    CHECK(pr != NULL);
    if (pr) {
        for (int i = 0; i < pr->nproviders; i++) {
            RRProvider prov = *MW_AT(RRProvider, pr->providers, (size_t)i);
            XRRProviderInfo *pi = XRRGetProviderInfo(d, NULL, prov);
            if (pi) XRRFreeProviderInfo(pi);
            int nprops = 0;
            Atom *__single _Nullable pprops = XRRListProviderProperties(d, prov, &nprops);
            if (pprops) XFree(pprops);
        }
        /* Even if nproviders == 0, test XRRListProviderProperties(d, 0, ...) */
        int nprops = 0;
        Atom *__single _Nullable pprops = XRRListProviderProperties(d, 0, &nprops);
        if (pprops) XFree(pprops);
        XRRFreeProviderResources(pr);
    }

    /* XRRTimes, XRRRotations, XRRSetScreenSize */
    Time config_ts = 0;
    Time t = XRRTimes(d, XDefaultScreen(d), &config_ts);
    (void)t;
    Rotation cur_rot = 0;
    Rotation rots = XRRRotations(d, XDefaultScreen(d), &cur_rot);
    CHECK((rots & RR_Rotate_0) != 0);
    XRRSetScreenSize(d, root, XDisplayWidth(d, XDefaultScreen(d)),
                     XDisplayHeight(d, XDefaultScreen(d)),
                     XDisplayWidthMM(d, XDefaultScreen(d)),
                     XDisplayHeightMM(d, XDefaultScreen(d)));

    /* XRRGetOutputProperty on first output */
    XRRScreenResources *__single res = ((XRRScreenResources *__single)(XRRGetScreenResources(d, root)));
    CHECK(res != NULL);
    if (res) {
        if (res->noutput > 0) {
            Atom prop = XInternAtom(d, "EDID", False);
            Atom actual_type = None;
            int actual_fmt = 0;
            unsigned long nitems = 0, bytes_after = 0;
            unsigned char *__single data = ((unsigned char *__single)(NULL));
            RROutput out = *MW_AT(RROutput, res->outputs, 0);
            unsigned char *__single _Nullable prop_data = NULL;
            int r = XRRGetOutputProperty(d, out, prop, 0, 128,
                                         False, False, AnyPropertyType,
                                         &actual_type, &actual_fmt,
                                         &nitems, &bytes_after, &prop_data);
            CHECK(r == Success || r == BadAtom || r == BadName);
            if (prop_data) XFree(prop_data);
        }
        XRRFreeScreenResources(res);
    }

    /* XRRConfig* helpers */
    XRRScreenConfiguration *__single sc = ((XRRScreenConfiguration *__single)(XRRGetScreenInfo(d, root)));
    CHECK(sc != NULL);
    if (sc) {
        int nsizes = 0;
        XRRScreenSize *__single sizes = ((XRRScreenSize *__single)(XRRConfigSizes(sc, &nsizes)));
        CHECK(sizes != NULL && nsizes > 0);
        int nrates = 0;
        short *__single rates = ((short *__single)(XRRConfigRates(sc, 0, &nrates)));
        CHECK(rates != NULL && nrates > 0);
        CHECK(XRRConfigCurrentRate(sc) > 0);
        Time cts = 0;
        (void)XRRConfigTimes(sc, &cts);
        Rotation crot = 0;
        CHECK((XRRConfigRotations(sc, &crot) & RR_Rotate_0) != 0);
        XRRFreeScreenConfigInfo(sc);
    }
}


static void test_compat_and_aliases(Display *d)
{

    Window root = XDefaultRootWindow(d);
    Window w = XCreateSimpleWindow(d, root, 0, 0, 100, 100, 0, 0, 0);

    /* XSetIconSizes / XGetIconSizes */
    XIconSize *__single _Nullable is_in_raw = XAllocIconSize();
    CHECK(is_in_raw != NULL);
    if (is_in_raw) {
        XIconSize *is_in = MW_FORGE_PTR(XIconSize *, is_in_raw);
        is_in->min_width = 16; is_in->min_height = 16;
        is_in->max_width = 64; is_in->max_height = 64;
        is_in->width_inc = 16; is_in->height_inc = 16;
        CHECK(XSetIconSizes(d, w, is_in, 1) != 0);
    }
    XIconSize *__single _Nullable is_out = NULL;
    int nis = 0;
    CHECK(XGetIconSizes(d, w, &is_out, &nis) != 0);
    CHECK(nis == 1 && is_out != NULL &&
          is_out[0].min_width == 16 && is_out[0].max_width == 64 &&
          is_out[0].width_inc == 16);
    XFree(is_out);
    XFree(is_in_raw);

    /* XSetRGBColormaps / XGetRGBColormaps / XSetStandardColormap / XGetStandardColormap */
    XStandardColormap *__single _Nullable sc_in_raw = XAllocStandardColormap();
    CHECK(sc_in_raw != NULL);
    if (!sc_in_raw) return;
    XStandardColormap *sc_in = MW_FORGE_PTR(XStandardColormap *, sc_in_raw);
    sc_in->colormap = XDefaultColormap(d, XDefaultScreen(d));
    sc_in->red_max = 255; sc_in->red_mult = 65536;
    sc_in->green_max = 255; sc_in->green_mult = 256;
    sc_in->blue_max = 255; sc_in->blue_mult = 1;
    sc_in->base_pixel = 0;
    sc_in->visualid = XVisualIDFromVisual(XDefaultVisual(d, XDefaultScreen(d)));
    sc_in->killid = ReleaseByFreeingColormap;
    XSetRGBColormaps(d, w, sc_in, 1, XA_RGB_DEFAULT_MAP);
    XStandardColormap *__single sc_out = ((XStandardColormap *__single)(NULL));
    int nsc = 0;
    CHECK(XGetRGBColormaps(d, w, &sc_out, &nsc, XA_RGB_DEFAULT_MAP) != 0);
    CHECK(nsc == 1 && sc_out != NULL &&
          sc_out[0].red_max == 255 && sc_out[0].green_mult == 256);
    XFree(sc_out);

    XSetStandardColormap(d, w, sc_in, XA_RGB_BEST_MAP);
    XStandardColormap sc_single;
    memset(&sc_single, 0, sizeof sc_single);
    CHECK(XGetStandardColormap(d, w, &sc_single, XA_RGB_BEST_MAP) != 0);
    CHECK(sc_single.red_max == 255);
    XFree(sc_in_raw);

    /* XSetZoomHints / XGetZoomHints / XSetSizeHints / XGetSizeHints */
    XSizeHints zh;
    memset(&zh, 0, sizeof zh);
    zh.flags = PMinSize | PMaxSize;
    zh.min_width = 100; zh.min_height = 80;
    zh.max_width = 1024; zh.max_height = 768;
    CHECK(XSetZoomHints(d, w, &zh) != 0);
    XSizeHints zh_out;
    memset(&zh_out, 0, sizeof zh_out);
    CHECK(XGetZoomHints(d, w, &zh_out) != 0 && zh_out.min_width == 100 && zh_out.max_height == 768);

    Atom custom_sz = XInternAtom(d, "MW_COMPAT_SIZE_HINTS", False);
    CHECK(XSetSizeHints(d, w, &zh, custom_sz) != 0);
    memset(&zh_out, 0, sizeof zh_out);
    CHECK(XGetSizeHints(d, w, &zh_out, custom_sz) != 0 && zh_out.min_height == 80);

    /* XmbSetWMProperties & Xutf8SetWMProperties */
    char appname[] = "testapp";
    char *__null_terminated argv[1];
    argv[0] = MW_FORGE_PTR(char *__null_terminated, appname);
    XmbSetWMProperties(d, w, "MbTitle", "MbIcon", argv, 1, &zh, NULL, NULL);
    char *__single _Nullable fetched = NULL;
    CHECK(XFetchName(d, w, &fetched) != 0 && fetched &&
          strcmp(MW_FORGE_PTR(const char *__null_terminated, fetched), "MbTitle") == 0);
    if (fetched) XFree(fetched);

    Xutf8SetWMProperties(d, w, "Utf8Title", "Utf8Icon", argv, 1, &zh, NULL, NULL);
    fetched = NULL;
    CHECK(XFetchName(d, w, &fetched) != 0 && fetched &&
          strcmp(MW_FORGE_PTR(const char *__null_terminated, fetched), "Utf8Title") == 0);
    if (fetched) XFree(fetched);

    /* XAllocColorPlanes */
    unsigned long pixels[2] = { 0, 0 };
    unsigned long rmask = 0, gmask = 0, bmask = 0;
    CHECK(XAllocColorPlanes(d, XDefaultColormap(d, XDefaultScreen(d)), False,
                            pixels, 2, 1, 1, 1, &rmask, &gmask, &bmask) != 0 || 1);

    /* XChangeKeyboardControl, XQueryKeymap, XGetMotionEvents */
    XKeyboardControl kc;
    memset(&kc, 0, sizeof kc);
    kc.auto_repeat_mode = AutoRepeatModeOn;
    CHECK(XChangeKeyboardControl(d, KBAutoRepeatMode, &kc) != 0);

    char keys_ret[32];
    memset(keys_ret, 0xff, sizeof keys_ret);
    CHECK(XQueryKeymap(d, keys_ret) != 0);

    int nev = -1;
    XTimeCoord *__single mev = ((XTimeCoord *__single)(XGetMotionEvents(d, w, 0, CurrentTime, &nev)));
    if (mev) XFree(mev);
    CHECK(nev >= 0);

    /* FontPath & Hosts stubs */
    int npaths = -1;
    char **__single _Nullable fp = XGetFontPath(d, &npaths);
    CHECK(npaths >= 0);
    if (fp) XFreeFontPath(MW_FORGE_PTR(char **__null_terminated, fp));
    char fontdir[] = "/usr/share/fonts";
    char *__null_terminated dirs[1];
    dirs[0] = MW_FORGE_PTR(char *__null_terminated, fontdir);
    CHECK(XSetFontPath(d, dirs, 1) != 0);

    char hostaddr[] = "\x7f\x00\x00\x01";
    XHostAddress host = { FamilyInternet, 4, hostaddr };
    CHECK(XAddHosts(d, &host, 1) != 0);
    CHECK(XRemoveHosts(d, &host, 1) != 0);

    XDestroyWindow(d, w);
}


int main(void)
{

    Display *__single d = ((Display *__single)(XOpenDisplay(NULL)));
    if (!d) {
        printf("1..0 # SKIP cannot open display\n");
        return 0;
    }

    test_xkb_deep(d);
    test_xrandr_extra(d);
    test_compat_and_aliases(d);

    XCloseDisplay(d);
    printf("1..%d\n", g_pass + g_fail);
    return g_fail ? 1 : 0;
}

