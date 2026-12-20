/* test_differential_display.c — display-backed behavioural comparison target.
 *
 * Compiled once against the system Xorg libX11 (run against a real X server)
 * and once against this tree's libX11 (run against the headless compositor).
 * Both runs must emit byte-identical output. */
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/Xatom.h>
#include <X11/Xresource.h>
#include <X11/keysym.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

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

static Bool match_cm_val(Display *d, XEvent *ev, XPointer arg)
{
    (void)d;
    return ev->type == ClientMessage && ev->xclient.data.l[0] == *(long *)arg;
}

static void check_drawing_and_gc(Display *d, Window root, int s)
{
    Visual *vis = DefaultVisual(d, s);
    int depth = DefaultDepth(d, s);
    Pixmap pm = XCreatePixmap(d, root, 48, 48, depth);
    GC gc = XCreateGC(d, pm, 0, NULL);

    /* XDrawRectangle (w+1)x(h+1), XDrawRectangles, XFillRectangles */
    XSetState(d, gc, 0x000000, 0x000000, GXcopy, AllPlanes);
    XFillRectangle(d, pm, gc, 0, 0, 48, 48);
    XSetForeground(d, gc, 0xFFFFFF);
    XDrawRectangle(d, pm, gc, 2, 2, 6, 6);
    XRectangle drs[2] = { { 12, 2, 4, 4 }, { 20, 2, 4, 4 } };
    XDrawRectangles(d, pm, gc, drs, 2);
    XRectangle frs[2] = { { 28, 2, 4, 4 }, { 34, 2, 4, 4 } };
    XSetForeground(d, gc, 0x00FF00);
    XFillRectangles(d, pm, gc, frs, 2);

    /* XDrawPoint, XDrawPoints, XDrawLines, XDrawSegments */
    XSetForeground(d, gc, 0x112233);
    XDrawPoint(d, pm, gc, 0, 12);
    XPoint pts[3] = { { 2, 12 }, { 2, 0 }, { 0, 2 } };
    XDrawPoints(d, pm, gc, pts, 3, CoordModePrevious);
    XPoint lpts[3] = { { 10, 12 }, { 6, 0 }, { 0, 4 } };
    XDrawLines(d, pm, gc, lpts, 3, CoordModePrevious);
    XSegment segs[1] = { { 22, 12, 26, 12 } };
    XDrawSegments(d, pm, gc, segs, 1);

    /* XFillArc (ArcPieSlice / ArcChord) & XFillPolygon */
    XSetArcMode(d, gc, ArcPieSlice);
    XSetForeground(d, gc, 0xFF0000);
    XFillArc(d, pm, gc, 2, 20, 14, 14, 0, 360 * 64);
    XSetFillRule(d, gc, WindingRule);
    XPoint poly[4] = { { 20, 20 }, { 28, 20 }, { 28, 28 }, { 20, 28 } };
    XSetForeground(d, gc, 0x0000FF);
    XFillPolygon(d, pm, gc, poly, 4, Convex, CoordModeOrigin);

    /* XSetRegion & XSetClipMask */
    Region clipr = XCreateRegion();
    XRectangle cr = { 32, 20, 6, 6 };
    XUnionRectWithRegion(&cr, clipr, clipr);
    XSetRegion(d, gc, clipr);
    XSetForeground(d, gc, 0xABCDEF);
    XFillRectangle(d, pm, gc, 30, 18, 12, 12);
    XSetClipMask(d, gc, None);
    XDestroyRegion(clipr);

    XSync(d, False);
    XImage *img = XGetImage(d, pm, 0, 0, 48, 48, AllPlanes, ZPixmap);
    if (img) {
        printf("draw2.rect=%d,%d,%d,%d,%d\n",
               (XGetPixel(img, 2, 2) & 0xFFFFFFUL) == 0xFFFFFF,
               (XGetPixel(img, 8, 8) & 0xFFFFFFUL) == 0xFFFFFF,
               (XGetPixel(img, 16, 6) & 0xFFFFFFUL) == 0xFFFFFF,
               (XGetPixel(img, 30, 4) & 0xFFFFFFUL) == 0x00FF00,
               (XGetPixel(img, 36, 4) & 0xFFFFFFUL) == 0x00FF00);
        printf("draw2.pts_lines=%d,%d,%d,%d\n",
               (XGetPixel(img, 0, 12) & 0xFFFFFFUL) == 0x112233,
               (XGetPixel(img, 4, 14) & 0xFFFFFFUL) == 0x112233,
               (XGetPixel(img, 14, 12) & 0xFFFFFFUL) == 0x112233,
               (XGetPixel(img, 24, 12) & 0xFFFFFFUL) == 0x112233);
        printf("draw2.arc_poly_clip=%d,%d,%d,%d,%d\n",
               (XGetPixel(img, 9, 27) & 0xFFFFFFUL) == 0xFF0000,
               (XGetPixel(img, 2, 20) & 0xFFFFFFUL) == 0x000000,
               (XGetPixel(img, 24, 24) & 0xFFFFFFUL) == 0x0000FF,
               (XGetPixel(img, 34, 22) & 0xFFFFFFUL) == 0xABCDEF,
               (XGetPixel(img, 30, 18) & 0xFFFFFFUL) == 0x000000);
        XImage *sub = XSubImage(img, 28, 2, 4, 4);
        if (sub) {
            XAddPixel(sub, 1);
            printf("draw2.sub_add=0x%06lx\n", XGetPixel(sub, 1, 1) & 0xFFFFFFUL);
            XDestroyImage(sub);
        }
        XDestroyImage(img);
    }

    /* All 16 GX raster ops + plane_mask */
    printf("draw2.gx=");
    for (int op = 0; op < 16; op++) {
        XSetFunction(d, gc, GXcopy);
        XSetForeground(d, gc, 0x336699);
        XFillRectangle(d, pm, gc, 0, 0, 4, 4);
        XSetFunction(d, gc, op);
        XSetForeground(d, gc, 0xF0F0F0);
        XFillRectangle(d, pm, gc, 0, 0, 4, 4);
        XSync(d, False);
        img = XGetImage(d, pm, 0, 0, 4, 4, AllPlanes, ZPixmap);
        printf("%s%06lx", op ? "," : "", img ? (XGetPixel(img, 1, 1) & 0xFFFFFFUL) : 0UL);
        if (img) XDestroyImage(img);
    }
    putchar('\n');
    XSetFunction(d, gc, GXcopy);
    XSetForeground(d, gc, 0x112233);
    XFillRectangle(d, pm, gc, 0, 0, 8, 8);
    XSetPlaneMask(d, gc, 0x00FF00);
    XSetForeground(d, gc, 0xAABBCC);
    XFillRectangle(d, pm, gc, 0, 0, 8, 8);
    XSetPlaneMask(d, gc, AllPlanes);
    XSync(d, False);
    img = XGetImage(d, pm, 0, 0, 8, 8, AllPlanes, ZPixmap);
    printf("draw2.planemask=0x%06lx\n", img ? (XGetPixel(img, 2, 2) & 0xFFFFFFUL) : 0UL);
    if (img) XDestroyImage(img);

    /* XCopyArea self-copy + NoExpose + XCopyPlane + XYBitmap XPutImage + XGetSubImage */
    XSetForeground(d, gc, 0x110000);
    XFillRectangle(d, pm, gc, 0, 0, 8, 8);
    XSetForeground(d, gc, 0x002200);
    XFillRectangle(d, pm, gc, 8, 0, 8, 8);
    XSync(d, True);
    XSetGraphicsExposures(d, gc, True);
    XCopyArea(d, pm, pm, gc, 0, 0, 16, 8, 4, 0);
    XSync(d, False);
    XEvent ev;
    int got_ne = XCheckTypedEvent(d, NoExpose, &ev);
    XSetGraphicsExposures(d, gc, False);
    img = XGetImage(d, pm, 0, 0, 24, 8, AllPlanes, ZPixmap);
    printf("draw2.selfcopy=ne:%d,0x%06lx,0x%06lx\n", got_ne,
           img ? (XGetPixel(img, 4, 4) & 0xFFFFFFUL) : 0UL,
           img ? (XGetPixel(img, 14, 4) & 0xFFFFFFUL) : 0UL);
    if (img) XDestroyImage(img);

    unsigned char bm_bits[] = { 0x55, 0xAA };
    Pixmap bm = XCreateBitmapFromData(d, root, (const char *)bm_bits, 8, 2);
    XSetForeground(d, gc, 0xFFFFFF);
    XSetBackground(d, gc, 0x112233);
    XCopyPlane(d, bm, pm, gc, 0, 0, 8, 2, 0, 36, 1);
    XImage *xyb = XCreateImage(d, vis, 1, XYBitmap, 0, (char *)bm_bits, 8, 2, 8, 1);
    xyb->bitmap_bit_order = LSBFirst;
    xyb->byte_order = LSBFirst;
    XInitImage(xyb);
    XPutImage(d, pm, gc, xyb, 1, 0, 10, 36, 4, 1);
    xyb->data = NULL;
    XDestroyImage(xyb);
    XImage *dst_im = XCreateImage(d, vis, depth, ZPixmap, 0,
                                  calloc(16 * 16, 4), 16, 16, 32, 0);
    XImage *sub_ret = XGetSubImage(d, pm, 0, 36, 14, 2, AllPlanes, ZPixmap, dst_im, 0, 0);
    printf("draw2.plane_xybm=%d,0x%06lx,0x%06lx,0x%06lx\n", sub_ret == dst_im,
           XGetPixel(dst_im, 0, 0) & 0xFFFFFFUL,
           XGetPixel(dst_im, 1, 0) & 0xFFFFFFUL,
           XGetPixel(dst_im, 10, 0) & 0xFFFFFFUL);
    XDestroyImage(dst_im);

    /* FillTiled + FillOpaqueStippled + XCreatePixmapFromBitmapData */
    Pixmap tile = XCreatePixmapFromBitmapData(d, root, (char *)bm_bits, 8, 2,
                                              0x224466, 0x664422, depth);
    XSetTSOrigin(d, gc, 0, 0);
    XSetTile(d, gc, tile);
    XSetFillStyle(d, gc, FillTiled);
    XFillRectangle(d, pm, gc, 0, 40, 8, 4);
    XSetFillStyle(d, gc, FillSolid);
    XSync(d, False);
    img = XGetImage(d, pm, 0, 40, 8, 4, AllPlanes, ZPixmap);
    printf("draw2.tile=0x%06lx,0x%06lx\n",
           img ? (XGetPixel(img, 0, 0) & 0xFFFFFFUL) : 0UL,
           img ? (XGetPixel(img, 1, 0) & 0xFFFFFFUL) : 0UL);
    if (img) XDestroyImage(img);

    /* XCopyGC */
    GC gc2 = XCreateGC(d, pm, 0, NULL);
    XSetForeground(d, gc, 0x654321);
    XSetLineAttributes(d, gc, 4, LineOnOffDash, CapRound, JoinBevel);
    XCopyGC(d, gc, GCForeground | GCLineWidth | GCLineStyle | GCCapStyle | GCJoinStyle, gc2);
    XGCValues gv;
    memset(&gv, 0, sizeof gv);
    XGetGCValues(d, gc2, GCForeground | GCLineWidth | GCLineStyle | GCCapStyle | GCJoinStyle, &gv);
    printf("draw2.copygc=0x%lx,%d,%d,%d,%d\n",
           gv.foreground, gv.line_width, gv.line_style, gv.cap_style, gv.join_style);

    XFreeGC(d, gc2);
    XFreePixmap(d, tile);
    XFreePixmap(d, bm);
    XFreeGC(d, gc);
    XFreePixmap(d, pm);
}

static void check_colors_visuals_fonts(Display *d, Window root, int s)
{
    Colormap cm = DefaultColormap(d, s);
    Visual *vis = DefaultVisual(d, s);
    int depth = DefaultDepth(d, s);

    /* Extended XParseColor, XLookupColor, XAllocNamedColor, XQueryColor(s) */
    const char *cs[] = { "#f0a", "#123456789abc", "rgb:ff/00/80", "dark slate gray" };
    for (size_t i = 0; i < sizeof cs / sizeof cs[0]; i++) {
        XColor c = {0};
        Status ok = XParseColor(d, cm, cs[i], &c);
        printf("color2.p%zu=%d,%04x,%04x,%04x\n", i, ok, c.red, c.green, c.blue);
    }
    XColor ex = {0}, sc = {0};
    Status lok = XLookupColor(d, cm, "red", &ex, &sc);
    XColor an_s = {0}, an_e = {0};
    Status aok = XAllocNamedColor(d, cm, "blue", &an_s, &an_e);
    XColor qcs[2];
    memset(qcs, 0, sizeof qcs);
    qcs[0].pixel = sc.pixel;
    qcs[1].pixel = an_s.pixel;
    XQueryColors(d, cm, qcs, 2);
    printf("color2.lookup_query=%d,%d,%04x,%04x\n", lok, aok, qcs[1].red, qcs[1].blue);

    /* Visuals & Colormap */
    XVisualInfo vi;
    Status mv = XMatchVisualInfo(d, s, depth, TrueColor, &vi);
    XVisualInfo tmpl = {0};
    tmpl.screen = s; tmpl.class = TrueColor;
    int nv = 0;
    XVisualInfo *vl = XGetVisualInfo(d, VisualScreenMask | VisualClassMask, &tmpl, &nv);
    printf("vis.match=%d,list=%d\n", mv != 0, vl != NULL && nv > 0);
    if (vl) XFree(vl);
    Colormap cm2 = XCreateColormap(d, root, vis, AllocNone);
    printf("cmap.create=%d\n", cm2 != None);
    if (cm2) XFreeColormap(d, cm2);

    /* Fonts & UTF8/MB text properties */
    XFontStruct *fs = XLoadQueryFont(d, "fixed");
    printf("font.fixed=%d\n", fs != NULL);
    if (fs) {
        int tw = XTextWidth(fs, "Hello", 5);
        int dir = 0, asc = 0, desc = 0;
        XCharStruct ov = {0};
        XTextExtents(fs, "Hello", 5, &dir, &asc, &desc, &ov);
        printf("font.ext=%d,%d,%d\n", tw > 0, asc > 0, ov.width == tw);
        XFreeFont(d, fs);
    }
    char *ulist[2] = { (char *)"hello", (char *)"caf\xc3\xa9" };
    XTextProperty utp = {0};
    int ur = Xutf8TextListToTextProperty(d, ulist, 2, XUTF8StringStyle, &utp);
    char **uback = NULL; int ucnt = 0;
    int ubr = Xutf8TextPropertyToTextList(d, &utp, &uback, &ucnt);
    printf("utf8.tp=%d,%d,%d,%d\n", ur, ubr, ucnt,
           ucnt == 2 && uback && strcmp(uback[0], "hello") == 0 && strcmp(uback[1], "caf\xc3\xa9") == 0);
    if (uback) XFreeStringList(uback);
    if (utp.value) XFree(utp.value);

    /* Best sizes & cursors & WMGeometry & misc */
    unsigned int bw = 0, bh = 0;
    Status bs1 = XQueryBestSize(d, TileShape, root, 16, 16, &bw, &bh);
    Status bs2 = XQueryBestTile(d, root, 16, 16, &bw, &bh);
    Status bs3 = XQueryBestStipple(d, root, 16, 16, &bw, &bh);
    Status bs4 = XQueryBestCursor(d, root, 16, 16, &bw, &bh);
    printf("bestsize=%d,%d,%d,%d,%d\n", bs1 != 0, bs2 != 0, bs3 != 0, bs4 != 0, bw > 0 && bh > 0);

    Cursor fc = XCreateFontCursor(d, 2);
    static const unsigned char cb[2] = { 0xFF, 0xFF };
    Pixmap cbm = XCreateBitmapFromData(d, root, (const char *)cb, 8, 2);
    XColor cfg = { 0, 0xFFFF, 0xFFFF, 0xFFFF, 7, 0 }, cbg = { 0, 0, 0, 0, 7, 0 };
    Cursor pc = XCreatePixmapCursor(d, cbm, cbm, &cfg, &cbg, 1, 1);
    printf("cursor.create=%d,%d\n", fc != None, pc != None);
    XFreeCursor(d, pc);
    XFreeCursor(d, fc);
    XFreePixmap(d, cbm);

    XSizeHints hints = {0};
    hints.flags = PBaseSize | PResizeInc;
    hints.base_width = 10; hints.base_height = 20;
    hints.width_inc = 8; hints.height_inc = 16;
    int gx = 0, gy = 0, gw = 0, gh = 0, grav = 0;
    int gm = XWMGeometry(d, s, "80x24+15+25", "40x12+0+0", 2, &hints,
                         &gx, &gy, &gw, &gh, &grav);
    printf("wmgeom=%d,%d,%d,%d,%d,%d\n", gm, gx, gy, gw, gh, grav);

    /* XrmGetDatabase / XrmSetDatabase */
    XrmInitialize();
    XrmDatabase my_db = XrmGetStringDatabase("diff.key: val\n");
    XrmSetDatabase(d, my_db);
    printf("xrm.dispdb=%d\n", XrmGetDatabase(d) == my_db);

    /* XListExtensions / XGrabServer / XUngrabServer */
    int next = 0;
    char **exts = XListExtensions(d, &next);
    printf("exts.list=%d\n", exts != NULL && next > 0);
    if (exts) XFreeExtensionList(exts);
    XGrabServer(d);
    XUngrabServer(d);
    XSync(d, False);
}

static void check_remaining_core(Display *d, Window root, int s)
{
    int depth = DefaultDepth(d, s);
    Pixmap pm = XCreatePixmap(d, root, 48, 48, depth);
    GC gc = XCreateGC(d, pm, 0, NULL);

    /* FillStippled & FillOpaqueStippled */
    unsigned char st_bits[] = { 0x55, 0xAA };
    Pixmap stip = XCreateBitmapFromData(d, root, (const char *)st_bits, 8, 2);
    XSetForeground(d, gc, 0x000000);
    XFillRectangle(d, pm, gc, 0, 0, 48, 48);
    XSetStipple(d, gc, stip);
    XSetTSOrigin(d, gc, 0, 0);
    XSetForeground(d, gc, 0xFF0000);
    XSetBackground(d, gc, 0x0000FF);
    XSetFillStyle(d, gc, FillOpaqueStippled);
    XFillRectangle(d, pm, gc, 0, 0, 8, 4);
    XSetForeground(d, gc, 0x00FF00);
    XSetFillStyle(d, gc, FillStippled);
    XFillRectangle(d, pm, gc, 10, 0, 8, 4);
    XSetFillStyle(d, gc, FillSolid);

    /* XDrawArc, XDrawArcs, XFillArcs */
    XSetForeground(d, gc, 0xFFFFFF);
    XDrawArc(d, pm, gc, 2, 10, 12, 12, 0, 360 * 64);
    XArc arcs[2] = { { 20, 10, 8, 8, 0, 360 * 64 }, { 32, 10, 8, 8, 0, 360 * 64 } };
    XDrawArcs(d, pm, gc, arcs, 2);
    XSetForeground(d, gc, 0x00FFFF);
    XFillArcs(d, pm, gc, arcs, 2);

    /* XDrawString, XDrawImageString, XDrawText */
    XFontStruct *fs = XLoadQueryFont(d, "fixed");
    if (fs) {
        XSetFont(d, gc, fs->fid);
        XSetForeground(d, gc, 0xFFFFFF);
        XSetBackground(d, gc, 0x223344);
        XDrawImageString(d, pm, gc, 2, 36, "A", 1);
        XDrawString(d, pm, gc, 16, 36, "B", 1);
        XTextItem ti = { (char *)"C", 1, 0, None };
        XDrawText(d, pm, gc, 30, 36, &ti, 1);

        int dir = 0, asc = 0, desc = 0;
        XCharStruct ov = {0};
        XQueryTextExtents(d, fs->fid, "Hi", 2, &dir, &asc, &desc, &ov);
        XFontStruct *qf = XQueryFont(d, fs->fid);
        printf("font2.qext=%d,%d,qfont=%d\n", ov.width > 0, asc > 0, qf != NULL);
        if (qf) XFreeFontInfo(NULL, qf, 1);
        XFreeFont(d, fs);
    }
    int nfonts = 0;
    char **flist = XListFonts(d, "*", 8, &nfonts);
    printf("font2.list=%d\n", flist != NULL && nfonts > 0);
    if (flist) XFreeFontNames(flist);

    XSync(d, False);
    XImage *img = XGetImage(d, pm, 0, 0, 48, 48, AllPlanes, ZPixmap);
    if (img) {
        printf("core2.stip=0x%06lx,0x%06lx,0x%06lx,0x%06lx\n",
               XGetPixel(img, 0, 0) & 0xFFFFFFUL,
               XGetPixel(img, 1, 0) & 0xFFFFFFUL,
               XGetPixel(img, 10, 0) & 0xFFFFFFUL,
               XGetPixel(img, 11, 0) & 0xFFFFFFUL);
        printf("core2.arcs=%d,%d\n",
               (XGetPixel(img, 24, 14) & 0xFFFFFFUL) == 0x00FFFF,
               (XGetPixel(img, 36, 14) & 0xFFFFFFUL) == 0x00FFFF);
        /* ImageString background box at (2, 36 - asc) should have bg or fg, not 0 */
        int any_bg_or_fg = 0;
        for (int yy = 24; yy < 38; yy++)
            for (int xx = 2; xx < 10; xx++)
                if ((XGetPixel(img, xx, yy) & 0xFFFFFFUL) == 0x223344) any_bg_or_fg = 1;
        printf("core2.imgstr_bg=%d\n", any_bg_or_fg);
        XDestroyImage(img);
    }
    XFreePixmap(d, stip);
    XFreeGC(d, gc);
    XFreePixmap(d, pm);

    /* Keyboard mapping & keysym/keycode roundtrip */
    int min_kc = 0, max_kc = 0;
    XDisplayKeycodes(d, &min_kc, &max_kc);
    int kpk = 0;
    KeySym *km = XGetKeyboardMapping(d, (KeyCode)min_kc, max_kc - min_kc + 1, &kpk);
    XModifierKeymap *mm = XGetModifierMapping(d);
    KeyCode kc_a = XKeysymToKeycode(d, XK_a);
    XKeyEvent kev = {0};
    kev.type = KeyPress; kev.display = d; kev.keycode = kc_a;
    KeySym back_a = XLookupKeysym(&kev, 0);
    printf("kbd.map=%d,%d,%d,%d\n",
           min_kc >= 8 && max_kc <= 255, km != NULL && kpk > 0,
           mm != NULL && mm->max_keypermod > 0, kc_a != 0 && back_a == XK_a);
    if (km) XFree(km);
    if (mm) XFreeModifiermap(mm);

    /* Xmb & Xwc text properties */
    char *mblist[2] = { (char *)"one", (char *)"two" };
    XTextProperty mbtp = {0};
    int mbr = XmbTextListToTextProperty(d, mblist, 2, XStringStyle, &mbtp);
    char **mbback = NULL; int mbcnt = 0;
    int mbbr = XmbTextPropertyToTextList(d, &mbtp, &mbback, &mbcnt);
    printf("mb.tp=%d,%d,%d,%d\n", mbr, mbbr, mbcnt,
           mbcnt == 2 && mbback && strcmp(mbback[0], "one") == 0 && strcmp(mbback[1], "two") == 0);
    if (mbback) XFreeStringList(mbback);
    if (mbtp.value) XFree(mbtp.value);

    wchar_t *wclist[2] = { (wchar_t *)L"alpha", (wchar_t *)L"beta" };
    XTextProperty wctp = {0};
    int wcr = XwcTextListToTextProperty(d, wclist, 2, XStringStyle, &wctp);
    wchar_t **wcback = NULL; int wccnt = 0;
    int wcbr = XwcTextPropertyToTextList(d, &wctp, &wcback, &wccnt);
    printf("wc.tp=%d,%d,%d,%d\n", wcr, wcbr, wccnt,
           wccnt == 2 && wcback && wcscmp(wcback[0], L"alpha") == 0 && wcscmp(wcback[1], L"beta") == 0);
    if (wcback) XwcFreeStringList(wcback);
    if (wctp.value) XFree(wctp.value);

    /* Window lifecycle: XMapRaised, XRestackWindows, XRaiseWindow, XLowerWindow,
     * XCirculateSubwindowsUp/Down, XUnmapSubwindows, XDestroySubwindows,
     * XSetWindowBackgroundPixmap(ParentRelative), XCheckMaskEvent, XCheckWindowEvent,
     * property error & nonexistent delete. */
    XSetWindowAttributes swa = {0};
    swa.override_redirect = True;
    swa.event_mask = StructureNotifyMask | SubstructureNotifyMask | PropertyChangeMask;
    Window par = XCreateWindow(d, root, 0, 0, 60, 60, 0, CopyFromParent, InputOutput,
                               CopyFromParent, CWOverrideRedirect | CWEventMask, &swa);
    Window w1 = XCreateSimpleWindow(d, par, 0, 0, 30, 30, 0, 0, 0);
    Window w2 = XCreateSimpleWindow(d, par, 10, 10, 30, 30, 0, 0, 0);
    XSetWindowBackgroundPixmap(d, w1, ParentRelative);
    XMapWindow(d, par);
    XMapRaised(d, w1);
    XMapRaised(d, w2);
    Window restack[2] = { w1, w2 };
    XRestackWindows(d, restack, 2);
    XLowerWindow(d, w1);
    XRaiseWindow(d, w1);
    XCirculateSubwindowsDown(d, par);
    XCirculateSubwindowsUp(d, par);
    XSync(d, True);

    /* XCheckMaskEvent & XCheckWindowEvent */
    Atom dummy = XInternAtom(d, "MW_DIFF_DUMMY", False);
    XChangeProperty(d, par, dummy, XA_STRING, 8, PropModeReplace, (unsigned char *)"x", 1);
    XSync(d, False);
    XEvent ev;
    int got_we = XCheckWindowEvent(d, par, PropertyChangeMask, &ev);
    XDeleteProperty(d, par, dummy);
    XSync(d, False);
    int got_me = XCheckMaskEvent(d, PropertyChangeMask, &ev);
    /* Deleting again must not emit PropertyNotify */
    XDeleteProperty(d, par, dummy);
    XSync(d, False);
    int got_dup_del = XCheckWindowEvent(d, par, PropertyChangeMask, &ev);
    printf("ev2.mask_win=%d,%d,%d\n", got_we, got_me, got_dup_del);

    /* Property validation errors: bad format (BadValue) & rotate missing (BadMatch) */
    XSetErrorHandler(error_handler);
    last_error = 0;
    XChangeProperty(d, par, dummy, XA_STRING, 24, PropModeReplace, (unsigned char *)"x", 1);
    XSync(d, False);
    printf("err2.badfmt=%d\n", last_error);
    Atom a_ok = XInternAtom(d, "MW_DIFF_ROTOK", False);
    XChangeProperty(d, par, a_ok, XA_STRING, 8, PropModeReplace, (unsigned char *)"y", 1);
    Atom rot2[2] = { a_ok, dummy };
    last_error = 0;
    XRotateWindowProperties(d, par, rot2, 2, 1);
    XSync(d, False);
    printf("err2.rotmiss=%d\n", last_error);
    XSetErrorHandler(NULL);

    XUnmapSubwindows(d, par);
    XDestroySubwindows(d, par);
    XSync(d, False);
    Window qr = 0, qp = 0, *qkids = NULL; unsigned int qn = 0;
    XQueryTree(d, par, &qr, &qp, &qkids, &qn);
    printf("win2.destroysub=%u\n", qn);
    if (qkids) XFree(qkids);
    XDestroyWindow(d, par);
    XSync(d, False);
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

    /* Extended core Xlib checks: drawing/GC/images, colors/visuals/fonts,
     * ICCCM/properties/event predicates. */
    check_drawing_and_gc(d, root, s);
    check_colors_visuals_fonts(d, root, s);
    check_remaining_core(d, root, s);

    /* Event queue predicates (XEventsQueued, XCheckIfEvent, XPeekIfEvent, XPutBackEvent). */
    XSetWindowAttributes qswa = {0};
    qswa.override_redirect = True;
    qswa.event_mask = StructureNotifyMask | PropertyChangeMask;
    Window qw = XCreateWindow(d, root, 0, 0, 40, 40, 0, CopyFromParent, InputOutput,
                              CopyFromParent, CWOverrideRedirect | CWEventMask, &qswa);
    XSync(d, True);
    XEvent cm1 = {0}, cm2 = {0};
    cm1.xclient.type = ClientMessage; cm1.xclient.window = qw;
    cm1.xclient.format = 32; cm1.xclient.data.l[0] = 101;
    cm2 = cm1; cm2.xclient.data.l[0] = 202;
    XSendEvent(d, qw, False, 0, &cm1);
    XSendEvent(d, qw, False, 0, &cm2);
    XSync(d, False);
    long want = 202;
    XEvent peek_ev = {0}, got_ev = {0};
    int qn0 = XEventsQueued(d, QueuedAlready);
    XPeekIfEvent(d, &peek_ev, match_cm_val, (XPointer)&want);
    int chk_ok = XCheckIfEvent(d, &got_ev, match_cm_val, (XPointer)&want);
    printf("evq.pred=%d,%ld,%d,%ld,%d\n", qn0, peek_ev.xclient.data.l[0],
           chk_ok, got_ev.xclient.data.l[0], XEventsQueued(d, QueuedAlready));

    /* Additional ICCCM & property modes (Prepend/Append, 16/32, Rotate, WMHints/Protocols/Transient/IconName) */
    Atom pa = XInternAtom(d, "MW_DIFF_PA", False);
    Atom pb = XInternAtom(d, "MW_DIFF_PB", False);
    XChangeProperty(d, qw, pa, XA_STRING, 8, PropModeReplace, (unsigned char *)"BC", 2);
    XChangeProperty(d, qw, pa, XA_STRING, 8, PropModePrepend, (unsigned char *)"A", 1);
    XChangeProperty(d, qw, pa, XA_STRING, 8, PropModeAppend,  (unsigned char *)"DE", 2);
    unsigned short v16[2] = { 0x1234, 0xABCD };
    XChangeProperty(d, qw, pb, XA_CARDINAL, 16, PropModeReplace, (unsigned char *)v16, 2);
    Atom rot[2] = { pa, pb };
    XRotateWindowProperties(d, qw, rot, 2, 1);
    Atom rat = None; int raf = 0; unsigned long rni = 0, rba = 0; unsigned char *rdata = NULL;
    XGetWindowProperty(d, qw, pb, 0, 10, False, XA_STRING, &rat, &raf, &rni, &rba, &rdata);
    printf("prop2.rot=%d,%lu,%.*s\n", raf, rni, (int)rni, rdata ? (char *)rdata : "");
    if (rdata) XFree(rdata);

    XWMHints wh = {0};
    wh.flags = InputHint | StateHint; wh.input = True; wh.initial_state = IconicState;
    XSetWMHints(d, qw, &wh);
    XWMHints *gwh = XGetWMHints(d, qw);
    printf("icccm2.wmhints=%d,%ld,%d\n", gwh != NULL, gwh ? gwh->flags : 0L, gwh ? gwh->initial_state : 0);
    if (gwh) XFree(gwh);

    Atom protos[2] = { pa, pb };
    XSetWMProtocols(d, qw, protos, 2);
    Atom *gp = NULL; int np = 0;
    Status pok = XGetWMProtocols(d, qw, &gp, &np);
    printf("icccm2.protos=%d,%d,%d\n", pok, np, np == 2 && gp && gp[0] == pa && gp[1] == pb);
    if (gp) XFree(gp);

    XSetIconName(d, qw, "diff-icon");
    char *iname = NULL;
    Status iok = XGetIconName(d, qw, &iname);
    printf("icccm2.icon=%d,%s\n", iok, iname ? iname : "(null)");
    if (iname) XFree(iname);

    XDestroyWindow(d, qw);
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
