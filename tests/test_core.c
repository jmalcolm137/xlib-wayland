/* test_core.c — unit tests for the parts that don't need a compositor. */
#include "mw_safe.h"
#include "mw_event.h"
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/Xatom.h>
#include <X11/Xresource.h>
#include <X11/keysym.h>
#include <X11/extensions/shape.h>
#include <wchar.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <unistd.h>

#include <X11/XKBlib.h>
#include "harness.h"
/* XKB/font/modifier arrays are exposed as raw public Xlib pointers without
 * bounds annotations; restore typed views after the checked size/count. */
static XCharStruct *__bidi_indexable
xchar_array(XCharStruct *p, size_t n)
{
    (void)n;
    __unsafe { return __unsafe_forge_bidi_indexable(XCharStruct *, p, n); }
}
static KeyCode *__bidi_indexable
modifier_keys(XModifierKeymap *mm)
{
    size_t n = (size_t)mm->max_keypermod * 8;
    (void)n;
    __unsafe {
        return __unsafe_forge_bidi_indexable(KeyCode *, mm->modifiermap, n);
    }
}


extern unsigned int KeySymToUcs4(KeySym keysym);
extern int (XDestroyImage)(XImage *);
extern unsigned long (XGetPixel)(XImage *, int, int);
extern int (XPutPixel)(XImage *, int, int, unsigned long);
extern XImage *_Nullable (XSubImage)(XImage *, int, int, unsigned int, unsigned int);
extern int (XAddPixel)(XImage *, long);

/* ------------------------------------------------------ Xrm and keysyms */

static void write_file(const char *path, const char *text)
{

    FILE *__single f = ((FILE *__single)(fopen(path, "w")));
    if (f) { fputs(text, f); fclose(f); }
 }

static int bytes_eq(const unsigned char *data, const char *__null_terminated lit,
                    size_t n)
{
    const unsigned char *__bidi_indexable dv = mw_xlib_text_bytes(data, n);
    const char *__bidi_indexable lv = __null_terminated_to_indexable(lit);
    for (size_t i = 0; i < n; i++)
        if (dv[i] != (unsigned char)lv[i])
            return 0;
    return 1;
}

static void check_xrm(void)
{
    /* XrmQGetSearchList asks for a bigger array when its own is too small
     * (Xt grows it and retries), and the list then answers lookups. */
    XrmDatabase db = XrmGetStringDatabase("*Form.background: blue\n"
                                          "app.form.foreground: green\n");
    XrmQuark names[3] = { XrmStringToQuark("app"), XrmStringToQuark("form"), NULLQUARK };
    XrmQuark classes[3] = { XrmStringToQuark("App"), XrmStringToQuark("Form"), NULLQUARK };
    XrmHashTable small[2], big[16];
    CHECK(!XrmQGetSearchList(db, names, classes, small, 2));
    CHECK(XrmQGetSearchList(db, names, classes, big, 16));
    XrmRepresentation type;
    XrmValue v;
    CHECK(XrmQGetSearchResource(big, XrmStringToQuark("background"),
                                XrmStringToQuark("Background"), &type, &v) &&
          v.addr && strcmp(mw_xlib_cstr(v.addr), "blue") == 0);
    CHECK(XrmQGetSearchResource(big, XrmStringToQuark("foreground"),
                                XrmStringToQuark("Foreground"), &type, &v) &&
          v.addr && strcmp(mw_xlib_cstr(v.addr), "green") == 0);
    CHECK(!XrmQGetSearchResource(big, XrmStringToQuark("font"),
                                 XrmStringToQuark("Font"), &type, &v));
    /* Many queries must not accumulate anything (LeakSanitizer checks). */
    for (int i = 0; i < 1000; i++)
        XrmQGetSearchList(db, names, classes, big, 16);
    XrmDestroyDatabase(db);

    /* #include "file", relative to the including file's directory. */
    const char *__null_terminated _Nullable raw_tmp = getenv("TMPDIR");
    const char *__null_terminated tmp = "/tmp";
    if (raw_tmp && *raw_tmp) tmp = raw_tmp;
    char dir[256];
    snprintf(dir, sizeof dir, "%s/mw-xrm-XXXXXX", tmp);
    if (mkdtemp(dir)) {
        char a[300], b[300];
        snprintf(a, sizeof a, "%s/main", dir);
        snprintf(b, sizeof b, "%s/base", dir);
        write_file(b, "XTerm*scrollBar: true\n");
        write_file(a, "#include \"base\"\nXTerm*saveLines: 500\n");
        char *__null_terminated aterm = mw_xlib_cstr(a);
        char *__null_terminated _Nullable apath = mw_strdup(aterm);
        db = apath ? XrmGetFileDatabase(apath) : NULL;
        free(apath);
        char *__single _Nullable t = NULL;
        CHECK(db && XrmGetResource(db, "xterm.vt100.scrollBar",
                                   "XTerm.VT100.ScrollBar", &t, &v) &&
              strcmp(mw_xlib_cstr(v.addr), "true") == 0);
        CHECK(db && XrmGetResource(db, "xterm.saveLines", "XTerm.SaveLines",
                                   &t, &v) && strcmp(mw_xlib_cstr(v.addr), "500") == 0);
        if (db) XrmDestroyDatabase(db);
        unlink(a); unlink(b); rmdir(dir);
    }

    /* Unicode and hex keysym names. */
    CHECK(XStringToKeysym("U20AC") == 0x10020ac);
    CHECK(XStringToKeysym("U00E9") == XK_eacute);
    CHECK(XStringToKeysym("0x1008ff13") == 0x1008ff13);
    CHECK(XStringToKeysym("Uxyz") == NoSymbol);
    CHECK(XStringToKeysym("U0007") == NoSymbol);       /* control: none */
    CHECK(XStringToKeysym("U0041") == XK_A);
    char *__single _Nullable ksraw = XKeysymToString(0x10020ac);
    const char *__null_terminated _Nullable ks = NULL;
    if (ksraw) ks = mw_xlib_cstr(ksraw);
    CHECK(ks && strcmp(ks, "U20AC") == 0);
    CHECK(ksraw && XKeysymToString(0x10020ac) == ksraw); /* the same, stable */
}

/* ------------------------------------------------ display-dependent checks */

static Bool any_event(Display *d, XEvent *e, XPointer a)
{
 (void)d; (void)e; (void)a; return True;
 }

static void drain(Display *d)
{
    XEvent ev;
    XSync(d, False);
    while (XCheckIfEvent(d, &ev, any_event, NULL)) {}
}

static unsigned long pix(XImage *im, int x, int y)
{
 return XGetPixel(im, x, y) & 0xffffff;
 }

static void check_properties(Display *d, Window win)
{

    Atom at; int af; unsigned long ni, ba; unsigned char *__single data = ((unsigned char *__single)(NULL));
    Atom p = XInternAtom(d, "MW_TEST_PROP", False);

    /* WM_COMMAND holds the strings, not the argv pointer array. */
    char *__null_terminated _Nullable argv[3];
    argv[0] = mw_abi_cstr("prog");
    argv[1] = mw_abi_cstr("-x");
    argv[2] = mw_abi_cstr("a b");
    XSetCommand(d, win, argv, 3);
    XGetWindowProperty(d, win, XA_WM_COMMAND, 0, 100, False, XA_STRING,
                       &at, &af, &ni, &ba, &data);
    CHECK(ni == 12 && data && bytes_eq(data, "prog\0-x\0a b\0", 12));
    XFree(data); data = NULL;
    char **__single _Nullable rargv = NULL; int rargc = 0;
    CHECK(XGetCommand(d, win, &rargv, &rargc) && rargc == 3);
    if (rargc == 3 && rargv) {
        char *__single *__bidi_indexable rv =
            mw_xlib_strlist_view(rargv, (size_t)rargc);
        char *a0 = rv[0];
        char *a2 = rv[2];
        CHECK(a0 && a2 &&
              strcmp(mw_xlib_cstr(a0), "prog") == 0 &&
              strcmp(mw_xlib_cstr(a2), "a b") == 0);
    }
    if (rargv) XFreeStringList(mw_xlib_strlist(rargv));

    /* A long WM_CLASS name used to overflow a 1 KiB stack buffer. */
    char longname[3000];
    for (size_t i = 0; i < sizeof longname - 1; i++)
        longname[i] = 'n';
    longname[sizeof longname - 1] = 0;
    XClassHint ch, rch;
    memset(&ch, 0, sizeof ch);
    memset(&rch, 0, sizeof rch);
    ch.res_name = longname;
    ch.res_class = mw_abi_str("Cls");
    XSetClassHint(d, win, &ch);
    CHECK(XGetClassHint(d, win, &rch));
    CHECK(rch.res_name &&
          strlen(mw_xlib_cstr(rch.res_name)) == sizeof longname - 1);
    CHECK(rch.res_class &&
          strcmp(mw_xlib_cstr(rch.res_class), "Cls") == 0);
    XFree(rch.res_name); XFree(rch.res_class);
    /* Only one string, without its NUL: the class is empty. */
    XChangeProperty(d, win, XA_WM_CLASS, XA_STRING, 8, PropModeReplace,
                    (const unsigned char *)"only", 4);
    CHECK(XGetClassHint(d, win, &rch));
    CHECK(rch.res_name &&
          strcmp(mw_xlib_cstr(rch.res_name), "only") == 0);
    CHECK(rch.res_class &&
          strcmp(mw_xlib_cstr(rch.res_class), "") == 0);
    XFree(rch.res_name); XFree(rch.res_class);

    /* long_length 0 probes the size: no data, the size in bytes_after. */
    XChangeProperty(d, win, p, XA_STRING, 8, PropModeReplace,
                    (const unsigned char *)"hello", 5);
    XGetWindowProperty(d, win, p, 0, 0, False, AnyPropertyType,
                       &at, &af, &ni, &ba, &data);
    CHECK(ni == 0 && ba == 5 && af == 8 && at == XA_STRING);
    XFree(data); data = NULL;

    /* An offset past the end is BadValue and deletes nothing. */
    CHECK(XGetWindowProperty(d, win, p, 5, 1, True, AnyPropertyType,
                             &at, &af, &ni, &ba, &data) == BadValue);
    CHECK(data == NULL);
    XGetWindowProperty(d, win, p, 0, 100, False, AnyPropertyType,
                       &at, &af, &ni, &ba, &data);
    CHECK(ni == 5);
    XFree(data); data = NULL;

    /* Appending another format is BadMatch: the property is unchanged. */
    long l = 7;
    XChangeProperty(d, win, p, XA_STRING, 32, PropModeAppend,
                    (const unsigned char *)&l, 1);
    XGetWindowProperty(d, win, p, 0, 100, False, AnyPropertyType,
                       &at, &af, &ni, &ba, &data);
    CHECK(af == 8 && ni == 5 && data && bytes_eq(data, "hello", 5));
    XFree(data); data = NULL;

    /* delete only takes effect once everything has been read, and then
     * reports PropertyDelete. */
    XSelectInput(d, win, PropertyChangeMask);
    XChangeProperty(d, win, p, XA_STRING, 8, PropModeReplace,
                    (const unsigned char *)"abcdefgh", 8);
    drain(d);
    XGetWindowProperty(d, win, p, 0, 1, True, AnyPropertyType,
                       &at, &af, &ni, &ba, &data);
    CHECK(ni == 4 && ba == 4);
    XFree(data); data = NULL;
    XEvent ev;
    CHECK(!XCheckTypedWindowEvent(d, win, PropertyNotify, &ev));
    XGetWindowProperty(d, win, p, 1, 1, True, AnyPropertyType,
                       &at, &af, &ni, &ba, &data);
    CHECK(ni == 4 && ba == 0 && data && bytes_eq(data, "efgh", 4));
    XFree(data); data = NULL;
    XPropertyEvent *pe = mw_event_property(&ev);
    CHECK(XCheckTypedWindowEvent(d, win, PropertyNotify, &ev) &&
          pe->state == PropertyDelete);
    XGetWindowProperty(d, win, p, 0, 100, False, AnyPropertyType,
                       &at, &af, &ni, &ba, &data);
    CHECK(at == None && ni == 0);
    XFree(data);
    XSelectInput(d, win, 0);
}

static void check_text_apis(Display *d, Window win)
{
    /* XListFonts' result is NULL-terminated for XFreeFontNames. */
    int n = 0;
    char **__single _Nullable names = XListFonts(d, "*", 100, &n);
    if (names && n > 0) {
        char *__single *__bidi_indexable nv =
            mw_xlib_strlist_view(names, (size_t)n + 1);
        CHECK(nv[n] == NULL);
    } else CHECK(0);
    if (names)
        XFreeFontNames(mw_xlib_strlist(names));

    /* The overall ink/logical returns are single rectangles; a too-small
     * per-character buffer fails with 0 (writing them per character used to
     * overrun the caller's struct). */
    XRectangle ink[2], logical[2], all_ink, all_logical;
    int num = 0;
    int ok = XmbTextPerCharExtents(NULL, "abcd", 4, ink, logical, 2, &num,
                                   &all_ink, &all_logical);
    CHECK(ok == 0 && num == 4);
    CHECK(all_logical.width == all_ink.width && all_ink.width > 0);
    ok = XmbTextPerCharExtents(NULL, "ab", 2, NULL, logical, 2, &num,
                               &all_ink, &all_logical);
    CHECK(ok == 1 && num == 2 && logical[1].x == (short)logical[0].width);

    /* XShapeGetRectangles hands back a copy; it used to free the window's
     * own shape, so the second call (and the destroy) touched freed memory. */
    XRectangle r = { 0, 0, 20, 10 };
    XShapeCombineRectangles(d, win, ShapeBounding, 0, 0, &r, 1, ShapeSet,
                            Unsorted);
    int cnt = 0, ord = 0;
    for (int i = 0; i < 2; i++) {
        XRectangle *__single rs = ((XRectangle *__single)(XShapeGetRectangles(d, win, ShapeBounding, &cnt, &ord)));
        CHECK(cnt == 1 && rs && rs[0].width == 20 && rs[0].height == 10);
        XFree(rs);
    }

    /* XwcLookupString reports a short buffer instead of truncating. */
    KeyCode kc = XKeysymToKeycode(d, XK_a);
    if (kc) {
        XKeyEvent ke = { 0 };
        ke.type = KeyPress; ke.display = d; ke.window = win; ke.keycode = kc;
        wchar_t wbuf[4];
        KeySym ks; Status st;
        int r1 = XwcLookupString(NULL, &ke, wbuf, 0, &ks, &st);
        CHECK(r1 == 1 && st == XBufferOverflow);
        r1 = XwcLookupString(NULL, &ke, wbuf, 4, &ks, &st);
        CHECK(r1 == 1 && wbuf[0] == L'a' && st == XLookupBoth && ks == XK_a);
        char mb[8];
        r1 = Xutf8LookupString(NULL, &ke, mb, 0, &ks, &st);
        CHECK(r1 == 1 && st == XBufferOverflow);
        /* The retry gets the same result for the same event. */
        r1 = Xutf8LookupString(NULL, &ke, mb, sizeof mb, &ks, &st);
        CHECK(r1 == 1 && mb[0] == 'a' && st == XLookupBoth);
    }
}

static void check_drawing(Display *d, Window root)
{

    Pixmap pm = XCreatePixmap(d, root, 40, 40, 24);
    GC gc = XCreateGC(d, pm, 0, NULL);
    XSetForeground(d, gc, 0xffffff);
    XFillRectangle(d, pm, gc, 0, 0, 40, 40);
    XSetForeground(d, gc, 0x000000);

    /* An outline arc is just the arc: the GC's default arc_mode (PieSlice)
     * only applies to fills, so no radius line through the centre. */
    XDrawArc(d, pm, gc, 5, 5, 30, 30, 0, 360 * 64);
    /* XDrawArcs: each arc its own sub-path, no line joining them. */
    XArc arcs[2] = { { 2, 2, 8, 8, 0, 180 * 64 }, { 30, 30, 8, 8, 0, 180 * 64 } };
    XDrawArcs(d, pm, gc, arcs, 2);
    XImage *__single im = ((XImage *__single)(XGetImage(d, pm, 0, 0, 40, 40, AllPlanes, ZPixmap)));
    CHECK(im != NULL);
    if (im) {
        CHECK(pix(im, 20, 20) == 0xffffff);      /* centre: no radius */
        CHECK(pix(im, 28, 20) == 0xffffff);      /* along the radius */
        CHECK(pix(im, 16, 24) == 0xffffff);      /* between the two arcs */
        int dark = 0;
        for (int x = 3; x <= 7; x++) dark += pix(im, x, 20) < 0x808080;
        CHECK(dark > 0);                          /* the circle itself */
        XDestroyImage(im);
    }

    /* X angles run counter-clockwise from 3 o'clock: a 0..90 degree pie is
     * the top-right quadrant (the arc used to come out as its complement). */
    XSetForeground(d, gc, 0xffffff);
    XFillRectangle(d, pm, gc, 0, 0, 40, 40);
    XSetForeground(d, gc, 0x000000);
    XFillArc(d, pm, gc, 0, 0, 40, 40, 0, 90 * 64);
    im = XGetImage(d, pm, 0, 0, 40, 40, AllPlanes, ZPixmap);
    if (im) {
        CHECK(pix(im, 28, 12) == 0x000000);      /* top right: inside */
        CHECK(pix(im, 12, 28) == 0xffffff);      /* bottom left: outside */
        CHECK(pix(im, 12, 12) == 0xffffff);      /* top left: outside */
        XDestroyImage(im);
    }
    XFreeGC(d, gc);
    XFreePixmap(d, pm);
 }

static void check_fonts(Display *d, Window root)
{

    Pixmap pm = XCreatePixmap(d, root, 60, 20, 24);

    /* GCs created without a font share one default font. */
    GC g1 = XCreateGC(d, pm, 0, NULL), g2 = XCreateGC(d, pm, 0, NULL);
    XGCValues v1, v2;
    XGetGCValues(d, g1, GCFont, &v1);
    XGetGCValues(d, g2, GCFont, &v2);
    CHECK(v1.font != None && v1.font == v2.font);

    /* Freeing a font a GC still uses is legal X: the GC keeps drawing with
     * it (this used to draw through freed memory). */
    XFontStruct *__single fs = ((XFontStruct *__single)(XLoadQueryFont(d, "fixed")));
    CHECK(fs != NULL);
    if (fs) {
        Font fid = fs->fid;
        XSetFont(d, g1, fid);
        XCopyGC(d, g1, GCFont, g2);          /* GCFont is copied too */
        XGetGCValues(d, g2, GCFont, &v2);
        CHECK(v2.font == fid);
        XFreeFont(d, fs);
        CHECK(XQueryFont(d, fid) == NULL);   /* the ID is gone ... */
        XSetForeground(d, g1, 0xffffff);
        XFillRectangle(d, pm, g1, 0, 0, 60, 20);
        XSetForeground(d, g1, 0);
        XDrawString(d, pm, g1, 2, 14, "Hi", 2);      /* ... the font is not */
        XDrawImageString(d, pm, g2, 20, 14, "Hi", 2);
        XImage *__single im = ((XImage *__single)(XGetImage(d, pm, 0, 0, 60, 20, AllPlanes, ZPixmap)));
        int dark = 0;
        for (int y = 0; im && y < 20; y++)
            for (int x = 0; x < 18; x++) dark += pix(im, x, y) < 0x808080;
        CHECK(dark > 0);
        if (im) XDestroyImage(im);
    }
    XFreeGC(d, g1);
    XFreeGC(d, g2);
    XFreePixmap(d, pm);
 }

/* ---------------------------------------------- core drawing semantics */

static Pixmap filled_pixmap(Display *d, Window root, int w, int h,
                            unsigned long pixel)
{

    Pixmap pm = XCreatePixmap(d, root, w, h, 24);
    GC gc = XCreateGC(d, pm, 0, NULL);
    XSetForeground(d, gc, pixel);
    XFillRectangle(d, pm, gc, 0, 0, w, h);
    XFreeGC(d, gc);
    return pm;
 }

static unsigned long pixel_at(Display *d, Drawable dr, int x, int y)
{

    XImage *__single im = ((XImage *__single)(XGetImage(d, dr, x, y, 1, 1, AllPlanes, ZPixmap)));
    if (!im) return 0xdeadbeef;
    unsigned long v = pix(im, 0, 0);
    XDestroyImage(im);
    return v;
 }

static void check_raster_ops(Display *d, Window root)
{

    Pixmap pm = filled_pixmap(d, root, 20, 20, 0x123456);
    GC gc = XCreateGC(d, pm, 0, NULL);

    /* GXxor is bitwise: applying it twice restores the pixels (cairo's XOR
     * operator is Porter-Duff and made opaque pixels transparent). */
    XSetFunction(d, gc, GXxor);
    XSetForeground(d, gc, 0xffffff);
    XFillRectangle(d, pm, gc, 0, 0, 10, 10);
    CHECK(pixel_at(d, pm, 5, 5) == 0xedcba9);
    CHECK(pixel_at(d, pm, 15, 15) == 0x123456);
    XFillRectangle(d, pm, gc, 0, 0, 10, 10);
    CHECK(pixel_at(d, pm, 5, 5) == 0x123456);

    /* A XOR line drawn twice leaves nothing behind (rubber banding). */
    XDrawLine(d, pm, gc, 0, 15, 19, 15);
    CHECK(pixel_at(d, pm, 10, 15) == 0xedcba9);
    XDrawLine(d, pm, gc, 0, 15, 19, 15);
    CHECK(pixel_at(d, pm, 10, 15) == 0x123456);

    /* GXand, GXor, GXnoop, GXequiv. */
    XSetFunction(d, gc, GXand);
    XSetForeground(d, gc, 0x0ff00f);
    XFillRectangle(d, pm, gc, 0, 0, 2, 2);
    CHECK(pixel_at(d, pm, 0, 0) == (0x123456 & 0x0ff00f));
    XSetFunction(d, gc, GXor);
    XSetForeground(d, gc, 0x800000);
    XFillRectangle(d, pm, gc, 2, 0, 2, 2);
    CHECK(pixel_at(d, pm, 2, 0) == (0x123456 | 0x800000));
    XSetFunction(d, gc, GXnoop);
    XFillRectangle(d, pm, gc, 4, 0, 2, 2);
    CHECK(pixel_at(d, pm, 4, 0) == 0x123456);
    XSetFunction(d, gc, GXequiv);
    XSetForeground(d, gc, 0x00ff00);
    XFillRectangle(d, pm, gc, 6, 0, 2, 2);
    CHECK(pixel_at(d, pm, 6, 0) == ((~(0x123456 ^ 0x00ff00)) & 0xffffff));

    /* GXinvert inverts the path, not its bounding box. */
    XSetFunction(d, gc, GXinvert);
    XPoint tri[3] = { { 10, 10 }, { 19, 10 }, { 10, 19 } };
    XFillPolygon(d, pm, gc, tri, 3, Convex, CoordModeOrigin);
    CHECK(pixel_at(d, pm, 11, 11) == (~0x123456 & 0xffffff));
    CHECK(pixel_at(d, pm, 18, 18) == 0x123456);

    /* The plane mask limits which bits change. */
    XSetFunction(d, gc, GXcopy);
    XSetPlaneMask(d, gc, 0x0000ff);
    XSetForeground(d, gc, 0xffffff);
    XFillRectangle(d, pm, gc, 0, 19, 1, 1);
    CHECK(pixel_at(d, pm, 0, 19) == 0x1234ff);
    XSetPlaneMask(d, gc, AllPlanes);

    /* XCopyArea with GXxor combines source and destination. */
    Pixmap src = filled_pixmap(d, root, 4, 4, 0x00ff00);
    XSetFunction(d, gc, GXxor);
    XCopyArea(d, src, pm, gc, 0, 0, 4, 4, 16, 0);
    CHECK(pixel_at(d, pm, 17, 1) == (0x123456 ^ 0x00ff00));
    XFreePixmap(d, src);

    XFreeGC(d, gc);
    XFreePixmap(d, pm);
 }

static void check_copies(Display *d, Window root)
{

    GC gc = XCreateGC(d, root, 0, NULL);

    /* Source pixels outside the source drawable leave the destination
     * alone (they used to come out transparent black). */
    Pixmap src = filled_pixmap(d, root, 10, 10, 0xff0000);
    Pixmap dst = filled_pixmap(d, root, 30, 30, 0xffffff);
    XCopyArea(d, src, dst, gc, 0, 0, 20, 20, 5, 5);
    CHECK(pixel_at(d, dst, 6, 6) == 0xff0000);
    CHECK(pixel_at(d, dst, 20, 20) == 0xffffff);
    XCopyArea(d, src, dst, gc, -5, -5, 10, 10, 0, 0);   /* negative source */
    CHECK(pixel_at(d, dst, 1, 1) == 0xffffff);
    CHECK(pixel_at(d, dst, 6, 6) == 0xff0000);

    /* XCopyPlane: set bits in the foreground, clear bits in the background,
     * from the plane that was asked for. */
    Pixmap bm = XCreatePixmap(d, root, 8, 2, 1);
    GC bgc = XCreateGC(d, bm, 0, NULL);
    XSetForeground(d, bgc, 0);
    XFillRectangle(d, bm, bgc, 0, 0, 8, 2);
    XSetForeground(d, bgc, 1);
    XFillRectangle(d, bm, bgc, 0, 0, 4, 2);
    XSetForeground(d, gc, 0xff0000);
    XSetBackground(d, gc, 0x0000ff);
    XCopyPlane(d, bm, dst, gc, 0, 0, 8, 2, 0, 28, 1);
    CHECK(pixel_at(d, dst, 1, 28) == 0xff0000);
    CHECK(pixel_at(d, dst, 6, 28) == 0x0000ff);
    Pixmap p24 = filled_pixmap(d, root, 2, 1, 0x000004);
    XCopyPlane(d, p24, dst, gc, 0, 0, 2, 1, 10, 28, 4);
    CHECK(pixel_at(d, dst, 10, 28) == 0xff0000);
    XCopyPlane(d, p24, dst, gc, 0, 0, 2, 1, 12, 28, 2);
    CHECK(pixel_at(d, dst, 12, 28) == 0x0000ff);

    /* XPutImage clips the source rectangle to the image. */
    XImage *__single im = ((XImage *__single)(XGetImage(d, src, 0, 0, 4, 4, AllPlanes, ZPixmap)));
    if (im) {
        XPutImage(d, dst, gc, im, 2, 0, 20, 0, 4, 4);
        CHECK(pixel_at(d, dst, 21, 1) == 0xff0000);
        CHECK(pixel_at(d, dst, 23, 1) == 0xffffff);   /* past the image */
        XPutImage(d, dst, gc, im, -2, 0, 24, 5, 4, 1);
        CHECK(pixel_at(d, dst, 24, 5) == 0xffffff);   /* before the image */
        CHECK(pixel_at(d, dst, 26, 5) == 0xff0000);
        XDestroyImage(im);
    }

    /* Reading a depth-1 pixmap back gives bit values. */
    XImage *__single bi = ((XImage *__single)(XGetImage(d, bm, 0, 0, 8, 1, AllPlanes, ZPixmap)));
    CHECK(bi && XGetPixel(bi, 1, 0) == 1 && XGetPixel(bi, 6, 0) == 0);
    if (bi) XDestroyImage(bi);

    XFreeGC(d, bgc);
    XFreePixmap(d, bm);
    XFreePixmap(d, p24);
    XFreePixmap(d, src);
    XFreePixmap(d, dst);
    XFreeGC(d, gc);
}

static void check_clipping(Display *d, Window root)
{

    Pixmap pm = filled_pixmap(d, root, 20, 20, 0xffffff);
    GC gc = XCreateGC(d, pm, 0, NULL);
    XSetForeground(d, gc, 0);

    /* An empty rectangle list disables output, not clipping. */
    XSetClipRectangles(d, gc, 0, 0, NULL, 0, Unsorted);
    XFillRectangle(d, pm, gc, 0, 0, 20, 20);
    CHECK(pixel_at(d, pm, 10, 10) == 0xffffff);

    /* XSetRegion clips to the region, not its bounding box. */
    Region r = XCreateRegion();
    XRectangle a = { 0, 0, 10, 5 }, b = { 0, 0, 5, 10 };
    XUnionRectWithRegion(&a, r, r);
    XUnionRectWithRegion(&b, r, r);
    XSetClipOrigin(d, gc, 3, 3);                 /* XSetRegion resets it */
    XSetRegion(d, gc, r);
    XFillRectangle(d, pm, gc, 0, 0, 20, 20);
    CHECK(pixel_at(d, pm, 2, 2) == 0);
    CHECK(pixel_at(d, pm, 8, 2) == 0);
    CHECK(pixel_at(d, pm, 8, 8) == 0xffffff);    /* inside the box, not the L */
    XDestroyRegion(r);

    /* Rectangles replace a clip mask. */
    Pixmap mask = XCreatePixmap(d, root, 20, 20, 1);
    GC mgc = XCreateGC(d, mask, 0, NULL);
    XSetForeground(d, mgc, 0);
    XFillRectangle(d, mask, mgc, 0, 0, 20, 20);   /* clips everything */
    XSetClipMask(d, gc, mask);
    XRectangle all = { 0, 0, 20, 20 };
    XSetClipRectangles(d, gc, 0, 0, &all, 1, Unsorted);
    XFillRectangle(d, pm, gc, 15, 15, 2, 2);
    CHECK(pixel_at(d, pm, 15, 15) == 0);
    XFreeGC(d, mgc);
    XFreePixmap(d, mask);

    XFreeGC(d, gc);
    XFreePixmap(d, pm);
}

static void check_stipples(Display *d, Window root)
{

    /* A 2x1 stipple: bit set at x=0, clear at x=1. */
    Pixmap st = XCreatePixmap(d, root, 2, 1, 1);
    GC sgc = XCreateGC(d, st, 0, NULL);
    XSetForeground(d, sgc, 0);
    XFillRectangle(d, st, sgc, 0, 0, 2, 1);
    XSetForeground(d, sgc, 1);
    XDrawPoint(d, st, sgc, 0, 0);

    Pixmap pm = filled_pixmap(d, root, 8, 4, 0xffffff);
    GC gc = XCreateGC(d, pm, 0, NULL);
    XSetForeground(d, gc, 0x000000);
    XSetBackground(d, gc, 0xff0000);
    XSetStipple(d, gc, st);
    XSetFillStyle(d, gc, FillStippled);
    XFillRectangle(d, pm, gc, 0, 0, 8, 1);
    CHECK(pixel_at(d, pm, 0, 0) == 0x000000);
    CHECK(pixel_at(d, pm, 1, 0) == 0xffffff);    /* clear bit: untouched */
    CHECK(pixel_at(d, pm, 2, 0) == 0x000000);

    XSetFillStyle(d, gc, FillOpaqueStippled);
    XFillRectangle(d, pm, gc, 0, 1, 8, 1);
    CHECK(pixel_at(d, pm, 0, 1) == 0x000000);
    CHECK(pixel_at(d, pm, 1, 1) == 0xff0000);    /* clear bit: background */

    /* The tile/stipple origin: (1,0) shifts the pattern one pixel right. */
    XSetTSOrigin(d, gc, 1, 0);
    XFillRectangle(d, pm, gc, 0, 2, 8, 1);
    CHECK(pixel_at(d, pm, 1, 2) == 0x000000);
    CHECK(pixel_at(d, pm, 0, 2) == 0xff0000);
    XSetTSOrigin(d, gc, 0, 0);

    /* A tile paints its own pixels. */
    Pixmap tile = filled_pixmap(d, root, 2, 1, 0x00ff00);
    GC tgc = XCreateGC(d, tile, 0, NULL);
    XSetForeground(d, tgc, 0x0000ff);
    XDrawPoint(d, tile, tgc, 1, 0);
    XSetTile(d, gc, tile);
    XSetFillStyle(d, gc, FillTiled);
    XFillRectangle(d, pm, gc, 0, 3, 8, 1);
    CHECK(pixel_at(d, pm, 0, 3) == 0x00ff00);
    CHECK(pixel_at(d, pm, 1, 3) == 0x0000ff);


    /* The raster op applies to stippled fills too: XOR through the set bits,
     * holes untouched. */
    XSetForeground(d, gc, 0x123456);
    XSetFillStyle(d, gc, FillSolid);
    XFillRectangle(d, pm, gc, 0, 0, 8, 1);
    XSetFunction(d, gc, GXxor);
    XSetForeground(d, gc, 0xffffff);
    XSetFillStyle(d, gc, FillStippled);
    XFillRectangle(d, pm, gc, 0, 0, 8, 1);
    CHECK(pixel_at(d, pm, 0, 0) == 0xedcba9);
    CHECK(pixel_at(d, pm, 1, 0) == 0x123456);

    XFreeGC(d, tgc);
    XFreePixmap(d, tile);
    XFreeGC(d, gc);
    XFreeGC(d, sgc);
    XFreePixmap(d, st);
    XFreePixmap(d, pm);
}

/* XDrawImageString: GXcopy whatever the GC says, and a background box that
 * is exactly the text's cells (it used to spill one pixel each way). */
static void check_image_text(Display *d, Window root)
{

    Pixmap pm = filled_pixmap(d, root, 60, 40, 0x123456);
    GC gc = XCreateGC(d, pm, 0, NULL);
    XFontStruct *__single fs = ((XFontStruct *__single)(XQueryFont(d, XGContextFromGC(gc))));
    int asc = fs ? fs->ascent : 10, desc = fs ? fs->descent : 3;
    int w = XTextWidth(fs, "ab", 2);
    if (fs) XFreeFontInfo(NULL, fs, 0);
    XSetFunction(d, gc, GXxor);
    XSetForeground(d, gc, 0xffffff);
    XSetBackground(d, gc, 0x00ff00);
    int x = 10, y = asc + 2;
    XDrawImageString(d, pm, gc, x, y, "ab", 2);
    CHECK(pixel_at(d, pm, x + w - 1, y + desc - 1) == 0x00ff00);  /* bg, copied */
    CHECK(pixel_at(d, pm, x - 1, y) == 0x123456);                  /* left of box */
    CHECK(pixel_at(d, pm, x + w, y) == 0x123456);                  /* right of box */
    CHECK(pixel_at(d, pm, x + 1, y - asc - 1) == 0x123456);        /* above */
    CHECK(pixel_at(d, pm, x + 1, y + desc) == 0x123456);           /* below */

    /* XCopyGC carries an empty clip list (which disables output). */
    GC empty = XCreateGC(d, pm, 0, NULL), copy = XCreateGC(d, pm, 0, NULL);
    XSetClipRectangles(d, empty, 0, 0, NULL, 0, Unsorted);
    XCopyGC(d, empty, GCClipMask, copy);
    XSetForeground(d, copy, 0xff0000);
    XFillRectangle(d, pm, copy, 0, 0, 60, 40);
    CHECK(pixel_at(d, pm, 50, 35) == 0x123456);
    XFreeGC(d, empty);
    XFreeGC(d, copy);
    XFreeGC(d, gc);
    XFreePixmap(d, pm);
}

/* XDrawString's bytes are Latin-1 (core fonts are ISO 8859-1): "\xe9" is é
 * and must draw what the UTF-8 entry point draws for "é". */
static void check_latin1_text(Display *d, Window root)
{

    Pixmap a = filled_pixmap(d, root, 40, 20, 0xffffff);
    Pixmap b = filled_pixmap(d, root, 40, 20, 0xffffff);
    GC gc = XCreateGC(d, a, 0, NULL);
    XSetForeground(d, gc, 0);
    XDrawString(d, a, gc, 2, 15, "\xe9" "A", 2);
    Xutf8DrawString(d, b, NULL, gc, 2, 15, "\xc3\xa9" "A", 3);
    XImage *__single ia = ((XImage *__single)(XGetImage(d, a, 0, 0, 40, 20, AllPlanes, ZPixmap)));
    XImage *__single ib = ((XImage *__single)(XGetImage(d, b, 0, 0, 40, 20, AllPlanes, ZPixmap)));
    int diff = 0, ink = 0;
    for (int y = 0; ia && ib && y < 20; y++)
        for (int x = 0; x < 40; x++) {
            diff += pix(ia, x, y) != pix(ib, x, y);
            ink += pix(ia, x, y) != 0xffffff;
        }
    CHECK(ink > 0 && diff == 0);
    if (ia) XDestroyImage(ia);
    if (ib) XDestroyImage(ib);
    XFreeGC(d, gc);
    XFreePixmap(d, a);
    XFreePixmap(d, b);
}

/* Text under a raster op combines bits like any other drawing: GXxor text
 * drawn twice leaves nothing (Xaw/Motif cursors and rubber-band labels),
 * and its pixels are exactly fg ^ dst -- cairo's operators made them
 * transparent or blended. */
static void check_text_raster_op(Display *d, Window root)
{

    Pixmap pm = filled_pixmap(d, root, 40, 20, 0x123456);
    GC gc = XCreateGC(d, pm, 0, NULL);
    XFontStruct *__single fs = ((XFontStruct *__single)(XLoadQueryFont(d, "fixed")));
    if (fs) XSetFont(d, gc, fs->fid);
    XSetFunction(d, gc, GXxor);
    XSetForeground(d, gc, 0xffffff);
    XDrawString(d, pm, gc, 2, 15, "MW", 2);
    XImage *__single im = ((XImage *__single)(XGetImage(d, pm, 0, 0, 40, 20, AllPlanes, ZPixmap)));
    int ink = 0, other = 0;
    for (int y = 0; im && y < 20; y++)
        for (int x = 0; x < 40; x++) {
            unsigned long v = pix(im, x, y);
            if (v == 0xedcba9) ink++;
            else if (v != 0x123456) other++;
        }
    CHECK(ink > 0 && other == 0);
    if (im) XDestroyImage(im);
    XDrawString(d, pm, gc, 2, 15, "MW", 2);
    im = XGetImage(d, pm, 0, 0, 40, 20, AllPlanes, ZPixmap);
    int left = 0;
    for (int y = 0; im && y < 20; y++)
        for (int x = 0; x < 40; x++) left += pix(im, x, y) != 0x123456;
    CHECK(left == 0);
    if (im) XDestroyImage(im);

    /* A plane mask limits text to its planes too. */
    XSetFunction(d, gc, GXcopy);
    XSetPlaneMask(d, gc, 0x0000ff);
    XSetForeground(d, gc, 0xffffff);
    XDrawString(d, pm, gc, 2, 15, "MW", 2);
    im = XGetImage(d, pm, 0, 0, 40, 20, AllPlanes, ZPixmap);
    ink = 0; other = 0;
    for (int y = 0; im && y < 20; y++)
        for (int x = 0; x < 40; x++) {
            unsigned long v = pix(im, x, y);
            if (v == 0x1234ff) ink++;
            else if (v != 0x123456) other++;
        }
    CHECK(ink > 0 && other == 0);
    if (im) XDestroyImage(im);
    if (fs) XFreeFont(d, fs);
    XFreeGC(d, gc);
    XFreePixmap(d, pm);
}

/* Zero-width ("thin") lines draw both endpoints, whichever way they run;
 * CapNotLast leaves out the final one.  A polyline's shared vertices and a
 * closed polyline's closing point are drawn once (so GXxor keeps them). */
static int inked(Display *d, Pixmap pm, int x, int y)
{

    return pixel_at(d, pm, x, y) != 0xffffff;
 }

static void check_thin_line_ends(Display *d, Window root)
{

    Pixmap pm = filled_pixmap(d, root, 30, 30, 0xffffff);
    GC gc = XCreateGC(d, pm, 0, NULL);
    XGCValues v;
    v.foreground = 0;
    XChangeGC(d, gc, GCForeground, &v);
    XFillRectangle(d, pm, gc, 0, 0, 0, 0);

    /* Left to right, right to left, and a diagonal. */
    XDrawLine(d, pm, gc, 2, 5, 10, 5);
    CHECK(inked(d, pm, 2, 5) && inked(d, pm, 10, 5));
    CHECK(!inked(d, pm, 1, 5) && !inked(d, pm, 11, 5));
    XDrawLine(d, pm, gc, 20, 8, 12, 8);
    CHECK(inked(d, pm, 20, 8) && inked(d, pm, 12, 8));
    CHECK(!inked(d, pm, 21, 8) && !inked(d, pm, 11, 8));
    XDrawLine(d, pm, gc, 1, 12, 10, 18);
    CHECK(inked(d, pm, 1, 12) && inked(d, pm, 10, 18));
    CHECK(!inked(d, pm, 11, 18) && !inked(d, pm, 10, 19));
    XDrawLine(d, pm, gc, 25, 25, 25, 25);           /* a point */
    CHECK(inked(d, pm, 25, 25) && !inked(d, pm, 26, 25) && !inked(d, pm, 25, 26));

    /* CapNotLast: the final endpoint is left out, the first is not. */
    XSetLineAttributes(d, gc, 0, LineSolid, CapNotLast, JoinMiter);
    XDrawLine(d, pm, gc, 2, 22, 10, 22);
    CHECK(inked(d, pm, 2, 22) && inked(d, pm, 9, 22) && !inked(d, pm, 10, 22));
    XDrawLine(d, pm, gc, 20, 27, 20, 27);           /* a point: nothing */
    CHECK(!inked(d, pm, 20, 27));
    XSegment seg[2] = { { 12, 2, 16, 2 }, { 20, 2, 24, 2 } };
    XDrawSegments(d, pm, gc, seg, 2);
    CHECK(inked(d, pm, 12, 2) && !inked(d, pm, 16, 2));
    CHECK(inked(d, pm, 20, 2) && !inked(d, pm, 24, 2));
    XFreePixmap(d, pm);

    /* GXxor polylines: vertices are covered once, so they stay inked, and
     * drawing again restores the pixmap. */
    pm = filled_pixmap(d, root, 30, 30, 0xffffff);
    XSetLineAttributes(d, gc, 0, LineSolid, CapButt, JoinMiter);
    XSetFunction(d, gc, GXxor);
    XSetForeground(d, gc, 0xffffff);
    XPoint open[3] = { { 2, 2 }, { 12, 2 }, { 12, 12 } };
    XDrawLines(d, pm, gc, open, 3, CoordModeOrigin);
    CHECK(inked(d, pm, 2, 2) && inked(d, pm, 12, 2) && inked(d, pm, 12, 12));
    XPoint closed[4] = { { 15, 15 }, { 25, 15 }, { 25, 25 }, { 15, 15 } };
    XDrawLines(d, pm, gc, closed, 4, CoordModeOrigin);
    CHECK(inked(d, pm, 15, 15) && inked(d, pm, 25, 15) && inked(d, pm, 25, 25));
    XDrawLines(d, pm, gc, open, 3, CoordModeOrigin);
    XDrawLines(d, pm, gc, closed, 4, CoordModeOrigin);
    XImage *__single im = ((XImage *__single)(XGetImage(d, pm, 0, 0, 30, 30, AllPlanes, ZPixmap)));
    int left = 0;
    for (int y = 0; im && y < 30; y++)
        for (int x = 0; x < 30; x++) left += pix(im, x, y) != 0xffffff;
    CHECK(left == 0);
    if (im) XDestroyImage(im);
    XFreeGC(d, gc);
    XFreePixmap(d, pm);
 }

/* Core font metrics, as Motif and Xaw lay text out with them. */
static void check_font_metrics(Display *d)
{
    XFontStruct *__single _Nullable fs =
        ((XFontStruct *__single _Nullable)(XLoadQueryFont(d, "fixed")));
    CHECK(fs && fs->per_char);
    if (!fs || !fs->per_char) return;
    XCharStruct *__bidi_indexable chars =
        xchar_array(fs->per_char, 256);
    XCharStruct *W = &chars['W'];
    XCharStruct *I = &chars['i'];
    /* rbearing is the ink's right edge from the origin (lbearing + ink
     * width), not the right side bearing. */
    CHECK(W->rbearing > W->lbearing);
    CHECK(W->rbearing >= W->width / 2 && W->rbearing <= W->width + 2);

    /* The font's bounds cover every character, not just 'x'. */
    int minw = 1 << 30, maxw = 0, maxr = -1000;
    for (int c = 32; c < 127; c++) {
        XCharStruct *pc = &chars[c];
        if (pc->width < minw) minw = pc->width;
        if (pc->width > maxw) maxw = pc->width;
        if (pc->rbearing > maxr) maxr = pc->rbearing;
    }
    CHECK(fs->max_bounds.width >= maxw && fs->min_bounds.width <= minw);
    CHECK(fs->max_bounds.rbearing >= maxr);

    /* XTextExtents places each character at its pen position. */
    int dir, asc, desc;
    XCharStruct all;
    XTextExtents(fs, "iW", 2, &dir, &asc, &desc, &all);
    CHECK(all.width == I->width + W->width);
    CHECK(all.rbearing == I->width + W->rbearing);
    int lb = I->lbearing < I->width + W->lbearing ? I->lbearing
                                                  : I->width + W->lbearing;
    CHECK(all.lbearing == lb);
    CHECK(asc == fs->ascent && all.ascent > 0);

    /* The 16-bit forms measure too (they used to return zeros). */
    XChar2b two[2] = { { 0, 'i' }, { 0, 'W' } };
    XCharStruct all16;
    XTextExtents16(fs, two, 2, &dir, &asc, &desc, &all16);
    CHECK(all16.width == all.width && all16.rbearing == all.rbearing &&
          all16.ascent == all.ascent);
    CHECK(XTextWidth16(fs, two, 2) == all.width);
    XFreeFont(d, fs);
}

/* The font-set accessors return storage owned by the set (Motif and Xaw
 * index the name list), each set has its own extents, and XFreeFontSet
 * frees it all (LeakSanitizer checks). */
static void check_font_sets(Display *d)
{
    char **__single _Nullable missing = NULL;
    char *__single _Nullable def = NULL;
    int nmissing = 0;
    XFontSet a = XCreateFontSet(d, "fixed", &missing, &nmissing, &def);
    XFontSet b = XCreateFontSet(d, "-*-helvetica-*-r-*-*-20-*", &missing, &nmissing, &def);
    CHECK(a && b);
    if (!a || !b) return;
    XFontStruct **__single _Nullable fl1 = NULL, **__single _Nullable fl2 = NULL;
    char **__single _Nullable nl1 = NULL, **__single _Nullable nl2 = NULL;
    CHECK(XFontsOfFontSet(a, &fl1, &nl1) == 1);
    CHECK(XFontsOfFontSet(a, &fl2, &nl2) == 1);
    CHECK(fl1 && fl2 && nl1 && nl2 && fl1 == fl2 && nl1 == nl2 &&
          fl1[0] && nl1[0]);
    char *__single _Nullable base = XBaseFontNameListOfFontSet(a);
    CHECK(base && strcmp(mw_xlib_cstr(base), "fixed") == 0);
    XFontSetExtents *__single _Nullable ea = XExtentsOfFontSet(a);
    XFontSetExtents *__single _Nullable eb = XExtentsOfFontSet(b);
    CHECK(ea && eb && ea != eb);
    CHECK(ea && ea->max_logical_extent.height > 0);
    XFreeFontSet(d, a);
    XFreeFontSet(d, b);
}

static void run_display_checks(Display *d)
{

    Window root = XDefaultRootWindow(d);
    Window win = XCreateSimpleWindow(d, root, 0, 0, 50, 50, 0, 0, 0);
    check_properties(d, win);
    check_text_apis(d, win);
    check_drawing(d, root);
    check_fonts(d, root);
    check_font_metrics(d);
    check_font_sets(d);
    check_raster_ops(d, root);
    check_copies(d, root);
    check_clipping(d, root);
    check_stipples(d, root);
    check_latin1_text(d, root);
    check_text_raster_op(d, root);
    check_thin_line_ends(d, root);
    check_image_text(d, root);
    XDestroyWindow(d, win);
 }

int main(void)
{
    /* Regions (pure, no server). */
    Region r1 = XCreateRegion();
    Region r2 = XCreateRegion();
    Region ri = XCreateRegion();
    XRectangle rect = { 10, 10, 100, 100 };
    XUnionRectWithRegion(&rect, r1, r1);
    rect = (XRectangle){ 50, 50, 100, 100 };
    XUnionRectWithRegion(&rect, r2, r2);
    XIntersectRegion(r1, r2, ri);
    CHECK(XPointInRegion(ri, 60, 60));
    CHECK(!XPointInRegion(ri, 20, 20));
    CHECK(XRectInRegion(ri, 60, 60, 10, 10) == RectangleIn);
    XRectangle box;
    XClipBox(ri, &box);
    CHECK(box.x == 50 && box.y == 50 && box.width == 60 && box.height == 60);
    CHECK(XEqualRegion(r1, r1));
    XDestroyRegion(r1); XDestroyRegion(r2); XDestroyRegion(ri);

    /* Geometry. */
    int x, y; unsigned int w, h;
    int m = XParseGeometry("=800x600+10-20", &x, &y, &w, &h);
    CHECK((m & WidthValue) && w == 800 && h == 600);
    CHECK((m & XValue) && x == 10);
    /* libX11: a negative offset is returned signed, with YValue as well as
     * YNegative (clients test YValue, then measure from the far edge). */
    CHECK((m & YValue) && (m & YNegative) && y == -20);
    m = XParseGeometry("-0-0", &x, &y, &w, &h);
    CHECK(m == (XValue | YValue | XNegative | YNegative) && x == 0 && y == 0);
    w = h = 7;
    m = XParseGeometry("x200", &x, &y, &w, &h);
    CHECK(m == HeightValue && h == 200 && w == 7);
    CHECK(XParseGeometry("100x", &x, &y, &w, &h) == 0);     /* no height digits */
    CHECK(XParseGeometry("80x24junk", &x, &y, &w, &h) == 0); /* trailing garbage */
    CHECK(XParseGeometry("", &x, &y, &w, &h) == NoValue);

    /* XWMGeometry: sizes are in resize increments over the base size (Xt's
     * Shell builds def_geom in character cells -- "xterm -geometry 80x24"),
     * and a negative position selects the matching gravity. */
    {
        XSizeHints hints = { 0 };
        hints.flags = PResizeInc | PBaseSize;
        hints.width_inc = 6; hints.height_inc = 13;
        hints.base_width = 4; hints.base_height = 2;
        int gx, gy, gw, gh, grav;
        int gm = XWMGeometry(NULL, 0, "80x24", "10x10", 1, &hints,
                             &gx, &gy, &gw, &gh, &grav);
        CHECK(gw == 4 + 80 * 6 && gh == 2 + 24 * 13);
        CHECK(!(gm & XValue) && gx == 0 && gy == 0 && grav == NorthWestGravity);
        gm = XWMGeometry(NULL, 0, "-5+7", "10x10", 1, &hints,
                         &gx, &gy, &gw, &gh, &grav);
        CHECK(gw == 4 + 10 * 6 && (gm & XNegative) && (gm & XValue));
        CHECK(grav == NorthEastGravity && gy == 7);
        CHECK(gx == 1280 - 5 - gw - 2);           /* default screen width */
        /* A default position alone is used but not reported as the user's. */
        gm = XWMGeometry(NULL, 0, NULL, "10x10-0-0", 0, &hints,
                         &gx, &gy, &gw, &gh, &grav);
        CHECK(!(gm & XValue) && (gm & XNegative) && grav == SouthEastGravity);
    }

    /* Keysyms. */
    CHECK(XStringToKeysym("Return") == XK_Return);
    CHECK(XStringToKeysym("a") == XK_a);
    char *__single _Nullable esc = XKeysymToString(XK_Escape);
    CHECK(esc && strcmp(mw_xlib_cstr(esc), "Escape") == 0);
    KeySym lo, up;
    XConvertCase(XK_A, &lo, &up);
    CHECK(lo == XK_a && up == XK_A);

    /* Colour parsing. */
    XColor c;
    XrmInitialize();
    /* As in libX11, #-forms are left-justified in 16 bits. */
    CHECK(XParseColor(NULL, 0, "#ff0000", &c) && c.red == 0xff00 && c.green == 0);
    CHECK(XParseColor(NULL, 0, "#f80", &c) && c.red == 0xf000 && c.green == 0x8000);
    CHECK(XParseColor(NULL, 0, "#123456789abc", &c) && c.red == 0x1234 &&
          c.blue == 0x9abc);
    CHECK(!XParseColor(NULL, 0, "#12345", &c));
    CHECK(XParseColor(NULL, 0, "RGB:ff/0/0", &c) && c.red == 0xffff);
    CHECK(XParseColor(NULL, 0, "black", &c) && c.red == 0 && c.green == 0);
    CHECK(XParseColor(NULL, 0, "white", &c) && c.blue == 0xffff);
    XColor screen;
    XAllocColor(NULL, 0, &c);
    CHECK(XAllocNamedColor(NULL, 0, "red", &screen, &c));

    /* Xrm database. */
    XrmDatabase db = XrmGetStringDatabase(
        "App*background: #ffffff\nApp.window.width: 640\n"
        "App.window.title: Hello\n");
    CHECK(db != NULL);
    char *__single _Nullable type = NULL;
    XrmValue value;
    if (XrmGetResource(db, "app.window.width", "App.Window.Width",
                       &type, &value)) {
        CHECK(value.addr != NULL);
        CHECK(strcmp(mw_xlib_cstr(value.addr), "640") == 0);
    } else {
        CHECK(0 && "XrmGetResource should find app.window.width");
    }
    XrmDestroyDatabase(db);

    /* XImage pixel round-trip.  As in libX11, XCreateImage does not
     * allocate the pixels: the caller supplies them (allocating here leaked
     * a buffer for every client that sets img->data itself). */
    XImage *__single img = ((XImage *__single)(XCreateImage(NULL, NULL, 24, ZPixmap, 0, NULL, 8, 4, 32, 0)));
    CHECK(img != NULL && img->data == NULL);
    if (!img) { fprintf(stderr, "test_core: XCreateImage failed\n"); return 1; }
    img->data = calloc((size_t)img->bytes_per_line * img->height, 1);
    CHECK(img->width == 8 && img->height == 4);
    XPutPixel(img, 3, 2, 0x123456);
    CHECK(XGetPixel(img, 3, 2) == 0x123456);
    /* XSubImage returns an independent copy the caller destroys; it used to
     * alias the parent's pixels, so XDestroyImage freed a pointer into the
     * middle of the parent's buffer. */
    XImage *__single sub = ((XImage *__single)(XSubImage(img, 1, 1, 4, 2)));
    CHECK(sub != NULL);
    if (sub) {
        CHECK(sub->width == 4 && sub->height == 2);
        CHECK(XGetPixel(sub, 2, 1) == 0x123456);
        XPutPixel(sub, 2, 1, 0xabcdef);
        CHECK(XGetPixel(img, 3, 2) == 0x123456);
        XDestroyImage(sub);
    }
    /* Clipped at the source edge: the part outside is zero. */
    sub = XSubImage(img, 6, 2, 4, 4);
    CHECK(sub && XGetPixel(sub, 0, 0) == XGetPixel(img, 6, 2));
    CHECK(sub && XGetPixel(sub, 3, 3) == 0);
    if (sub) XDestroyImage(sub);
    XDestroyImage(img);

    /* 1-bit bitmaps have a sub-image too (it used to return NULL). */
    XImage *__single bm = ((XImage *__single)(XCreateImage(NULL, NULL, 1, XYBitmap, 0, NULL, 16, 4, 8, 0)));
    CHECK(bm != NULL);
    if (!bm) { fprintf(stderr, "test_core: XCreateImage failed\n"); return 1; }
    bm->data = calloc((size_t)bm->bytes_per_line * bm->height, 1);
    XPutPixel(bm, 9, 3, 1);
    sub = XSubImage(bm, 8, 2, 8, 2);
    CHECK(sub && XGetPixel(sub, 1, 1) == 1 && XGetPixel(sub, 0, 0) == 0);
    if (sub) XDestroyImage(sub);
    XDestroyImage(bm);

    /* A depth-1 ZPixmap is one bit per pixel, as the server lays it out. */
    XImage *__single z1 = ((XImage *__single)(XCreateImage(NULL, NULL, 1, ZPixmap, 0, NULL, 20, 2, 32, 0)));
    CHECK(z1 && z1->bits_per_pixel == 1 && z1->bytes_per_line == 4);
    if (z1) {
        z1->data = calloc((size_t)z1->bytes_per_line * z1->height, 1);
        XPutPixel(z1, 19, 1, 1);
        CHECK(XGetPixel(z1, 19, 1) == 1 && XGetPixel(z1, 18, 1) == 0);
        XDestroyImage(z1);
    }
    /* An XYPixmap holds the pixel spread over `depth` bit planes. */
    XImage *__single xy = ((XImage *__single)(XCreateImage(NULL, NULL, 24, XYPixmap, 0, NULL, 9, 2, 8, 0)));
    CHECK(xy && xy->bits_per_pixel == 1 && xy->bytes_per_line == 2);
    if (xy) {
        xy->data = calloc((size_t)xy->bytes_per_line * xy->height * 24, 1);
        XPutPixel(xy, 8, 1, 0xa5c3e1);
        CHECK(XGetPixel(xy, 8, 1) == 0xa5c3e1 && XGetPixel(xy, 7, 1) == 0);
        XDestroyImage(xy);
    }

    check_xrm();

    /* XGetDefault reads the display's resources (RESOURCE_MANAGER, built
     * from $XENVIRONMENT among others). */
    const char *__null_terminated tmp = mw_tmpdir();
    char envfile[256];
    snprintf(envfile, sizeof envfile, "%s/mw-xenv-XXXXXX", tmp);
    MwSavedEnv env_saved = {0};
    int efd = mkstemp(envfile);
    if (efd >= 0) {
        /* A continued value spans lines (the loader used to add a newline
         * per line, which cut it at the first). */
        static const char res[] = "*background: red\nxterm.foreground: green\n"
                          "Program.font: fixed\n"
                          "xterm.translations: #override \\\n"
                          "    <Key>a: b()\n"
                          "xterm.after: yes\n";
        if (write(efd, res, sizeof res - 1) < 0) {}
        close(efd);
        mw_env_set(&env_saved, "XENVIRONMENT", envfile);
    }

    /* Atoms/properties need a display; skip if none. */
    Display *__single d = ((Display *__single)(XOpenDisplay(NULL)));
    if (d && efd >= 0) {
        /* Loose bindings and class names match; results stay distinct and
         * valid (they used to share one static buffer). */
        char *__single _Nullable bg = XGetDefault(d, "/usr/bin/xterm", "background");
        char *__single _Nullable fg = XGetDefault(d, "xterm", "foreground");
        char *__single _Nullable fn = XGetDefault(d, "anything", "font");
        CHECK(bg && strcmp(mw_xlib_cstr(bg), "red") == 0);
        CHECK(fg && strcmp(mw_xlib_cstr(fg), "green") == 0);
        CHECK(bg && fg && bg != fg &&
              strcmp(mw_xlib_cstr(bg), "red") == 0);
        CHECK(fn && strcmp(mw_xlib_cstr(fn), "fixed") == 0);
        CHECK(XGetDefault(d, "xterm", "nosuch") == NULL);
        char *__single _Nullable tr = XGetDefault(d, "xterm", "translations");
        CHECK(tr && strstr(mw_xlib_cstr(tr), "<Key>a: b()") != NULL);
        char *__single _Nullable after = XGetDefault(d, "xterm", "after");
        CHECK(after && strcmp(mw_xlib_cstr(after), "yes") == 0);
    }
    if (efd >= 0) unlink(envfile);
    if (d) {
        Atom a = XInternAtom(d, "TEST_ATOM", False);
        CHECK(a != None);
        char *__single _Nullable an = XGetAtomName(d, a);
        CHECK(an && strcmp(mw_xlib_cstr(an), "TEST_ATOM") == 0);
        if (an) XFree(an);
        CHECK(XInternAtom(d, "TEST_ATOM", True) == a);
        CHECK(XInternAtom(d, "NO_SUCH_ATOM_XYZ", True) == None);
        CHECK(XInternAtom(d, "PRIMARY", True) == XA_PRIMARY);

        Window root = XDefaultRootWindow(d);
        static const char val[] = "hello";
        XChangeProperty(d, root, a, XA_STRING, 8, PropModeReplace,
                        (const unsigned char *)val, 5);
        Atom at; int af; unsigned long ni, ba; unsigned char *__single data = ((unsigned char *__single)(NULL));
        XGetWindowProperty(d, root, a, 0, 100, False, XA_STRING, &at, &af,
                           &ni, &ba, &data);
        CHECK(ni == 5 && data && bytes_eq(data, "hello", 5));
        XFree(data);

        /* A TrueColor visual has no writable cells (clients then fall back
         * to XAllocColor). */
        unsigned long cells[2];
        CHECK(!XAllocColorCells(d, XDefaultColormap(d, 0), False, NULL, 0, cells, 2));

        /* Class 0 is StaticGray, not a wildcard. */
        XVisualInfo vi;
        CHECK(!XMatchVisualInfo(d, 0, 24, StaticGray, &vi));
        CHECK(XMatchVisualInfo(d, 0, 24, TrueColor, &vi));
        XColor scr, exact;
        CHECK(XAllocNamedColor(d, XDefaultColormap(d, 0), "red", &scr, &exact) &&
              exact.pixel == scr.pixel && scr.pixel == 0xff0000);

        /* An 8-element (pre-ICCCM-2) standard colormap reads back with the
         * rest zeroed, without reading past the property. */
        long old8[8] = { 0x21, 255, 65536, 255, 256, 255, 1, 0 };
        XChangeProperty(d, root, XA_RGB_DEFAULT_MAP, XA_RGB_COLOR_MAP, 32,
                        PropModeReplace, (unsigned char *)old8, 8);
        XStandardColormap sc;
        memset(&sc, 0xee, sizeof sc);
        CHECK(XGetStandardColormap(d, root, &sc, XA_RGB_DEFAULT_MAP));
        CHECK(sc.colormap == 0x21 && sc.red_max == 255 && sc.visualid == 0 &&
              sc.killid == 0);

        /* Text properties: UTF-8 by style, every string back (the last one
         * need not end in a NUL), nitems without the final NUL. */
        wchar_t w1[] = { 'a', 0xe9, 0x20ac, 0x1f600, 0 }, w2[] = { 'z', 0 };
        wchar_t *wl[2] = { w1, w2 };
        XTextProperty tp;
        CHECK(XwcTextListToTextProperty(d, wl, 2, XUTF8StringStyle, &tp) == Success);
        CHECK(tp.encoding == XInternAtom(d, "UTF8_STRING", False));
        CHECK(tp.nitems == 1 + 2 + 3 + 4 + 1 + 1);
        wchar_t **__single _Nullable back = NULL; int nback = 0;
        CHECK(XwcTextPropertyToTextList(d, &tp, &back, &nback) == Success);
        int wok = (nback == 2 && back != NULL);
        if (wok) {
            wchar_t *__single *__bidi_indexable bv =
                mw_xlib_wcs_list_view(back, (size_t)nback);
            wchar_t *s0 = bv[0];
            wchar_t *s1 = bv[1];
            wok = s0 && s1;
            if (wok) {
                const wchar_t *__bidi_indexable s0v = mw_xlib_wcs_view(s0);
                const wchar_t *__bidi_indexable s1v = mw_xlib_wcs_view(s1);
                const wchar_t *__bidi_indexable w1v = mw_xlib_wcs_view(w1);
                const wchar_t *__bidi_indexable w2v = mw_xlib_wcs_view(w2);
                if (!s0v || !s1v || !w1v || !w2v) {
                    wok = 0;
                } else {
                    for (int i = 0; wok && i < 5; i++)
                        if (s0v[i] != w1v[i]) wok = 0;
                    for (int i = 0; wok && i < 2; i++)
                        if (s1v[i] != w2v[i]) wok = 0;
                }
            }
        }
        CHECK(wok);
        if (back) XwcFreeStringList(mw_xlib_wcslist(back));
        XFree(tp.value);
        unsigned char fooname[3] = { 'f', 'o', 'o' };
        XTextProperty name = { fooname, XA_STRING, 8, 3 };
        char **__single _Nullable sl = NULL; int nsl = 0;
        if (XTextPropertyToStringList(&name, &sl, &nsl) &&
            nsl == 1 && sl) {
            char *__single *__bidi_indexable sv =
                mw_xlib_strlist_view(sl, (size_t)nsl);
            CHECK(sv[0] && strcmp(mw_xlib_cstr(sv[0]), "foo") == 0);
        } else CHECK(0);
        if (sl) XFreeStringList(mw_xlib_strlist(sl));
        if (XwcTextPropertyToTextList(d, &name, &back, &nback) == Success &&
            nback == 1 && back) {
            wchar_t *__single *__bidi_indexable bv =
                mw_xlib_wcs_list_view(back, (size_t)nback);
            const wchar_t *__bidi_indexable bw = mw_xlib_wcs_view(bv[0]);
            CHECK(bw && bw[0] == L'f');
        } else CHECK(0);
        if (back) XwcFreeStringList(mw_xlib_wcslist(back));

        /* Visual/screen sanity. */
        CHECK(XDefaultDepth(d, 0) == 24);
        CHECK(XDefaultVisual(d, 0)->class == TrueColor);

        /* Stacking changes.  XRaiseWindow used to read win->parent after
         * unlink_child() had already cleared it, so every call dereferenced
         * NULL -- and NEdit raises a document window the moment a file has
         * been loaded, which killed the application. */
        {
            Window p = XCreateSimpleWindow(d, root, 0, 0, 100, 100, 0, 0, 0);
            Window c1 = XCreateSimpleWindow(d, p, 0, 0, 10, 10, 0, 0, 0);
            Window c2 = XCreateSimpleWindow(d, p, 0, 0, 10, 10, 0, 0, 0);
            Window rr; int rx, ry; unsigned int rw, rh, rb, rd;
            XMapWindow(d, p);
            XMapWindow(d, c1);
            XMapWindow(d, c2);
            CHECK(XRaiseWindow(d, c1) == 1);
            CHECK(XLowerWindow(d, c1) == 1);
            CHECK(XRaiseWindow(d, c2) == 1);
            CHECK(XMoveResizeWindow(d, c2, 5, 6, 30, 40) == 1);
            CHECK(XGetGeometry(d, c2, &rr, &rx, &ry, &rw, &rh, &rb, &rd));
            CHECK(rx == 5 && ry == 6 && rw == 30 && rh == 40);
            XDestroyWindow(d, p);
        }

        /* Regression checks for review round 6:
         * - XGetWMNormalHints reports the full Xorg supplied-hint mask
         * - XGetWindowProperty on empty property returns non-NULL 1-byte NUL
         * - XUnionRectWithRegion with empty rect copies src to dest
         * - XrmGetResource handles name_str longer than class_str safely
         * - XParseGeometry edge cases match Xorg ParseGeom
         * - XCreateBitmapFromData / CoordModePrevious drawing */
        {
            Window tw = XCreateSimpleWindow(d, root, 0, 0, 64, 64, 0, 0, 0);
            XSizeHints sh;
            memset(&sh, 0, sizeof sh);
            sh.flags = PMinSize | PMaxSize;
            sh.min_width = 10; sh.min_height = 20;
            sh.max_width = 100; sh.max_height = 200;
            XSetWMNormalHints(d, tw, &sh);
            XSizeHints got; long sup = 0;
            memset(&got, 0, sizeof got);
            CHECK(XGetWMNormalHints(d, tw, &got, &sup) == 1);
            CHECK(sup == (USPosition | USSize | PAllHints |
                          PBaseSize | PWinGravity));

            Atom empty_prop = XInternAtom(d, "MW_EMPTY_PROP_TEST", False);
            XChangeProperty(d, tw, empty_prop, XA_STRING, 8, PropModeReplace,
                            (const unsigned char *)"", 0);
            Atom at; int af; unsigned long ni, ba; unsigned char *__single pd = ((unsigned char *__single)(NULL));
            CHECK(XGetWindowProperty(d, tw, empty_prop, 0, 10, False,
                                     XA_STRING, &at, &af, &ni, &ba, &pd) == Success);
            CHECK(at == XA_STRING && af == 8 && ni == 0 && pd != NULL && pd[0] == 0);
            XFree(pd);

            Region r1 = XCreateRegion(), r2 = XCreateRegion();
            XRectangle non_empty = { 10, 20, 30, 40 }, empty_r = { 0, 0, 0, 0 }, box;
            XUnionRectWithRegion(&non_empty, r1, r1);
            XUnionRectWithRegion(&empty_r, r1, r2);
            XClipBox(r2, &box);
            CHECK(box.x == 10 && box.y == 20 && box.width == 30 && box.height == 40);
            XDestroyRegion(r1); XDestroyRegion(r2);

            XrmDatabase rdb = XrmGetStringDatabase("a.b.c.d: ok\n");
            char *__single _Nullable rt = NULL; XrmValue rv;
            CHECK(XrmGetResource(rdb, "a.b.c.d", "A", &rt, &rv) &&
                  rv.addr &&
                  strcmp(mw_xlib_cstr(rv.addr), "ok") == 0);
            XrmDestroyDatabase(rdb);

            int gx = 0, gy = 0; unsigned int gw = 0, gh = 0;
            CHECK(XParseGeometry("X100", &gx, &gy, &gw, &gh) == 0);
            CHECK(XParseGeometry("+-10+20", &gx, &gy, &gw, &gh) ==
                  (XValue | YValue) && gx == -10 && gy == 20);
            CHECK(XParseGeometry("--10+20", &gx, &gy, &gw, &gh) ==
                  (XValue | YValue | XNegative) && gx == 10 && gy == 20);

            /* Direct bitmap write + CoordModePrevious. */
            static const char bits[2] = { 0x05, 0x02 }; /* row0: x=0,2; row1: x=1 */
            Pixmap bm = XCreateBitmapFromData(d, tw, bits, 4, 2);
            XImage *__single bi = ((XImage *__single)(XGetImage(d, bm, 0, 0, 4, 2, AllPlanes, ZPixmap)));
            CHECK(bi && XGetPixel(bi, 0, 0) == 1 && XGetPixel(bi, 1, 0) == 0 &&
                  XGetPixel(bi, 2, 0) == 1 && XGetPixel(bi, 1, 1) == 1);
            if (bi) XDestroyImage(bi);
            XFreePixmap(d, bm);

            Pixmap pm = XCreatePixmap(d, tw, 32, 32, 24);
            GC gc = XCreateGC(d, pm, 0, NULL);
            XSetForeground(d, gc, 0x000000);
            XFillRectangle(d, pm, gc, 0, 0, 32, 32);
            XSetForeground(d, gc, 0x00ff00);
            XPoint pts[3] = { { 5, 5 }, { 10, 0 }, { 0, 10 } };
            XDrawPoints(d, pm, gc, pts, 3, CoordModePrevious);
            XImage *__single pi = ((XImage *__single)(XGetImage(d, pm, 0, 0, 32, 32, AllPlanes, ZPixmap)));
            CHECK(pi && (XGetPixel(pi, 5, 5) & 0xffffff) == 0x00ff00 &&
                  (XGetPixel(pi, 15, 5) & 0xffffff) == 0x00ff00 &&
                  (XGetPixel(pi, 15, 15) & 0xffffff) == 0x00ff00);
            if (pi) XDestroyImage(pi);
            XFreeGC(d, gc);
            XFreePixmap(d, pm);
            XDestroyWindow(d, tw);
        }

        /* ABI additions: real implementations of previously missing exports. */
        {
            Window root = XDefaultRootWindow(d);
            CHECK(XAllPlanes() == ~0UL);
            CHECK(KeySymToUcs4(XK_A) == 'A');
            CHECK(KeySymToUcs4(XK_EuroSign) == 0x20ac);
            CHECK(XDefaultString() != NULL);
            CHECK(XLocaleOfFontSet(NULL) != NULL);
            CHECK(!XContextDependentDrawing(NULL));
            CHECK(!XContextualDrawing(NULL));
            CHECK(!XDirectionalDependentDrawing(NULL));

            /* Call the exported XImage functions directly (not the macros). */
            Pixmap pm = XCreatePixmap(d, root, 8, 8, 24);
            XImage *__single im = ((XImage *__single)(XGetImage(d, pm, 0, 0, 8, 8, AllPlanes, ZPixmap)));
            CHECK(im != NULL);
            if (im) {
                (XPutPixel)(im, 2, 3, 0x112233);
                CHECK(((XGetPixel)(im, 2, 3) & 0xffffff) == 0x112233);
                (XAddPixel)(im, 1);
                CHECK(((XGetPixel)(im, 2, 3) & 0xffffff) == 0x112234);
                XImage *__single sub = ((XImage *__single)((XSubImage)(im, 2, 3, 2, 2)));
                CHECK(sub != NULL && ((XGetPixel)(sub, 0, 0) & 0xffffff) == 0x112234);
                if (sub) (XDestroyImage)(sub);
                (XDestroyImage)(im);
            }
            XFreePixmap(d, pm);

            /* Modifier map creation, insertion (including growth), deletion. */
            XModifierKeymap *__single _Nullable mmp = XNewModifiermap(1);
            CHECK(mmp && mmp->max_keypermod == 1);
            if (!mmp) return 1;
            XModifierKeymap *mm = mmp;
            mmp = XInsertModifiermapEntry(mm, 50, ShiftMapIndex);
            if (!mmp) return 1;
            mm = mmp;
            mmp = XInsertModifiermapEntry(mm, 62, ShiftMapIndex);
            if (!mmp) return 1;
            mm = mmp;
            CHECK(mm->max_keypermod == 2);
            KeyCode *__bidi_indexable mk = modifier_keys(mm);
            CHECK(mk[ShiftMapIndex * 2 + 0] == 50);
            CHECK(mk[ShiftMapIndex * 2 + 1] == 62);
            mmp = XDeleteModifiermapEntry(mm, 50, ShiftMapIndex);
            if (!mmp) return 1;
            mm = mmp;
            mk = modifier_keys(mm);
            CHECK(mk[ShiftMapIndex * 2 + 0] == 0);
            XFreeModifiermap(mm);

            /* XRotateWindowProperties. */
            Window rw = XCreateSimpleWindow(d, root, 0, 0, 10, 10, 0, 0, 0);
            Atom pa = XInternAtom(d, "_MW_ROT_A", False);
            Atom pb = XInternAtom(d, "_MW_ROT_B", False);
            Atom pc = XInternAtom(d, "_MW_ROT_C", False);
            XChangeProperty(d, rw, pa, XA_STRING, 8, PropModeReplace, (const unsigned char *)"A", 1);
            XChangeProperty(d, rw, pb, XA_STRING, 8, PropModeReplace, (const unsigned char *)"B", 1);
            XChangeProperty(d, rw, pc, XA_STRING, 8, PropModeReplace, (const unsigned char *)"C", 1);
            Atom rot[3] = { pa, pb, pc };
            XRotateWindowProperties(d, rw, rot, 3, 1);
            Atom at; int af; unsigned long ni, ba; unsigned char *__single val = ((unsigned char *__single)(NULL));
            XGetWindowProperty(d, rw, pb, 0, 4, False, XA_STRING, &at, &af, &ni, &ba, &val);
            CHECK(val && ni == 1 && val[0] == 'A');
            XFree(val);
            XDestroyWindow(d, rw);

            /* XDrawText and XQueryTextExtents. */
            Pixmap tpm = XCreatePixmap(d, root, 64, 32, 24);
            GC tgc = XCreateGC(d, tpm, 0, NULL);
            char hitxt[3] = "Hi", bangtxt[2] = "!";
            XTextItem items[2] = {
                { hitxt, 2, 0, None },
                { bangtxt, 1, 2, None },
            };
            CHECK(XDrawText(d, tpm, tgc, 2, 16, items, 2) == 1);
            int dir = 0, asc = 0, desc = 0; XCharStruct ov;
            CHECK(XQueryTextExtents(d, XGContextFromGC(tgc), "Hi", 2,
                                    &dir, &asc, &desc, &ov) == 1 && ov.width > 0);
            XFreeGC(d, tgc);
            XFreePixmap(d, tpm);

            /* Extension list, Xpermalloc, XKB helpers. */
            XExtData e1 = { 1, NULL, NULL, NULL }, e2 = { 2, NULL, NULL, NULL };
            XExtData *__single elist = ((XExtData *__single)(NULL));
            CHECK(XAddToExtensionList(&elist, &e1) == 1);
            CHECK(XAddToExtensionList(&elist, &e2) == 1 && elist == &e2 && elist->next == &e1);
            char *__single _Nullable perm = Xpermalloc(16);
            CHECK(perm != NULL);
            if (perm) free(perm);
            CHECK(XkbToControl('a') == 1 && XkbToControl('?') == 0x7f);
            KeySym ks_a = XK_a; char kbuf[8] = {0}; int kextra = 0;
            CHECK(XkbTranslateKeySym(d, &ks_a, ControlMask, kbuf, sizeof kbuf, &kextra) == 1
                  && kbuf[0] == 1);
            Bool dar_sup = False;
            CHECK(XkbGetDetectableAutoRepeat(d, &dar_sup) && dar_sup);
            unsigned int rdel = 0, rint = 0;
            CHECK(XkbGetAutoRepeatRate(d, XkbUseCoreKbd, &rdel, &rint) && rdel > 0 && rint > 0);
        }

        run_display_checks(d);
        XCloseDisplay(d);
        mw_env_restore(&env_saved);
    } else {
        mw_env_restore(&env_saved);
        return mw_no_display();
    }

    return mw_test_done();
}
