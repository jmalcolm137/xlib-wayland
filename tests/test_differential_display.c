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
    printf("%s.attrs2=%d,%d,%d,%d,%lu,%d,%ld,%d,%d\n", tag, ok,
           a.bit_gravity, a.win_gravity, a.backing_store, a.backing_planes,
           a.save_under, a.do_not_propagate_mask,
           a.colormap != None, a.visual != NULL);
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
    XSetWindowBorderWidth(d, c1, 4);
    XSync(d, False);
    print_geom(d, c1, "c1.border4");

    XMoveWindow(d, c2, 12, 13);
    XResizeWindow(d, c2, 44, 33);
    XSync(d, False);
    print_geom(d, c2, "c2.moved-resized");
    XMoveResizeWindow(d, c2, 14, 15, 46, 35);
    XSync(d, False);
    print_geom(d, c2, "c2.move-resize");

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
    Atom missing_atom = XInternAtom(d, "MW_DIFF_ABSENT_ATOM", True);
    Atom created_atom = XInternAtom(d, "MW_DIFF_CREATED_ATOM", False);
    Atom found_atom = XInternAtom(d, "MW_DIFF_CREATED_ATOM", True);
    printf("atom.only-if-exists=%d,%d,%d\n", missing_atom == None,
           created_atom != None, found_atom == created_atom);
    Atom sel_none = XInternAtom(d, "MW_DIFF_SEL_NONE", False);
    printf("selection.none-owner=%d\n", XGetSelectionOwner(d, sel_none) == None);

    /* Batch atom interning and name lookup. */
    char *batch_names_in[3] = {
        (char *)"MW_DIFF_BATCH_A", (char *)"MW_DIFF_BATCH_B",
        (char *)"MW_DIFF_BATCH_C"
    };
    Atom batch_atoms[3] = { None, None, None };
    Status batch_ok = XInternAtoms(d, batch_names_in, 3, False, batch_atoms);
    char *batch_names_out[3] = { NULL, NULL, NULL };
    Status names_ok = XGetAtomNames(d, batch_atoms, 3, batch_names_out);
    printf("atom.batch=%d,%d,%d,%d,%d", batch_ok, names_ok,
           batch_atoms[0] != None && batch_atoms[1] != None &&
           batch_atoms[2] != None,
           batch_atoms[0] != batch_atoms[1],
           batch_atoms[1] != batch_atoms[2]);
    for (int bi = 0; bi < 3; bi++) {
        printf(",%s", batch_names_out[bi] ? batch_names_out[bi] : "(null)");
        if (batch_names_out[bi]) XFree(batch_names_out[bi]);
    }
    putchar('\n');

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

    /* Property append/prepend and partial reads. */
    Atom a3 = XInternAtom(d, "MW_DIFF_PROP_C", False);
    XChangeProperty(d, top, a3, XA_STRING, 8, PropModeReplace,
                    (const unsigned char *)"mid", 3);
    XChangeProperty(d, top, a3, XA_STRING, 8, PropModeAppend,
                    (const unsigned char *)"end", 3);
    XChangeProperty(d, top, a3, XA_STRING, 8, PropModePrepend,
                    (const unsigned char *)"pre", 3);
    XSync(d, False);
    at = None; af = -1; ni = 0; ba = 0; prop = NULL;
    gr = XGetWindowProperty(d, top, a3, 0, 64, False, AnyPropertyType,
                             &at, &af, &ni, &ba, &prop);
    printf("prop.appended=%d,%d,%lu,%lu,%d,", gr, af, ni, ba, prop != NULL);
    if (prop) { for (unsigned long i = 0; i < ni; i++) putchar(prop[i]); XFree(prop); }
    putchar('\n');
    prop = NULL; at = None; af = -1; ni = 0; ba = 0;
    gr = XGetWindowProperty(d, top, a1, 1, 2, False, AnyPropertyType,
                             &at, &af, &ni, &ba, &prop);
    printf("prop.partial=%d,%d,%lu,%lu,%d,", gr, af, ni, ba, prop != NULL);
    if (prop) { for (unsigned long i = 0; i < ni; i++) putchar(prop[i]); XFree(prop); }
    putchar('\n');
    XDeleteProperty(d, top, a3);
    XSync(d, False);

    /* 32-bit property payload round trip. */
    Atom a32 = XInternAtom(d, "MW_DIFF_PROP_32", False);
    long vals32[3] = { 0x11223344L, 0xfffffffbL, 7L };
    XChangeProperty(d, top, a32, XA_CARDINAL, 32, PropModeReplace,
                    (const unsigned char *)vals32, 3);
    XSync(d, False);
    at = None; af = -1; ni = 0; ba = 0; prop = NULL;
    gr = XGetWindowProperty(d, top, a32, 0, 64, False, XA_CARDINAL,
                            &at, &af, &ni, &ba, &prop);
    printf("prop32.get=%d,%d,%lu,%lu,%d", gr, af, ni, ba, prop != NULL);
    if (prop) {
        const long *lp = (const long *)prop;
        for (unsigned long i = 0; i < ni && i < 3; i++)
            printf(",0x%lx", (unsigned long)lp[i] & 0xffffffffUL);
        XFree(prop);
    }
    putchar('\n');

    /* 16-bit property payload and delete-on-read semantics. */
    Atom a16 = XInternAtom(d, "MW_DIFF_PROP_16", False);
    short vals16[3] = { 0x1234, -2, 7 };
    XChangeProperty(d, top, a16, XA_INTEGER, 16, PropModeReplace,
                    (const unsigned char *)vals16, 3);
    XSync(d, False);
    at = None; af = -1; ni = 0; ba = 0; prop = NULL;
    gr = XGetWindowProperty(d, top, a16, 0, 64, False, XA_INTEGER,
                            &at, &af, &ni, &ba, &prop);
    printf("prop16.get=%d,%d,%lu,%lu,%d", gr, af, ni, ba, prop != NULL);
    if (prop) {
        const short *sp = (const short *)prop;
        for (unsigned long i = 0; i < ni && i < 3; i++)
            printf(",0x%x", (unsigned short)sp[i] & 0xffffu);
        XFree(prop);
    }
    putchar('\n');
    Atom aDel = XInternAtom(d, "MW_DIFF_PROP_DELETE", False);
    XChangeProperty(d, top, aDel, XA_STRING, 8, PropModeReplace,
                    (const unsigned char *)"gone", 4);
    XSync(d, False);
    at = None; af = -1; ni = 0; ba = 0; prop = NULL;
    gr = XGetWindowProperty(d, top, aDel, 0, 64, True, AnyPropertyType,
                            &at, &af, &ni, &ba, &prop);
    printf("prop.delete-read=%d,%d,%lu,%lu,%d,", gr, af, ni, ba, prop != NULL);
    if (prop) { for (unsigned long i = 0; i < ni; i++) putchar(prop[i]); XFree(prop); }
    putchar('\n');
    prop = NULL; at = None; af = -1; ni = 0; ba = 0;
    gr = XGetWindowProperty(d, top, aDel, 0, 64, False, AnyPropertyType,
                            &at, &af, &ni, &ba, &prop);
    printf("prop.delete-after=%d,%d,%lu,%d\n", gr, af, ni, prop != NULL);
    if (prop) XFree(prop);

    /* ICCCM WM properties on an unmanaged override-redirect window. */
    XStoreName(d, top, "diff-title");
    char *wn = NULL;
    if (XFetchName(d, top, &wn)) { out_str("wm.name", wn); if (wn) XFree(wn); }
    else printf("wm.name=(none)\n");
    XTextProperty gname;
    memset(&gname, 0, sizeof gname);
    int gnok = XGetWMName(d, top, &gname);
    printf("wm.getname=%d,%lu,", gnok, (unsigned long)gname.nitems);
    if (gnok && gname.value) {
        for (unsigned long i = 0; i < gname.nitems; i++) putchar(gname.value[i]);
        XFree(gname.value);
    }
    putchar('\n');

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

    XWMHints wh;
    memset(&wh, 0, sizeof wh);
    wh.flags = InputHint | StateHint | WindowGroupHint;
    wh.input = True;
    wh.initial_state = IconicState;
    wh.window_group = top;
    int whset = XSetWMHints(d, top, &wh);
    XSync(d, False);
    XWMHints *gwh = XGetWMHints(d, top);
    printf("wm.hints2=%d,%d,%d,%d,%lu,%d\n", whset != 0, gwh != NULL,
           gwh ? (gwh->flags & InputHint) != 0 : -1,
           gwh ? (gwh->flags & StateHint) != 0 : -1,
           gwh ? (unsigned long)gwh->initial_state : 0UL,
           gwh ? (gwh->window_group == top) : -1);
    if (gwh) XFree(gwh);

    Atom delete_atom = XInternAtom(d, "WM_DELETE_WINDOW", False);
    Atom focus_atom = XInternAtom(d, "WM_TAKE_FOCUS", False);
    Atom wm_protocols[2] = { delete_atom, focus_atom };
    Atom *gprots = NULL;
    int nprot = 0;
    int pset = XSetWMProtocols(d, top, wm_protocols, 2);
    XSync(d, False);
    int pget = XGetWMProtocols(d, top, &gprots, &nprot);
    printf("wm.protocols=%d,%d,%d,%d,%d\n", pset != 0, pget != 0, nprot,
           nprot > 0 && gprots && gprots[0] == delete_atom,
           nprot > 1 && gprots && gprots[1] == focus_atom);
    if (gprots) XFree(gprots);

    XSetIconName(d, top, "diff-icon");
    XSync(d, False);
    char *gicon = NULL;
    int icon_ok = XGetIconName(d, top, &gicon);
    out_str("wm.icon", icon_ok ? gicon : "(none)");
    if (gicon) XFree(gicon);
    XTextProperty gicon_tp;
    memset(&gicon_tp, 0, sizeof gicon_tp);
    int giconok = XGetWMIconName(d, top, &gicon_tp);
    printf("wm.geticonname=%d,%lu,", giconok, (unsigned long)gicon_tp.nitems);
    if (giconok && gicon_tp.value) {
        for (unsigned long i = 0; i < gicon_tp.nitems; i++) putchar(gicon_tp.value[i]);
        XFree(gicon_tp.value);
    }
    putchar('\n');

    XSetTransientForHint(d, c2, top);
    XSync(d, False);
    Window trans = None;
    int tget = XGetTransientForHint(d, c2, &trans);
    printf("wm.transient=%d,%d,%d\n", tget != 0, trans != None, trans == top);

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

    char *mach_list[] = { (char *)"diff-host" };
    XTextProperty mtp;
    memset(&mtp, 0, sizeof mtp);
    if (XStringListToTextProperty(mach_list, 1, &mtp)) {
        XSetWMClientMachine(d, top, &mtp);
        if (mtp.value) XFree(mtp.value);
        memset(&mtp, 0, sizeof mtp);
    }
    XTextProperty gmtp;
    memset(&gmtp, 0, sizeof gmtp);
    int mok = XGetWMClientMachine(d, top, &gmtp);
    printf("wm.clientmachine=%d,%lu,", mok, (unsigned long)gmtp.nitems);
    if (mok && gmtp.value) {
        for (unsigned long i = 0; i < gmtp.nitems; i++) putchar(gmtp.value[i]);
        XFree(gmtp.value);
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
    const char *lookup_specs[] = { "navy", "rgb:12/34/56", "#abc", "bad-colour" };
    for (size_t li = 0; li < sizeof lookup_specs / sizeof lookup_specs[0]; li++) {
        XColor ex, sc;
        memset(&ex, 0, sizeof ex);
        memset(&sc, 0, sizeof sc);
        int lr = XLookupColor(d, DefaultColormap(d, s), lookup_specs[li], &ex, &sc);
        printf("colour.lookup.%zu=%d,%u,%u,%u,%u,%u,%u\n", li, lr,
               ex.red, ex.green, ex.blue, sc.red, sc.green, sc.blue);
    }
    XColor alloc1 = c1c, alloc2 = c2c;
    int ac1 = XAllocColor(d, DefaultColormap(d, s), &alloc1);
    int ac2 = XAllocColor(d, DefaultColormap(d, s), &alloc2);
    printf("colour.alloc=%d,%d,%d\n", ac1, ac2,
           alloc1.pixel != alloc2.pixel);
    XColor queried = alloc1;
    int qok = XQueryColor(d, DefaultColormap(d, s), &queried);
    printf("colour.query=%d,%u,%u,%u,%d\n", qok, queried.red,
           queried.green, queried.blue, queried.flags);

    Pixmap pm = XCreatePixmap(d, top, 40, 30, DefaultDepth(d, s));
    print_geom(d, pm, "pixmap");
    GC gc = XCreateGC(d, pm, 0, NULL);
    XSetForeground(d, gc, alloc1.pixel);
    XSetBackground(d, gc, 0x123456UL);
    XSetLineAttributes(d, gc, 3, LineSolid, CapButt, JoinMiter);
    XSetFunction(d, gc, GXxor);
    XGCValues gcv;
    memset(&gcv, 0, sizeof gcv);
    int gcvok = XGetGCValues(d, gc, GCForeground | GCBackground | GCLineWidth |
                             GCFunction, &gcv);
    printf("gc.values=%d,%lu,%lu,%d,%d\n", gcvok, gcv.foreground,
           gcv.background, gcv.line_width, gcv.function);
    XFillRectangle(d, pm, gc, 0, 0, 40, 30);
    XSetFunction(d, gc, GXcopy);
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

    /* Error text and XErrorDB lookup. */
    const int err_codes[] = { 0, 1, 2, 3, 17, 18, 100, -1 };
    for (size_t ei = 0; ei < sizeof err_codes / sizeof err_codes[0]; ei++) {
        char eb[128];
        memset(eb, 0, sizeof eb);
        int er = XGetErrorText(d, err_codes[ei], eb, sizeof eb);
        char label[64];
        snprintf(label, sizeof label, "errtext.%d", err_codes[ei]);
        printf("%s.ret=%d\n", label, er);
        out_str(label, eb);
    }
    char db[128];
    memset(db, 0, sizeof db);
    XGetErrorDatabaseText(d, "XProtoError", "0", "DEF", db, sizeof db);
    out_str("errdb.xproto.0", db);
    memset(db, 0, sizeof db);
    XGetErrorDatabaseText(d, "XProtoError", "3", "DEF", db, sizeof db);
    out_str("errdb.xproto.3", db);
    memset(db, 0, sizeof db);
    XGetErrorDatabaseText(d, "XProtoError", "18", "DEF", db, sizeof db);
    out_str("errdb.xproto.18", db);
    memset(db, 0, sizeof db);
    XGetErrorDatabaseText(d, "XRequest", "1", "DEF", db, sizeof db);
    out_str("errdb.xrequest.1", db);
    memset(db, 0, sizeof db);
    XGetErrorDatabaseText(d, "XlibMessage", "XError", "DEF", db, sizeof db);
    out_str("errdb.xlibmessage.xerror", db);
    memset(db, 0, sizeof db);
    XGetErrorDatabaseText(d, "NoSuch", "x", "DEF", db, sizeof db);
    out_str("errdb.nosuch", db);

    /* UTF-8 text list/property round trip. */
    char *utf8_list[2] = { (char *)"hello \xc3\xa9", (char *)"world" };
    XTextProperty utp;
    memset(&utp, 0, sizeof utp);
    Status uok = Xutf8TextListToTextProperty(d, utf8_list, 2,
                                             XUTF8StringStyle, &utp);
    const char *uenc = utp.encoding != None ? XGetAtomName(d, utp.encoding) : NULL;
    printf("utf8.tp=%d,%d,%d,%lu,%s\n", uok, utp.format != 0, utp.encoding != None,
           (unsigned long)utp.nitems, uenc ? uenc : "(null)");
    if (uenc) XFree((char *)uenc);
    char **uback = NULL;
    int nuback = 0;
    Status ub = uok ? Xutf8TextPropertyToTextList(d, &utp, &uback, &nuback) : -1;
    printf("utf8.back=%d,%d", ub, nuback);
    for (int i = 0; i < nuback; i++) {
        printf(",%s", uback[i] ? uback[i] : "(null)");
    }
    putchar('\n');
    if (uback) XFreeStringList(uback);
    if (utp.value) XFree(utp.value);

    /* Combined XSetWMProperties write and legacy readbacks. */
    char *wn_s[] = { (char *)"PropsTitle" };
    char *wi_s[] = { (char *)"PropsIcon" };
    XTextProperty wn_tp, wi_tp;
    memset(&wn_tp, 0, sizeof wn_tp);
    memset(&wi_tp, 0, sizeof wi_tp);
    XStringListToTextProperty(wn_s, 1, &wn_tp);
    XStringListToTextProperty(wi_s, 1, &wi_tp);
    XClassHint pch = { (char *)"propres", (char *)"PropClass" };
    XSizeHints psh;
    memset(&psh, 0, sizeof psh);
    psh.flags = PPosition | PSize;
    psh.x = 21; psh.y = 22; psh.width = 300; psh.height = 200;
    XWMHints pwh;
    memset(&pwh, 0, sizeof pwh);
    pwh.flags = InputHint | WindowGroupHint;
    pwh.input = False;
    pwh.window_group = top;
    char *pargv[] = { (char *)"prog", (char *)"-x", (char *)"y" };
    XSetWMProperties(d, top, &wn_tp, &wi_tp, pargv, 3, &psh, &pwh, &pch);
    XSync(d, False);
    if (wn_tp.value) XFree(wn_tp.value);
    if (wi_tp.value) XFree(wi_tp.value);
    XTextProperty gwn, gwi;
    memset(&gwn, 0, sizeof gwn);
    memset(&gwi, 0, sizeof gwi);
    int gwnok = XGetWMName(d, top, &gwn);
    int gwiok = XGetWMIconName(d, top, &gwi);
    printf("wm.props.names=%d,%d,%lu,", gwnok, gwiok, (unsigned long)gwn.nitems);
    if (gwnok && gwn.value)
        for (unsigned long i = 0; i < gwn.nitems; i++) putchar(gwn.value[i]);
    printf(",%.*s\n", (int)gwi.nitems, gwi.value ? (char *)gwi.value : "");
    if (gwn.value) XFree(gwn.value);
    if (gwi.value) XFree(gwi.value);
    char **pback = NULL; int pnback = 0;
    int pcok = XGetCommand(d, top, &pback, &pnback);
    printf("wm.props.command=%d,%d", pcok, pnback);
    for (int i = 0; i < pnback; i++) printf(",%s", pback[i] ? pback[i] : "(null)");
    putchar('\n');
    if (pback) XFreeStringList(pback);
    XClassHint pchg = { NULL, NULL };
    int pchok = XGetClassHint(d, top, &pchg);
    printf("wm.props.class=%d,%s,%s\n", pchok,
           pchg.res_name ? pchg.res_name : "(null)",
           pchg.res_class ? pchg.res_class : "(null)");
    if (pchg.res_name) XFree(pchg.res_name);
    if (pchg.res_class) XFree(pchg.res_class);
    XSizeHints pshg; memset(&pshg, 0, sizeof pshg);
    long psupplied = 0;
    int pshok = XGetWMNormalHints(d, top, &pshg, &psupplied);
    printf("wm.props.hints=%d,%ld,%d,%d,%d\n", pshok, psupplied,
           pshg.x, pshg.y, pshg.width);
    XWMHints *pwhg = XGetWMHints(d, top);
    printf("wm.props.wmhints=%d,%d,%d,%d\n", pwhg != NULL,
           pwhg ? (pwhg->flags & InputHint) != 0 : -1,
           pwhg ? pwhg->input != 0 : -1,
           pwhg ? pwhg->window_group == top : -1);
    if (pwhg) XFree(pwhg);

    /* Reparenting updates both window trees and translation. */
    XReparentWindow(d, c3, c2, 2, 3);
    XSync(d, False);
    print_geom(d, c3, "c3.reparented");
    query_children(d, c2, "children.c2-reparent");
    query_children(d, top, "children.top-reparent");

    /* Synthetic ClientMessage delivery to the window creator. */
    Atom cm_atom = XInternAtom(d, "MW_DIFF_CLIENT_MESSAGE", False);
    XEvent sent;
    memset(&sent, 0, sizeof sent);
    sent.xclient.type = ClientMessage;
    sent.xclient.display = d;
    sent.xclient.window = top;
    sent.xclient.message_type = cm_atom;
    sent.xclient.format = 32;
    sent.xclient.data.l[0] = 0x1234;
    sent.xclient.data.l[1] = 42;
    int send_ok = XSendEvent(d, top, False, NoEventMask, &sent);
    XSync(d, False);
    int got_cm = 0;
    long cm_l0 = -1, cm_l1 = -1;
    for (int tries = 0; tries < 100; tries++) {
        while (XPending(d)) {
            XEvent ev;
            XNextEvent(d, &ev);
            if (ev.type == ClientMessage && ev.xclient.message_type == cm_atom) {
                got_cm = 1;
                cm_l0 = ev.xclient.data.l[0];
                cm_l1 = ev.xclient.data.l[1];
            }
        }
        if (got_cm) break;
        XSync(d, False);
    }
    printf("event.clientmessage=%d,%d,%ld,%ld\n", send_ok, got_cm,
           cm_l0, cm_l1);

    /* Error codes for bad window operations. */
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
    XSetErrorHandler(NULL);

    XDestroyWindow(d, c3);
    XDestroyWindow(d, c2);
    XDestroyWindow(d, c1);
    XDestroyWindow(d, top);
    XSync(d, False);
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
