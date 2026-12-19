/* test_conformance_core.c — X11 behavioral conformance tests for Region,
 * XContext, Xrm, Cut Buffers, Display/Screen accessors, Geometry, ICCCM
 * properties, and Color parsing. */
#include "mw_safe.h"
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/Xatom.h>
#include <X11/Xresource.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "harness.h"

/* XrmOptionDescRec.value carries the legacy integer/pointer union word. */
static XPointer xrm_word_pointer(uintptr_t v)
{
    __unsafe {
        return __unsafe_forge_single(XPointer, (void *)v);
    }
}
/* XTextProperty.value is an untagged public byte buffer viewed as a C string
 * by these checks; restore its terminated string view at this ABI point. */
static const char *__null_terminated tp_cstr(const unsigned char *p)
{
    __unsafe { return __unsafe_forge_null_terminated(const char *, p); }
}

static int bytes_eq(const char *__null_terminated s,
                    const char *__null_terminated lit, size_t n)
{
    const char *__bidi_indexable sv = __null_terminated_to_indexable(s);
    const char *__bidi_indexable lv = __null_terminated_to_indexable(lit);
    for (size_t i = 0; i < n; i++)
        if (sv[i] != lv[i])
            return 0;
    return 1;
}

static int ubytes_eq(const unsigned char *data,
                     const char *__null_terminated lit, size_t n)
{
    const unsigned char *__bidi_indexable dv = mw_xlib_text_bytes(data, n);
    const char *__bidi_indexable lv = __null_terminated_to_indexable(lit);
    for (size_t i = 0; i < n; i++)
        if (dv[i] != (unsigned char)lv[i])
            return 0;
    return 1;
}

/* ------------------------------------------------------------------ Region */

static void check_regions(Display *d, Window w)
{
/* Empty region & basic predicates */
    Region r1 = XCreateRegion();
    Region r2 = XCreateRegion();
    Region out = XCreateRegion();
    CHECK(r1 && r2 && out);
    CHECK(XEmptyRegion(r1));
    CHECK(XEqualRegion(r1, r2));

    XRectangle a = { 10, 10, 20, 20 };
    XRectangle b = { 20, 10, 20, 20 };
    XUnionRectWithRegion(&a, r1, r1);
    XUnionRectWithRegion(&b, r2, r2);
    CHECK(!XEmptyRegion(r1));
    CHECK(!XEqualRegion(r1, r2));

    /* Point & rect containment */
    CHECK(XPointInRegion(r1, 10, 10));
    CHECK(XPointInRegion(r1, 29, 29));
    CHECK(!XPointInRegion(r1, 30, 10));
    CHECK(!XPointInRegion(r1, 9, 10));
    CHECK(XRectInRegion(r1, 12, 12, 5, 5) == RectangleIn);
    CHECK(XRectInRegion(r1, 50, 50, 5, 5) == RectangleOut);
    CHECK(XRectInRegion(r1, 25, 15, 10, 10) == RectanglePart);

    /* Union, Intersect, Subtract, Xor */
    XUnionRegion(r1, r2, out);
    XRectangle clip;
    XClipBox(out, &clip);
    CHECK(clip.x == 10 && clip.y == 10 && clip.width == 30 && clip.height == 20);

    XIntersectRegion(r1, r2, out);
    XClipBox(out, &clip);
    CHECK(clip.x == 20 && clip.y == 10 && clip.width == 10 && clip.height == 20);

    XSubtractRegion(r1, r2, out);
    XClipBox(out, &clip);
    CHECK(clip.x == 10 && clip.y == 10 && clip.width == 10 && clip.height == 20);

    XXorRegion(r1, r2, out);
    CHECK(XPointInRegion(out, 15, 15));
    CHECK(!XPointInRegion(out, 25, 15));
    CHECK(XPointInRegion(out, 35, 15));

    /* Offset & Shrink */
    XOffsetRegion(r1, 5, -3);
    XClipBox(r1, &clip);
    CHECK(clip.x == 15 && clip.y == 7 && clip.width == 20 && clip.height == 20);

    XShrinkRegion(r1, 2, 3);
    XClipBox(r1, &clip);
    CHECK(clip.x == 17 && clip.y == 10 && clip.width == 16 && clip.height == 14);

    /* Shrink past empty */
    XShrinkRegion(r1, 20, 20);
    CHECK(XEmptyRegion(r1));

    /* XPolygonRegion: concave L-shape (EvenOddRule & WindingRule) */
    XPoint lshape[] = {
        { 0, 0 }, { 20, 0 }, { 20, 10 }, { 10, 10 }, { 10, 20 }, { 0, 20 }
    };
    Region poly_eo = XPolygonRegion(lshape, 6, EvenOddRule);
    Region poly_wr = XPolygonRegion(lshape, 6, WindingRule);
    CHECK(poly_eo && poly_wr);
    CHECK(XPointInRegion(poly_eo, 5, 5));
    CHECK(XPointInRegion(poly_eo, 15, 5));
    CHECK(XPointInRegion(poly_eo, 5, 15));
    CHECK(!XPointInRegion(poly_eo, 15, 15));
    CHECK(XEqualRegion(poly_eo, poly_wr));

    /* Self-intersecting bowtie polygon: edges (0,0)-(20,20)-(20,0)-(0,20)-(0,0)
     * enclose the left and right triangles, not top/bottom. */
    XPoint bowtie[] = { { 0, 0 }, { 20, 20 }, { 20, 0 }, { 0, 20 } };
    Region poly_bt = XPolygonRegion(bowtie, 4, EvenOddRule);
    CHECK(poly_bt && !XEmptyRegion(poly_bt));
    CHECK(XPointInRegion(poly_bt, 2, 10));
    CHECK(XPointInRegion(poly_bt, 18, 10));
    CHECK(!XPointInRegion(poly_bt, 10, 2));
    CHECK(!XPointInRegion(poly_bt, 10, 18));

    /* WindingRule vs EvenOddRule on nested square */
    XPoint nested[] = {
        { 0, 0 }, { 40, 0 }, { 40, 40 }, { 0, 40 }, { 0, 0 },
        { 10, 10 }, { 30, 10 }, { 30, 30 }, { 10, 30 }, { 10, 10 }
    };
    Region n_eo = XPolygonRegion(nested, 10, EvenOddRule);
    Region n_wr = XPolygonRegion(nested, 10, WindingRule);
    CHECK(n_eo && n_wr);
    CHECK(!XPointInRegion(n_eo, 20, 20)); /* hole in EvenOdd */
    CHECK(XPointInRegion(n_wr, 20, 20));  /* filled in same-direction Winding */

    /* XSetRegion on a GC */
    GC gc = XCreateGC(d, w, 0, NULL);
    CHECK(gc != NULL);
    CHECK(XSetRegion(d, gc, poly_eo) != 0);
    XFreeGC(d, gc);

    XDestroyRegion(poly_eo);
    XDestroyRegion(poly_wr);
    XDestroyRegion(poly_bt);
    XDestroyRegion(n_eo);
    XDestroyRegion(n_wr);
    XDestroyRegion(r1);
    XDestroyRegion(r2);
    XDestroyRegion(out);
 }

/* ---------------------------------------------------------------- XContext */

static void check_contexts(Display *d, Window w)
{
    XContext ctx1 = XUniqueContext();
    XContext ctx2 = XUniqueContext();
    CHECK(ctx1 != ctx2);

    int a = 42, b = 99, c = 123;
    XPointer __single val = (XPointer)&a;
    CHECK(XFindContext(d, w, ctx1, &val) == XCNOENT);
    CHECK(XDeleteContext(d, w, ctx1) == XCNOENT);
    CHECK(XSaveContext(d, w, ctx1, (XPointer)&a) == 0);
    CHECK(XSaveContext(d, w, ctx2, (XPointer)&b) == 0);
    CHECK(XFindContext(d, w, ctx1, &val) == 0 && val == (XPointer)&a);
    CHECK(XFindContext(d, w, ctx2, &val) == 0 && val == (XPointer)&b);

    /* Overwrite existing context entry */
    CHECK(XSaveContext(d, w, ctx1, (XPointer)&c) == 0);
    CHECK(XFindContext(d, w, ctx1, &val) == 0 && val == (XPointer)&c);

    /* Delete one context leaves the other intact */
    CHECK(XDeleteContext(d, w, ctx1) == 0);
    CHECK(XFindContext(d, w, ctx1, &val) == XCNOENT);
    CHECK(XFindContext(d, w, ctx2, &val) == 0 && val == (XPointer)&b);
    CHECK(XDeleteContext(d, w, ctx2) == 0);
    CHECK(XFindContext(d, w, ctx2, &val) == XCNOENT);
}

/* --------------------------------------------------------------------- Xrm */

static int xrm_val_is(const XrmValue *v, const char *__null_terminated lit)
{
    if (!v->addr) return 0;
    return strcmp(mw_xlib_cstr(v->addr), lit) == 0;
}

static int enum_count;
static Bool enum_cb(XrmDatabase *db, XrmBindingList bindings,
                    XrmQuarkList quarks, XrmRepresentation *type,
                    XrmValue *value, XPointer closure)
{

    (void)db; (void)bindings; (void)quarks; (void)type; (void)value; (void)closure;
    enum_count++;
    return False;
 }

static void check_xrm(void)
{
    XrmInitialize();

    /* Quarks */
    XrmQuark q1 = XrmPermStringToQuark("mw_perm_quark");
    XrmQuark q2 = XrmStringToQuark("mw_perm_quark");
    CHECK(q1 != NULLQUARK && q1 == q2);
    char *__single _Nullable qstr = XrmQuarkToString(q1);
    CHECK(qstr != NULL);
    if (qstr)
        CHECK(strcmp(mw_xlib_cstr(qstr), "mw_perm_quark") == 0);
    XrmQuark u1 = XrmUniqueQuark();
    XrmQuark u2 = XrmUniqueQuark();
    CHECK(u1 != NULLQUARK && u2 != NULLQUARK && u1 != u2);

    /* Binding/Quark list parsing */
    XrmBinding binds[16];
    XrmQuark quarks[16];
    XrmStringToBindingQuarkList("app.form*button.label", binds, quarks);
    CHECK(binds[0] == XrmBindTightly && binds[1] == XrmBindTightly &&
          binds[2] == XrmBindLoosely && binds[3] == XrmBindTightly);
    CHECK(quarks[0] == XrmStringToQuark("app") &&
          quarks[3] == XrmStringToQuark("label") &&
          quarks[4] == NULLQUARK);

    /* Database creation, Put variants, and precedence */
    XrmDatabase db = XrmGetStringDatabase(
        "App*background: gray\n"
        "App.main.background: white\n"
        "App.?.background: blue\n"
        "! comment line\n"
        "App.multi: line1\\\nline2\n");
    CHECK(db != NULL);
    CHECK(XrmLocaleOfDatabase(db) != NULL);
    if (!db) return;

    XrmPutStringResource(&db, "App.main.foreground", "black");
    XrmPutLineResource(&db, "App.main.font: fixed");
    XrmValue putv = { 5, mw_abi_str("bold") };
    XrmPutResource(&db, "App.main.weight", "String", &putv);

    char *__single _Nullable rtype = NULL;
    XrmValue val;
    CHECK(XrmGetResource(db, "App.main.background", "App.Main.Background",
                         &rtype, &val) && xrm_val_is(&val, "white"));
    CHECK(XrmGetResource(db, "App.other.background", "App.Other.Background",
                         &rtype, &val) && xrm_val_is(&val, "blue"));
    CHECK(XrmGetResource(db, "App.a.b.background", "App.A.B.Background",
                         &rtype, &val) && xrm_val_is(&val, "gray"));
    CHECK(XrmGetResource(db, "App.main.foreground", "App.Main.Foreground",
                         &rtype, &val) && xrm_val_is(&val, "black"));
    CHECK(XrmGetResource(db, "App.main.font", "App.Main.Font",
                         &rtype, &val) && xrm_val_is(&val, "fixed"));
    CHECK(XrmGetResource(db, "App.main.weight", "App.Main.Weight",
                         &rtype, &val) && xrm_val_is(&val, "bold"));

    /* XrmQGetSearchList + XrmQGetSearchResource */
    XrmName names[] = { XrmStringToName("App"), XrmStringToName("main"), NULLQUARK };
    XrmClass classes[] = { XrmStringToClass("App"), XrmStringToClass("Main"), NULLQUARK };
    XrmHashTable slist[16];
    CHECK(XrmQGetSearchList(db, names, classes, slist, 16));
    XrmRepresentation qrep = NULLQUARK;
    CHECK(XrmQGetSearchResource(slist, XrmStringToName("background"),
                                XrmStringToClass("Background"), &qrep, &val));
    CHECK(xrm_val_is(&val, "white"));

    /* Enumerate */
    enum_count = 0;
    XrmName enames[] = { NULLQUARK };
    XrmClass eclasses[] = { NULLQUARK };
    XrmEnumerateDatabase(db, enames, eclasses, XrmEnumAllLevels, enum_cb, NULL);
    CHECK(enum_count >= 6);

    /* File save / load / combine / merge */
    char path[256];
    snprintf(path, sizeof path, "%s/mw-xrm-XXXXXX", mw_tmpdir());
    int fd = mkstemp(path);
    CHECK(fd >= 0);
    if (fd >= 0) {
        close(fd);
        char *__null_terminated path_s = strdup(path);
        XrmPutFileDatabase(db, mw_abi_str(path_s));
        XrmDatabase loaded = XrmGetFileDatabase(path_s);
        CHECK(loaded != NULL);
        if (loaded)
            CHECK(XrmGetResource(loaded, "App.main.foreground", "App.Main.Foreground",
                                 &rtype, &val) && xrm_val_is(&val, "black"));
        XrmDatabase target = XrmGetStringDatabase("App.main.foreground: red\n");
        if (target) {
            CHECK(XrmCombineFileDatabase(path_s, &target, False)); /* do not override */
            CHECK(XrmGetResource(target, "App.main.foreground", "App.Main.Foreground",
                                 &rtype, &val) && xrm_val_is(&val, "red"));
            XrmMergeDatabases(loaded, &target); /* loaded is consumed; overrides red */
            CHECK(XrmGetResource(target, "App.main.foreground", "App.Main.Foreground",
                                 &rtype, &val) && xrm_val_is(&val, "black"));
            XrmDestroyDatabase(target);
        }
        free(path_s);
        unlink(path);
    }

    /* XrmParseCommand covering all option kinds */
    XrmOptionDescRec opts[] = {
        { mw_abi_str("-bg"),  mw_abi_str("*background"), XrmoptionSepArg,    NULL },
        { mw_abi_str("-fg"),  mw_abi_str("*foreground"), XrmoptionStickyArg, NULL },
        { mw_abi_str("-rv"),  mw_abi_str("*reverse"),    XrmoptionNoArg,     mw_abi_str("true") },
        { mw_abi_str("-xrm"), NULL,                    XrmoptionResArg,    NULL },
        { mw_abi_str("-skip1"), NULL,                  XrmoptionSkipArg,   NULL },
        { mw_abi_str("-skipn"), NULL,                  XrmoptionSkipNArgs, xrm_word_pointer(2) },
        { mw_abi_str("-isarg"), mw_abi_str("*flag"),     XrmoptionIsArg,     NULL },
        { mw_abi_str("--"),   NULL,                    XrmoptionSkipLine,  NULL },
    };
    char *__null_terminated argv[17] = {
        mw_abi_cstr("prog"), mw_abi_cstr("-bg"), mw_abi_cstr("navy"), mw_abi_cstr("-fgyellow"),
        mw_abi_cstr("-rv"), mw_abi_cstr("-xrm"), mw_abi_cstr("prog.title: hi"),
        mw_abi_cstr("-skip1"), mw_abi_cstr("ignored"), mw_abi_cstr("-skipn"), mw_abi_cstr("a"),
        mw_abi_cstr("b"), mw_abi_cstr("-isarg"), mw_abi_cstr("positional"),
        mw_abi_cstr("--"), mw_abi_cstr("-bg"), mw_abi_cstr("afterdash")
    };
    int argc = (int)(sizeof argv / sizeof argv[0]);
    XrmDatabase cmd = NULL;
    XrmParseCommand(&cmd, opts, (int)(sizeof opts / sizeof(XrmOptionDescRec)),
                    mw_abi_cstr("prog"), &argc, argv);
    CHECK(cmd != NULL);
    if (!cmd) return;
    CHECK(XrmGetResource(cmd, "prog.background", "Prog.Background", &rtype, &val) &&
          xrm_val_is(&val, "navy"));
    CHECK(XrmGetResource(cmd, "prog.foreground", "Prog.Foreground", &rtype, &val) &&
          xrm_val_is(&val, "yellow"));
    CHECK(XrmGetResource(cmd, "prog.reverse", "Prog.Reverse", &rtype, &val) &&
          xrm_val_is(&val, "true"));
    CHECK(XrmGetResource(cmd, "prog.title", "Prog.Title", &rtype, &val) &&
          xrm_val_is(&val, "hi"));
    CHECK(XrmGetResource(cmd, "prog.flag", "Prog.Flag", &rtype, &val) &&
          xrm_val_is(&val, "-isarg"));
    CHECK(argc >= 2); /* "prog", "positional", and skipped args remain */

    XrmDestroyDatabase(cmd);
    XrmDestroyDatabase(db);
}

/* ----------------------------------------------------- Compat & Accessors */

static void check_compat_and_accessors(Display *d)
{
    int s = XDefaultScreen(d);
    CHECK(XScreenCount(d) >= 1);
    CHECK(XDisplayString(d) != NULL);
    CHECK(XServerVendor(d) != NULL);
    CHECK(XProtocolVersion(d) == 11);
    CHECK(XProtocolRevision(d) == 0);
    CHECK(XBitmapUnit(d) == 32 && XBitmapPad(d) == 32);
    CHECK(XBitmapBitOrder(d) == LSBFirst || XBitmapBitOrder(d) == MSBFirst);
    CHECK(XImageByteOrder(d) == LSBFirst || XImageByteOrder(d) == MSBFirst);
    CHECK(XAllPlanes() == ~0UL);
    CHECK(XDefaultDepth(d, s) == 24);
    CHECK(XDefaultVisual(d, s) != NULL);
    CHECK(XDefaultColormap(d, s) != None);
    CHECK(XDefaultGC(d, s) != NULL);
    CHECK(XDefaultRootWindow(d) != None);
    CHECK(XDisplayWidth(d, s) > 0 && XDisplayHeight(d, s) > 0);
    CHECK(XDisplayWidthMM(d, s) > 0 && XDisplayHeightMM(d, s) > 0);
    Screen *__single scr = ((Screen *__single)(XScreenOfDisplay(d, s)));
    CHECK(scr != NULL);
    CHECK(XRootWindowOfScreen(scr) == XDefaultRootWindow(d));
    CHECK(XWidthOfScreen(scr) == XDisplayWidth(d, s));
    CHECK(XHeightOfScreen(scr) == XDisplayHeight(d, s));
    CHECK(XWhitePixelOfScreen(scr) == XWhitePixel(d, s));
    CHECK(XBlackPixelOfScreen(scr) == XBlackPixel(d, s));

    /* Cut buffers + rotation */
    CHECK(XStoreBuffer(d, "buf0", 4, 0) != 0);
    CHECK(XStoreBuffer(d, "buf1", 4, 1) != 0);
    int n = 0;
    char *__single _Nullable got = XFetchBuffer(d, &n, 0);
    CHECK(got && n == 4 && bytes_eq(mw_xlib_cstr(got), "buf0", 4));
    XFree(got);

    CHECK(XRotateBuffers(d, 1) != 0);
    got = XFetchBuffer(d, &n, 1);
    CHECK(got && n == 4 && bytes_eq(mw_xlib_cstr(got), "buf0", 4));
    XFree(got);

    CHECK(XStoreBytes(d, "hello", 5) != 0);
    got = XFetchBytes(d, &n);
    CHECK(got && n == 5 && bytes_eq(mw_xlib_cstr(got), "hello", 5));
    XFree(got);

    /* Screen saver & keyboard/pointer controls */
    CHECK(XSetScreenSaver(d, 300, 60, PreferBlanking, AllowExposures) != 0);
    int to = -1, iv = -1, pb = -1, ae = -1;
    CHECK(XGetScreenSaver(d, &to, &iv, &pb, &ae) != 0);
    CHECK(XForceScreenSaver(d, ScreenSaverReset) != 0);
    CHECK(XActivateScreenSaver(d) != 0);
    CHECK(XResetScreenSaver(d) != 0);

    CHECK(XChangePointerControl(d, True, True, 2, 1, 4) != 0);
    int an = 0, ad = 0, th = 0;
    CHECK(XGetPointerControl(d, &an, &ad, &th) != 0);
    unsigned char pmap[8];
    int nbtn = XGetPointerMapping(d, pmap, 8);
    CHECK(nbtn >= 3);
    CHECK(XSetPointerMapping(d, pmap, nbtn) == MappingSuccess);

    XKeyboardState ks;
    CHECK(XGetKeyboardControl(d, &ks) != 0);
    CHECK(XBell(d, 0) != 0);
}

/* --------------------------------------------------------- Geometry & Color */

static void check_geometry_and_color(Display *d)
{
int x = 0, y = 0;
    unsigned int w = 0, h = 0;
    int m = XParseGeometry("640x480+10-20", &x, &y, &w, &h);
    CHECK((m & (WidthValue | HeightValue | XValue | YValue | YNegative)) ==
          (WidthValue | HeightValue | XValue | YValue | YNegative));
    CHECK(w == 640 && h == 480 && x == 10 && y == -20);

    m = XParseGeometry("-30+40", &x, &y, &w, &h);
    CHECK((m & (XValue | YValue | XNegative)) == (XValue | YValue | XNegative));
    CHECK(x == -30 && y == 40);

    XSizeHints hints;
    memset(&hints, 0, sizeof hints);
    hints.flags = PResizeInc | PBaseSize;
    hints.width_inc = 8; hints.height_inc = 16;
    hints.base_width = 4; hints.base_height = 4;
    int gx = 0, gy = 0, gw = 0, gh = 0, grav = 0;
    m = XWMGeometry(d, XDefaultScreen(d), "80x24+5+6", "40x12+0+0", 2,
                    &hints, &gx, &gy, &gw, &gh, &grav);
    CHECK((m & (WidthValue | HeightValue | XValue | YValue)) != 0);
    CHECK(gw == 80 * 8 + 4 && gh == 24 * 16 + 4 && gx == 5 && gy == 6);

    /* Colors: all X11 formats + TrueColor XAllocColorCells failure */
    Colormap cmap = XDefaultColormap(d, XDefaultScreen(d));
    XColor c, exact;
    /* X11 #RGB left-justifies each nibble: #f0a -> 0xf000, 0x0000, 0xa000 */
    CHECK(XParseColor(d, cmap, "#f0a", &c) &&
          c.red == 0xf000 && c.green == 0x0000 && c.blue == 0xa000);
    CHECK(XParseColor(d, cmap, "#123456", &c) &&
          (c.red >> 8) == 0x12 && (c.green >> 8) == 0x34 && (c.blue >> 8) == 0x56);
    CHECK(XParseColor(d, cmap, "rgb:ff/80/00", &c) &&
          (c.red >> 8) == 0xff && (c.green >> 8) == 0x80 && (c.blue >> 8) == 0x00);
    CHECK(XLookupColor(d, cmap, "cornflowerblue", &exact, &c));
    CHECK((exact.red >> 8) == 100 && (exact.green >> 8) == 149 && (exact.blue >> 8) == 237);
    CHECK(XAllocNamedColor(d, cmap, "tomato", &c, &exact));
    CHECK((c.red >> 8) == 255 && (c.green >> 8) == 99 && (c.blue >> 8) == 71);
    CHECK(!XParseColor(d, cmap, "not_a_real_color_xyz", &c));

    XColor q[2];
    q[0].pixel = c.pixel;
    q[1].pixel = 0x00112233UL;
    CHECK(XQueryColors(d, cmap, q, 2) != 0);
    CHECK((q[1].red >> 8) == 0x11 && (q[1].green >> 8) == 0x22 && (q[1].blue >> 8) == 0x33);

    unsigned long planes[1], pixels[1];
    CHECK(XAllocColorCells(d, cmap, False, planes, 0, pixels, 1) == 0);
 }

/* ----------------------------------------------------------- ICCCM & Props */

static void check_icccm_and_props(Display *d, Window w)
{
    /* Property append / prepend / offset / delete */
    Atom p = XInternAtom(d, "MW_CONF_PROP", False);
    const unsigned char d1[] = "mid";
    const unsigned char d0[] = "pre-";
    const unsigned char d2[] = "-post";
    XChangeProperty(d, w, p, XA_STRING, 8, PropModeReplace, d1, 3);
    XChangeProperty(d, w, p, XA_STRING, 8, PropModePrepend, d0, 4);
    XChangeProperty(d, w, p, XA_STRING, 8, PropModeAppend,  d2, 5);

    Atom type = None; int fmt = 0;
    unsigned long n = 0, after = 0;
    unsigned char *__single _Nullable data = NULL;
    CHECK(XGetWindowProperty(d, w, p, 0, 100, True, XA_STRING,
                             &type, &fmt, &n, &after, &data) == Success);
    CHECK(type == XA_STRING && fmt == 8 && n == 12 && after == 0 &&
          data && ubytes_eq(data, "pre-mid-post", 12));
    XFree(data);

    /* Delete=True must have removed it */
    data = NULL;
    CHECK(XGetWindowProperty(d, w, p, 0, 100, False, AnyPropertyType,
                             &type, &fmt, &n, &after, &data) == Success);
    CHECK(type == None && n == 0);
    XFree(data);

    /* ICCCM hints round-trips */
    XSizeHints *__single sh = ((XSizeHints *__single)(XAllocSizeHints()));
    if (!sh) return;
    sh->flags = PMinSize | PMaxSize | PResizeInc | PBaseSize | PWinGravity;
    sh->min_width = 100; sh->min_height = 80;
    sh->max_width = 800; sh->max_height = 600;
    sh->width_inc = 4; sh->height_inc = 8;
    sh->base_width = 10; sh->base_height = 12;
    sh->win_gravity = NorthWestGravity;
    XSetWMNormalHints(d, w, sh);
    XSizeHints got_sh;
    memset(&got_sh, 0, sizeof got_sh);
    long supplied = 0;
    CHECK(XGetWMNormalHints(d, w, &got_sh, &supplied) != 0);
    CHECK(got_sh.min_width == 100 && got_sh.max_height == 600 &&
          got_sh.width_inc == 4 && got_sh.win_gravity == NorthWestGravity);
    XFree(sh);

    XWMHints *__single wh = ((XWMHints *__single)(XAllocWMHints()));
    if (!wh) return;
    wh->flags = InputHint | StateHint;
    wh->input = True;
    wh->initial_state = NormalState;
    XSetWMHints(d, w, wh);
    XWMHints *__single _Nullable got_wh = XGetWMHints(d, w);
    CHECK(got_wh && got_wh->input == True && got_wh->initial_state == NormalState);
    XFree(got_wh);
    XFree(wh);

    XClassHint *__single ch = ((XClassHint *__single)(XAllocClassHint()));
    if (!ch) return;
    ch->res_name = mw_abi_str("myprog");
    ch->res_class = mw_abi_str("MyProg");
    XSetClassHint(d, w, ch);
    XClassHint got_ch;
    memset(&got_ch, 0, sizeof got_ch);
    CHECK(XGetClassHint(d, w, &got_ch) != 0);
    CHECK(got_ch.res_name && got_ch.res_class &&
          strcmp(mw_xlib_cstr(got_ch.res_name), "myprog") == 0 &&
          strcmp(mw_xlib_cstr(got_ch.res_class), "MyProg") == 0);
    XFree(got_ch.res_name);
    XFree(got_ch.res_class);
    free(ch);

    char *__null_terminated _Nullable cmd[3];
    cmd[0] = mw_abi_cstr("myprog");
    cmd[1] = mw_abi_cstr("--flag");
    cmd[2] = mw_abi_cstr("arg1");
    XSetCommand(d, w, cmd, 3);
    char **__single _Nullable got_argv = NULL; int got_argc = 0;
    CHECK(XGetCommand(d, w, &got_argv, &got_argc) != 0);
    CHECK(got_argc == 3 && got_argv);
    if (got_argv && got_argc == 3) {
        char *__single *__bidi_indexable gv =
            mw_xlib_strlist_view(got_argv, (size_t)got_argc);
        char *a0 = gv[0];
        char *a2 = gv[2];
        CHECK(a0 && a2 &&
              strcmp(mw_xlib_cstr(a0), "myprog") == 0 &&
              strcmp(mw_xlib_cstr(a2), "arg1") == 0);
        XFreeStringList(mw_xlib_strlist(got_argv));
    } else CHECK(0);

    XTextProperty tp;
    memset(&tp, 0, sizeof tp);
    char *__null_terminated _Nullable names[1];
    names[0] = mw_abi_cstr("Window Title");
    CHECK(XStringListToTextProperty(names, 1, &tp) != 0);
    XSetWMName(d, w, &tp);
    XSetWMIconName(d, w, &tp);
    XSetWMClientMachine(d, w, &tp);
    XTextProperty got_tp;
    memset(&got_tp, 0, sizeof got_tp);
    CHECK(XGetWMName(d, w, &got_tp) && got_tp.value &&
          strcmp(tp_cstr(got_tp.value),
                 "Window Title") == 0);
    XFree(got_tp.value);
    memset(&got_tp, 0, sizeof got_tp);
    CHECK(XGetWMIconName(d, w, &got_tp) && got_tp.value &&
          strcmp(tp_cstr(got_tp.value),
                 "Window Title") == 0);
    XFree(got_tp.value);
    memset(&got_tp, 0, sizeof got_tp);
    CHECK(XGetWMClientMachine(d, w, &got_tp) && got_tp.value &&
          strcmp(tp_cstr(got_tp.value),
                 "Window Title") == 0);
    XFree(got_tp.value);
    XFree(tp.value);

    Window owner = XCreateSimpleWindow(d, XDefaultRootWindow(d), 0, 0, 10, 10, 0, 0, 0);
    XSetTransientForHint(d, w, owner);
    Window got_owner = None;
    CHECK(XGetTransientForHint(d, w, &got_owner) && got_owner == owner);
    XDestroyWindow(d, owner);

    Atom protos[2] = {
        XInternAtom(d, "WM_DELETE_WINDOW", False),
        XInternAtom(d, "WM_TAKE_FOCUS", False)
    };
    CHECK(XSetWMProtocols(d, w, protos, 2) != 0);
    Atom *__single _Nullable got_p = NULL; int np = 0;
    CHECK(XGetWMProtocols(d, w, &got_p, &np) && got_p && np == 2 &&
          (Atom)mw_xlib_long_view(got_p, (size_t)np)[0] == protos[0] &&
          (Atom)mw_xlib_long_view(got_p, (size_t)np)[1] == protos[1]);
    XFree(got_p);
}

int main(void)
{

    check_xrm();

    Display *__single d = ((Display *__single)(XOpenDisplay(NULL)));
    if (!d) return mw_no_display();
    Window w = XCreateSimpleWindow(d, XDefaultRootWindow(d), 0, 0, 100, 100, 0, 0, 0);

    check_regions(d, w);
    check_contexts(d, w);
    check_compat_and_accessors(d);
    check_geometry_and_color(d);
    check_icccm_and_props(d, w);

    XDestroyWindow(d, w);
    XCloseDisplay(d);
    return mw_test_done();
 }
