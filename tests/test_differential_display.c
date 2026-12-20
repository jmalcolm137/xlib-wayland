/* test_differential_display.c — display-backed behavioural comparison target.
 *
 * Compiled once against the system Xorg libX11 (run against a real X server)
 * and once against this tree's libX11 (run against the headless compositor).
 * Both runs must emit byte-identical output. */
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/Xatom.h>
#include <X11/Xresource.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void out_str(const char *name, const char *s)
{
    printf("%s=", name);
    if (!s) { printf("(null)\n"); return; }
    for (const unsigned char *p = (const unsigned char *)s; *p; p++) {
        unsigned char c = *p;
        if (c >= 32 && c < 127 && c != '\\') putchar(c);
        else printf("\\x%02x", c);
    }
    putchar('\n');
}

static int last_error;
static int error_handler(Display *d, XErrorEvent *ev)
{
    (void)d;
    last_error = ev->error_code;
    return 0;
}

static void print_win_attrs(Display *d, Window w, const char *tag)
{
    XWindowAttributes a;
    memset(&a, 0, sizeof a);
    int ok = XGetWindowAttributes(d, w, &a) != 0;
    printf("%s.attrs=%d,%d,%d,%d,%d,%d,%d,%d,%d,%ld\n", tag, ok,
           a.x, a.y, a.width, a.height, a.border_width,
           a.map_state, a.override_redirect, a.class,
           a.your_event_mask);
}

static void print_geom(Display *d, Window w, const char *tag)
{
    Window root = 0;
    int x = 0, y = 0;
    unsigned int width = 0, height = 0, bw = 0, depth = 0;
    int ok = XGetGeometry(d, w, &root, &x, &y, &width, &height, &bw, &depth) != 0;
    printf("%s.geom=%d,%d,%d,%u,%u,%u,%u\n", tag, ok, x, y, width, height, bw, depth);
}

static void query_children(Display *d, Window w, const char *tag)
{
    Window root = 0, parent = 0;
    Window *kids = NULL;
    unsigned int n = 0;
    int ok = XQueryTree(d, w, &root, &parent, &kids, &n) != 0;
    printf("%s.tree=%d,%u", tag, ok, n);
    for (unsigned int i = 0; i < n; i++) {
        Window k = kids[i];
        Window c1 = 0, c2 = 0, c3 = 0;
        int x = 0, y = 0;
        unsigned int width = 0, height = 0, bw = 0, depth = 0;
        XGetGeometry(d, k, &c1, &x, &y, &width, &height, &bw, &depth);
        (void)c2; (void)c3;
        printf(",%d,%d,%u,%u", x, y, width, height);
    }
    putchar('\n');
    if (kids) XFree(kids);
}

static void check_display(Display *d)
{
    int s = XDefaultScreen(d);
    Window root = RootWindow(d, s);
    printf("display.defaults=%d,%d,%d,%d\n", d != NULL, s,
           XDefaultDepth(d, s), XDisplayWidth(d, s) > 0);

    XSetWindowAttributes swa;
    memset(&swa, 0, sizeof swa);
    swa.override_redirect = True;
    swa.background_pixel = BlackPixel(d, s);
    swa.event_mask = StructureNotifyMask | ExposureMask;
    Window top = XCreateWindow(d, root, 10, 10, 160, 120, 0,
                               CopyFromParent, InputOutput, CopyFromParent,
                               CWOverrideRedirect | CWBackPixel | CWEventMask,
                               &swa);
    XSelectInput(d, top, StructureNotifyMask | ExposureMask);
    XMapWindow(d, top);
    XSync(d, False);
    print_win_attrs(d, top, "top");
    print_geom(d, top, "top");

    Window c1 = XCreateSimpleWindow(d, top, 1, 2, 30, 20, 1, 0, 0);
    Window c2 = XCreateSimpleWindow(d, top, 3, 4, 40, 25, 2, 0, 0);
    Window c3 = XCreateSimpleWindow(d, top, 5, 6, 50, 30, 3, 0, 0);
    XMapSubwindows(d, top);
    XSync(d, False);
    query_children(d, top, "children.initial");

    XMoveResizeWindow(d, c1, 7, 8, 33, 22);
    XSync(d, False);
    print_geom(d, c1, "c1");
    print_win_attrs(d, c1, "c1");

    XConfigureWindow(d, c1, CWX | CWY | CWWidth | CWHeight | CWBorderWidth,
                     &(XWindowChanges){ .x = 9, .y = 10, .width = 35, .height = 24, .border_width = 1 });
    XSync(d, False);
    print_geom(d, c1, "c1.configured");

    /* Stacking among controlled children. */
    XWindowChanges wc;
    memset(&wc, 0, sizeof wc);
    wc.stack_mode = Above;
    XConfigureWindow(d, c1, CWStackMode, &wc);
    XSync(d, False);
    query_children(d, top, "children.c1-above");
    wc.stack_mode = Below;
    XConfigureWindow(d, c1, CWStackMode, &wc);
    XSync(d, False);
    query_children(d, top, "children.c1-below");
    wc.sibling = c2;
    wc.stack_mode = Below;
    XConfigureWindow(d, c1, CWSibling | CWStackMode, &wc);
    XSync(d, False);
    query_children(d, top, "children.c1-below-c2");

    /* Translate coordinates between parent and child. */
    int tx = -1, ty = -1;
    Window child = None;
    int tr = XTranslateCoordinates(d, top, c3, 2, 3, &tx, &ty, &child);
    printf("translate.top-c3=%d,%d,%d,%d\n", tr, tx, ty, child != None);
    tr = XTranslateCoordinates(d, c1, top, 1, 1, &tx, &ty, &child);
    printf("translate.c1-top=%d,%d,%d,%d\n", tr, tx, ty, child == None);

    /* Atoms and properties. */
    Atom a1 = XInternAtom(d, "MW_DIFF_PROP_A", False);
    Atom a2 = XInternAtom(d, "MW_DIFF_PROP_B", False);
    Atom a1b = XInternAtom(d, "MW_DIFF_PROP_A", False);
    const char *n1 = XGetAtomName(d, a1);
    out_str("atom.a1-name", n1);
    if (n1) XFree((char *)n1);
    printf("atom.identity=%d,%d,%d\n", a1 != None, a1 == a1b, a1 != a2);

    const unsigned char data1[] = "value-one";
    XChangeProperty(d, top, a1, XA_STRING, 8, PropModeReplace, data1, 9);
    XChangeProperty(d, top, a2, XA_STRING, 8, PropModeReplace,
                    (const unsigned char *)"value-two", 9);
    XSync(d, False);
    Atom at = None; int af = -1; unsigned long ni = 0, ba = 0;
    unsigned char *prop = NULL;
    int gr = XGetWindowProperty(d, top, a1, 0, 64, False, AnyPropertyType,
                                &at, &af, &ni, &ba, &prop);
    const char *atn = XGetAtomName(d, at);
    printf("prop.get=%d,%s,%d,%lu,%lu,%d\n", gr, atn ? atn : "(null)",
           af, ni, ba, prop != NULL);
    if (atn) XFree((char *)atn);
    if (prop) {
        printf("prop.data=");
        for (unsigned long i = 0; i < ni; i++) putchar(prop[i]);
        putchar('\n');
        XFree(prop);
    }
    int nprops = 0;
    Atom *props = XListProperties(d, top, &nprops);
    printf("prop.list=%d", nprops);
    if (props && nprops > 0) {
        /* sort names so server hash order does not matter */
        char *names[16]; int nn = 0;
        for (int i = 0; i < nprops && nn < 16; i++) {
            char *nm = XGetAtomName(d, props[i]);
            names[nn++] = nm ? nm : strdup("(null)");
        }
        for (int i = 0; i < nn; i++)
            for (int j = i + 1; j < nn; j++)
                if (strcmp(names[i], names[j]) > 0) {
                    char *t = names[i]; names[i] = names[j]; names[j] = t;
                }
        for (int i = 0; i < nn; i++) { printf(",%s", names[i]); free(names[i]); }
    }
    putchar('\n');
    if (props) XFree(props);
    XDeleteProperty(d, top, a2);
    XSync(d, False);
    XGetWindowProperty(d, top, a2, 0, 1, False, AnyPropertyType,
                       &at, &af, &ni, &ba, &prop);
    printf("prop.deleted=%d,%lu,%d\n", af, ni, prop != NULL);
    if (prop) XFree(prop);

    /* ICCCM WM properties on an unmanaged override-redirect window. */
    XStoreName(d, top, "diff-title");
    char *wn = NULL;
    if (XFetchName(d, top, &wn)) { out_str("wm.name", wn); if (wn) XFree(wn); }
    else printf("wm.name=(none)\n");

    XClassHint ch;
    ch.res_name = (char *)"diffres";
    ch.res_class = (char *)"DiffClass";
    XSetClassHint(d, top, &ch);
    XClassHint gch = { NULL, NULL };
    int chok = XGetClassHint(d, top, &gch);
    printf("wm.class=%d,%s,%s\n", chok, gch.res_name ? gch.res_name : "(null)",
           gch.res_class ? gch.res_class : "(null)");
    if (gch.res_name) XFree(gch.res_name);
    if (gch.res_class) XFree(gch.res_class);

    XSizeHints sh;
    memset(&sh, 0, sizeof sh);
    sh.flags = PPosition | PSize | PMinSize | PMaxSize;
    sh.x = 11; sh.y = 12; sh.width = 100; sh.height = 80;
    sh.min_width = 50; sh.min_height = 40; sh.max_width = 200; sh.max_height = 160;
    XSetWMNormalHints(d, top, &sh);
    XSizeHints gsh;
    memset(&gsh, 0, sizeof gsh);
    long supplied = 0;
    int shok = XGetWMNormalHints(d, top, &gsh, &supplied);
    printf("wm.hints=%d,%ld,%d,%d,%d,%d,%d,%d,%d,%d\n", shok, supplied,
           (gsh.flags & PPosition) != 0, (gsh.flags & PSize) != 0,
           (gsh.flags & PMinSize) != 0, (gsh.flags & PMaxSize) != 0,
           gsh.x, gsh.y, gsh.width, gsh.height);

    char *argv[] = { (char *)"diff", (char *)"-flag", (char *)"arg" };
    XTextProperty tp;
    memset(&tp, 0, sizeof tp);
    char **strs = argv;
    if (XStringListToTextProperty(strs, 3, &tp)) {
        XSetCommand(d, top, argv, 3);
        if (tp.value) XFree(tp.value);
    }
    char **gargv = NULL; int gargc = 0;
    int cok = XGetCommand(d, top, &gargv, &gargc);
    printf("wm.command=%d,%d", cok, gargc);
    if (gargv) {
        for (int i = 0; i < gargc; i++) printf(",%s", gargv[i] ? gargv[i] : "(null)");
        XFreeStringList(gargv);
    }
    putchar('\n');

    /* XContext */
    XContext ctx1 = XUniqueContext();
    XContext ctx2 = XUniqueContext();
    int v1 = 7, v2 = 8;
    XPointer got = NULL;
    int sr1 = XSaveContext(d, top, ctx1, (XPointer)&v1);
    int sr2 = XSaveContext(d, top, ctx2, (XPointer)&v2);
    int fr1 = XFindContext(d, top, ctx1, &got);
    printf("context.save=%d,%d find=%d,%d del=%d,%d\n", sr1, sr2, fr1,
           got == (XPointer)&v1, XDeleteContext(d, top, ctx1),
           XDeleteContext(d, top, ctx1));
    int fr2 = XFindContext(d, top, ctx2, &got);
    printf("context.other=%d,%d,%d,%d\n", fr2, got == (XPointer)&v2,
           ctx1 != ctx2, XDeleteContext(d, top, ctx2));

    /* Colours and drawing. */
    XColor c1c, c2c, c3c;
    int pc1 = XParseColor(d, DefaultColormap(d, s), "red", &c1c);
    int pc2 = XParseColor(d, DefaultColormap(d, s), "#12ab34", &c2c);
    int pc3 = XParseColor(d, DefaultColormap(d, s), "bad-colour", &c3c);
    printf("colour.parse=%d,%d,%d,%lu,%d,%d\n", pc1, pc2, pc3,
           (unsigned long)c2c.red, c1c.green, c1c.blue);
    printf("colour.rgb=%u,%u,%u,%d,%u,%u,%u\n",
           c1c.red, c1c.green, c1c.blue, c1c.flags,
           c2c.red, c2c.green, c2c.blue);
    XColor alloc1 = c1c, alloc2 = c2c;
    int ac1 = XAllocColor(d, DefaultColormap(d, s), &alloc1);
    int ac2 = XAllocColor(d, DefaultColormap(d, s), &alloc2);
    printf("colour.alloc=%d,%d,%d\n", ac1, ac2,
           alloc1.pixel != alloc2.pixel);

    Pixmap pm = XCreatePixmap(d, top, 40, 30, DefaultDepth(d, s));
    GC gc = XCreateGC(d, pm, 0, NULL);
    XSetForeground(d, gc, alloc1.pixel);
    XFillRectangle(d, pm, gc, 0, 0, 40, 30);
    XSetForeground(d, gc, alloc2.pixel);
    XFillRectangle(d, pm, gc, 5, 6, 10, 8);
    XSync(d, False);
    XImage *img = XGetImage(d, pm, 0, 0, 40, 30, AllPlanes, ZPixmap);
    printf("draw.image=%d\n", img != NULL);
    if (img) {
        printf("draw.pixels=%d,%d,%d\n",
               XGetPixel(img, 0, 0) == alloc1.pixel,
               XGetPixel(img, 10, 10) == alloc2.pixel,
               XGetPixel(img, 39, 29) == alloc1.pixel);
        XDestroyImage(img);
    }
    XFreeGC(d, gc);
    XFreePixmap(d, pm);

    /* Error codes for bad window and resource operations. */
    XSetErrorHandler(error_handler);
    last_error = 0;
    XWindowAttributes ba_attr;
    int bad_attrs = XGetWindowAttributes(d, 0x0badc0de, &ba_attr);
    XSync(d, False);
    printf("error.getString=%d,%d\n", bad_attrs, last_error);
    last_error = 0;
    XDeleteProperty(d, 0x0badc0de, a1);
    XSync(d, False);
    printf("error.deleteProp=%d\n", last_error);
    last_error = 0;
    XConfigureWindow(d, c1, CWSibling | CWStackMode,
                     &(XWindowChanges){ .sibling = 0x0badc0de, .stack_mode = Above });
    XSync(d, False);
    printf("error.configureSibling=%d\n", last_error);
    last_error = 0;
    char *bad_atom = XGetAtomName(d, 0);
    XSync(d, False);
    printf("error.badAtom=%d,%d\n", bad_atom != NULL, last_error);
    if (bad_atom) XFree(bad_atom);
    last_error = 0;
    XFreePixmap(d, 0x0badbeef);
    XSync(d, False);
    printf("error.freePixmap=%d\n", last_error);
    last_error = 0;
    XCopyArea(d, 0x0badbeef, top, DefaultGC(d, s), 0, 0, 1, 1, 0, 0);
    XSync(d, False);
    printf("error.copyArea=%d\n", last_error);
    last_error = 0;
    XFreeCursor(d, 0x0badbeef);
    XSync(d, False);
    printf("error.freeCursor=%d\n", last_error);
    last_error = 0;
    (void)XCreateWindow(d, top, 0, 0, 10, 10, 2, 0, InputOnly, CopyFromParent, 0, NULL);
    XSync(d, False);
    printf("error.inputOnlyBorder=%d\n", last_error);
    last_error = 0;
    (void)XCreateSimpleWindow(d, top, 0, 0, 0, 10, 0, 0, 0);
    XSync(d, False);
    printf("error.zeroWidth=%d\n", last_error);
    XSetErrorHandler(NULL);

    /* Property type mismatch still allocates a NUL-terminated buffer. */
    at = None; af = -1; ni = 0; ba = 0; prop = NULL;
    gr = XGetWindowProperty(d, top, a1, 0, 64, False, XA_CARDINAL,
                            &at, &af, &ni, &ba, &prop);
    printf("prop.typemismatch=%d,%d,%lu,%lu,%d\n",
           gr, af, ni, ba, prop != NULL);
    if (prop) XFree(prop);

    /* GC defaults and XGetGCValues rules. */
    GC dgc = XCreateGC(d, top, 0, NULL);
    XGCValues gcv;
    memset(&gcv, 0, sizeof gcv);
    int gok = XGetGCValues(d, dgc, GCForeground | GCBackground | GCSubwindowMode |
                           GCGraphicsExposures | GCClipXOrigin | GCClipYOrigin, &gcv);
    printf("gc.defaults=%d,%lu,%lu,%d,%d,%d,%d\n", gok,
           gcv.foreground, gcv.background, gcv.subwindow_mode,
           gcv.graphics_exposures, gcv.clip_x_origin, gcv.clip_y_origin);
    printf("gc.reject=%d,%d\n",
           XGetGCValues(d, dgc, GCClipMask, &gcv),
           XGetGCValues(d, dgc, GCDashList, &gcv));
    XSetClipOrigin(d, dgc, 7, 9);
    XSetSubwindowMode(d, dgc, IncludeInferiors);
    memset(&gcv, 0, sizeof gcv);
    gok = XGetGCValues(d, dgc, GCClipXOrigin | GCClipYOrigin | GCSubwindowMode, &gcv);
    printf("gc.updated=%d,%d,%d,%d\n", gok,
           gcv.clip_x_origin, gcv.clip_y_origin, gcv.subwindow_mode);
    XFreeGC(d, dgc);

    /* WinGravity child repositioning on parent resize. */
    XSetWindowAttributes grav_a;
    memset(&grav_a, 0, sizeof grav_a);
    grav_a.win_gravity = SouthEastGravity;
    XChangeWindowAttributes(d, c2, CWWinGravity, &grav_a);
    XMoveResizeWindow(d, c2, 10, 20, 40, 25);
    XSync(d, False);
    XResizeWindow(d, top, 180, 150);
    XSync(d, False);
    print_geom(d, c2, "c2.gravity");

    /* CirculateSubwindows emits CirculateNotify and restacks. */
    XSelectInput(d, top, StructureNotifyMask | SubstructureNotifyMask);
    XSelectInput(d, c1, StructureNotifyMask);
    XMoveResizeWindow(d, c1, 10, 10, 50, 50);
    XMoveResizeWindow(d, c2, 20, 20, 50, 50);
    XSync(d, True);
    XCirculateSubwindows(d, top, RaiseLowest);
    XSync(d, False);
    XEvent ev;
    int got_circ = XCheckTypedWindowEvent(d, top, CirculateNotify, &ev);
    printf("circ.notify=%d,%d\n", got_circ, got_circ ? ev.xcirculate.place : -1);

    /* Reparenting a mapped child emits UnmapNotify, ReparentNotify, MapNotify. */
    XSync(d, True);
    XReparentWindow(d, c1, c2, 5, 6);
    XSync(d, False);
    printf("reparent.events=");
    int rne = 0;
    while (XPending(d) > 0) {
        XNextEvent(d, &ev);
        if (ev.type != UnmapNotify && ev.type != ReparentNotify &&
            ev.type != MapNotify && ev.type != ConfigureNotify)
            continue;
        if (rne++) putchar(',');
        if (ev.type == UnmapNotify) printf("Unmap(%d)", ev.xunmap.event == c1);
        else if (ev.type == ReparentNotify) printf("Reparent(%d,%d,%d)", ev.xreparent.event == c1, ev.xreparent.x, ev.xreparent.y);
        else if (ev.type == MapNotify) printf("Map(%d)", ev.xmap.event == c1);
        else printf("Configure");
    }
    putchar('\n');

    /* Input focus PointerRoot + revert_to roundtrip. */
    XSetInputFocus(d, PointerRoot, RevertToNone, CurrentTime);
    Window foc = 0;
    int rev = -1;
    XGetInputFocus(d, &foc, &rev);
    printf("focus.pr=%d,%d\n", foc == PointerRoot, rev);

    /* InputOnly & resize/configure/reparent/GetImage validation errors. */
    Window io = XCreateWindow(d, top, 0, 0, 20, 20, 0, 0, InputOnly,
                              CopyFromParent, 0, NULL);
    XSetErrorHandler(error_handler);
    last_error = 0;
    XSetWindowAttributes io_bad;
    memset(&io_bad, 0, sizeof io_bad);
    io_bad.background_pixel = 0;
    XChangeWindowAttributes(d, io, CWBackPixel, &io_bad);
    XSync(d, False);
    printf("error.ioBackPixel=%d\n", last_error);
    last_error = 0;
    XClearArea(d, io, 0, 0, 10, 10, False);
    XSync(d, False);
    printf("error.ioClear=%d\n", last_error);
    last_error = 0;
    XResizeWindow(d, top, 0, 10);
    XSync(d, False);
    printf("error.resizeZero=%d\n", last_error);
    last_error = 0;
    XConfigureWindow(d, top, CWWidth, &(XWindowChanges){ .width = 0 });
    XSync(d, False);
    printf("error.configZero=%d\n", last_error);
    last_error = 0;
    XReparentWindow(d, c3, io, 0, 0);
    XSync(d, False);
    printf("error.reparentIntoIO=%d\n", last_error);
    Pixmap oob_pm = XCreatePixmap(d, top, 16, 16, DefaultDepth(d, s));
    last_error = 0;
    XImage *oob = XGetImage(d, oob_pm, 10, 10, 10, 10, AllPlanes, ZPixmap);
    XSync(d, False);
    printf("error.getImageOOB=%d,%d\n", oob != NULL, last_error);
    if (oob) XDestroyImage(oob);
    last_error = 0;
    XImage *neg = XGetImage(d, oob_pm, -1, 0, 8, 8, AllPlanes, ZPixmap);
    XSync(d, False);
    printf("error.getImageNeg=%d,%d\n", neg != NULL, last_error);
    if (neg) XDestroyImage(neg);
    XSetErrorHandler(NULL);

    /* LineDoubleDash paints even dashes in fg and odd dashes in bg. */
    GC ddgc = XCreateGC(d, oob_pm, 0, NULL);
    XSetForeground(d, ddgc, 0x000000);
    XFillRectangle(d, oob_pm, ddgc, 0, 0, 16, 16);
    char dashes[2] = { 4, 4 };
    XSetDashes(d, ddgc, 0, dashes, 2);
    XSetLineAttributes(d, ddgc, 1, LineDoubleDash, CapButt, JoinMiter);
    XSetForeground(d, ddgc, 0xFF0000);
    XSetBackground(d, ddgc, 0x0000FF);
    XDrawLine(d, oob_pm, ddgc, 0, 5, 16, 5);
    XSync(d, False);
    XImage *ddimg = XGetImage(d, oob_pm, 0, 0, 16, 16, AllPlanes, ZPixmap);
    if (ddimg) {
        printf("draw.doubledash=0x%06lx,0x%06lx,0x%06lx\n",
               XGetPixel(ddimg, 1, 5) & 0xFFFFFFUL,
               XGetPixel(ddimg, 5, 5) & 0xFFFFFFUL,
               XGetPixel(ddimg, 9, 5) & 0xFFFFFFUL);
        XDestroyImage(ddimg);
    }
    XFreeGC(d, ddgc);
    XFreePixmap(d, oob_pm);
    XDestroyWindow(d, io);

    /* DestroyNotify order: child StructureNotify before parent SubstructureNotify. */
    XSelectInput(d, c3, StructureNotifyMask);
    XSync(d, True);
    XDestroyWindow(d, c1);
    XDestroyWindow(d, c2);
    XDestroyWindow(d, top);
    XSync(d, False);
    printf("destroy.order=");
    int dn = 0;
    while (XPending(d) > 0) {
        XNextEvent(d, &ev);
        if (ev.type != DestroyNotify) continue;
        if (ev.xdestroywindow.window != c3 && ev.xdestroywindow.window != top)
            continue;
        if (dn++) putchar(',');
        printf("%s(%s)",
               ev.xdestroywindow.window == c3 ? "c3" : "top",
               ev.xdestroywindow.event == c3 ? "c3" : "top");
    }
    putchar('\n');
}

int main(void)
{
    Display *d = XOpenDisplay(NULL);
    if (!d) {
        printf("no-display\n");
        return 77;
    }
    check_display(d);
    XCloseDisplay(d);
    return 0;
}
