/* test_differential_core_more.c — additional core Xlib behavioural comparison
 * against a real X server: window stacking/focus/grabs, GC/drawing state,
 * keyboard maps/strings, colormap allocation, IMs and misc client state.
 * Compiled once against system libX11 and once against xlib-wayland; both
 * runs must emit byte-identical output. */
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/Xatom.h>
#include <X11/keysym.h>
#include <X11/cursorfont.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <locale.h>
#include <wchar.h>
#include <unistd.h>

extern unsigned int KeySymToUcs4(KeySym);

static int last_error;
static int err_handler(Display *d, XErrorEvent *ev)
{
    (void)d;
    last_error = ev->error_code;
    return 0;
}

static void out_str(const char *name, const char *s)
{
    printf("%s=", name);
    if (!s) { printf("(null)\n"); return; }
    for (const unsigned char *p = (const unsigned char *)s; *p; p++) {
        if (*p >= 32 && *p < 127 && *p != '\\') putchar((char)*p);
        else printf("\\x%02x", *p);
    }
    putchar('\n');
}

static void print_geom(Display *d, Window w, const char *tag)
{
    Window r = 0;
    int x = 0, y = 0;
    unsigned int width = 0, height = 0, bw = 0, depth = 0;
    int ok = XGetGeometry(d, w, &r, &x, &y, &width, &height, &bw, &depth);
    printf("%s=%d,%d,%d,%u,%u,%u,%u\n", tag, ok, x, y, width, height, bw, depth);
}

static unsigned long img_hash(Display *d, Drawable dr, int w, int h)
{
    XImage *im = XGetImage(d, dr, 0, 0, (unsigned)w, (unsigned)h,
                           AllPlanes, ZPixmap);
    if (!im) return 0;
    unsigned long hsh = 1469598103934665603UL;
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) {
            unsigned long px = XGetPixel(im, x, y) & 0xffffffUL;
            hsh ^= px;
            hsh *= 1099511628211UL;
        }
    }
    XDestroyImage(im);
    return hsh;
}

static Window make_top(Display *d, Window root, int x, int y, int w, int h)
{
    XSetWindowAttributes swa;
    memset(&swa, 0, sizeof swa);
    swa.override_redirect = True;
    swa.background_pixel = 0;
    swa.event_mask = StructureNotifyMask | ExposureMask;
    return XCreateWindow(d, root, x, y, (unsigned)w, (unsigned)h, 0,
                         CopyFromParent, InputOutput, CopyFromParent,
                         CWOverrideRedirect | CWBackPixel | CWEventMask, &swa);
}

static void check_errors_gc_window(Display *d, Window root, int s)
{
    Window top = make_top(d, root, 20, 20, 180, 140);
    XMapWindow(d, top);
    XSync(d, False);

    XSetErrorHandler(err_handler);
    last_error = 0;
    char *bad_atom = XGetAtomName(d, None);
    XSync(d, False);
    printf("cm.err.badatom=%d,%d\n", bad_atom != NULL, last_error);
    if (bad_atom) XFree(bad_atom);

    last_error = 0;
    int fr = XFreePixmap(d, 0x0badbeef);
    XSync(d, False);
    printf("cm.err.freepixmap=%d,%d\n", fr, last_error);

    last_error = 0;
    int ca = XCopyArea(d, 0x0badbeef, top, DefaultGC(d, s), 0, 0, 1, 1, 0, 0);
    XSync(d, False);
    printf("cm.err.copyarea=%d,%d\n", ca, last_error);

    last_error = 0;
    int fcur = XFreeCursor(d, 0x0badbeef);
    XSync(d, False);
    printf("cm.err.freecursor=%d,%d\n", fcur, last_error);

    last_error = 0;
    Window io_bad = XCreateWindow(d, top, 0, 0, 10, 10, 2, 0, InputOnly,
                                  CopyFromParent, 0, NULL);
    XSync(d, False);
    printf("cm.err.inputonlyborder=%d,%d\n", io_bad != None, last_error);

    last_error = 0;
    Window zero_w = XCreateSimpleWindow(d, top, 0, 0, 0, 10, 0, 0, 0);
    XSync(d, False);
    printf("cm.err.zerowidth=%d,%d\n", zero_w != None, last_error);
    XSetErrorHandler(NULL);

    /* GC defaults, XChangeGC and every readable/queryable GC component. */
    Pixmap pm = XCreatePixmap(d, top, 32, 32, (unsigned)DefaultDepth(d, s));
    GC gc = XCreateGC(d, pm, 0, NULL);
    XGCValues gv;
    memset(&gv, 0, sizeof gv);
    int gok = XGetGCValues(d, gc, GCForeground | GCBackground | GCFunction |
                           GCPlaneMask | GCLineWidth | GCLineStyle | GCCapStyle |
                           GCJoinStyle | GCFillStyle | GCFillRule | GCArcMode |
                           GCSubwindowMode | GCGraphicsExposures |
                           GCClipXOrigin | GCClipYOrigin | GCDashOffset, &gv);
    printf("cm.gc.defaults=%d,%lu,%lu,%d,%lu,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d\n",
           gok, gv.foreground, gv.background, gv.function, gv.plane_mask,
           gv.line_width, gv.line_style, gv.cap_style, gv.join_style,
           gv.fill_style, gv.fill_rule, gv.arc_mode, gv.subwindow_mode,
           gv.graphics_exposures, gv.clip_x_origin, gv.clip_y_origin,
           gv.dash_offset);
    printf("cm.gc.reject=%d,%d\n",
           XGetGCValues(d, gc, GCClipMask, &gv),
           XGetGCValues(d, gc, GCDashList, &gv));

    XGCValues chg;
    memset(&chg, 0, sizeof chg);
    chg.foreground = 0x123456;
    chg.background = 0xabcdef;
    chg.function = GXxor;
    chg.plane_mask = 0x0f0f0f;
    chg.line_width = 2;
    chg.line_style = LineOnOffDash;
    chg.cap_style = CapRound;
    chg.join_style = JoinBevel;
    chg.fill_style = FillTiled;
    chg.fill_rule = WindingRule;
    chg.arc_mode = ArcChord;
    chg.subwindow_mode = IncludeInferiors;
    chg.graphics_exposures = False;
    chg.clip_x_origin = 3;
    chg.clip_y_origin = 4;
    chg.dash_offset = 1;
    int cr = XChangeGC(d, gc, GCForeground | GCBackground | GCFunction |
                       GCPlaneMask | GCLineWidth | GCLineStyle | GCCapStyle |
                       GCJoinStyle | GCFillStyle | GCFillRule | GCArcMode |
                       GCSubwindowMode | GCGraphicsExposures |
                       GCClipXOrigin | GCClipYOrigin | GCDashOffset, &chg);
    XSetArcMode(d, gc, ArcPieSlice);
    XSetFillRule(d, gc, EvenOddRule);
    XSetFillStyle(d, gc, FillSolid);
    XSetGraphicsExposures(d, gc, True);
    XSetSubwindowMode(d, gc, ClipByChildren);
    XSetTSOrigin(d, gc, 5, 6);
    XSetPlaneMask(d, gc, 0x00ff00);
    memset(&gv, 0, sizeof gv);
    gok = XGetGCValues(d, gc, GCForeground | GCBackground | GCFunction |
                       GCPlaneMask | GCLineWidth | GCLineStyle | GCCapStyle |
                       GCJoinStyle | GCFillStyle | GCFillRule | GCArcMode |
                       GCSubwindowMode | GCGraphicsExposures |
                       GCClipXOrigin | GCClipYOrigin | GCDashOffset |
                       GCTileStipXOrigin | GCTileStipYOrigin, &gv);
    printf("cm.gc.changed=%d,%d,%lu,%lu,%d,%lu,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d\n",
           cr, gok, gv.foreground, gv.background, gv.function, gv.plane_mask,
           gv.line_width, gv.line_style, gv.cap_style, gv.join_style,
           gv.fill_style, gv.fill_rule, gv.arc_mode, gv.subwindow_mode,
           gv.graphics_exposures, gv.clip_x_origin, gv.clip_y_origin,
           gv.dash_offset, gv.ts_x_origin);

    GC gc2 = XCreateGC(d, pm, 0, NULL);
    XCopyGC(d, gc, GCForeground | GCFunction | GCLineWidth, gc2);
    memset(&gv, 0, sizeof gv);
    XGetGCValues(d, gc2, GCForeground | GCFunction | GCLineWidth | GCBackground, &gv);
    printf("cm.gc.copy=%lu,%d,%d,%lu\n", gv.foreground, gv.function,
           gv.line_width, gv.background);
    XFreeGC(d, gc2);

    /* WinGravity child adjustment on parent resize. */
    Window child = XCreateSimpleWindow(d, top, 10, 20, 40, 25, 0, 0, 0);
    XSetWindowAttributes ga;
    memset(&ga, 0, sizeof ga);
    ga.win_gravity = SouthEastGravity;
    XChangeWindowAttributes(d, child, CWWinGravity, &ga);
    XMapWindow(d, child);
    XSync(d, False);
    print_geom(d, child, "cm.gravity.before");
    XResizeWindow(d, top, 200, 160);
    XSync(d, False);
    print_geom(d, child, "cm.gravity.after");
    XDestroyWindow(d, child);

    /* CirculateSubwindows restacks and emits CirculateNotify. */
    Window c1 = XCreateSimpleWindow(d, top, 0, 0, 50, 50, 0, 0, 0);
    Window c2 = XCreateSimpleWindow(d, top, 10, 10, 50, 50, 0, 0, 0);
    XSelectInput(d, top, StructureNotifyMask | SubstructureNotifyMask);
    XSelectInput(d, c1, StructureNotifyMask);
    XMapSubwindows(d, top);
    XSync(d, True);
    int circ_ret = XCirculateSubwindows(d, top, RaiseLowest);
    XSync(d, False);
    XEvent ev;
    int circ_ev = XCheckTypedWindowEvent(d, top, CirculateNotify, &ev);
    printf("cm.circ=%d,%d,%d\n", circ_ret, circ_ev,
           circ_ev ? ev.xcirculate.place : -1);
    XSync(d, True);

    /* Reparenting a mapped child emits Unmap, Reparent, Map (no Configure). */
    XReparentWindow(d, c1, c2, 5, 6);
    XSync(d, False);
    printf("cm.reparent=");
    int re = 0;
    while (XPending(d) > 0) {
        XNextEvent(d, &ev);
        if (ev.type != UnmapNotify && ev.type != ReparentNotify &&
            ev.type != MapNotify && ev.type != ConfigureNotify)
            continue;
        if (re++) putchar(',');
        if (ev.type == UnmapNotify) printf("U(%d)", ev.xunmap.event == c1);
        else if (ev.type == ReparentNotify)
            printf("R(%d,%d,%d)", ev.xreparent.event == c1,
                   ev.xreparent.x, ev.xreparent.y);
        else if (ev.type == MapNotify) printf("M(%d)", ev.xmap.event == c1);
        else printf("C");
    }
    putchar('\n');

    /* Input focus PointerRoot/revert_to round trip. */
    XSetInputFocus(d, PointerRoot, RevertToNone, CurrentTime);
    Window foc = 0;
    int rev = -1;
    XGetInputFocus(d, &foc, &rev);
    printf("cm.focus=%d,%d\n", foc == PointerRoot, rev);

    /* InputOnly validation and GetImage bounds errors. */
    Window io = XCreateWindow(d, top, 0, 0, 20, 20, 0, 0, InputOnly,
                              CopyFromParent, 0, NULL);
    XSetErrorHandler(err_handler);
    last_error = 0;
    XSetWindowAttributes io_bad_attr;
    memset(&io_bad_attr, 0, sizeof io_bad_attr);
    XChangeWindowAttributes(d, io, CWBackPixel, &io_bad_attr);
    XSync(d, False);
    printf("cm.err.ioback=%d\n", last_error);
    last_error = 0;
    XClearArea(d, io, 0, 0, 10, 10, False);
    XSync(d, False);
    printf("cm.err.ioclear=%d\n", last_error);
    last_error = 0;
    XResizeWindow(d, top, 0, 10);
    XSync(d, False);
    printf("cm.err.resize0=%d\n", last_error);
    last_error = 0;
    XWindowChanges wc0;
    memset(&wc0, 0, sizeof wc0);
    wc0.width = 0;
    XConfigureWindow(d, top, CWWidth, &wc0);
    XSync(d, False);
    printf("cm.err.config0=%d\n", last_error);
    last_error = 0;
    XReparentWindow(d, c2, io, 0, 0);
    XSync(d, False);
    printf("cm.err.reparentio=%d\n", last_error);
    Pixmap oob = XCreatePixmap(d, top, 16, 16, (unsigned)DefaultDepth(d, s));
    last_error = 0;
    XImage *oim = XGetImage(d, oob, 10, 10, 10, 10, AllPlanes, ZPixmap);
    XSync(d, False);
    printf("cm.err.getoob=%d,%d\n", oim != NULL, last_error);
    if (oim) XDestroyImage(oim);
    last_error = 0;
    XImage *nim = XGetImage(d, oob, -1, 0, 8, 8, AllPlanes, ZPixmap);
    XSync(d, False);
    printf("cm.err.getneg=%d,%d\n", nim != NULL, last_error);
    if (nim) XDestroyImage(nim);
    XSetErrorHandler(NULL);
    XDestroyWindow(d, io);

    /* LineDoubleDash paints odd dashes with the GC background. */
    GC ddgc = XCreateGC(d, oob, 0, NULL);
    XSetForeground(d, ddgc, 0x000000);
    XFillRectangle(d, oob, ddgc, 0, 0, 16, 16);
    char dashes[2] = { 4, 4 };
    XSetDashes(d, ddgc, 0, dashes, 2);
    XSetLineAttributes(d, ddgc, 1, LineDoubleDash, CapButt, JoinMiter);
    XSetForeground(d, ddgc, 0xFF0000);
    XSetBackground(d, ddgc, 0x0000FF);
    XDrawLine(d, oob, ddgc, 0, 5, 16, 5);
    XSync(d, False);
    XImage *dd = XGetImage(d, oob, 0, 0, 16, 16, AllPlanes, ZPixmap);
    if (dd) {
        printf("cm.doubledash=0x%06lx,0x%06lx,0x%06lx\n",
               XGetPixel(dd, 1, 5) & 0xffffffUL,
               XGetPixel(dd, 5, 5) & 0xffffffUL,
               XGetPixel(dd, 9, 5) & 0xffffffUL);
        XDestroyImage(dd);
    }
    XFreeGC(d, ddgc);
    XFreePixmap(d, oob);

    /* DestroyNotify ordering: child StructureNotify before parent Substructure. */
    XSelectInput(d, top, StructureNotifyMask | SubstructureNotifyMask);
    XSelectInput(d, c2, StructureNotifyMask);
    XSync(d, True);
    XDestroyWindow(d, c1);
    XDestroyWindow(d, top);
    XSync(d, False);
    printf("cm.destroy=");
    int dn = 0;
    while (XPending(d) > 0) {
        XNextEvent(d, &ev);
        if (ev.type != DestroyNotify) continue;
        if (dn++) putchar(',');
        printf("%s(%s)",
               ev.xdestroywindow.window == c2 ? "c2" :
               ev.xdestroywindow.window == top ? "top" : "other",
               ev.xdestroywindow.event == c2 ? "c2" :
               ev.xdestroywindow.event == top ? "top" : "other");
    }
    putchar('\n');
    XFreeGC(d, gc);
    XFreePixmap(d, pm);
}

static void check_stacking(Display *d, Window root)
{
    Window tops[3];
    for (int i = 0; i < 3; i++)
        tops[i] = make_top(d, root, 300 + i * 10, 20, 40, 40);
    for (int i = 0; i < 3; i++) XMapWindow(d, tops[i]);
    XSync(d, False);
    Window rr = 0, par = 0, *kids = NULL;
    unsigned int nk = 0;
    XQueryTree(d, root, &rr, &par, &kids, &nk);
    int init_order = -1;
    if (kids) {
        int pos[3] = { -1, -1, -1 };
        for (unsigned int i = 0; i < nk; i++)
            for (int k = 0; k < 3; k++)
                if (kids[i] == tops[k]) pos[k] = (int)i;
        if (pos[0] >= 0 && pos[1] >= 0 && pos[2] >= 0)
            init_order = pos[0] < pos[1] && pos[1] < pos[2];
        XFree(kids);
    }
    printf("cm.stack.init=%d\n", init_order);

    XLowerWindow(d, tops[2]);
    XSync(d, False);
    kids = NULL; nk = 0;
    XQueryTree(d, root, &rr, &par, &kids, &nk);
    int lowered = -1;
    if (kids) {
        int pos[3] = { -1, -1, -1 };
        for (unsigned int i = 0; i < nk; i++)
            for (int k = 0; k < 3; k++)
                if (kids[i] == tops[k]) pos[k] = (int)i;
        lowered = pos[2] < pos[0] && pos[0] < pos[1];
        XFree(kids);
    }
    printf("cm.stack.lower=%d\n", lowered);

    XRaiseWindow(d, tops[2]);
    XSync(d, False);
    kids = NULL; nk = 0;
    XQueryTree(d, root, &rr, &par, &kids, &nk);
    int raised = -1;
    if (kids) {
        int pos[3] = { -1, -1, -1 };
        for (unsigned int i = 0; i < nk; i++)
            for (int k = 0; k < 3; k++)
                if (kids[i] == tops[k]) pos[k] = (int)i;
        raised = pos[0] < pos[1] && pos[1] < pos[2];
        XFree(kids);
    }
    printf("cm.stack.raise=%d\n", raised);

    XRestackWindows(d, tops, 3);
    XSync(d, False);
    kids = NULL; nk = 0;
    XQueryTree(d, root, &rr, &par, &kids, &nk);
    int restacked = -1;
    if (kids) {
        int pos[3] = { -1, -1, -1 };
        for (unsigned int i = 0; i < nk; i++)
            for (int k = 0; k < 3; k++)
                if (kids[i] == tops[k]) pos[k] = (int)i;
        restacked = pos[2] < pos[1] && pos[1] < pos[0];
        XFree(kids);
    }
    printf("cm.stack.restack=%d\n", restacked);

    XUnmapWindow(d, tops[0]);
    XMapRaised(d, tops[0]);
    XSync(d, False);
    XWindowAttributes wa;
    memset(&wa, 0, sizeof wa);
    XGetWindowAttributes(d, tops[0], &wa);
    printf("cm.stack.mapraised=%d\n", wa.map_state == IsViewable);

    int wr1 = XWithdrawWindow(d, tops[1], DefaultScreen(d));
    XSync(d, False);
    memset(&wa, 0, sizeof wa);
    XGetWindowAttributes(d, tops[1], &wa);
    int wr2 = XIconifyWindow(d, tops[0], DefaultScreen(d));
    XSync(d, False);
    printf("cm.win.withdraw=%d,%d\n", wr1, wa.map_state == IsUnmapped);
    printf("cm.win.iconify=%d\n", wr2);

    for (int i = 0; i < 3; i++) {
        if (i == 1) XDestroyWindow(d, tops[i]);
        else XDestroyWindow(d, tops[i]);
    }
    XSync(d, False);
}


static void check_props_subwindows(Display *d, Window root)
{
    Window p = make_top(d, root, 80, 80, 120, 100);
    XSelectInput(d, p, StructureNotifyMask | SubstructureNotifyMask |
                       PropertyChangeMask);
    XMapWindow(d, p);
    XSync(d, False);

    Atom pa = XInternAtom(d, "MW_CM_ROT_A", False);
    Atom pb = XInternAtom(d, "MW_CM_ROT_B", False);
    XChangeProperty(d, p, pa, XA_STRING, 8, PropModeReplace,
                    (const unsigned char *)"BC", 2);
    XChangeProperty(d, p, pa, XA_STRING, 8, PropModePrepend,
                    (const unsigned char *)"A", 1);
    XChangeProperty(d, p, pa, XA_STRING, 8, PropModeAppend,
                    (const unsigned char *)"DE", 2);
    unsigned short v16[2] = { 0x1234, 0xABCD };
    XChangeProperty(d, p, pb, XA_CARDINAL, 16, PropModeReplace,
                    (const unsigned char *)v16, 2);
    Atom rot[2] = { pa, pb };
    int rr = XRotateWindowProperties(d, p, rot, 2, 1);
    XSync(d, False);
    Atom at = None;
    int af = -1;
    unsigned long ni = 0, ba = 0;
    unsigned char *data = NULL;
    int gr = XGetWindowProperty(d, p, pb, 0, 10, False, XA_STRING,
                                &at, &af, &ni, &ba, &data);
    printf("cm.prop.rot=%d,%d,%d,%d,%lu,", rr, gr, af, (int)ni,
           (unsigned long)(at == XA_STRING));
    if (data) {
        for (unsigned long i = 0; i < ni; i++) putchar(data[i]);
        XFree(data);
    }
    putchar('\n');

    XSetErrorHandler(err_handler);
    last_error = 0;
    Atom missing = XInternAtom(d, "MW_CM_ROT_MISSING", False);
    Atom rot2[2] = { pa, missing };
    XRotateWindowProperties(d, p, rot2, 2, 1);
    XSync(d, False);
    printf("cm.prop.rotmiss=%d\n", last_error);
    last_error = 0;
    XChangeProperty(d, p, pb, XA_STRING, 24, PropModeReplace,
                    (const unsigned char *)"x", 1);
    XSync(d, False);
    printf("cm.prop.badfmt=%d\n", last_error);
    XSetErrorHandler(NULL);
    XDeleteProperty(d, p, pa);
    XDeleteProperty(d, p, pb);
    XSync(d, False);

    Window sub = XCreateSimpleWindow(d, p, 0, 0, 100, 80, 0, 0, 0);
    Window k1 = XCreateSimpleWindow(d, sub, 0, 0, 20, 20, 0, 0, 0);
    Window k2 = XCreateSimpleWindow(d, sub, 25, 0, 20, 20, 0, 0, 0);
    XMapSubwindows(d, sub);
    XSync(d, False);
    XUnmapSubwindows(d, sub);
    XSync(d, False);
    XWindowAttributes a1, a2;
    memset(&a1, 0, sizeof a1);
    memset(&a2, 0, sizeof a2);
    XGetWindowAttributes(d, k1, &a1);
    XGetWindowAttributes(d, k2, &a2);
    printf("cm.sub.unmap=%d,%d\n", a1.map_state == IsUnmapped,
           a2.map_state == IsUnmapped);
    XMapSubwindows(d, sub);
    XSync(d, False);
    XDestroySubwindows(d, sub);
    XSync(d, False);
    Window qr = 0, qp = 0, *kids = NULL;
    unsigned int nk = 0;
    XQueryTree(d, sub, &qr, &qp, &kids, &nk);
    printf("cm.sub.destroy=%u\n", nk);
    if (kids) XFree(kids);
    XDestroyWindow(d, sub);
    XDestroyWindow(d, p);
    XSync(d, False);
}

static void check_keyboard(Display *d, Window root)
{
    KeySym kslist[] = {
        XK_a, XK_A, XK_BackSpace, XK_Return, XK_F1, XK_EuroSign,
        XK_Greek_alpha, XK_Cyrillic_A, XK_Arabic_comma, XK_hebrew_aleph,
        0x010000e9, 0x0101f600, 0x00
    };
    printf("cm.ucs4=");
    for (size_t i = 0; kslist[i]; i++)
        printf("%s%u", i ? "," : "", KeySymToUcs4(kslist[i]));
    putchar('\n');

    KeySym lower = 0, upper = 0;
    XConvertCase(0x010000e9, &lower, &upper);
    printf("cm.case.latin1=0x%lx,0x%lx\n",
           (unsigned long)lower, (unsigned long)upper);
    XConvertCase(XK_Greek_alpha, &lower, &upper);
    printf("cm.case.greek=0x%lx,0x%lx\n",
           (unsigned long)lower, (unsigned long)upper);

    int per = 0;
    KeySym *orig = XGetKeyboardMapping(d, 38, 1, &per);
    printf("cm.kb.getmap=%d,%d,%d\n", orig != NULL, per >= 2,
           orig && per > 0 && orig[0] == XK_a);
    if (orig && per >= 2) {
        KeySym *saved = calloc((size_t)per, sizeof(KeySym));
        memcpy(saved, orig, (size_t)per * sizeof(KeySym));
        KeySym *custom = calloc((size_t)per, sizeof(KeySym));
        custom[0] = XK_F13;
        custom[1] = XK_F13;
        int ckr = XChangeKeyboardMapping(d, 38, per, custom, 1);
        XSync(d, False);
        int per2 = 0;
        KeySym *got = XGetKeyboardMapping(d, 38, 1, &per2);
        printf("cm.kb.change=%d,%d,%d\n", ckr, got != NULL,
               got && per2 > 0 && got[0] == XK_F13);
        XMappingEvent me;
        memset(&me, 0, sizeof me);
        me.type = MappingNotify;
        me.display = d;
        me.window = root;
        me.request = MappingKeyboard;
        me.first_keycode = 38;
        me.count = 1;
        int ref = XRefreshKeyboardMapping(&me);
        printf("cm.kb.refresh=%d\n", ref);
        int rst = XChangeKeyboardMapping(d, 38, per, saved, 1);
        XSync(d, False);
        printf("cm.kb.restore=%d\n", rst);
        if (got) XFree(got);
        free(saved);
        free(custom);
    }
    if (orig) XFree(orig);

    int kc_a = XKeysymToKeycode(d, XK_a);
    XKeyEvent kev;
    memset(&kev, 0, sizeof kev);
    kev.type = KeyPress;
    kev.display = d;
    kev.window = root;
    kev.root = root;
    kev.subwindow = None;
    kev.time = CurrentTime;
    kev.x = 1; kev.y = 1;
    kev.x_root = 1; kev.y_root = 1;
    kev.same_screen = True;
    kev.keycode = (unsigned int)kc_a;
    char kbuf[16];
    memset(kbuf, 0, sizeof kbuf);
    KeySym lks = 0;
    int lkn = XLookupString(&kev, kbuf, (int)sizeof kbuf, &lks, NULL);
    printf("cm.kb.lookup=%d,%d,%d,0x%lx,%d\n", kc_a != 0, lkn,
           lkn == 1 && kbuf[0] == 'a', (unsigned long)lks,
           XLookupKeysym(&kev, 0) == lks);
    kev.state = ShiftMask;
    memset(kbuf, 0, sizeof kbuf);
    lks = 0;
    lkn = XLookupString(&kev, kbuf, (int)sizeof kbuf, &lks, NULL);
    printf("cm.kb.lookup.shift=%d,%d,0x%lx\n", lkn,
           lkn == 1 && kbuf[0] == 'A', (unsigned long)lks);
    kev.state = 0;

    XModifierKeymap *mm = XGetModifierMapping(d);
    int msame = -1;
    int mset = -1;
    if (mm) {
        XModifierKeymap *mm2 = XGetModifierMapping(d);
        if (mm2) {
            int bytes = 8 * mm->max_keypermod;
            msame = bytes > 0 &&
                    memcmp(mm->modifiermap, mm2->modifiermap, (size_t)bytes) == 0;
            if (msame) mset = XSetModifierMapping(d, mm);
            XFreeModifiermap(mm2);
        }
        printf("cm.kb.modmap=%d,%d\n", mm->max_keypermod > 0, msame);
        printf("cm.kb.modset=%d\n", mset);
        XFreeModifiermap(mm);
    } else {
        printf("cm.kb.modmap=0,-1\ncm.kb.modset=-1\n");
    }

    char qkeys[32];
    memset(qkeys, 0, sizeof qkeys);
    int qr = XQueryKeymap(d, qkeys);
    int any = 0;
    for (int i = 0; i < 32; i++) if (qkeys[i]) any = 1;
    printf("cm.kb.query=%d\n", qr != 0 && !any);

    int bellr = XBell(d, 40);
    int fs1 = XForceScreenSaver(d, ScreenSaverReset);
    int fs2 = XForceScreenSaver(d, ScreenSaverActive);
    int fs3 = XForceScreenSaver(d, ScreenSaverReset);
    int ar1 = XActivateScreenSaver(d);
    int ar2 = XResetScreenSaver(d);
    XSync(d, False);
    printf("cm.kb.bell=%d,saver=%d,%d,%d,act=%d,reset=%d\n",
           bellr, fs1, fs2, fs3, ar1, ar2);
}

static void check_pointer_grabs(Display *d, Window root)
{
    Window w = make_top(d, root, 40, 40, 120, 100);
    XMapWindow(d, w);
    XSync(d, False);

    int gp = XGrabPointer(d, w, False, ButtonPressMask | PointerMotionMask,
                          GrabModeAsync, GrabModeAsync, None, None, CurrentTime);
    XSync(d, False);
    int cap = XChangeActivePointerGrab(d, PointerMotionMask, None, CurrentTime);
    int up = XUngrabPointer(d, CurrentTime);
    int gk = XGrabKeyboard(d, w, False, GrabModeAsync, GrabModeAsync, CurrentTime);
    int uk = XUngrabKeyboard(d, CurrentTime);
    int gb = XGrabButton(d, Button1, AnyModifier, w, False,
                         ButtonPressMask, GrabModeAsync, GrabModeAsync,
                         None, None);
    int ub = XUngrabButton(d, Button1, AnyModifier, w);
    int keycode = XKeysymToKeycode(d, XK_a);
    int gkey = XGrabKey(d, keycode, AnyModifier, w, False,
                        GrabModeAsync, GrabModeAsync);
    int ukey = XUngrabKey(d, keycode, AnyModifier, w);
    int gs = XGrabServer(d);
    int us = XUngrabServer(d);
    int ae = XAllowEvents(d, AsyncPointer, CurrentTime);
    XSync(d, False);
    printf("cm.grab=%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d\n",
           gp == GrabSuccess, cap, up, gk == GrabSuccess, uk,
           gb, ub, gkey, ukey, gs, us, ae);

    int wx = -1, wy = -1;
    unsigned int mask = 0;
    Window rr = 0, cr = 0;
    int qx = 0, qy = 0, qrx = 0, qry = 0;
    Bool qp = XQueryPointer(d, root, &rr, &cr, &qrx, &qry, &qx, &qy, &mask);
    printf("cm.pointer.query=%d,%d,%d\n", qp != 0, rr == root,
           (qrx >= 0 && qry >= 0));
    int warp = XWarpPointer(d, None, w, 0, 0, 0, 0, 7, 9);
    XSync(d, False);
    qx = -1; qy = -1;
    qp = XQueryPointer(d, w, &rr, &cr, &qrx, &qry, &qx, &qy, &mask);
    printf("cm.pointer.warp=%d,%d,%d,%d\n", warp, qp != 0,
           qx == 7, qy == 9);
    (void)wx; (void)wy;

    XDestroyWindow(d, w);
    XSync(d, False);
}

static void check_colors_gc(Display *d, Window root, int s)
{
    Colormap cmap = DefaultColormap(d, s);
    XColor c;
    memset(&c, 0, sizeof c);
    c.red = 0x1111; c.green = 0x2222; c.blue = 0x3333;
    int ac = XAllocColor(d, cmap, &c);
    XColor cq;
    memset(&cq, 0, sizeof cq);
    cq.pixel = c.pixel;
    XQueryColors(d, cmap, &cq, 1);
    printf("cm.color.alloc=%d,%d,%d,%d\n", ac != 0,
           cq.red == c.red, cq.green == c.green, cq.blue == c.blue);
    unsigned long pixels[4] = { c.pixel, 0, 0, 0 };
    XSetErrorHandler(err_handler);
    last_error = 0;
    int f1 = XFreeColors(d, cmap, pixels, 1, 0);
    XSync(d, False);
    printf("cm.color.free=%d,%d\n", f1, last_error);
    XSetErrorHandler(NULL);

    Pixmap plane = 0;
    unsigned long rmask = 0, gmask = 0, bmask = 0;
    int acp = XAllocColorPlanes(d, cmap, True, &plane, 4, 2, 2, 2,
                                &rmask, &gmask, &bmask);
    printf("cm.color.planes=%d,%d\n", acp != 0, acp ? rmask != 0 : 1);

    int ncm = -1;
    Colormap *cms = XListInstalledColormaps(d, root, &ncm);
    int has_default = 0;
    for (int i = 0; i < ncm; i++)
        if (cms[i] == cmap) has_default = 1;
    printf("cm.color.installed=%d,%d\n", cms != NULL && ncm >= 1, has_default);
    if (cms) XFree(cms);

    /* XSetRegion clips drawing; XSetPlaneMask masks destination bits. */
    Pixmap pm = XCreatePixmap(d, root, 24, 24, (unsigned)DefaultDepth(d, s));
    GC gc = XCreateGC(d, pm, 0, NULL);
    XSetForeground(d, gc, 0x000000);
    XFillRectangle(d, pm, gc, 0, 0, 24, 24);
    XSetForeground(d, gc, 0xffffff);
    XRectangle rect = { 4, 4, 8, 8 };
    Region reg = XCreateRegion();
    XUnionRectWithRegion(&rect, reg, reg);
    int sr = XSetRegion(d, gc, reg);
    XFillRectangle(d, pm, gc, 0, 0, 24, 24);
    printf("cm.gc.region=%d,0x%06lx,0x%06lx\n", sr,
           img_hash(d, pm, 24, 24),
           (unsigned long)XGetPixel(XGetImage(d, pm, 4, 4, 1, 1, AllPlanes, ZPixmap), 0, 0));
    XDestroyRegion(reg);

    XSetClipMask(d, gc, None);
    XSetPlaneMask(d, gc, 0x00ff00);
    XSetForeground(d, gc, 0xffffff);
    XFillRectangle(d, pm, gc, 0, 0, 24, 24);
    XImage *im = XGetImage(d, pm, 20, 20, 1, 1, AllPlanes, ZPixmap);
    printf("cm.gc.planemask=0x%06lx\n",
           im ? XGetPixel(im, 0, 0) & 0xffffffUL : 0UL);
    if (im) XDestroyImage(im);

    /* Tile and stipple fills. */
    Pixmap tile = XCreatePixmap(d, root, 2, 2, (unsigned)DefaultDepth(d, s));
    GC tgc = XCreateGC(d, tile, 0, NULL);
    XSetForeground(d, tgc, 0x0000ff);
    XFillRectangle(d, tile, tgc, 0, 0, 1, 1);
    XSetForeground(d, tgc, 0x00ff00);
    XFillRectangle(d, tile, tgc, 1, 0, 1, 1);
    XSetForeground(d, tgc, 0xff0000);
    XFillRectangle(d, tile, tgc, 0, 1, 1, 1);
    XSetForeground(d, tgc, 0xffff00);
    XFillRectangle(d, tile, tgc, 1, 1, 1, 1);
    XFreeGC(d, tgc);
    XSetFillStyle(d, gc, FillTiled);
    XSetTile(d, gc, tile);
    XSetTSOrigin(d, gc, 0, 0);
    XSetPlaneMask(d, gc, AllPlanes);
    XFillRectangle(d, pm, gc, 0, 0, 24, 24);
    im = XGetImage(d, pm, 0, 0, 2, 2, AllPlanes, ZPixmap);
    printf("cm.gc.tile=");
    if (im) {
        for (int y = 0; y < 2; y++)
            for (int x = 0; x < 2; x++)
                printf("%s%06lx", (x || y) ? "," : "",
                       XGetPixel(im, x, y) & 0xffffffUL);
        XDestroyImage(im);
    }
    putchar('\n');

    Pixmap stip = XCreateBitmapFromData(d, pm,
                                        "\x0f\x0f\x30\x30", 8, 4);
    XSetFillStyle(d, gc, FillOpaqueStippled);
    XSetStipple(d, gc, stip);
    XSetForeground(d, gc, 0xffffff);
    XSetBackground(d, gc, 0x000000);
    XSetTSOrigin(d, gc, 0, 0);
    XFillRectangle(d, pm, gc, 0, 0, 8, 4);
    im = XGetImage(d, pm, 0, 0, 8, 4, AllPlanes, ZPixmap);
    printf("cm.gc.stipple=%d", im != NULL);
    if (im) {
        for (int y = 0; y < 4; y++) {
            unsigned row = 0;
            for (int x = 0; x < 8; x++)
                if (XGetPixel(im, x, y) & 0xffffffUL) row |= 1u << (7 - x);
            printf(",%02x", row);
        }
        XDestroyImage(im);
    }
    putchar('\n');

    XFreePixmap(d, stip);
    XFreePixmap(d, tile);
    XFreeGC(d, gc);
    XFreePixmap(d, pm);
}

static void check_misc_im(Display *d, Window root)
{
    unsigned long n1 = XNextRequest(d);
    XNoOp(d);
    XFlush(d);
    XSync(d, False);
    unsigned long n2 = XNextRequest(d);
    unsigned long lr = XLastKnownRequestProcessed(d);
    printf("cm.req=%d,%d\n", n2 > n1, lr <= n2);

    int after_calls = 0;
    int dummy_after(Display *dd);
    int (*prev)(Display *) = XSetAfterFunction(d, dummy_after);
    (void)prev;
    XSync(d, False);
    XSetAfterFunction(d, NULL);
    printf("cm.after=%d\n", after_calls > 0 ? 1 : 0);

    const char *dn = XDisplayName("literal-name");
    out_str("cm.displayname", dn);
    printf("cm.screens=%d\n", XScreenCount(d) > 0);

    int next = 0;
    char **exts = XListExtensions(d, &next);
    int qok = 0;
    if (exts && next > 0) {
        int op = 0, ev = 0, er = 0;
        qok = XQueryExtension(d, exts[0], &op, &ev, &er) && op >= 0;
    }
    printf("cm.exts=%d,%d,%d\n", exts != NULL, next > 0, qok);
    if (exts) XFreeExtensionList(exts);

    int nh = -1;
    Bool hstate = False;
    XHostAddress *hosts = XListHosts(d, &nh, &hstate);
    printf("cm.hosts=%d,%d\n", hosts != NULL, nh >= 0);
    if (hosts) XFree(hosts);
    XHostAddress host;
    memset(&host, 0, sizeof host);
    host.family = FamilyInternet;
    host.length = 4;
    unsigned char addr[4] = { 127, 0, 0, 1 };
    host.address = (char *)addr;
    int ah = XAddHost(d, &host);
    int nh2 = -1;
    hosts = XListHosts(d, &nh2, &hstate);
    int added = 0;
    if (hosts) XFree(hosts);
    XHostAddress host2;
    memset(&host2, 0, sizeof host2);
    host2.family = FamilyInternet;
    host2.length = 4;
    host2.address = (char *)addr;
    int dh = XRemoveHost(d, &host2);
    int ac = XSetAccessControl(d, 1);
    int en = XEnableAccessControl(d);
    int dis = XDisableAccessControl(d);
    XSync(d, False);
    printf("cm.hostops=%d,%d,%d,%d,%d,%d,%d\n",
           ah, nh2 >= nh, added, dh, ac, en, dis);

    Window w = make_top(d, root, 60, 60, 100, 80);
    XMapWindow(d, w);
    XSync(d, False);
    XSetLocaleModifiers("");
    int sup = XSupportsLocale() != 0;
    XIM im = XOpenIM(d, NULL, NULL, NULL);
    int imok = im != NULL;
    XIC ic = NULL;
    if (im) {
        ic = XCreateIC(im, XNInputStyle, XIMPreeditNothing | XIMStatusNothing,
                       XNClientWindow, w, XNFocusWindow, w, NULL);
    }
    printf("cm.xim=%d,%d,%d\n", sup, imok, ic != NULL);
    if (ic) {
        XSetICFocus(ic);
        XUnsetICFocus(ic);
        XSetICFocus(ic);
        XKeyEvent kev;
        memset(&kev, 0, sizeof kev);
        kev.type = KeyPress;
        kev.display = d;
        kev.window = w;
        kev.root = root;
        kev.subwindow = None;
        kev.time = CurrentTime;
        kev.x = 1; kev.y = 1; kev.x_root = 1; kev.y_root = 1;
        kev.same_screen = True;
        kev.keycode = (unsigned int)XKeysymToKeycode(d, XK_a);
        kev.state = 0;
        char ubuf[16];
        KeySym uks = 0;
        Status ust = 0;
        memset(ubuf, 0, sizeof ubuf);
        int ulen = Xutf8LookupString(ic, &kev, ubuf, (int)sizeof ubuf,
                                     &uks, &ust);
        wchar_t wbuf[16];
        KeySym wks = 0;
        Status wst = 0;
        memset(wbuf, 0, sizeof wbuf);
        int wlen = XwcLookupString(ic, &kev, wbuf, 16, &wks, &wst);
        char mbuf[16];
        KeySym mks = 0;
        Status mst = 0;
        memset(mbuf, 0, sizeof mbuf);
        int mlen = XmbLookupString(ic, &kev, mbuf, (int)sizeof mbuf,
                                   &mks, &mst);
        XEvent fev;
        memset(&fev, 0, sizeof fev);
        fev.xkey = kev;
        int filt = XFilterEvent(&fev, w);
        printf("cm.xim.lookup=%d,%d,%d,%d,%d,%d,%d,%d\n",
               ulen, uks == XK_a, ust == XLookupKeySym || ust == XLookupChars ||
               ust == XLookupBoth, wlen, wks == XK_a, mlen, mks == XK_a,
               filt == False);
        char *mr = XmbResetIC(ic);
        char *ur = Xutf8ResetIC(ic);
        wchar_t *wr = XwcResetIC(ic);
        printf("cm.xim.reset=%d,%d,%d\n", mr != NULL, ur != NULL, wr != NULL);
        if (mr) XFree(mr);
        if (ur) XFree(ur);
        if (wr) XFree(wr);
        XDestroyIC(ic);
    }
    if (im) XCloseIM(im);
    XDestroyWindow(d, w);
}

int dummy_after(Display *dd)
{
    (void)dd;
    return 1;
}

int main(void)
{
    setbuf(stdout, NULL);
    setlocale(LC_ALL, "C");
    int xh = XInitThreads();
    Display *d = XOpenDisplay(NULL);
    if (!d) return 77;
    int s = DefaultScreen(d);
    Window root = RootWindow(d, s);
    check_errors_gc_window(d, root, s);
    check_stacking(d, root);
    check_props_subwindows(d, root);
    check_keyboard(d, root);
    check_pointer_grabs(d, root);
    check_colors_gc(d, root, s);
    check_misc_im(d, root);
    XCloseDisplay(d);
    int xf = XFreeThreads();
    printf("cm.threads=%d,%d\n", xh != 0, xf != 0);
    return 0;
}
