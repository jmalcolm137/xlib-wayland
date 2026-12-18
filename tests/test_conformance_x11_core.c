/*
 * X11 behavioral conformance suite (part 4):
 * Window stacking & hierarchy (XConfigureWindow stack modes/siblings,
 * XRestackWindows, XCirculateSubwindows*, subwindow lifecycle, background/border),
 * ICCCM properties & atom batch APIs, 16-bit font metrics/drawing/info,
 * and XImage/XBitmap round-trips.
 */
#define _POSIX_C_SOURCE 200809L
#include "mw_safe.h"
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/Xatom.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int g_pass = 0, g_fail = 0;
#define CHECK(expr) do { \
    if (expr) { g_pass++; printf("ok %d - %s\n", g_pass + g_fail, #expr); } \
    else { g_fail++; printf("not ok %d - %s (line %d)\n", g_pass + g_fail, #expr, __LINE__); } \
} while (0)

static int g_last_err = 0;
static int err_capture(Display *d, XErrorEvent *ev)
{

    (void)d;
    g_last_err = ev->error_code;
    return 0;
 }

static int query_order(Display *d, Window par, Window *out, int cap)
{
    Window root = 0, parent = 0;
    Window *__single _Nullable kids = NULL;
    unsigned int nkids = 0;
    if (!XQueryTree(d, par, &root, &parent, &kids, &nkids)) return -1;
    int n = (int)nkids < cap ? (int)nkids : cap;
    if (kids) {
        for (int i = 0; i < n; i++)
            *MW_AT(Window, out, (size_t)i) =
                *MW_AT(Window, kids, (size_t)i);
        XFree(kids);
    }
    return (int)nkids;
}

static void test_window_stacking_and_lifecycle(Display *d)
{__unsafe { 
    Window root = XDefaultRootWindow(d);
    Window par = XCreateSimpleWindow(d, root, 0, 0, 200, 200, 0, 0, 0);
    Window other = XCreateSimpleWindow(d, root, 0, 0, 50, 50, 0, 0, 0);
    /* Three overlapping children: initial bottom-to-top order is c1, c2, c3. */
    Window c1 = XCreateSimpleWindow(d, par, 10, 10, 60, 60, 1, 0, 0x111111);
    Window c2 = XCreateSimpleWindow(d, par, 20, 20, 60, 60, 1, 0, 0x222222);
    Window c3 = XCreateSimpleWindow(d, par, 30, 30, 60, 60, 1, 0, 0x333333);

    Window ord[8];
    CHECK(query_order(d, par, ord, 8) == 3);
    CHECK(ord[0] == c1 && ord[1] == c2 && ord[2] == c3);

    /* XConfigureWindow: geometry + border_width */
    XWindowChanges wc;
    mw_memset(&wc, 0, sizeof wc);
    wc.x = 12; wc.y = 14; wc.width = 64; wc.height = 66; wc.border_width = 3;
    CHECK(XConfigureWindow(d, c1, CWX | CWY | CWWidth | CWHeight | CWBorderWidth, &wc) != 0);
    XWindowAttributes wa;
    CHECK(XGetWindowAttributes(d, c1, &wa) != 0);
    CHECK(wa.x == 12 && wa.y == 14 && wa.width == 64 && wa.height == 66 && wa.border_width == 3);

    /* CWStackMode without CWSibling: Above / Below */
    wc.stack_mode = Above;
    CHECK(XConfigureWindow(d, c1, CWStackMode, &wc) != 0);
    CHECK(query_order(d, par, ord, 8) == 3 && ord[0] == c2 && ord[1] == c3 && ord[2] == c1);

    wc.stack_mode = Below;
    CHECK(XConfigureWindow(d, c1, CWStackMode, &wc) != 0);
    CHECK(query_order(d, par, ord, 8) == 3 && ord[0] == c1 && ord[1] == c2 && ord[2] == c3);

    /* CWStackMode with CWSibling: Above / Below */
    wc.sibling = c2; wc.stack_mode = Above;
    CHECK(XConfigureWindow(d, c1, CWSibling | CWStackMode, &wc) != 0);
    CHECK(query_order(d, par, ord, 8) == 3 && ord[0] == c2 && ord[1] == c1 && ord[2] == c3);

    wc.sibling = c2; wc.stack_mode = Below;
    CHECK(XConfigureWindow(d, c3, CWSibling | CWStackMode, &wc) != 0);
    CHECK(query_order(d, par, ord, 8) == 3 && ord[0] == c3 && ord[1] == c2 && ord[2] == c1);

    /* TopIf / BottomIf / Opposite (overlapping mapped siblings) */
    XMapWindow(d, par);
    XMapSubwindows(d, par);
    wc.stack_mode = TopIf;
    CHECK(XConfigureWindow(d, c3, CWStackMode, &wc) != 0);
    CHECK(query_order(d, par, ord, 8) == 3 && ord[2] == c3); /* raised to top */

    wc.stack_mode = BottomIf;
    CHECK(XConfigureWindow(d, c3, CWStackMode, &wc) != 0);
    CHECK(query_order(d, par, ord, 8) == 3 && ord[0] == c3); /* lowered to bottom */

    /* TopIf ignores unmapped siblings */
    XUnmapWindow(d, c1);
    XUnmapWindow(d, c2);
    wc.stack_mode = TopIf;
    CHECK(XConfigureWindow(d, c3, CWStackMode, &wc) != 0);
    CHECK(query_order(d, par, ord, 8) == 3 && ord[0] == c3); /* stays at bottom */
    XMapWindow(d, c1);
    XMapWindow(d, c2);

    /* XMapRaised raises a bottom child to the top */
    XUnmapWindow(d, c3);
    CHECK(XMapRaised(d, c3) != 0);
    CHECK(query_order(d, par, ord, 8) == 3 && ord[2] == c3);
    wc.stack_mode = Below;
    XConfigureWindow(d, c3, CWStackMode, &wc);

    wc.sibling = c1; wc.stack_mode = Opposite;
    CHECK(XConfigureWindow(d, c3, CWSibling | CWStackMode, &wc) != 0);
    CHECK(query_order(d, par, ord, 8) == 3 && ord[2] == c3); /* c1 occluded c3 -> top */

    wc.sibling = c1; wc.stack_mode = Opposite;
    CHECK(XConfigureWindow(d, c3, CWSibling | CWStackMode, &wc) != 0);
    CHECK(query_order(d, par, ord, 8) == 3 && ord[0] == c3); /* c3 occluded c1 -> bottom */

    /* CWSibling error checks: non-sibling -> BadMatch, self -> BadMatch,
     * CWSibling without CWStackMode -> BadMatch, nonexistent -> BadWindow */
    XErrorHandler prev = XSetErrorHandler(err_capture);
    g_last_err = 0;
    wc.sibling = other; wc.stack_mode = Above;
    XConfigureWindow(d, c1, CWSibling | CWStackMode, &wc);
    XSync(d, False);
    CHECK(g_last_err == BadMatch);

    g_last_err = 0;
    wc.sibling = c1; wc.stack_mode = Above;
    XConfigureWindow(d, c1, CWSibling | CWStackMode, &wc);
    XSync(d, False);
    CHECK(g_last_err == BadMatch);

    g_last_err = 0;
    wc.sibling = c2;
    XConfigureWindow(d, c1, CWSibling, &wc);
    XSync(d, False);
    CHECK(g_last_err == BadMatch);

    g_last_err = 0;
    wc.sibling = 0xdeadbeef; wc.stack_mode = Above;
    XConfigureWindow(d, c1, CWSibling | CWStackMode, &wc);
    XSync(d, False);
    CHECK(g_last_err == BadWindow);

    /* XGrabPointer on invalid window -> GrabNotViewable + BadWindow */
    g_last_err = 0;
    CHECK(XGrabPointer(d, 0xdeadbeef, False, 0, GrabModeAsync, GrabModeAsync,
                       None, None, CurrentTime) == GrabNotViewable);
    XSync(d, False);
    CHECK(g_last_err == BadWindow);
    XSetErrorHandler(prev);

    /* XWarpPointer relative (dest == None) */
    CHECK(XWarpPointer(d, None, par, 0, 0, 0, 0, 20, 20) != 0);
    CHECK(XWarpPointer(d, None, None, 0, 0, 0, 0, 15, 10) != 0);
    Window qr = None, qc = None;
    int qrx = 0, qry = 0, qwx = 0, qwy = 0;
    unsigned int qmask = 0;
    CHECK(XQueryPointer(d, par, &qr, &qc, &qrx, &qry, &qwx, &qwy, &qmask) != False);
    CHECK(qwx == 35 && qwy == 30);

    /* XRestackWindows: top-to-bottom list [c2, c1, c3] -> bottom-to-top [c3, c1, c2] */
    Window restack[3] = { c2, c1, c3 };
    CHECK(XRestackWindows(d, restack, 3) != 0);
    CHECK(query_order(d, par, ord, 8) == 3 && ord[0] == c3 && ord[1] == c1 && ord[2] == c2);

    /* XCirculateSubwindows: RaiseLowest & LowerHighest */
    CHECK(XCirculateSubwindows(d, par, RaiseLowest) != 0);
    CHECK(query_order(d, par, ord, 8) == 3 && ord[0] == c1 && ord[1] == c2 && ord[2] == c3);

    CHECK(XCirculateSubwindows(d, par, LowerHighest) != 0);
    CHECK(query_order(d, par, ord, 8) == 3 && ord[0] == c3 && ord[1] == c1 && ord[2] == c2);

    /* Background, background pixmap, border */
    CHECK(XSetWindowBackground(d, c1, 0x445566) != 0);
    Pixmap bgpm = XCreatePixmap(d, par, 8, 8, XDefaultDepth(d, XDefaultScreen(d)));
    CHECK(XSetWindowBackgroundPixmap(d, c1, bgpm) != 0);
    CHECK(XSetWindowBackgroundPixmap(d, c1, None) != 0);
    CHECK(XSetWindowBorder(d, c1, 0xabcdef) != 0);
    XFreePixmap(d, bgpm);

    /* MapSubwindows, UnmapSubwindows, Iconify, Withdraw, ReconfigureWMWindow, DestroySubwindows */
    CHECK(XMapWindow(d, par) != 0);
    CHECK(XMapSubwindows(d, par) != 0);
    CHECK(XGetWindowAttributes(d, c1, &wa) != 0 && wa.map_state == IsViewable);
    CHECK(XUnmapSubwindows(d, par) != 0);
    CHECK(XGetWindowAttributes(d, c1, &wa) != 0 && wa.map_state == IsUnmapped);

    wc.width = 210; wc.height = 220;
    CHECK(XReconfigureWMWindow(d, par, XDefaultScreen(d), CWWidth | CWHeight, &wc) != 0);
    CHECK(XIconifyWindow(d, par, XDefaultScreen(d)) != 0);
    CHECK(XWithdrawWindow(d, par, XDefaultScreen(d)) != 0);

    CHECK(XDestroySubwindows(d, par) != 0);
    CHECK(query_order(d, par, ord, 8) == 0);

    XDestroyWindow(d, other);
    XDestroyWindow(d, par);
 }}

static void test_properties_and_atoms(Display *d)
{
    Window root = XDefaultRootWindow(d);
    Window w = XCreateSimpleWindow(d, root, 0, 0, 100, 100, 0, 0, 0);

    /* XInternAtoms + XGetAtomNames */
    char *__null_terminated names_in[3] = {
        MW_FORGE_PTR(char *__null_terminated, "MW_CONF_A"),
        MW_FORGE_PTR(char *__null_terminated, "MW_CONF_B"),
        MW_FORGE_PTR(char *__null_terminated, "MW_CONF_C")
    };
    Atom atoms[3] = { 0, 0, 0 };
    CHECK(XInternAtoms(d, names_in, 3, False, atoms) != 0);
    CHECK(atoms[0] != None && atoms[1] != None && atoms[2] != None);
    CHECK(atoms[0] != atoms[1] && atoms[1] != atoms[2]);

    char *__null_terminated _Nullable names_out[3] = { NULL, NULL, NULL };
    CHECK(XGetAtomNames(d, atoms, 3, names_out) != 0);
    const char *__null_terminated _Nullable n0 = names_out[0];
    const char *__null_terminated _Nullable n1 = names_out[1];
    const char *__null_terminated _Nullable n2 = names_out[2];
    CHECK(n0 && strcmp(n0, "MW_CONF_A") == 0);
    CHECK(n1 && strcmp(n1, "MW_CONF_B") == 0);
    CHECK(n2 && strcmp(n2, "MW_CONF_C") == 0);
    for (int i = 0; i < 3; i++) XFree(*MW_AT(char *, names_out, (size_t)i));

    /* XListProperties + XRotateWindowProperties */
    long v1 = 10, v2 = 20, v3 = 30;
    XChangeProperty(d, w, atoms[0], XA_CARDINAL, 32, PropModeReplace, (unsigned char *)&v1, 1);
    XChangeProperty(d, w, atoms[1], XA_CARDINAL, 32, PropModeReplace, (unsigned char *)&v2, 1);
    XChangeProperty(d, w, atoms[2], XA_CARDINAL, 32, PropModeReplace, (unsigned char *)&v3, 1);

    int nprops = 0;
    Atom *__single _Nullable plist = XListProperties(d, w, &nprops);
    CHECK(plist != NULL && nprops == 3);
    XFree(plist);

    /* Rotate +1: atoms[0] -> atoms[1], atoms[1] -> atoms[2], atoms[2] -> atoms[0] */
    CHECK(XRotateWindowProperties(d, w, atoms, 3, 1) != 0);
    Atom actual_type; int actual_fmt; unsigned long nitems, after; unsigned char *__single prop = ((unsigned char *__single)(NULL));
    CHECK(XGetWindowProperty(d, w, atoms[0], 0, 1, False, XA_CARDINAL,
                             &actual_type, &actual_fmt, &nitems, &after, &prop) == Success);
    CHECK(prop && nitems == 1 && *MW_FORGE_PTR(const long *, prop) == 30);
    XFree(prop);

    /* Rotate -1: restores original */
    CHECK(XRotateWindowProperties(d, w, atoms, 3, -1) != 0);
    prop = NULL;
    CHECK(XGetWindowProperty(d, w, atoms[0], 0, 1, False, XA_CARDINAL,
                             &actual_type, &actual_fmt, &nitems, &after, &prop) == Success);
    CHECK(prop && nitems == 1 && *MW_FORGE_PTR(const long *, prop) == 10);
    XFree(prop);

    /* Missing property in XRotateWindowProperties triggers BadMatch */
    Atom missing = XInternAtom(d, "MW_CONF_MISSING", False);
    Atom bad_list[2] = { atoms[0], missing };
    XErrorHandler prev = XSetErrorHandler(err_capture);
    g_last_err = 0;
    XRotateWindowProperties(d, w, bad_list, 2, 1);
    XSync(d, False);
    CHECK(g_last_err == BadMatch);
    XSetErrorHandler(prev);

    /* XSetStandardProperties + XGetIconName */
    char *__null_terminated argv[2] = {
        MW_FORGE_PTR(char *__null_terminated, "prog"),
        MW_FORGE_PTR(char *__null_terminated, "--flag")
    };
    XSizeHints sh;
    memset(&sh, 0, sizeof sh);
    sh.flags = PMinSize | PMaxSize;
    sh.min_width = 50; sh.min_height = 40;
    sh.max_width = 800; sh.max_height = 600;
    CHECK(XSetStandardProperties(d, w, "StdTitle", "StdIcon", None, argv, 2, &sh) != 0);
    char *__single _Nullable icon_name = NULL;
    CHECK(XGetIconName(d, w, &icon_name) != 0 && icon_name &&
          strcmp(MW_FORGE_PTR(const char *__null_terminated, icon_name),
                 "StdIcon") == 0);
    XFree(icon_name);

    /* XSetWMSizeHints / XGetWMSizeHints on arbitrary atom */
    Atom custom_sh = XInternAtom(d, "MW_CUSTOM_SIZE_HINTS", False);
    XSetWMSizeHints(d, w, &sh, custom_sh);
    XSizeHints sh_out;
    long supplied = 0;
    memset(&sh_out, 0, sizeof sh_out);
    CHECK(XGetWMSizeHints(d, w, &sh_out, &supplied, custom_sh) != 0);
    CHECK(sh_out.min_width == 50 && sh_out.min_height == 40 &&
          sh_out.max_width == 800 && sh_out.max_height == 600);

    /* XSetWMProperties */
    XTextProperty win_tp, icon_tp;
    char *__null_terminated _Nullable wn[1] = {
        MW_FORGE_PTR(char *__null_terminated, "WMPropWin")
    };
    char *__null_terminated _Nullable in[1] = {
        MW_FORGE_PTR(char *__null_terminated, "WMPropIcon")
    };
    CHECK(XStringListToTextProperty(wn, 1, &win_tp) != 0);
    CHECK(XStringListToTextProperty(in, 1, &icon_tp) != 0);
    XWMHints *__single wmh = ((XWMHints *__single)(XAllocWMHints()));
    if (!wmh) return;
    wmh->flags = InputHint | StateHint;
    wmh->input = True;
    wmh->initial_state = NormalState;
    XClassHint *__single ch = ((XClassHint *__single)(XAllocClassHint()));
    if (!ch) return;
    ch->res_name = MW_FORGE_PTR(char *, "myres");
    ch->res_class = MW_FORGE_PTR(char *, "MyClass");
    XSetWMProperties(d, w, &win_tp, &icon_tp, argv, 2, &sh, wmh, ch);
    XFree(win_tp.value);
    XFree(icon_tp.value);
    XFree(wmh);
    free(ch);

    char *__single _Nullable got_icon = NULL;
    CHECK(XGetIconName(d, w, &got_icon) != 0 && got_icon &&
          strcmp(MW_FORGE_PTR(const char *__null_terminated, got_icon),
                 "WMPropIcon") == 0);
    XFree(got_icon);

    /* XSetWMColormapWindows / XGetWMColormapWindows */
    Window cw_in[2] = { w, root };
    CHECK(XSetWMColormapWindows(d, w, cw_in, 2) != 0);
    Window *__single _Nullable cw_out = NULL;
    int ncw = 0;
    CHECK(XGetWMColormapWindows(d, w, &cw_out, &ncw) != 0);
    CHECK(ncw == 2 && cw_out &&
          *MW_AT(Window, cw_out, 0) == w &&
          *MW_AT(Window, cw_out, 1) == root);
    XFree(cw_out);

    XDestroyWindow(d, w);
}

static void test_fonts_16bit_and_info(Display *d)
{
    /* XListFonts with maxnames <= 0 returns NULL and count == 0 */
    int zero_cnt = 99;
    CHECK(XListFonts(d, "*", 0, &zero_cnt) == NULL && zero_cnt == 0);
    CHECK(XListFonts(d, "*", -5, &zero_cnt) == NULL && zero_cnt == 0);

    /* XListFontsWithInfo + XFreeFontInfo */
    int count = 0;
    XFontStruct *__single _Nullable info = NULL;
    char **_Nullable names = XListFontsWithInfo(d, "*", 10, &count, &info);
    CHECK(names != NULL && count > 0 && info != NULL);
    if (!names || !info) return;
    CHECK(info[0].ascent > 0 && info[0].max_bounds.width > 0);
    CHECK(XFreeFontInfo(MW_FORGE_PTR(char **__null_terminated, names), info, count) != 0);

    /* XLoadFont + XUnloadFont */
    Font fid = XLoadFont(d, "fixed");
    CHECK(fid != None);
    CHECK(XUnloadFont(d, fid) != 0);

    /* XGetFontProperty */
    XFontStruct *__single _Nullable fs = XLoadQueryFont(d, "fixed");
    CHECK(fs != NULL);
    if (!fs) return;
    unsigned long propval = 999;
    CHECK(XGetFontProperty(fs, XA_POINT_SIZE, &propval) == False && propval == 0);

    XFontProp fp = { XA_POINT_SIZE, 120 };
    XFontStruct fake = *fs;
    fake.properties = &fp;
    fake.n_properties = 1;
    CHECK(XGetFontProperty(&fake, XA_POINT_SIZE, &propval) == True && propval == 120);

    /* 16-bit text metrics & drawing (XDrawString16, XDrawImageString16, XDrawText16) */
    XChar2b text16[4] = { {0, 'A'}, {0, 'B'}, {0, 'C'}, {0, 'D'} };
    int w16 = XTextWidth16(fs, text16, 4);
    CHECK(w16 > 0);

    int dir = 0, asc = 0, desc = 0;
    XCharStruct overall;
    XTextExtents16(fs, text16, 4, &dir, &asc, &desc, &overall);
    CHECK(overall.width == w16 && asc > 0);

    XQueryTextExtents16(d, fs->fid, text16, 4, &dir, &asc, &desc, &overall);
    CHECK(overall.width == w16);

    Window root = XDefaultRootWindow(d);
    Pixmap pm = XCreatePixmap(d, root, 120, 40, XDefaultDepth(d, XDefaultScreen(d)));
    GC gc = XCreateGC(d, pm, 0, NULL);
    XSetFont(d, gc, fs->fid);
    XSetForeground(d, gc, 0x000000);
    XFillRectangle(d, pm, gc, 0, 0, 120, 40);

    XSetForeground(d, gc, 0xffffff);
    XSetBackground(d, gc, 0x002244);
    XDrawString16(d, pm, gc, 4, 16, text16, 4);
    XDrawImageString16(d, pm, gc, 4, 34, text16, 4);

    XTextItem16 items16[2] = {
        { text16, 2, 0, None },
        { MW_AT(XChar2b, text16, 2), 2, 4, None },
    };
    XDrawText16(d, pm, gc, 60, 16, items16, 2);
    /* NULL gc / NULL chars must not crash */
    CHECK(XDrawText16(d, pm, NULL, 0, 0, items16, 1) == 0);
    XTextItem16 bad16 = { NULL, 2, 0, None };
    CHECK(XDrawText16(d, pm, gc, 0, 0, &bad16, 1) == 1);

    XImage *__single _Nullable img = XGetImage(d, pm, 0, 0, 120, 40, AllPlanes, ZPixmap);
    CHECK(img != NULL);
    int lit = 0;
    if (img) {
        for (int y = 0; y < 40; y++)
            for (int x = 0; x < 120; x++)
                if ((XGetPixel(img, x, y) & 0xffffff) == 0xffffff) lit++;
        XDestroyImage(img);
    }
    CHECK(lit > 10);

    XFreeGC(d, gc);
    XFreePixmap(d, pm);
    XFreeFont(d, fs);
}

static void test_image_and_bitmap_roundtrip(Display *d)
{
    Window root = XDefaultRootWindow(d);
    unsigned int depth = (unsigned int)XDefaultDepth(d, XDefaultScreen(d));

    /* 8x4 checkerboard bitmap (LSB first per byte) */
    char bits[4] = { 0x55, (char)0xaa, 0x55, (char)0xaa };
    Pixmap pm = XCreatePixmapFromBitmapData(d, root, bits, 8, 4,
                                            0x00ff00, 0x0000ff, depth);
    CHECK(pm != None);

    XImage *__single _Nullable img = XGetImage(d, pm, 0, 0, 8, 4, AllPlanes, ZPixmap);
    CHECK(img != NULL);
    if (!img) return;
    CHECK((XGetPixel(img, 0, 0) & 0xffffff) == 0x00ff00);
    CHECK((XGetPixel(img, 1, 0) & 0xffffff) == 0x0000ff);
    CHECK((XGetPixel(img, 0, 1) & 0xffffff) == 0x0000ff);
    CHECK((XGetPixel(img, 1, 1) & 0xffffff) == 0x00ff00);

    /* XGetSubImage into a larger destination XImage at offset (2, 1) */
    char *__single buf = calloc(16 * 8, 4);
    if (!buf) return;
    XImage *__single _Nullable dst = XCreateImage(d, XDefaultVisual(d, XDefaultScreen(d)), depth,
                               ZPixmap, 0, buf, 16, 8, 32, 16 * 4);
    CHECK(dst != NULL);
    if (!dst) return;
    XImage *__single _Nullable ret = XGetSubImage(d, pm, 0, 0, 8, 4, AllPlanes, ZPixmap, dst, 2, 1);
    CHECK(ret == dst);
    CHECK((XGetPixel(dst, 2, 1) & 0xffffff) == 0x00ff00);
    CHECK((XGetPixel(dst, 3, 1) & 0xffffff) == 0x0000ff);
    CHECK((XGetPixel(dst, 0, 0) & 0xffffff) == 0x000000);

    /* XSubImage + XAddPixel */
    XImage *__single _Nullable sub = XSubImage(dst, 2, 1, 4, 2);
    CHECK(sub != NULL);
    if (!sub) return;
    CHECK((XGetPixel(sub, 0, 0) & 0xffffff) == 0x00ff00);
    CHECK(XAddPixel(sub, 1) != 0);
    CHECK((XGetPixel(sub, 0, 0) & 0xffffff) == 0x00ff01);
    XDestroyImage(sub);
    XDestroyImage(dst);
    XDestroyImage(img);
    XFreePixmap(d, pm);

    /* XWriteBitmapFile + XReadBitmapFile round-trip with hotspot */
    Pixmap bm = XCreateBitmapFromData(d, root, bits, 8, 4);
    CHECK(bm != None);
    char path[] = "/tmp/mw-xbm-XXXXXX";
    int fd = mkstemp(path);
    CHECK(fd >= 0);
    if (fd >= 0) close(fd);
    CHECK(XWriteBitmapFile(d, path, bm, 8, 4, 3, 2) == BitmapSuccess);

    unsigned int rw = 0, rh = 0;
    int xh = -1, yh = -1;
    Pixmap bm2 = None;
    CHECK(XReadBitmapFile(d, root, path, &rw, &rh, &bm2, &xh, &yh) == BitmapSuccess);
    CHECK(rw == 8 && rh == 4 && xh == 3 && yh == 2 && bm2 != None);
    unlink(path);
    XFreePixmap(d, bm2);
    XFreePixmap(d, bm);
}

int main(void)
{

    Display *__single d = ((Display *__single)(XOpenDisplay(NULL)));
    if (!d) {
        printf("1..0 # SKIP cannot open display\n");
        return 0;
    }

    test_window_stacking_and_lifecycle(d);
    test_properties_and_atoms(d);
    test_fonts_16bit_and_info(d);
    test_image_and_bitmap_roundtrip(d);

    XCloseDisplay(d);
    printf("1..%d\n", g_pass + g_fail);
    return g_fail ? 1 : 0;
 }
