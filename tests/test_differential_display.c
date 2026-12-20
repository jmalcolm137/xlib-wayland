/* test_differential_display.c — display-backed behavioural comparison target.
 *
 * Compiled once against the system Xorg libX11 (run against a real X server)
 * and once against this tree's libX11 (run against the headless compositor).
 * Both runs must emit byte-identical output. */
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/Xatom.h>
#include <X11/Xresource.h>
#include <X11/cursorfont.h>
#include <X11/extensions/Xfixes.h>
#include <X11/extensions/Xrandr.h>
#include <X11/extensions/Xrender.h>
#include <X11/extensions/shape.h>
#include <X11/extensions/XShm.h>
#include <X11/extensions/sync.h>
#include <X11/extensions/Xdamage.h>
#include <X11/extensions/Xcomposite.h>
#include <X11/extensions/Xdbe.h>
#include <X11/extensions/dpms.h>
#include <X11/extensions/MITMisc.h>
#include <X11/extensions/security.h>
#include <X11/extensions/Xcup.h>
#include <X11/extensions/XEVI.h>
#include <X11/extensions/Xag.h>
#include <X11/extensions/XLbx.h>
#include <X11/extensions/Xge.h>
#include <X11/extensions/Xinerama.h>
#include <X11/extensions/panoramiXext.h>
#include <X11/extensions/XInput2.h>
#include <X11/Xcursor/Xcursor.h>
#include <X11/Xft/Xft.h>
#include <X11/XKBlib.h>
#include <X11/keysym.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <locale.h>
#include <unistd.h>
#include <stdint.h>
#include <wchar.h>
#include <sys/ipc.h>
#include <sys/shm.h>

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

static Bool match_client_msg(Display *d, XEvent *e, XPointer arg)
{
    (void)d;
    const long *want = (const long *)arg;
    return e->type == ClientMessage && e->xclient.message_type == (Atom)*want;
}

static int probe_io_error_handler(Display *d)
{
    (void)d;
    return 0;
}

static Bool match_property_notify(Display *d, XEvent *e, XPointer arg)
{
    (void)d;
    (void)arg;
    return e->type == PropertyNotify;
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


static void fingerprint_image(Display *d, Drawable dr, int w, int h,
                              const char *tag)
{
    XImage *im = XGetImage(d, dr, 0, 0, (unsigned int)w, (unsigned int)h,
                           AllPlanes, ZPixmap);
    if (!im) {
        printf("%s=none\n", tag);
        return;
    }
    unsigned long hsh = 1469598103934665603UL;
    int lit = 0;
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            unsigned long p = XGetPixel(im, x, y) & 0xffffffUL;
            if (p) lit++;
            hsh ^= p;
            hsh *= 1099511628211UL;
        }
    printf("%s=%d,%016lx\n", tag, lit, hsh);
    XDestroyImage(im);
}

static void bbox_image(Display *d, Drawable dr, int w, int h,
                       const char *tag)
{
    XImage *im = XGetImage(d, dr, 0, 0, (unsigned int)w, (unsigned int)h,
                           AllPlanes, ZPixmap);
    if (!im) {
        printf("%s=none\n", tag);
        return;
    }
    int x0 = w, y0 = h, x1 = -1, y1 = -1, n = 0;
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++)
            if (XGetPixel(im, x, y) & 0xffffffUL) {
                if (x < x0) x0 = x;
                if (x > x1) x1 = x;
                if (y < y0) y0 = y;
                if (y > y1) y1 = y;
                n++;
            }
    printf("%s=%d,%d,%d,%d,%d\n", tag, x0, y0, x1, y1, n > 0);
    XDestroyImage(im);
}

static void probe_extensions(Display *d, Window top)
{
    int ev = 0, err = 0, maj = 0, min = 0, ok;
    ok = XFixesQueryExtension(d, &ev, &err);
    int q = XFixesQueryVersion(d, &maj, &min);
    printf("ext.xfixes=%d,%d,%d.%d\n", ok != 0, q != 0, maj, min);
    ok = XRenderQueryExtension(d, &ev, &err);
    q = XRenderQueryVersion(d, &maj, &min);
    printf("ext.xrender=%d,%d,%d.%d\n", ok != 0, q != 0, maj, min);
    ok = XShapeQueryExtension(d, &ev, &err);
    q = XShapeQueryVersion(d, &maj, &min);
    printf("ext.shape=%d,%d,%d.%d\n", ok != 0, q != 0, maj, min);
    ok = XDamageQueryExtension(d, &ev, &err);
    q = XDamageQueryVersion(d, &maj, &min);
    printf("ext.damage=%d,%d,%d.%d\n", ok != 0, q != 0, maj, min);
    ok = XCompositeQueryExtension(d, &ev, &err);
    q = XCompositeQueryVersion(d, &maj, &min);
    printf("ext.composite=%d,%d,%d.%d\n", ok != 0, q != 0, maj, min);
    {
        XSetWindowAttributes cwa;
        memset(&cwa, 0, sizeof cwa);
        cwa.override_redirect = True;
        Window cw = XCreateWindow(d, DefaultRootWindow(d), 0, 0, 40, 30,
                                  0, CopyFromParent, InputOutput,
                                  CopyFromParent, CWOverrideRedirect, &cwa);
        XMapWindow(d, cw);
        XSync(d, False);
        XCompositeRedirectWindow(d, cw, CompositeRedirectAutomatic);
        XSync(d, False);
        Pixmap cp = XCompositeNameWindowPixmap(d, cw);
        Window cr = None;
        int cx = 0, cy = 0;
        unsigned int cww = 0, chh = 0, cbw = 0, cd = 0;
        int cg = cp != None &&
                 XGetGeometry(d, cp, &cr, &cx, &cy, &cww, &chh, &cbw, &cd);
        XserverRegion bcr = XCompositeCreateRegionFromBorderClip(d, cw);
        int bcn = -1;
        XRectangle *bcrr = bcr != None
            ? XFixesFetchRegion(d, bcr, &bcn) : NULL;
        int bcempty = bcr != None && bcn == 0;
        if (bcrr) XFree(bcrr);
        if (bcr != None) XFixesDestroyRegion(d, bcr);
        printf("ext.composite.detail=%d,%d,%d,%d,%d\n",
               XCompositeVersion() == XCOMPOSITE_VERSION, cp != None, cg,
               cg && cww == 40 && chh == 30, bcempty);
        Window cov = XCompositeGetOverlayWindow(d, cw);
        XWindowAttributes coa;
        memset(&coa, 0, sizeof coa);
        int cog = XGetWindowAttributes(d, cov, &coa);
        Window coroot = None, copar = None, *coch = NULL;
        unsigned int conoc = 0;
        XQueryTree(d, cov, &coroot, &copar, &coch, &conoc);
        printf("ext.composite.overlay=%d,%d,%d,%d,%d,%d\n",
               cov != None, cov != DefaultRootWindow(d), cog,
               coa.override_redirect,
               coa.width == DisplayWidth(d, DefaultScreen(d)),
               copar == DefaultRootWindow(d));
        if (coch) XFree(coch);
        XCompositeReleaseOverlayWindow(d, cw);
        if (cp != None) XFreePixmap(d, cp);
        XCompositeUnredirectWindow(d, cw, CompositeRedirectAutomatic);
        XDestroyWindow(d, cw);
        XSync(d, False);
    }
    ok = XRRQueryExtension(d, &ev, &err);
    q = XRRQueryVersion(d, &maj, &min);
    printf("ext.xrandr=%d,%d,%d,%d\n", ok != 0, q != 0, maj == 1,
           min >= 2);
    ok = XShmQueryExtension(d);
    int pixmaps = -1;
    q = XShmQueryVersion(d, &maj, &min, &pixmaps);
    printf("ext.xshm=%d,%d,%d.%d,%d\n", ok != 0, q != 0, maj, min,
           XShmPixmapFormat(d));

    int xi_ev = 0, xi_err = 0;
    int xi_act = 0;
    ok = XineramaQueryExtension(d, &xi_ev, &xi_err);
    if (ok) xi_act = XineramaIsActive(d);
    int nsc = 0;
    XineramaScreenInfo *sc = XineramaQueryScreens(d, &nsc);
    printf("ext.xinerama=%d,%d,%d,%d\n", ok != 0, xi_act != 0,
           nsc > 0, sc != NULL);
    if (sc) XFree(sc);
    int ximaj = 0, ximin = 0;
    int xiv = XineramaQueryVersion(d, &ximaj, &ximin);
    XPanoramiXInfo *pxi = XPanoramiXAllocInfo();
    int pxev = -1, pxer = -1, pxok = 0, pxv = 0, pmaj = 0, pmin = 0;
    int pstate = 0, pcount = 0, psize = 0, psw = 0;
    if (pxi) {
        pxok = XPanoramiXQueryExtension(d, &pxev, &pxer);
        pxv = XPanoramiXQueryVersion(d, &pmaj, &pmin);
        memset(pxi, 0, sizeof *pxi);
        int gs = XPanoramiXGetState(d, DefaultRootWindow(d), pxi);
        pstate = gs && pxi->State != 0 && pxi->window == DefaultRootWindow(d);
        memset(pxi, 0, sizeof *pxi);
        int gc = XPanoramiXGetScreenCount(d, DefaultRootWindow(d), pxi);
        pcount = gc && pxi->ScreenCount > 0;
        memset(pxi, 0, sizeof *pxi);
        int gz = XPanoramiXGetScreenSize(d, DefaultRootWindow(d), 0, pxi);
        psize = gz != 0;
        psw = pxi->width > 0 && pxi->height > 0;
        XFree(pxi);
    }
    printf("ext.xinerama.version=%d,%d,%d\n", xiv != 0, ximaj, ximin);
    printf("ext.panoramix=%d,%d,%d,%d,%d,%d,%d,%d,%d\n",
           pxi != NULL, pxok, pxer, pxv, pmaj, pmin, pstate, pcount,
           psize && psw);
    printf("ext.fixes.version=%d\n", XFixesVersion());
    {
        XserverRegion er = XFixesCreateRegion(d, NULL, 0);
        int ern = -1;
        XRectangle efb;
        memset(&efb, 0x55, sizeof efb);
        XRectangle *erp = er != None
            ? XFixesFetchRegionAndBounds(d, er, &ern, &efb) : NULL;
        printf("ext.fixes.bounds.empty=%d,%d,%d,%d,%d,%u,%u\n",
               er != None, erp != NULL, ern, efb.x, efb.y,
               efb.width, efb.height);
        if (erp) XFree(erp);
        if (er != None) XFixesDestroyRegion(d, er);
    }

    int op = 0;
    maj = 0; min = 0;
    ok = XkbQueryExtension(d, &op, &ev, &err, &maj, &min);
    printf("ext.xkb=%d,%d.%d,%d,%d\n", ok != 0, maj, min, op != 0,
           ev != 0);
    {
        int scr = DefaultScreen(d);
        Screen *ds = DefaultScreenOfDisplay(d);
        printf("core.accessors.screen=%d,%d\n", ds != NULL,
               XDefaultScreen(d) == scr);
        printf("core.accessors.dims=%d,%d,%d,%d,%d,%d\n",
               XDisplayWidth(d, scr) > 0 &&
                   XWidthOfScreen(ds) == XDisplayWidth(d, scr),
               XDisplayHeight(d, scr) > 0 &&
                   XHeightOfScreen(ds) == XDisplayHeight(d, scr),
               XDisplayWidthMM(d, scr) > 0,
               XDisplayHeightMM(d, scr) > 0,
               XWidthMMOfScreen(ds) == XDisplayWidthMM(d, scr),
               XHeightMMOfScreen(ds) == XDisplayHeightMM(d, scr));
        printf("core.accessors.root=%d,%d,%d\n",
               XRootWindow(d, scr) == XDefaultRootWindow(d),
               XRootWindowOfScreen(ds) == XDefaultRootWindow(d),
               XDefaultRootWindow(d) != None);
        printf("core.accessors.pixels=%d,%d,%d\n",
               XWhitePixel(d, scr) == XWhitePixelOfScreen(ds),
               XWhitePixel(d, scr) != XBlackPixel(d, scr),
               XBlackPixel(d, scr) == XBlackPixelOfScreen(ds));
        printf("core.accessors.screen2=%d,%d,%d,%d,%d,%d\n",
               XDisplayCells(d, scr) > 0,
               XCellsOfScreen(ds) == XDisplayCells(d, scr),
               XDisplayPlanes(d, scr) > 0,
               XPlanesOfScreen(ds) == XDisplayPlanes(d, scr),
               XDefaultDepth(d, scr) == XDefaultDepthOfScreen(ds),
               XDefaultVisual(d, scr) == XDefaultVisualOfScreen(ds));
        printf("core.accessors.order=%d,%d,%d,%d,%d\n",
               XBitmapUnit(d) > 0, XBitmapPad(d) > 0,
               (XBitmapBitOrder(d) == LSBFirst ||
                XBitmapBitOrder(d) == MSBFirst),
               (XImageByteOrder(d) == LSBFirst ||
                XImageByteOrder(d) == MSBFirst),
               XConnectionNumber(d) >= 0);
        printf("core.accessors.server=%d,%d,%d,%d\n",
               XProtocolVersion(d) == 11 && XProtocolRevision(d) >= 0,
               XVendorRelease(d) > 0,
               XServerVendor(d) != NULL && XServerVendor(d)[0] != 0,
               XMaxRequestSize(d) > 0 &&
                   (XExtendedMaxRequestSize(d) == 0 ||
                    XExtendedMaxRequestSize(d) >= XMaxRequestSize(d)));
        printf("core.accessors.gc=%d,%d\n",
               XDefaultGCOfScreen(ds) == XDefaultGC(d, scr),
               XDefaultColormapOfScreen(ds) == XDefaultColormap(d, scr));
        int qop = -1, qev = -1, qer = -1;
        int qm = XQueryExtension(d, "NO_SUCH_EXTENSION", &qop, &qev, &qer);
        printf("core.accessors.extmissing=%d,%d,%d,%d\n", qm, qop, qev, qer);
        const char *dflt = XDefaultString();
        printf("core.accessors.misc=%d,%d\n",
               XAllPlanes() == ~0UL, dflt != NULL && dflt[0] == '\0');
        printf("core.accessors.backing=%d,%d\n",
               XDoesBackingStore(ds), XDoesSaveUnders(ds));
        printf("core.accessors.eventmask=%ld\n", XEventMaskOfScreen(ds));
        int ndepths = -1;
        int *depths = XListDepths(d, scr, &ndepths);
        printf("core.accessors.depths=%d", ndepths);
        if (depths) {
            for (int i = 0; i < ndepths && i < 8; i++)
                printf(",%d", depths[i]);
            XFree(depths);
        }
        putchar('\n');
        int npf = -1;
        XPixmapFormatValues *pf = XListPixmapFormats(d, &npf);
        printf("core.accessors.pformats=%d", npf);
        if (pf) {
            for (int i = 0; i < npf && i < 8; i++)
                printf(",%d:%d:%d", pf[i].depth, pf[i].bits_per_pixel,
                       pf[i].scanline_pad);
            XFree(pf);
        }
        putchar('\n');
    }

    Visual *vis = DefaultVisual(d, DefaultScreen(d));
    XRenderPictFormat *pf = XRenderFindVisualFormat(d, vis);
    printf("ext.render.visual=%d", pf != NULL);
    if (pf)
        printf(",%d,%d,%d,%d,%d,%d", pf->type, pf->depth,
               pf->direct.red, pf->direct.green, pf->direct.blue,
               pf->direct.alpha);
    putchar('\n');
    XRenderPictFormat *af = XRenderFindStandardFormat(d, PictStandardARGB32);
    printf("ext.render.argb=%d", af != NULL);
    if (af)
        printf(",%d,%d,%d,%d,%d,%d", af->type, af->depth,
               af->direct.red, af->direct.green, af->direct.blue,
               af->direct.alpha);
    putchar('\n');
    int rfmt_count = 0;
    while (XRenderFindFormat(d, 0, NULL, rfmt_count) != NULL) rfmt_count++;
    XRenderPictFormat ft;
    memset(&ft, 0, sizeof ft);
    ft.type = PictTypeDirect;
    ft.depth = 24;
    XRenderPictFormat *f24a = XRenderFindFormat(
        d, PictFormatType | PictFormatDepth, &ft, 0);
    XRenderPictFormat *f24b = XRenderFindFormat(
        d, PictFormatType | PictFormatDepth, &ft, 1);
    ft.depth = 16;
    XRenderPictFormat *f16 = XRenderFindFormat(
        d, PictFormatType | PictFormatDepth, &ft, 0);
    ft.depth = 15;
    XRenderPictFormat *f15 = XRenderFindFormat(
        d, PictFormatType | PictFormatDepth, &ft, 0);
    printf("ext.render.formats=%d,%d,%d,%d,%d\n", rfmt_count,
           f24a != NULL && f24a->type == PictTypeDirect && f24a->depth == 24,
           f24b != NULL && f24b->type == PictTypeDirect && f24b->depth == 24,
           f16 != NULL && f16->type == PictTypeDirect && f16->depth == 16,
           f15 != NULL && f15->type == PictTypeDirect && f15->depth == 15);
    XFilters *rfilt = XRenderQueryFilters(d, top);
    printf("ext.render.filters=%d,%d,%d", rfilt != NULL,
           rfilt ? rfilt->nfilter : -1, rfilt ? rfilt->nalias : -1);
    if (rfilt) {
        for (int i = 0; i < rfilt->nfilter && i < 6; i++)
            printf(",%s", rfilt->filter && rfilt->filter[i]
                              ? rfilt->filter[i] : "(null)");
        for (int i = 0; i < rfilt->nalias && i < 6; i++)
            printf(";%d", rfilt->alias ? rfilt->alias[i] : -99);
        XFree(rfilt);
    }
    putchar('\n');
    if (pf) {
        Picture pic = XRenderCreatePicture(d, top, pf, 0, NULL);
        printf("ext.render.picture=%d\n", pic != None);
        if (pic != None) XRenderFreePicture(d, pic);
    }

    XRectangle rr[2] = { { 10, 20, 30, 40 }, { 40, 30, 20, 20 } };
    XserverRegion reg = XFixesCreateRegion(d, rr, 2);
    int nr = 0;
    XRectangle *rects = XFixesFetchRegion(d, reg, &nr);
    printf("ext.fixes.region=%d,%d", reg != None, nr);
    if (rects) {
        for (int i = 0; i < nr && i < 4; i++)
            printf(",%d:%d,%u,%u", rects[i].x, rects[i].y,
                   rects[i].width, rects[i].height);
        XFree(rects);
    }
    putchar('\n');
    XFixesTranslateRegion(d, reg, 5, -3);
    nr = 0;
    rects = XFixesFetchRegion(d, reg, &nr);
    printf("ext.fixes.translate=%d", nr);
    if (rects) {
        for (int i = 0; i < nr && i < 4; i++)
            printf(",%d:%d,%u,%u", rects[i].x, rects[i].y,
                   rects[i].width, rects[i].height);
        XFree(rects);
    }
    putchar('\n');
    XserverRegion ereg = XFixesCreateRegion(d, NULL, 0);
    XFixesRegionExtents(d, ereg, reg);
    int ner = 0;
    XRectangle *erects = XFixesFetchRegion(d, ereg, &ner);
    printf("ext.fixes.extents=%d,%d", ereg != None, ner);
    if (erects && ner > 0)
        printf(",%d:%d,%u,%u", erects[0].x, erects[0].y,
               erects[0].width, erects[0].height);
    putchar('\n');
    if (erects) XFree(erects);
    XFixesDestroyRegion(d, ereg);
    XFixesDestroyRegion(d, reg);

    Cursor cur = XCreateFontCursor(d, XC_left_ptr);
    Atom catom = None;
    const char *cname = XFixesGetCursorName(d, cur, &catom);
    printf("ext.fixes.cursor.name=");
    if (cname) printf("%s\n", cname); else printf("(null)\n");
    XFixesSetCursorName(d, cur, "diff-ext-cursor");
    XSync(d, False);
    cname = XFixesGetCursorName(d, cur, &catom);
    printf("ext.fixes.cursor.renamed=%d", cname != NULL);
    if (cname) printf(",%s", cname);
    putchar('\n');
    XColor rfg, rbg;
    memset(&rfg, 0, sizeof rfg);
    memset(&rbg, 0, sizeof rbg);
    rfg.red = 65535; rbg.blue = 65535;
    rfg.flags = rbg.flags = DoRed | DoGreen | DoBlue;
    int recolo = XRecolorCursor(d, cur, &rfg, &rbg);
    printf("ext.cursor.recolor=%d\n", recolo != 0);
    XFreeCursor(d, cur);
    Font gfont = XLoadFont(d, "cursor");
    Cursor gcur = gfont != None
        ? XCreateGlyphCursor(d, gfont, gfont, 68, 68, &rfg, &rbg) : None;
    cname = XFixesGetCursorName(d, gcur, &catom);
    int gempty = cname != NULL && cname[0] == '\0';
    XFixesSetCursorName(d, gcur, "diff-glyph-cursor");
    XSync(d, False);
    cname = XFixesGetCursorName(d, gcur, &catom);
    printf("ext.cursor.glyph=%d,%d,%d\n", gcur != None, gempty,
           cname != NULL && strcmp(cname, "diff-glyph-cursor") == 0);
    if (gcur != None) XFreeCursor(d, gcur);
    if (gfont != None) XUnloadFont(d, gfont);

    {
        XcursorImage *cim = XcursorImageCreate(16, 8);
        printf("ext.xcursor.image=%d,%u,%u,%u,%u,%d\n", cim != NULL,
               cim ? cim->version : 0, cim ? cim->size : 0,
               cim ? cim->width : 0, cim ? cim->height : 0,
               cim && cim->pixels != NULL);
        if (cim) XcursorImageDestroy(cim);
        XcursorImages *cis = XcursorImagesCreate(3);
        printf("ext.xcursor.images=%d,%d\n", cis != NULL,
               cis ? cis->nimage : -1);
        if (cis) XcursorImagesDestroy(cis);
        XcursorComment *ccm = XcursorCommentCreate(1, 8);
        printf("ext.xcursor.comment=%d,%u,%d\n", ccm != NULL,
               ccm ? ccm->comment_type : 0,
               ccm && ccm->comment != NULL);
        if (ccm) XcursorCommentDestroy(ccm);
        int dsz0 = XcursorGetDefaultSize(d);
        int dset = XcursorSetDefaultSize(d, 32);
        int dsz1 = XcursorGetDefaultSize(d);
        XcursorSetDefaultSize(d, dsz0 > 0 ? dsz0 : 24);
        printf("ext.xcursor.default=%d,%d,%d\n", dsz0 > 0, dset, dsz1 == 32);
        int rset = XcursorSetResizable(d, True);
        int rget = XcursorGetResizable(d);
        XcursorSetResizable(d, False);
        printf("ext.xcursor.resizable=%d,%d,%d\n", rset, rget,
               XcursorGetResizable(d));
        int tset = XcursorSetTheme(d, "diff-xcursor-theme");
        const char *tget = XcursorGetTheme(d);
        printf("ext.xcursor.theme=%d,%d,%d\n", tset,
               tget != NULL && strcmp(tget, "diff-xcursor-theme") == 0,
               XcursorSetTheme(d, NULL));
        printf("ext.xcursor.features=%d,%d,%d\n", XcursorSupportsARGB(d),
               XcursorSupportsAnim(d), XcursorLibraryPath() != NULL);
        char *hdata = calloc(16 * 8 * 4, 1);
        XImage *hxi = hdata ? XCreateImage(d, DefaultVisual(d, DefaultScreen(d)),
                                           (unsigned)DefaultDepth(d, DefaultScreen(d)),
                                           ZPixmap, 0, hdata, 16, 8, 32, 0) : NULL;
        printf("ext.xcursor.hash=%d", hxi != NULL);
        if (hxi) {
            for (int y = 0; y < 8; y++)
                for (int x = 0; x < 16; x++)
                    if ((x + y) % 3 == 0) XPutPixel(hxi, x, y, 0xffffffUL);
            unsigned char h1[XCURSOR_BITMAP_HASH_SIZE];
            unsigned char h2[XCURSOR_BITMAP_HASH_SIZE];
            XcursorImageHash(hxi, h1);
            hxi->bitmap_bit_order = MSBFirst;
            XcursorImageHash(hxi, h2);
            printf(",");
            for (int i = 0; i < XCURSOR_BITMAP_HASH_SIZE; i++)
                printf("%02x", h1[i]);
            printf(",");
            for (int i = 0; i < XCURSOR_BITMAP_HASH_SIZE; i++)
                printf("%02x", h2[i]);
            XDestroyImage(hxi);
        } else if (hdata) {
            free(hdata);
        }
        putchar('\n');
        XcursorImages *ximgs = XcursorImagesCreate(1);
        printf("ext.xcursor.imageset=%d", ximgs != NULL);
        if (ximgs) {
            XcursorImagesSetName(ximgs, "mw-diff-xcursor");
            printf(",%d,%s", ximgs->nimage,
                   ximgs->name ? ximgs->name : "(null)");
            XcursorImage *xim = XcursorImageCreate(16, 8);
            if (xim) {
                xim->xhot = 2;
                xim->yhot = 3;
                xim->delay = 50;
                for (int i = 0; i < 16 * 8; i++)
                    xim->pixels[i] = 0xff000000u | (unsigned)i;
                ximgs->images[0] = xim;
                ximgs->nimage = 1;
            }
            const char *xpath = "/tmp/mw_diff_xcursor_file";
            unlink(xpath);
            int xsave = XcursorFilenameSaveImages(xpath, ximgs);
            XcursorImage *xld = XcursorFilenameLoadImage(xpath, 16);
            printf(",%d,%d", xsave, xld != NULL);
            if (xld) {
                printf(",%u,%u,%u,%u,%u,%08x", xld->width, xld->height,
                       xld->xhot, xld->yhot, xld->delay,
                       xld->pixels[5]);
                XcursorImageDestroy(xld);
            }
            XcursorImages *xli = XcursorFilenameLoadImages(xpath, 16);
            printf(",%d", xli != NULL);
            if (xli) {
                printf(",%d", xli->nimage);
                if (xli->nimage > 0 && xli->images[0])
                    printf(",%u,%08x", xli->images[0]->width,
                           xli->images[0]->pixels[5]);
                XcursorImagesDestroy(xli);
            }
            XcursorImages *xla = XcursorFilenameLoadAllImages(xpath);
            printf(",%d", xla != NULL);
            if (xla) {
                printf(",%d", xla->nimage);
                XcursorImagesDestroy(xla);
            }
            unlink(xpath);
            XcursorImagesDestroy(ximgs);
        }
        putchar('\n');
        printf("ext.xcursor.missing=%d\n",
               XcursorFilenameLoadImage("/tmp/mw_no_such_xcursor_file", 16) != NULL);
        XcursorBool xtc0 = XcursorGetThemeCore(d);
        XcursorBool xts = XcursorSetThemeCore(d, True);
        XcursorBool xtc1 = XcursorGetThemeCore(d);
        XcursorSetThemeCore(d, False);
        printf("ext.xcursor.themecore=%d,%d,%d\n", xtc0, xts, xtc1);
        printf("ext.xcursor.shape=%d,%d\n",
               XcursorLibraryShape("left_ptr"),
               XcursorLibraryShape("no_such_cursor_name_xyz"));
        Window xcw = XCreateSimpleWindow(d, DefaultRootWindow(d), 0, 0,
                                         20, 20, 0, 0, 0);
        XcursorImage *xci = XcursorImageCreate(8, 8);
        if (xci) {
            xci->xhot = 1;
            xci->yhot = 1;
            for (int i = 0; i < 64; i++) xci->pixels[i] = 0xff112233u;
            Cursor xcur = XcursorImageLoadCursor(d, xci);
            printf("ext.xcursor.loadcur=%d", xcur != None);
            if (xcur) XFreeCursor(d, xcur);
            XcursorImages *xis = XcursorImagesCreate(1);
            xis->images[0] = xci;
            xis->nimage = 1;
            Cursor xcur2 = XcursorImagesLoadCursor(d, xis);
            printf(",%d", xcur2 != None);
            if (xcur2) XFreeCursor(d, xcur2);
            XcursorCursors *xcs = XcursorImagesLoadCursors(d, xis);
            printf(",%d", xcs != NULL);
            if (xcs) {
                XcursorAnimate *xan = XcursorAnimateCreate(xcs);
                Cursor xa1 = XcursorAnimateNext(xan);
                Cursor xa2 = XcursorAnimateNext(xan);
                Cursor xa3 = XcursorAnimateNext(xan);
                printf(",%d,%d,%d", xa1 != None, xa2 == xa1, xa3 == xa1);
                XcursorAnimateDestroy(xan);
                XcursorCursorsDestroy(xcs);
            }
            putchar('\n');
            xis->images[0] = NULL;
            XcursorImagesDestroy(xis);
            XcursorImageDestroy(xci);
        } else {
            printf("ext.xcursor.loadcur=0\n");
        }
        XDestroyWindow(d, xcw);
    }
    {
        static const char xftpat[] =
            "DejaVu Sans:pixelsize=16:antialias=true:hinting=true:"
            "hintstyle=hintslight:rgba=rgb:autohint=false:embolden=false:"
            "minspace=false:embeddedbitmap=true";
        printf("ext.xft.version=%d,%d,%d\n", XftGetVersion() == XftVersion,
               XftInit(NULL), XftInitFtLibrary());
        printf("ext.xft.render=%d\n", XftDefaultHasRender(d));
        XftFont *xfont = XftFontOpenName(d, DefaultScreen(d), xftpat);
        printf("ext.xft.font=%d", xfont != NULL);
        if (xfont) {
            printf(",%d,%d,%d,%d", xfont->ascent, xfont->descent,
                   xfont->height, xfont->max_advance_width);
        }
        putchar('\n');
        if (xfont) {
            static const char *xstrs[] = {
                "H", "j", "AV", "Hello", "....", "____", "Hello World"
            };
            for (int i = 0; i < 7; i++) {
                XGlyphInfo gi;
                memset(&gi, 0, sizeof gi);
                XftTextExtents8(d, xfont, (const FcChar8 *)xstrs[i],
                                (int)strlen(xstrs[i]), &gi);
                printf("ext.xft.ext8.%d=%u,%u,%u,%u,%d,%d\n", i,
                       gi.width, gi.height, gi.x, gi.y, gi.xOff, gi.yOff);
            }
            FT_UInt xg[5] = {
                XftCharIndex(d, xfont, 'H'), XftCharIndex(d, xfont, 'e'),
                XftCharIndex(d, xfont, 'l'), XftCharIndex(d, xfont, 'l'),
                XftCharIndex(d, xfont, 'o')
            };
            XGlyphInfo xgi;
            memset(&xgi, 0, sizeof xgi);
            XftGlyphExtents(d, xfont, xg, 5, &xgi);
            printf("ext.xft.glyph=%u,%u,%u,%u,%d,%d\n",
                   xgi.width, xgi.height, xgi.x, xgi.y, xgi.xOff, xgi.yOff);
            const XftChar16 s16[3] = { 0x41, 0x56, 0x00e9 };
            memset(&xgi, 0, sizeof xgi);
            XftTextExtents16(d, xfont, s16, 3, &xgi);
            printf("ext.xft.ext16=%u,%u,%u,%u,%d,%d\n",
                   xgi.width, xgi.height, xgi.x, xgi.y, xgi.xOff, xgi.yOff);
            const XftChar32 s32[3] = { 0x41, 0x56, 0x1f600 };
            memset(&xgi, 0, sizeof xgi);
            XftTextExtents32(d, xfont, s32, 3, &xgi);
            printf("ext.xft.ext32=%u,%u,%u,%u,%d,%d\n",
                   xgi.width, xgi.height, xgi.x, xgi.y, xgi.xOff, xgi.yOff);
            const char *u8 = "A\xc3\xa9V";
            memset(&xgi, 0, sizeof xgi);
            XftTextExtentsUtf8(d, xfont, (const FcChar8 *)u8,
                               (int)strlen(u8), &xgi);
            printf("ext.xft.extutf8=%u,%u,%u,%u,%d,%d\n",
                   xgi.width, xgi.height, xgi.x, xgi.y, xgi.xOff, xgi.yOff);
            printf("ext.xft.chars=%d,%d,%u,%u\n",
                   XftCharExists(d, xfont, 'H'),
                   XftCharExists(d, xfont, 0x10FFFF),
                   XftCharIndex(d, xfont, 'H'),
                   XftCharIndex(d, xfont, 0x10FFFF));
            XftFont *xc = XftFontCopy(d, xfont);
            printf("ext.xft.copy=%d\n", xc == xfont);
            XftFontClose(d, xc);
            XftFontClose(d, xfont);
        }
        FcPattern *xpat = XftNameParse("DejaVu Sans:pixelsize=16");
        char xpbuf[256];
        memset(xpbuf, 0, sizeof xpbuf);
        int xpok = xpat ? XftNameUnparse(xpat, xpbuf, sizeof xpbuf) : 0;
        printf("ext.xft.name=%d,%d,%d\n", xpat != NULL, xpok,
               strstr(xpbuf, "DejaVu Sans") != NULL);
        FcPattern *xlfd = XftXlfdParse(
            "-misc-fixed-medium-r-normal--13-120-75-75-c-70-iso8859-1",
            False, False);
        printf("ext.xft.xlfd=%d\n", xlfd != NULL);
        XftColor xcol;
        memset(&xcol, 0, sizeof xcol);
        int xca = XftColorAllocName(d, DefaultVisual(d, DefaultScreen(d)),
                                    DefaultColormap(d, DefaultScreen(d)),
                                    "red", &xcol);
        printf("ext.xft.color=%d,%06lx,%d\n", xca,
               (unsigned long)(xcol.pixel & 0xffffffUL),
               xcol.color.red == 0xffff && xcol.color.green == 0 &&
                   xcol.color.blue == 0 && xcol.color.alpha == 0xffff);
        if (xca)
            XftColorFree(d, DefaultVisual(d, DefaultScreen(d)),
                         DefaultColormap(d, DefaultScreen(d)), &xcol);
        Window xw = XCreateSimpleWindow(d, DefaultRootWindow(d), 0, 0,
                                        64, 48, 0, 0, 0);
        XftDraw *xdr = XftDrawCreate(d, xw, DefaultVisual(d, DefaultScreen(d)),
                                     DefaultColormap(d, DefaultScreen(d)));
        printf("ext.xft.draw=%d", xdr != NULL);
        if (xdr) {
            printf(",%d,%d,%d,%d", XftDrawDisplay(xdr) == d,
                   XftDrawDrawable(xdr) == xw,
                   XftDrawVisual(xdr) == DefaultVisual(d, DefaultScreen(d)),
                   XftDrawColormap(xdr) == DefaultColormap(d, DefaultScreen(d)));
            XftDrawChange(xdr, xw);
            XftDrawDestroy(xdr);
        }
        putchar('\n');
        XDestroyWindow(d, xw);
        FcPattern *xfi_bad = XftNameParse("DejaVu Sans:pixelsize=16");
        XftFontInfo *xfi0 = XftFontInfoCreate(d, xfi_bad);
        printf("ext.xft.fi.unmatched=%d\n", xfi0 != NULL);
        if (xfi0) XftFontInfoDestroy(d, xfi0);
        FcResult xfr = FcResultNoMatch;
        FcPattern *xmatched = XftFontMatch(d, DefaultScreen(d), xfi_bad, &xfr);
        XftFontInfo *xfi1 = XftFontInfoCreate(d, xmatched);
        XftFontInfo *xfi2 = XftFontInfoCreate(d, xmatched);
        printf("ext.xft.fi=%d,%d,%d,%d\n", xfi1 != NULL, xfi2 != NULL,
               XftFontInfoEqual(xfi1, xfi2),
               XftFontInfoHash(xfi1) == XftFontInfoHash(xfi2));
        if (xfi1) XftFontInfoDestroy(d, xfi1);
        if (xfi2) XftFontInfoDestroy(d, xfi2);
        Window xwd = XCreateSimpleWindow(d, DefaultRootWindow(d), 0, 0,
                                         40, 30, 0, 0, 0);
        XftDraw *xdb = XftDrawCreateBitmap(d, xwd);
        printf("ext.xft.drawbitmap=%d,%d,%d\n", xdb != NULL,
               XftDrawDisplay(xdb) == d, XftDrawDrawable(xdb) == xwd);
        if (xdb) XftDrawDestroy(xdb);
        XftDraw *xda = XftDrawCreateAlpha(d, xwd, 24);
        printf("ext.xft.drawalpha=%d,%d\n", xda != NULL,
               XftDrawDrawable(xda) == xwd);
        if (xda) XftDrawDestroy(xda);
        XftDraw *xdc = XftDrawCreate(d, xwd, DefaultVisual(d, DefaultScreen(d)),
                                     DefaultColormap(d, DefaultScreen(d)));
        int xcrc = 0, xccs = 0, xcrs = 0;
        if (xdc) {
            XRectangle xclips[2] = { { 0, 0, 20, 30 }, { 30, 0, 10, 30 } };
            xcrc = XftDrawSetClipRectangles(xdc, 0, 0, xclips, 2);
            xccs = XftDrawSetClip(xdc, None);
            Region xreg = XCreateRegion();
            XRectangle xrr = { 0, 0, 10, 10 };
            XUnionRectWithRegion(&xrr, xreg, xreg);
            xcrs = XftDrawSetClip(xdc, xreg);
            XDestroyRegion(xreg);
            XftDrawSetSubwindowMode(xdc, IncludeInferiors);
            XftDrawDestroy(xdc);
        }
        printf("ext.xft.clip=%d,%d,%d\n", xcrc, xccs, xcrs);
        XftFont *xxlfd = XftFontOpenXlfd(
            d, DefaultScreen(d),
            "-misc-fixed-medium-r-normal--13-120-75-75-c-70-iso8859-1");
        printf("ext.xft.xlfdopen=%d,%d,%d\n", xxlfd != NULL,
               xxlfd != NULL && xxlfd->ascent > 0,
               xxlfd != NULL && xxlfd->descent >= 0);
        if (xxlfd) XftFontClose(d, xxlfd);
        XDestroyWindow(d, xwd);
    }

    XSetWindowAttributes swa;
    memset(&swa, 0, sizeof swa);
    swa.override_redirect = True;
    Window sw = XCreateWindow(d, top, 0, 0, 80, 80, 0,
                              CopyFromParent, InputOutput, CopyFromParent,
                              CWOverrideRedirect, &swa);
    XMapWindow(d, sw);
    XSync(d, False);
    XRectangle sr[2] = { { 10, 10, 20, 20 }, { 20, 20, 20, 20 } };
    XShapeCombineRectangles(d, sw, ShapeBounding, 0, 0, sr, 2, ShapeSet,
                            Unsorted);
    XSync(d, False);
    int nsh = 0, ord = 0;
    XRectangle *srects = XShapeGetRectangles(d, sw, ShapeBounding, &nsh, &ord);
    printf("ext.shape.rects=%d,%d,%d", srects != NULL, nsh, ord);
    if (srects) {
        for (int i = 0; i < nsh && i < 4; i++)
            printf(",%d:%d,%u,%u", srects[i].x, srects[i].y,
                   srects[i].width, srects[i].height);
        XFree(srects);
    }
    putchar('\n');
    XShapeOffsetShape(d, sw, ShapeBounding, 5, 0);
    XSync(d, False);
    Bool bs = False, cs = False;
    int xb = 0, yb = 0, xc = 0, yc = 0;
    unsigned wb = 0, hb = 0, wc = 0, hc = 0;
    int qok = XShapeQueryExtents(d, sw, &bs, &xb, &yb, &wb, &hb,
                                 &cs, &xc, &yc, &wc, &hc);
    printf("ext.shape.extents=%d,%d,%d,%d,%u,%u,%d\n", qok, bs, xb, wb,
           hb, cs, xc);
    XShapeCombineMask(d, sw, ShapeBounding, 0, 0, None, ShapeSet);
    XSync(d, False);
    qok = XShapeQueryExtents(d, sw, &bs, &xb, &yb, &wb, &hb,
                             &cs, &xc, &yc, &wc, &hc);
    printf("ext.shape.reset=%d,%d,%u,%u\n", qok, bs, wb, hb);
    static const char sbits[4] = { 0x0f, 0x0f, 0x30, 0x30 };
    Pixmap sm = XCreateBitmapFromData(d, sw, sbits, 8, 4);
    XShapeCombineMask(d, sw, ShapeBounding, 10, 20, sm, ShapeSet);
    XSync(d, False);
    nsh = 0; ord = 0;
    srects = XShapeGetRectangles(d, sw, ShapeBounding, &nsh, &ord);
    printf("ext.shape.mask=%d,%d,%d", srects != NULL, nsh, ord);
    if (srects) {
        for (int i = 0; i < nsh && i < 4; i++)
            printf(",%d:%d,%u,%u", srects[i].x, srects[i].y,
                   srects[i].width, srects[i].height);
        XFree(srects);
    }
    putchar('\n');
    XFreePixmap(d, sm);
    Region xreg = XCreateRegion();
    XRectangle xr = { 3, 4, 10, 12 };
    XUnionRectWithRegion(&xr, xreg, xreg);
    XShapeCombineRegion(d, sw, ShapeBounding, 5, 6, xreg, ShapeSet);
    XSync(d, False);
    nsh = 0; ord = 0;
    srects = XShapeGetRectangles(d, sw, ShapeBounding, &nsh, &ord);
    printf("ext.shape.region=%d,%d,%d", srects != NULL, nsh, ord);
    if (srects && nsh > 0)
        printf(",%d:%d,%u,%u", srects[0].x, srects[0].y,
               srects[0].width, srects[0].height);
    putchar('\n');
    if (srects) XFree(srects);
    XDestroyRegion(xreg);
    {
        unsigned long smasks[5] = { 0, 1, 2, 3, 0xffffffffUL };
        printf("ext.shape.inputsel=");
        for (int i = 0; i < 5; i++) {
            XShapeSelectInput(d, sw, smasks[i]);
            XSync(d, False);
            if (i) putchar(',');
            printf("%lu", XShapeInputSelected(d, sw));
        }
        putchar('\n');
    }
    XShapeSelectInput(d, sw, 0);
    XSync(d, False);
    {
        XRectangle sinp = { 2, 3, 10, 12 };
        XShapeCombineRectangles(d, sw, ShapeInput, 0, 0, &sinp, 1,
                                ShapeSet, Unsorted);
        XSync(d, False);
        int nsi = -1, ordi = -1;
        XRectangle *sir = XShapeGetRectangles(d, sw, ShapeInput, &nsi,
                                              &ordi);
        printf("ext.shape.inputkind=%d,%d,%d", sir != NULL, nsi, ordi);
        if (sir && nsi > 0)
            printf(",%d,%d,%u,%u", sir[0].x, sir[0].y,
                   sir[0].width, sir[0].height);
        putchar('\n');
        if (sir) XFree(sir);
    }
    XDestroyWindow(d, sw);
    {
        int sev = -7, ser = -7;
        int sok = XShapeQueryExtension(d, &sev, &ser);
        printf("ext.shape.bases=%d,%d,%d\n", sok, sev, ser);
        XSetWindowAttributes sna;
        memset(&sna, 0, sizeof sna);
        sna.override_redirect = True;
        Window snw = XCreateWindow(d, DefaultRootWindow(d), 0, 0, 40, 30,
                                   0, CopyFromParent, InputOutput,
                                   CopyFromParent, CWOverrideRedirect, &sna);
        XSelectInput(d, snw, StructureNotifyMask);
        XMapWindow(d, snw);
        XSync(d, False);
        XEvent se;
        while (XCheckTypedWindowEvent(d, snw, MapNotify, &se)) { }
        XShapeSelectInput(d, snw, ShapeNotifyMask);
        XSync(d, False);
        XRectangle snr = { 2, 3, 10, 12 };
        XShapeCombineRectangles(d, snw, ShapeBounding, 0, 0, &snr, 1,
                                ShapeSet, Unsorted);
        XSync(d, False);
        int snok = XCheckTypedWindowEvent(d, snw, sev + ShapeNotify, &se);
        printf("ext.shape.notify.set=%d", snok);
        if (snok) {
            XShapeEvent *xse = (XShapeEvent *)&se;
            printf(",%d,%d,%d,%d,%d,%d,%d", xse->kind, xse->x, xse->y,
                   xse->width, xse->height, xse->shaped, xse->time != 0);
        }
        putchar('\n');
        XShapeCombineMask(d, snw, ShapeBounding, 0, 0, None, ShapeSet);
        XSync(d, False);
        snok = XCheckTypedWindowEvent(d, snw, sev + ShapeNotify, &se);
        printf("ext.shape.notify.reset=%d", snok);
        if (snok) {
            XShapeEvent *xse = (XShapeEvent *)&se;
            printf(",%d,%d,%d,%d,%d,%d,%d", xse->kind, xse->x, xse->y,
                   xse->width, xse->height, xse->shaped, xse->time != 0);
        }
        putchar('\n');
        XShapeOffsetShape(d, snw, ShapeBounding, 5, 6);
        XSync(d, False);
        snok = XCheckTypedWindowEvent(d, snw, sev + ShapeNotify, &se);
        printf("ext.shape.notify.off=%d", snok);
        if (snok) {
            XShapeEvent *xse = (XShapeEvent *)&se;
            printf(",%d,%d,%d,%d,%d,%d,%d", xse->kind, xse->x, xse->y,
                   xse->width, xse->height, xse->shaped, xse->time != 0);
        }
        putchar('\n');
        XShapeCombineRectangles(d, snw, ShapeClip, 0, 0, &snr, 1,
                                ShapeSet, Unsorted);
        XSync(d, False);
        snok = XCheckTypedWindowEvent(d, snw, sev + ShapeNotify, &se);
        printf("ext.shape.notify.clip=%d", snok);
        if (snok) {
            XShapeEvent *xse = (XShapeEvent *)&se;
            printf(",%d,%d,%d,%d,%d,%d,%d", xse->kind, xse->x, xse->y,
                   xse->width, xse->height, xse->shaped, xse->time != 0);
        }
        putchar('\n');
        XDestroyWindow(d, snw);
    }
    {
        int a = -7, b = -7;
        int r = DPMSQueryExtension(d, &a, &b);
        printf("ext.missing.dpms.q=%d,%d,%d\n", r, a, b);
        int maj = -7, min = -7;
        r = DPMSGetVersion(d, &maj, &min);
        printf("ext.missing.dpms.v=%d,%d,%d\n", r, maj, min);
        unsigned short pl = 99;
        unsigned char st = 99;
        r = DPMSInfo(d, &pl, &st);
        printf("ext.missing.dpms.info=%d,%u,%u\n", r, pl, st);
        r = XMITMiscQueryExtension(d, &a, &b);
        printf("ext.missing.mit=%d,%d,%d\n", r, a, b);
        maj = -7; min = -7;
        r = XcupQueryVersion(d, &maj, &min);
        printf("ext.missing.cup=%d,%d,%d\n", r, maj, min);
        maj = -7; min = -7;
        r = XeviQueryVersion(d, &maj, &min);
        printf("ext.missing.evi.v=%d,%d,%d\n", r, maj, min);
        ExtendedVisualInfo *einfo = (ExtendedVisualInfo *)(intptr_t)0x1234;
        int eninf = -7;
        r = XeviGetVisualInfo(d, NULL, 0, &einfo, &eninf);
        printf("ext.missing.evi.get=%d,%d,%d\n", r, eninf,
               einfo == (ExtendedVisualInfo *)(intptr_t)0x1234);
        maj = -7; min = -7;
        r = XagQueryVersion(d, &maj, &min);
        printf("ext.missing.ag=%d,%d,%d\n", r, maj, min);
        maj = -7; min = -7;
        r = XLbxQueryVersion(d, &maj, &min);
        printf("ext.missing.lbx.v=%d,%d,%d\n", r, maj, min);
        a = -7; b = -7;
        int c = -7;
        r = XLbxQueryExtension(d, &c, &a, &b);
        printf("ext.missing.lbx.q=%d,%d,%d,%d\n", r, c, a, b);
    }
    {
        int gev = -7, ger = -7;
        int gor = XGEQueryExtension(d, &gev, &ger);
        int gmaj = -7, gmin = -7;
        int gver = XGEQueryVersion(d, &gmaj, &gmin);
        printf("ext.ge=%d,%d,%d,%d,%d,%d\n", gor, gev, ger, gver, gmaj, gmin);
        int smaj = -7, smin = -7;
        int sor = XSecurityQueryExtension(d, &smaj, &smin);
        Xauth *xa = XSecurityAllocXauth();
        printf("ext.sec=%d,%d,%d,%d", sor, smaj, smin, xa != NULL);
        if (xa) {
            printf(",%d,%d,%d,%d", xa->address_length == 0,
                   xa->number_length == 0, xa->name_length == 0,
                   xa->data_length == 0);
            XSecurityFreeXauth(xa);
        }
        putchar('\n');
        int dmaj = -7, dmin = -7;
        int dor = XdbeQueryExtension(d, &dmaj, &dmin);
        int nvis = 1;
        Drawable vscr = DefaultRootWindow(d);
        XdbeScreenVisualInfo *dvi = XdbeGetVisualInfo(d, &vscr, &nvis);
        int dvok = 0;
        if (dvi && nvis == 1) {
            VisualID dv = XVisualIDFromVisual(DefaultVisual(d, DefaultScreen(d)));
            int dd = DefaultDepth(d, DefaultScreen(d));
            int have_def = 0, perfok = 1, total = 0;
            for (int i = 0; i < nvis; i++) {
                for (int j = 0; j < dvi[i].count; j++) {
                    total++;
                    if (dvi[i].visinfo[j].perflevel != 0) perfok = 0;
                    if (dvi[i].visinfo[j].visual == dv &&
                        dvi[i].visinfo[j].depth == dd) have_def = 1;
                }
            }
            dvok = dvi->count > 0 && total > 0 && have_def && perfok;
            XdbeFreeVisualInfo(dvi);
        }
        printf("ext.dbe.q=%d,%d,%d,%d\n", dor, dmaj, dmin, dvok);
        int dbid = XdbeBeginIdiom(d);
        int deid = XdbeEndIdiom(d);
        XSetWindowAttributes dba;
        memset(&dba, 0, sizeof dba);
        dba.override_redirect = True;
        Window dbw = XCreateWindow(d, DefaultRootWindow(d), 0, 0, 20, 20,
                                   0, CopyFromParent, InputOutput,
                                   CopyFromParent, CWOverrideRedirect, &dba);
        XMapWindow(d, dbw);
        XSync(d, False);
        XdbeBackBuffer bb = XdbeAllocateBackBufferName(d, dbw, XdbeBackground);
        XdbeBackBufferAttributes *ba0 = XdbeGetBackBufferAttributes(d, 0);
        XdbeBackBufferAttributes *bax = XdbeGetBackBufferAttributes(d, bb);
        int b0ok = ba0 != NULL && ba0->window == None;
        int bxok = bax != NULL && bax->window == dbw;
        if (ba0) XFree(ba0);
        if (bax) XFree(bax);
        unsigned long dpix = 0;
        int dsw = 0;
        if (bb != None && bb != dbw) {
            GC dgc = XCreateGC(d, bb, 0, NULL);
            XSetForeground(d, dgc, 0xff0000);
            XFillRectangle(d, bb, dgc, 0, 0, 20, 20);
            XdbeSwapInfo dswi = { dbw, XdbeBackground };
            dsw = XdbeSwapBuffers(d, &dswi, 1);
            XSync(d, False);
            XImage *dim = XGetImage(d, dbw, 0, 0, 20, 20, AllPlanes, ZPixmap);
            if (dim) {
                dpix = XGetPixel(dim, 5, 5) & 0xffffffUL;
                XDestroyImage(dim);
            }
            XFreeGC(d, dgc);
        }
        printf("ext.dbe.ops=%d,%d,%d,%d,%d,%d,%06lx\n",
               dbid, deid, bb != None && bb != dbw, b0ok, bxok, dsw, dpix);
        int dfree = bb != None ? XdbeDeallocateBackBufferName(d, bb) : 0;
        printf("ext.dbe.free=%d\n", dfree);
        XDestroyWindow(d, dbw);
    }

    {
        unsigned bw = 0, bh = 0;
        int br = XQueryBestSize(d, TileShape, DefaultRootWindow(d), 5, 6,
                                &bw, &bh);
        printf("core.best=%d,%u,%u", br, bw, bh);
        br = XQueryBestSize(d, StippleShape, DefaultRootWindow(d), 33, 21,
                            &bw, &bh);
        printf(",%d,%u,%u", br, bw, bh);
        br = XQueryBestCursor(d, DefaultRootWindow(d), 300, 200, &bw, &bh);
        printf(",%d,%u,%u\n", br, bw, bh);
        int nh = -1;
        Bool hstate = False;
        XHostAddress *hosts = XListHosts(d, &nh, &hstate);
        printf("core.hosts=%d,%d,%d\n", hosts != NULL, nh > 0, hstate);
        if (hosts) XFree(hosts);
        Display *cd = XOpenDisplay(NULL);
        if (cd) {
            int m1 = XSetCloseDownMode(cd, RetainTemporary);
            int m2 = XSetCloseDownMode(cd, RetainPermanent);
            int m3 = XSetCloseDownMode(cd, DestroyAll);
            printf("core.closedown=%d,%d,%d\n", m1, m2, m3);
            XCloseDisplay(cd);
        }
        XSetWindowAttributes cwa;
        memset(&cwa, 0, sizeof cwa);
        cwa.override_redirect = True;
        Window cp = XCreateWindow(d, DefaultRootWindow(d), 0, 0, 100, 100,
                                  0, CopyFromParent, InputOutput,
                                  CopyFromParent, CWOverrideRedirect, &cwa);
        XMapWindow(d, cp);
        Window o1 = XCreateSimpleWindow(d, cp, 0, 0, 20, 20, 0, 0, 0);
        Window o2 = XCreateSimpleWindow(d, cp, 10, 10, 20, 20, 0, 0, 0);
        Window o3 = XCreateSimpleWindow(d, cp, 20, 20, 20, 20, 0, 0, 0);
        XMapWindow(d, o1);
        XMapWindow(d, o2);
        XMapWindow(d, o3);
        XSync(d, False);
        Window cro = None, crp = None, *cch = NULL;
        unsigned int cnc = 0;
        XQueryTree(d, cp, &cro, &crp, &cch, &cnc);
        printf("core.circ.init=");
        for (unsigned int i = 0; i < cnc; i++)
            printf("%s%d", i ? "," : "",
                   cch[i] == o1 ? 1 : cch[i] == o2 ? 2 : 3);
        putchar('\n');
        if (cch) XFree(cch);
        cch = NULL; cnc = 0;
        XCirculateSubwindowsUp(d, cp);
        XSync(d, False);
        XQueryTree(d, cp, &cro, &crp, &cch, &cnc);
        printf("core.circ.up=");
        for (unsigned int i = 0; i < cnc; i++)
            printf("%s%d", i ? "," : "",
                   cch[i] == o1 ? 1 : cch[i] == o2 ? 2 : 3);
        putchar('\n');
        if (cch) XFree(cch);
        cch = NULL; cnc = 0;
        XCirculateSubwindowsDown(d, cp);
        XSync(d, False);
        XQueryTree(d, cp, &cro, &crp, &cch, &cnc);
        printf("core.circ.down=");
        for (unsigned int i = 0; i < cnc; i++)
            printf("%s%d", i ? "," : "",
                   cch[i] == o1 ? 1 : cch[i] == o2 ? 2 : 3);
        putchar('\n');
        if (cch) XFree(cch);
        cch = NULL; cnc = 0;
        XUnmapWindow(d, o2);
        XSync(d, False);
        XCirculateSubwindowsUp(d, cp);
        XSync(d, False);
        XQueryTree(d, cp, &cro, &crp, &cch, &cnc);
        printf("core.circ.unmap=");
        for (unsigned int i = 0; i < cnc; i++)
            printf("%s%d", i ? "," : "",
                   cch[i] == o1 ? 1 : cch[i] == o2 ? 2 : 3);
        putchar('\n');
        if (cch) XFree(cch);
        XDestroyWindow(d, cp);
        int gx = 0, gy = 0, gw = 0, gh = 0;
        int g1 = XGeometry(d, DefaultScreen(d), "100x50+10+20", NULL,
                           0, 0, 0, 0, 0, &gx, &gy, &gw, &gh);
        printf("core.geom.pos=%d,%d,%d,%d,%d\n", g1, gx, gy, gw, gh);
        g1 = XGeometry(d, DefaultScreen(d), "100x50-10-20", NULL,
                       0, 0, 0, 0, 0, &gx, &gy, &gw, &gh);
        printf("core.geom.neg=%d,%d,%d,%d\n", g1,
               gx == DisplayWidth(d, DefaultScreen(d)) - 10,
               gy == DisplayHeight(d, DefaultScreen(d)) - 20,
               gw == 100 && gh == 50);
        static const char pfbits[4] = { 0x0f, 0x0f, 0x30, 0x30 };
        Pixmap pfpm = XCreatePixmapFromBitmapData(d, DefaultRootWindow(d),
                                                  (char *)pfbits, 8, 4,
                                                  0xffff, 0x0000, 24);
        printf("core.pixfrombitmap=%d", pfpm != None);
        if (pfpm) {
            fingerprint_image(d, pfpm, 8, 4, "pm");
            XFreePixmap(d, pfpm);
        } else {
            putchar('\n');
        }
        int dw = 80, dh = 48;
        Pixmap dpm = XCreatePixmap(d, DefaultRootWindow(d), dw, dh, 24);
        GC dgc = XCreateGC(d, dpm, 0, NULL);
        XSetForeground(d, dgc, 0);
        XFillRectangle(d, dpm, dgc, 0, 0, dw, dh);
        XSetForeground(d, dgc, 0xffffff);
        XSetBackground(d, dgc, 0);
        XPoint dpts[] = { { 5, 5 }, { 15, 5 }, { 15, 15 }, { 5, 15 } };
        XDrawLines(d, dpm, dgc, dpts, 4, CoordModeOrigin);
        XSync(d, False);
        fingerprint_image(d, dpm, dw, dh, "draw2.lines");
        XSetForeground(d, dgc, 0);
        XFillRectangle(d, dpm, dgc, 0, 0, dw, dh);
        XSetForeground(d, dgc, 0x00ff00);
        XSegment dsegs[] = { { 2, 2, 30, 10 }, { 10, 20, 40, 20 } };
        XDrawSegments(d, dpm, dgc, dsegs, 2);
        XSync(d, False);
        fingerprint_image(d, dpm, dw, dh, "draw2.segs");
        XSetForeground(d, dgc, 0);
        XFillRectangle(d, dpm, dgc, 0, 0, dw, dh);
        XSetForeground(d, dgc, 0x0000ff);
        XRectangle drcs[] = { { 3, 4, 20, 10 }, { 30, 5, 15, 25 } };
        XDrawRectangles(d, dpm, dgc, drcs, 2);
        XSync(d, False);
        fingerprint_image(d, dpm, dw, dh, "draw2.rects");
        XSetForeground(d, dgc, 0);
        XFillRectangle(d, dpm, dgc, 0, 0, dw, dh);
        XSetForeground(d, dgc, 0xff0000);
        XArc darcs[] = { { 5, 5, 30, 20, 0, 180 * 64 },
                         { 40, 5, 20, 30, 270 * 64, 90 * 64 } };
        XDrawArcs(d, dpm, dgc, darcs, 2);
        XSync(d, False);
        fingerprint_image(d, dpm, dw, dh, "draw2.arcs");
        XSetForeground(d, dgc, 0);
        XFillRectangle(d, dpm, dgc, 0, 0, dw, dh);
        XFillArcs(d, dpm, dgc, darcs, 2);
        XSync(d, False);
        fingerprint_image(d, dpm, dw, dh, "draw2.fillarcs");
        XSetForeground(d, dgc, 0);
        XFillRectangle(d, dpm, dgc, 0, 0, dw, dh);
        XSetForeground(d, dgc, 0xffffff);
        XSetLineAttributes(d, dgc, 3, LineOnOffDash, CapRound, JoinBevel);
        XSetDashes(d, dgc, 2, "\5\3", 2);
        XDrawLine(d, dpm, dgc, 2, 30, 78, 30);
        XSync(d, False);
        fingerprint_image(d, dpm, dw, dh, "draw2.dash");
        XSetLineAttributes(d, dgc, 1, LineSolid, CapButt, JoinMiter);
        XSetForeground(d, dgc, 0);
        XFillRectangle(d, dpm, dgc, 0, 0, dw, dh);
        XSetForeground(d, dgc, 0xffffff);
        XSetClipRectangles(d, dgc, 2, 2, drcs, 2, Unsorted);
        XSetForeground(d, dgc, 0x00ffff);
        XFillRectangle(d, dpm, dgc, 0, 0, dw, dh);
        XSync(d, False);
        fingerprint_image(d, dpm, dw, dh, "draw2.cliprect");
        XSetClipMask(d, dgc, None);
        XSetForeground(d, dgc, 0);
        XFillRectangle(d, dpm, dgc, 0, 0, dw, dh);
        XSetForeground(d, dgc, 0xffffff);
        XSetClipOrigin(d, dgc, 5, 5);
        XRectangle dcr = { 0, 0, 10, 10 };
        XSetClipRectangles(d, dgc, 0, 0, &dcr, 1, Unsorted);
        XSetClipOrigin(d, dgc, 20, 10);
        XFillRectangle(d, dpm, dgc, 0, 0, dw, dh);
        XSync(d, False);
        fingerprint_image(d, dpm, dw, dh, "draw2.cliporigin");
        XSetClipMask(d, dgc, None);
        XSetClipOrigin(d, dgc, 0, 0);
        GC dgc2 = XCreateGC(d, dpm, 0, NULL);
        XSetForeground(d, dgc2, 0x123456);
        XSetLineAttributes(d, dgc2, 4, LineDoubleDash,
                           CapProjecting, JoinRound);
        XCopyGC(d, dgc2, GCForeground | GCLineWidth | GCLineStyle |
                        GCCapStyle | GCJoinStyle, dgc);
        XGCValues dgv;
        memset(&dgv, 0, sizeof dgv);
        int dgvr = XGetGCValues(d, dgc, GCForeground | GCLineWidth |
                                GCLineStyle | GCCapStyle | GCJoinStyle, &dgv);
        printf("draw2.copygc=%d,%lu,%d,%d,%d,%d,%d\n",
               dgvr, dgv.foreground, dgv.line_width, dgv.line_style,
               dgv.cap_style, dgv.join_style, XGContextFromGC(dgc) != 0);
        XFreeGC(d, dgc2);
        XSetForeground(d, dgc, 0);
        XFillRectangle(d, dpm, dgc, 0, 0, dw, dh);
        XSetForeground(d, dgc, 0xffffff);
        XFontStruct *dfs = XLoadQueryFont(d, "fixed");
        if (dfs) {
            GC dtgc = XCreateGC(d, dpm, 0, NULL);
            XSetFont(d, dtgc, dfs->fid);
            XSetForeground(d, dtgc, 0xffff);
            XTextItem dti;
            memset(&dti, 0, sizeof dti);
            dti.chars = "Hello";
            dti.nchars = 5;
            XDrawText(d, dpm, dtgc, 2, 12, &dti, 1);
            XChar2b dc2[2] = { { 0, 'H' }, { 0, 'i' } };
            XTextItem16 dti16;
            memset(&dti16, 0, sizeof dti16);
            dti16.chars = dc2;
            dti16.nchars = 2;
            XDrawText16(d, dpm, dtgc, 2, 30, &dti16, 1);
            XSync(d, False);
            fingerprint_image(d, dpm, dw, dh, "draw2.text");
            XFreeGC(d, dtgc);
            XFreeFont(d, dfs);
        } else {
            printf("draw2.text=nofont\n");
        }
        XFreeGC(d, dgc);
        XFreePixmap(d, dpm);
        XKeyboardState kbs0;
        memset(&kbs0, 0, sizeof kbs0);
        XGetKeyboardControl(d, &kbs0);
        XKeyboardControl kbc;
        memset(&kbc, 0, sizeof kbc);
        kbc.bell_percent = 75;
        kbc.bell_pitch = 500;
        kbc.bell_duration = 120;
        kbc.key_click_percent = 30;
        XChangeKeyboardControl(d, KBBellPercent | KBBellPitch |
                               KBBellDuration | KBKeyClickPercent, &kbc);
        XSync(d, False);
        XKeyboardState kbs1;
        memset(&kbs1, 0, sizeof kbs1);
        XGetKeyboardControl(d, &kbs1);
        printf("core.kbctrl=%d,%d,%u,%u,%d\n", kbs1.bell_percent,
               kbs1.bell_pitch, kbs1.bell_duration, kbs1.key_click_percent,
               kbs0.bell_percent == 50 && kbs0.bell_pitch == 400);
        XKeyboardControl kbr;
        memset(&kbr, 0, sizeof kbr);
        kbr.bell_percent = kbs0.bell_percent;
        kbr.bell_pitch = (int)kbs0.bell_pitch;
        kbr.bell_duration = (int)kbs0.bell_duration;
        kbr.key_click_percent = kbs0.key_click_percent;
        XChangeKeyboardControl(d, KBBellPercent | KBBellPitch |
                               KBBellDuration | KBKeyClickPercent, &kbr);
        XSync(d, False);
    }

    XRectangle ra_a[1] = { { 0, 0, 10, 10 } };
    XRectangle rb_b[1] = { { 5, 5, 10, 10 } };
    XRectangle inv_rect = { 2, 2, 6, 6 };
    XserverRegion fra = XFixesCreateRegion(d, ra_a, 1);
    XserverRegion frb = XFixesCreateRegion(d, rb_b, 1);
    XFixesInvertRegion(d, fra, &inv_rect, frb);
    nr = 0;
    rects = XFixesFetchRegion(d, fra, &nr);
    printf("ext.fixes.invert=%d", nr);
    if (rects) {
        for (int i = 0; i < nr && i < 4; i++)
            printf(",%d:%d,%u,%u", rects[i].x, rects[i].y,
                   rects[i].width, rects[i].height);
        XFree(rects);
    }
    putchar('\n');
    XFixesDestroyRegion(d, fra);
    XFixesDestroyRegion(d, frb);
    {
        XRectangle xr1 = { 5, 6, 7, 8 };
        XserverRegion xreg = XFixesCreateRegion(d, &xr1, 1);
        XRectangle xr2 = { 1, 2, 3, 4 };
        XFixesSetRegion(d, xreg, &xr2, 1);
        int xn = -1;
        XRectangle *xo = XFixesFetchRegion(d, xreg, &xn);
        printf("ext.fixes.set=%d,%d", xn, xo != NULL);
        if (xo && xn > 0)
            printf(",%d,%d,%u,%u", xo[0].x, xo[0].y,
                   xo[0].width, xo[0].height);
        putchar('\n');
        if (xo) XFree(xo);
        XserverRegion xdst = XFixesCreateRegion(d, NULL, 0);
        XRectangle xr3 = { 10, 10, 5, 5 };
        XFixesSetRegion(d, xreg, &xr3, 1);
        XFixesExpandRegion(d, xdst, xreg, 1, 2, 3, 4);
        xn = -1;
        xo = XFixesFetchRegion(d, xdst, &xn);
        printf("ext.fixes.expand=%d", xn);
        if (xo && xn > 0)
            printf(",%d,%d,%u,%u", xo[0].x, xo[0].y,
                   xo[0].width, xo[0].height);
        putchar('\n');
        if (xo) XFree(xo);
        static const char xbits[4] = { 0x0f, 0x0f, 0x30, 0x30 };
        Pixmap xbm = XCreateBitmapFromData(d, DefaultRootWindow(d), xbits, 8, 4);
        XserverRegion xbreg = XFixesCreateRegionFromBitmap(d, xbm);
        xn = -1;
        xo = XFixesFetchRegion(d, xbreg, &xn);
        printf("ext.fixes.bitmap=%d", xn);
        if (xo && xn > 0)
            printf(",%d,%d,%u,%u", xo[0].x, xo[0].y,
                   xo[0].width, xo[0].height);
        putchar('\n');
        if (xo) XFree(xo);
        XFixesDestroyRegion(d, xbreg);
        XFreePixmap(d, xbm);
        Pixmap xpm = XCreatePixmap(d, DefaultRootWindow(d), 10, 10,
                                   (unsigned)DefaultDepth(d, DefaultScreen(d)));
        GC xgc = XCreateGC(d, xpm, 0, NULL);
        Pixmap xcm = XCreateBitmapFromData(d, DefaultRootWindow(d), xbits, 8, 4);
        XSetClipMask(d, xgc, xcm);
        XSetClipOrigin(d, xgc, 2, 3);
        XserverRegion xgreg = XFixesCreateRegionFromGC(d, xgc);
        xn = -1;
        xo = XFixesFetchRegion(d, xgreg, &xn);
        printf("ext.fixes.gc=%d", xn);
        if (xo && xn > 0)
            printf(",%d,%d,%u,%u", xo[0].x, xo[0].y,
                   xo[0].width, xo[0].height);
        putchar('\n');
        if (xo) XFree(xo);
        XFixesDestroyRegion(d, xgreg);
        XFreeGC(d, xgc);
        XFreePixmap(d, xpm);
        XFreePixmap(d, xcm);
        XFixesDestroyRegion(d, xreg);
        XFixesDestroyRegion(d, xdst);
        int dm0 = XFixesGetClientDisconnectMode(d);
        XFixesSetClientDisconnectMode(d, 1);
        int dm1 = XFixesGetClientDisconnectMode(d);
        XFixesSetClientDisconnectMode(d, 0);
        int dm2 = XFixesGetClientDisconnectMode(d);
        printf("ext.fixes.disconnect=%d,%d,%d\n", dm0, dm1, dm2);
        XFixesCursorImage *xci = XFixesGetCursorImage(d);
        printf("ext.fixes.cursorimage=%d", xci != NULL);
        if (xci) {
            printf(",%d,%d,%d,%d,%d,%d", xci->width > 0, xci->height > 0,
                   xci->xhot < xci->width, xci->yhot < xci->height,
                   xci->pixels != NULL, xci->name != NULL);
            XFree(xci);
        }
        putchar('\n');
    }

    int min_kc = 0, max_kc = 0;
    XDisplayKeycodes(d, &min_kc, &max_kc);
    int nmap = 0;
    KeySym *kmap = XGetKeyboardMapping(d, (KeyCode)min_kc, 1, &nmap);
    printf("ext.keys.display=%d,%d,%d\n", min_kc <= 8, max_kc >= 255,
           kmap != NULL && nmap > 0);
    if (kmap) XFree(kmap);
    XModifierKeymap *modmap = XGetModifierMapping(d);
    printf("ext.keys.modmap=%d,%d\n", modmap != NULL,
           modmap ? modmap->max_keypermod : -1);
    if (modmap) {
        printf("ext.keys.modrows=");
        for (int r = 0; r < 8; r++) {
            int nz = 0;
            for (int j = 0; j < modmap->max_keypermod; j++)
                if (modmap->modifiermap[r * modmap->max_keypermod + j] != 0)
                    nz++;
            printf("%s%d", r ? "," : "", nz);
        }
        putchar('\n');
        XFreeModifiermap(modmap);
    }

    XFontStruct *fs = XLoadQueryFont(d, "fixed");
    printf("ext.font.load=%d", fs != NULL);
    if (fs) {
        unsigned long fpv = 0;
        int gfp = XGetFontProperty(fs, XA_POINT_SIZE, &fpv);
        int fw = XTextWidth(fs, "Hello", 5);
        int dir = 0, asc = 0, desc = 0;
        XCharStruct ov;
        memset(&ov, 0, sizeof ov);
        int te8 = XTextExtents(fs, "Hello", 5, &dir, &asc, &desc, &ov);
        printf(",%d,%d,%d,%d", gfp, fw > 0, ov.width == fw, asc > 0);
        const char *pnames[5] = { "PIXEL_SIZE", "RESOLUTION_X",
                                  "CAP_HEIGHT", "QUAD_WIDTH", "SLANT" };
        printf(",props=");
        for (int i = 0; i < 5; i++) {
            Atom pa = XInternAtom(d, pnames[i], True);
            unsigned long pv = 0;
            int pok = pa ? XGetFontProperty(fs, pa, &pv) : 0;
            printf("%s%d:%lu", i ? ";" : "", pok, pv);
        }
        unsigned long unknownv = 12345;
        int unk = XGetFontProperty(
            fs, XInternAtom(d, "MW_DIFF_NO_SUCH_FONT_PROP", False),
            &unknownv);
        printf(",unk=%d:%lu", unk, unknownv);
        XChar2b h16[2] = { { 0, 'H' }, { 0, 'i' } };
        int tw16 = XTextWidth16(fs, h16, 2);
        int qdir = -1, qasc = -1, qdesc = -1;
        XCharStruct qov;
        memset(&qov, 0, sizeof qov);
        int qte = XQueryTextExtents16(d, fs->fid, h16, 2,
                                      &qdir, &qasc, &qdesc, &qov);
        int tdir = -1, tasc = -1, tdesc = -1;
        XCharStruct tov;
        memset(&tov, 0, sizeof tov);
        int te16 = XTextExtents16(fs, h16, 2, &tdir, &tasc, &tdesc, &tov);
        printf(",f16=%d,%d,%d,%d,%d", tw16 > 0, qte != 0,
               qov.width == tw16, te8 == 0, te16 == 0);
        XFontStruct *qf = XQueryFont(d, fs->fid);
        printf(",q=%d,%d,%d,%d,%d", qf != NULL,
               qf && qf->ascent == fs->ascent,
               qf && qf->descent == fs->descent,
               qf && qf->max_bounds.width == fs->max_bounds.width,
               qf && qf->n_properties == fs->n_properties);
        if (qf) XFreeFontInfo(NULL, qf, 1);
        XFreeFont(d, fs);
    }
    putchar('\n');
    {
        char **missing = NULL;
        int nmissing = 0;
        char *defstr = NULL;
        XFontSet fset = XCreateFontSet(d, "fixed", &missing, &nmissing,
                                       &defstr);
        printf("ext.fontset=%d,%d", fset != NULL,
               fset ? XLocaleOfFontSet(fset) != NULL : 0);
        if (fset) {
            int mbe = XmbTextEscapement(fset, "Hello", 5);
            int u8e = Xutf8TextEscapement(fset, "Hello", 5);
            printf(",%d,%d", mbe > 0, mbe == u8e);
            XFreeFontSet(d, fset);
        }
        putchar('\n');
        /* The returned default string is not XFree-able in real libX11
         * (it points into static locale data), so leave it alone. */
        if (missing) XFreeStringList(missing);
    }
    int nf = -1;
    char **fl = XListFonts(d, "mw-no-such-font-pattern", 10, &nf);
    printf("ext.font.nomatch=%d,%d\n", fl == NULL, nf);
    if (fl) XFreeFontNames(fl);
    const char *fpat[3] = { "fixed", "FIXED", "*" };
    for (int i = 0; i < 3; i++) {
        nf = -1;
        fl = XListFonts(d, fpat[i], 100, &nf);
        printf("ext.font.list%d=%d,%d", i, fl != NULL, nf > 0);
        if (fl && nf > 0 && i < 2)
            printf(",%d", strcmp(fl[0], "fixed") == 0);
        putchar('\n');
        if (fl) XFreeFontNames(fl);
    }
    {
        static const char *const exact_fixed[] = {
            "-misc-fixed-medium-r-semicondensed--13-100-100-100-c-60-iso8859-1",
            "-misc-fixed-medium-r-semicondensed--13-120-75-75-c-60-iso8859-1",
            "-misc-fixed-medium-r-semicondensed--0-0-75-75-c-0-iso8859-1"
        };
        int exact_counts[3] = { -1, -1, -1 };
        for (int i = 0; i < 3; i++) {
            char **ex = XListFonts(d, exact_fixed[i], 10, &exact_counts[i]);
            if (ex) XFreeFontNames(ex);
        }
        printf("ext.font.exact=%d,%d,%d\n", exact_counts[0],
               exact_counts[1], exact_counts[2]);
    }
    {
        static const char info_canon[] =
            "-misc-fixed-medium-r-semicondensed--0-0-75-75-c-0-iso8859-1";
        int nfi = -1;
        XFontStruct *fi = NULL;
        char **finames = XListFontsWithInfo(d, "fixed", 10, &nfi, &fi);
        int iname = finames && nfi == 1 && finames[0] &&
                    strcmp(finames[0], info_canon) == 0;
        int imetrics = fi && nfi == 1 && fi[0].ascent == 11 &&
                       fi[0].descent == 2 && fi[0].max_bounds.width == 6;
        printf("ext.font.info=%d,%d,%d\n", nfi, iname, imetrics);
        if (finames) XFreeFontInfo(finames, fi, nfi);
        else if (fi) XFreeFontInfo(NULL, fi, nfi);
    }
    Font lfid = XLoadFont(d, "fixed");
    int uok = lfid != None ? XUnloadFont(d, lfid) : 0;
    printf("ext.font.loadunload=%d,%d\n", lfid != None, uok != 0);
    {
        int zc = -1;
        char **z = XListFonts(d, "*", 0, &zc);
        printf("ext.font.max0=%d,%d\n", z == NULL, zc);
        if (z) XFreeFontNames(z);
        int nc = -1;
        char **neg = XListFonts(d, "fixed", -5, &nc);
        printf("ext.font.maxneg=%d,%d\n", neg != NULL, nc > 0);
        if (neg) XFreeFontNames(neg);
        XFontStruct *unknown = XLoadQueryFont(d, "mw-no-such-font-at-all");
        printf("ext.font.missing=%d\n", unknown != NULL);
        if (unknown) XFreeFont(d, unknown);
        int npaths = -1;
        char **paths = XGetFontPath(d, &npaths);
        printf("ext.font.path=%d,%d\n", paths != NULL, npaths > 0);
        if (paths) XFreeFontPath(paths);
    }
    {
        XKeyboardState ks;
        memset(&ks, 0, sizeof ks);
        int kcok = XGetKeyboardControl(d, &ks);
        printf("ext.keys.kbdctrl=%d,%d,%d,%d,%d,%u\n", kcok,
               ks.bell_percent, ks.bell_pitch, ks.bell_duration,
               ks.global_auto_repeat, (unsigned char)ks.auto_repeats[0]);
        int ar0 = ks.global_auto_repeat;
        int aroff = XAutoRepeatOff(d);
        XSync(d, False);
        XGetKeyboardControl(d, &ks);
        int ar1 = ks.global_auto_repeat;
        int aron = XAutoRepeatOn(d);
        XSync(d, False);
        XGetKeyboardControl(d, &ks);
        int ar2 = ks.global_auto_repeat;
        printf("ext.keys.autorepeat=%d,%d,%d,%d,%d\n", ar0 != 0,
               aroff != 0, ar1 == 0, aron != 0, ar2 != 0);
        int sat = -1, sai = -1, sap = -1, saa = -1;
        XGetScreenSaver(d, &sat, &sai, &sap, &saa);
        printf("ext.saver.default=%d,%d,%d,%d\n", sat, sai, sap, saa);
        int ssr = XSetScreenSaver(d, 300, 60, PreferBlanking, AllowExposures);
        XSync(d, False);
        XGetScreenSaver(d, &sat, &sai, &sap, &saa);
        printf("ext.saver.set=%d,%d,%d,%d,%d\n", ssr, sat, sai, sap, saa);
        XSetScreenSaver(d, 0, 0, PreferBlanking, AllowExposures);
        int pctrl_a = -1, pctrl_d = -1, pctrl_t = -1;
        int pctrl = XGetPointerControl(d, &pctrl_a, &pctrl_d, &pctrl_t);
        unsigned int bw = 0, bh = 0;
        int best = XQueryBestSize(d, CursorShape, top, 17, 23, &bw, &bh);
        int nev = -1;
        XTimeCoord *mev = XGetMotionEvents(d, top, 0, CurrentTime, &nev);
        printf("ext.pointer.ctrl=%d,%d,%d,%d,best=%d,%u,%u,motion=%d,%d\n",
               pctrl, pctrl_a, pctrl_d, pctrl_t, best, bw, bh,
               mev != NULL, nev);
        if (mev) XFree(mev);
        unsigned char pmap[12];
        memset(pmap, 0, sizeof pmap);
        int npmap = XGetPointerMapping(d, pmap, (int)sizeof pmap);
        printf("ext.pointer.mapping=%d", npmap);
        for (int i = 0; i < npmap && i < 12; i++) printf(",%u", pmap[i]);
        putchar('\n');
        unsigned char pswap[10];
        memset(pswap, 0, sizeof pswap);
        for (int i = 0; i < 10 && i < npmap; i++) pswap[i] = pmap[i];
        unsigned char tmpm = pswap[0]; pswap[0] = pswap[1]; pswap[1] = tmpm;
        int pmset = XSetPointerMapping(d, pswap, 10);
        XSync(d, False);
        unsigned char pgot[10];
        memset(pgot, 0, sizeof pgot);
        int pmgot = XGetPointerMapping(d, pgot, 10);
        int pmsame = pmgot == 10 && memcmp(pgot, pswap, 10) == 0;
        XSetPointerMapping(d, pmap, 10);
        XSync(d, False);
        memset(pgot, 0, sizeof pgot);
        XGetPointerMapping(d, pgot, 10);
        int pmrest = memcmp(pgot, pmap, 10) == 0;
        printf("ext.pointer.setmap=%d,%d,%d\n", pmset, pmsame, pmrest);
        printf("ext.pointer.motionbuf=%lu\n",
               (unsigned long)XDisplayMotionBufferSize(d));
        unsigned int tw = 0, th = 0, sw = 0, sh = 0;
        int bt = XQueryBestSize(d, TileShape, top, 17, 23, &tw, &th);
        int bs = XQueryBestSize(d, StippleShape, top, 3, 5, &sw, &sh);
        printf("ext.pointer.bestmore=%d,%u,%u,%d,%u,%u\n",
               bt, tw, th, bs, sw, sh);
        {
            int save_a = pctrl_a, save_d = pctrl_d, save_t = pctrl_t;
            int ga = -1, gd = -1, gt = -1;
            int pc1 = XChangePointerControl(d, True, True, 3, 5, 7);
            XSync(d, False);
            XGetPointerControl(d, &ga, &gd, &gt);
            printf("ext.pointer.ctrl.set=%d,%d,%d,%d\n", pc1, ga, gd, gt);
            int pc2 = XChangePointerControl(d, False, True, 9, 9, 11);
            XSync(d, False);
            XGetPointerControl(d, &ga, &gd, &gt);
            printf("ext.pointer.ctrl.thresh=%d,%d,%d,%d\n", pc2, ga, gd, gt);
            int pc3 = XChangePointerControl(d, True, False, 13, 17, 19);
            XSync(d, False);
            XGetPointerControl(d, &ga, &gd, &gt);
            printf("ext.pointer.ctrl.accel=%d,%d,%d,%d\n", pc3, ga, gd, gt);
            XChangePointerControl(d, True, True, save_a, save_d, save_t);
            XSync(d, False);
        }
        XEvent cev;
        memset(&cev, 0, sizeof cev);
        cev.type = ClientMessage;
        int ed_non = XGetEventData(d, (XGenericEventCookie *)&cev);
        memset(&cev, 0, sizeof cev);
        cev.type = GenericEvent;
        int ed_empty = XGetEventData(d, (XGenericEventCookie *)&cev);
        printf("ext.event.data=%d,%d\n", ed_non, ed_empty);
    }
    {
        setlocale(LC_ALL, "C");
        XOM om = XOpenOM(d, NULL, "", "");
        int omok = om != NULL;
        int omdisp = om && XDisplayOfOM(om) == d;
        char *omloc = om ? XLocaleOfOM(om) : NULL;
        int omlocok = omloc && strcmp(omloc, "C") == 0;
        XOC ocnull = om ? XCreateOC(om, NULL) : NULL;
        int ocno = ocnull == NULL;
        if (ocnull) XDestroyOC(ocnull);
        XOC oc = om ? XCreateOC(om, XNBaseFontName, "fixed", NULL) : NULL;
        int ocok = oc != NULL;
        int ocom = oc && XOMOfOC(oc) == om;
        int dummy = 0;
        char *base_out = NULL;
        char *omgerr = om ? XGetOMValues(om, "bogus", &dummy, NULL) : NULL;
        char *omserr = om ? XSetOMValues(om, "bogus", "v", NULL) : NULL;
        char *ocgerr = oc ? XGetOCValues(oc, "bogus", &dummy, NULL) : NULL;
        char *ocserr = oc ? XSetOCValues(oc, "bogus", "v", NULL) : NULL;
        char *ocbgerr = oc ? XGetOCValues(oc, XNBaseFontName, &base_out, NULL)
                           : NULL;
        char *ocbserr = oc ? XSetOCValues(oc, XNBaseFontName, "other", NULL)
                           : NULL;
        printf("ext.xoc.values=%d,%d,%d,%d,%d,%d\n",
               omgerr && strcmp(omgerr, "bogus") == 0,
               omserr && strcmp(omserr, "bogus") == 0,
               ocgerr && strcmp(ocgerr, "bogus") == 0,
               ocserr && strcmp(ocserr, "bogus") == 0,
               ocbgerr == NULL && base_out &&
                   strcmp(base_out, "fixed") == 0,
               ocbserr && strcmp(ocbserr, "baseFontName") == 0);
        if (oc) XDestroyOC(oc);
        if (om) XCloseOM(om);
        printf("ext.xom=%d,%d,%d,%d,%d,%d\n",
               omok, omdisp, omlocok, ocno, ocok, ocom);
        int sup = XSupportsLocale() != 0;
        XIM xim = XOpenIM(d, NULL, NULL, NULL);
        int imok = xim != NULL;
        int st_ok = 0, err_ok = 0, ic_ok = 0, icv_ok = 0;
        XIMStyle got_style = 0;
        Window client_win = None;
        if (xim) {
            XIMStyles *styles = NULL;
            char *err = XGetIMValues(xim, XNQueryInputStyle, &styles, NULL);
            err_ok = err == NULL;
            st_ok = styles != NULL && styles->count_styles > 0;
            if (styles) XFree(styles);
            Window xw = XCreateSimpleWindow(d, top, 0, 0, 40, 30, 0, 0, 0);
            XIC ic = XCreateIC(xim, XNInputStyle,
                               XIMPreeditNothing | XIMStatusNothing,
                               XNClientWindow, xw,
                               XNFocusWindow, xw, NULL);
            ic_ok = ic != NULL;
            if (ic) {
                char *err2 = XGetICValues(ic, XNInputStyle, &got_style,
                                          XNClientWindow, &client_win, NULL);
                icv_ok = err2 == NULL && got_style ==
                    (XIMPreeditNothing | XIMStatusNothing) &&
                    client_win == xw;
                XDestroyIC(ic);
            }
            XDestroyWindow(d, xw);
            XCloseIM(xim);
        }
        printf("ext.xim=%d,%d,%d,%d,%d,%d,%lu,%d\n", sup, imok, err_ok,
               st_ok, ic_ok, icv_ok, (unsigned long)got_style,
               client_win != None);
    }

    Pixmap rp = XCreatePixmap(d, top, 10, 10,
                              (unsigned int)DefaultDepth(d, DefaultScreen(d)));
    Picture rpic = XRenderCreatePicture(d, rp, pf, 0, NULL);
    XRenderColor rcol = { 0x1234, 0x5678, 0x9abc, 0xffff };
    XRenderFillRectangle(d, PictOpSrc, rpic, &rcol, 0, 0, 10, 10);
    XSync(d, False);
    XImage *rim = XGetImage(d, rp, 0, 0, 10, 10, AllPlanes, ZPixmap);
    printf("ext.render.fill=%d,0x%lx\n", rpic != None,
           rim ? (XGetPixel(rim, 5, 5) & 0xffffffUL) : 0UL);
    if (rim) XDestroyImage(rim);
    if (rpic != None) XRenderFreePicture(d, rpic);
    XFreePixmap(d, rp);

    {
        Window rroot = DefaultRootWindow(d);
        Pixmap cpm = XCreatePixmap(d, rroot, 20, 20,
                                   (unsigned int)DefaultDepth(d, DefaultScreen(d)));
        GC cgc = XCreateGC(d, cpm, 0, NULL);
        XSetForeground(d, cgc, 0x000000UL);
        XFillRectangle(d, cpm, cgc, 0, 0, 20, 20);
        XSync(d, False);
        Picture cpic = XRenderCreatePicture(d, cpm, pf, 0, NULL);
        XRectangle clipr = { 5, 5, 10, 10 };
        XserverRegion creg = XFixesCreateRegion(d, &clipr, 1);
        XFixesSetPictureClipRegion(d, cpic, 0, 0, creg);
        XRenderColor rcol2 = { 0xffff, 0, 0, 0xffff };
        XRenderFillRectangle(d, PictOpSrc, cpic, &rcol2, 0, 0, 20, 20);
        XSync(d, False);
        XImage *cim = XGetImage(d, cpm, 0, 0, 20, 20, AllPlanes, ZPixmap);
        printf("ext.render.clip=%d,%d,%d\n",
               cim && (XGetPixel(cim, 5, 5) & 0xffffffUL) == 0xff0000UL,
               cim && (XGetPixel(cim, 14, 14) & 0xffffffUL) == 0xff0000UL,
               cim && (XGetPixel(cim, 4, 5) & 0xffffffUL) == 0);
        if (cim) XDestroyImage(cim);
        XserverRegion cback = XFixesCreateRegionFromPicture(d, cpic);
        int ncb = 0;
        XRectangle *cbr = cback != None
            ? XFixesFetchRegion(d, cback, &ncb) : NULL;
        printf("ext.fixes.clipregion=%d,%d", cback != None, ncb);
        if (cbr && ncb > 0)
            printf(",%d:%d,%u,%u", cbr[0].x, cbr[0].y,
                   cbr[0].width, cbr[0].height);
        putchar('\n');
        if (cbr) XFree(cbr);
        if (cback != None) XFixesDestroyRegion(d, cback);
        XFixesSetPictureClipRegion(d, cpic, 0, 0, None);
        XRectangle fr[2] = { { 1, 1, 3, 3 }, { 10, 10, 4, 4 } };
        XRenderColor gcol = { 0, 0xffff, 0, 0xffff };
        XRenderFillRectangles(d, PictOpSrc, cpic, &gcol, fr, 2);
        XSync(d, False);
        cim = XGetImage(d, cpm, 0, 0, 20, 20, AllPlanes, ZPixmap);
        printf("ext.render.fillrects=%d,%d,%d\n",
               cim && (XGetPixel(cim, 1, 1) & 0xffffffUL) == 0x00ff00UL,
               cim && (XGetPixel(cim, 10, 10) & 0xffffffUL) == 0x00ff00UL,
               cim && (XGetPixel(cim, 5, 5) & 0xffffffUL) == 0xff0000UL);
        if (cim) XDestroyImage(cim);
        Pixmap cspm = XCreatePixmap(d, rroot, 20, 20,
                                     (unsigned int)DefaultDepth(d, DefaultScreen(d)));
        Picture cspic = XRenderCreatePicture(d, cspm, pf, 0, NULL);
        XRenderColor bcol = { 0, 0, 0xffff, 0xffff };
        XRenderFillRectangle(d, PictOpSrc, cspic, &bcol, 0, 0, 20, 20);
        XRenderComposite(d, PictOpSrc, cspic, None, cpic,
                         0, 0, 0, 0, 2, 3, 5, 4);
        XSync(d, False);
        cim = XGetImage(d, cpm, 0, 0, 20, 20, AllPlanes, ZPixmap);
        printf("ext.render.composite=%d,%d,%d\n",
               cim && (XGetPixel(cim, 2, 3) & 0xffffffUL) == 0x0000ffUL,
               cim && (XGetPixel(cim, 6, 6) & 0xffffffUL) == 0x0000ffUL,
               cim && (XGetPixel(cim, 7, 7) & 0xffffffUL) == 0xff0000UL);
        if (cim) XDestroyImage(cim);
        Picture solidpic = XRenderCreateSolidFill(d, &bcol);
        XRenderComposite(d, PictOpSrc, solidpic, None, cpic,
                         0, 0, 0, 0, 16, 16, 3, 3);
        XSync(d, False);
        cim = XGetImage(d, cpm, 0, 0, 20, 20, AllPlanes, ZPixmap);
        printf("ext.render.solid=%d,%d,%d\n", solidpic != None,
               cim && (XGetPixel(cim, 16, 16) & 0xffffffUL) == 0x0000ffUL,
               cim && (XGetPixel(cim, 19, 19) & 0xffffffUL) != 0x0000ffUL);
        if (cim) XDestroyImage(cim);
        if (solidpic != None) XRenderFreePicture(d, solidpic);
        XRenderFreePicture(d, cspic);
        XFreePixmap(d, cspm);
        XRenderFreePicture(d, cpic);
        XFreeGC(d, cgc);
        XFreePixmap(d, cpm);
        XFixesDestroyRegion(d, creg);

        XSetWindowAttributes cswa;
        memset(&cswa, 0, sizeof cswa);
        cswa.override_redirect = True;
        Window csrc = XCreateWindow(d, rroot, 0, 0, 30, 30, 0,
                                    CopyFromParent, InputOutput,
                                    CopyFromParent, CWOverrideRedirect,
                                    &cswa);
        XRectangle srect = { 2, 3, 10, 10 };
        XShapeCombineRectangles(d, csrc, ShapeBounding, 0, 0, &srect, 1,
                                ShapeSet, Unsorted);
        XSync(d, False);
        Window cdst = XCreateWindow(d, rroot, 0, 0, 30, 30, 0,
                                    CopyFromParent, InputOutput,
                                    CopyFromParent, CWOverrideRedirect,
                                    &cswa);
        XShapeCombineShape(d, cdst, ShapeBounding, 5, 5, csrc, ShapeBounding,
                           ShapeSet);
        XSync(d, False);
        int ncc = 0, cord = 0;
        XRectangle *crects = XShapeGetRectangles(d, cdst, ShapeBounding,
                                                 &ncc, &cord);
        printf("ext.shape.combine=%d,%d,%d", crects != NULL, ncc, cord);
        if (crects && ncc > 0)
            printf(",%d:%d,%u,%u", crects[0].x, crects[0].y,
                   crects[0].width, crects[0].height);
        putchar('\n');
        if (crects) XFree(crects);
        XDestroyWindow(d, cdst);
        XDestroyWindow(d, csrc);
    }

    Damage dam = XDamageCreate(d, top, XDamageReportRawRectangles);
    printf("ext.damage.create=%d\n", dam != None);
    if (dam != None) XDamageDestroy(d, dam);

    maj = 0; min = 0;
    int qkey = XQueryKeymap(d, (char[32]){ 0 });
    KeyCode kc = XKeysymToKeycode(d, XK_a);
    printf("ext.keys.map=%d,%d,%lu,%lu,%lu\n", qkey, kc != 0,
           (unsigned long)XkbKeycodeToKeysym(d, kc, 0, 0),
           (unsigned long)XkbKeycodeToKeysym(d, kc, 0, 1),
           (unsigned long)XkbKeysymToModifiers(d, XK_a));
    {
        int kper = -1;
        KeySym *akmap = XGetKeyboardMapping(d, kc, 1, &kper);
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wdeprecated-declarations"
        KeySym ck0 = XKeycodeToKeysym(d, kc, 0);
        KeySym ck2 = XKeycodeToKeysym(d, kc, 2);
        XKeyEvent lkev;
        memset(&lkev, 0, sizeof lkev);
        lkev.display = d;
        lkev.keycode = kc;
        KeySym lk2 = XLookupKeysym(&lkev, 2);
#pragma GCC diagnostic pop
        printf("ext.keys.coremap=%d,%d,%d,%d,%d,%d\n", kper,
               akmap != NULL && akmap[0] == ck0 && akmap[1] == XK_A,
               ck2 == 0, lk2 == 0,
               XkbKeycodeToKeysym(d, kc, 1, 0) == 0,
               XkbKeycodeToKeysym(d, kc, 1, 1) == 0);
        if (akmap) XFree(akmap);
    }
    {
        XKeyEvent kev;
        memset(&kev, 0, sizeof kev);
        kev.type = KeyPress;
        kev.display = d;
        kev.keycode = kc;
        char kbuf[8];
        memset(kbuf, 0, sizeof kbuf);
        KeySym lks = 0;
        int lkn = XLookupString(&kev, kbuf, sizeof kbuf, &lks, NULL);
        printf("ext.keys.lookup0=%d,%d,0x%lx", lkn,
               lkn == 1 && kbuf[0] == 'a', (unsigned long)lks);
        kev.state = ShiftMask;
        memset(kbuf, 0, sizeof kbuf);
        lks = 0;
        lkn = XLookupString(&kev, kbuf, sizeof kbuf, &lks, NULL);
        printf(",%d,%d,0x%lx\n", lkn,
               lkn == 1 && kbuf[0] == 'A', (unsigned long)lks);
    }
    XkbDescPtr map = XkbGetMap(d, XkbAllClientInfoMask, XkbUseCoreKbd);
    printf("ext.keys.xkbmap=%d\n", map != NULL);
    if (map) {
        KeySym tk = 0;
        unsigned int tmods = 0;
        Bool tok = XkbTranslateKeyCode(map, kc, ShiftMask, &tmods, &tk);
        printf("ext.keys.translate=%d,0x%lx,%u\n", tok,
               (unsigned long)tk, tmods);
        XkbFreeKeyboard(map, XkbAllComponentsMask, True);
    }
    XkbStateRec xst;
    memset(&xst, 0, sizeof xst);
    int sret = XkbGetState(d, XkbUseCoreKbd, &xst);
    printf("ext.keys.state=%d,%d,%u,%u,%u\n", sret, xst.group,
           xst.locked_mods, xst.base_mods, xst.latched_mods);
    XkbDescPtr xmap = XkbGetMap(d, XkbAllClientInfoMask, XkbUseCoreKbd);
    if (xmap) {
        int cok = XkbGetControls(d, XkbAllControlsMask, xmap);
        int nok = XkbGetNames(d, XkbAllNamesMask, xmap);
        int iok = XkbGetIndicatorMap(d, XkbAllIndicatorsMask, xmap);
        unsigned int ist = 0;
        int sok = XkbGetIndicatorState(d, XkbUseCoreKbd, &ist);
        printf("ext.keys.xkbcontrols=%d,%d,%d,%d,%d\n",
               cok == Success, nok == Success, iok == Success,
               sok == Success,
               xmap->ctrls ? xmap->ctrls->num_groups : -1);
        XkbFreeKeyboard(xmap, XkbAllComponentsMask, True);
    }
    KeySym lks = 0;
    unsigned int lconsumed = 0;
    int lok = XkbLookupKeySym(d, kc, ShiftMask, &lconsumed, &lks);
    char tbuf[8];
    memset(tbuf, 0, sizeof tbuf);
    KeySym tsym = XK_a;
    int textra = 0;
    int tn = XkbTranslateKeySym(d, &tsym, 0, tbuf, sizeof tbuf, &textra);
    printf("ext.keys.xkbsym=%d,%d,%d,%d,%d\n", lok, lks == XK_A,
           lconsumed, tn, tn == 1 && tbuf[0] == 'a');
    {
        XSizeHints zh;
        memset(&zh, 0, sizeof zh);
        zh.flags = PSize | PMinSize | PMaxSize;
        zh.width = 123; zh.height = 45;
        zh.min_width = 50; zh.min_height = 20;
        zh.max_width = 200; zh.max_height = 100;
        int sz = XSetZoomHints(d, top, &zh);
        XSync(d, False);
        XSizeHints zg;
        memset(&zg, 0, sizeof zg);
        int gz = XGetZoomHints(d, top, &zg);
        printf("ext.wm.zoom=%d,%d,%ld,%d,%d,%d,%d\n", sz != 0, gz != 0,
               (long)zg.flags, zg.width, zg.height, zg.min_width,
               zg.max_width);
        Atom map = XInternAtom(d, "RGB_DEFAULT_MAP", False);
        XStandardColormap scm[2];
        memset(scm, 0, sizeof scm);
        for (int i = 0; i < 2; i++) {
            scm[i].colormap = DefaultColormap(d, DefaultScreen(d));
            scm[i].red_max = 255; scm[i].red_mult = 65536;
            scm[i].green_max = 255; scm[i].green_mult = 256;
            scm[i].blue_max = 255; scm[i].blue_mult = 1;
            scm[i].visualid = DefaultVisual(d, DefaultScreen(d))->visualid;
        }
        XSetRGBColormaps(d, top, scm, 2, map);
        XSync(d, False);
        XStandardColormap *gsc = NULL;
        int ng = -1;
        int gr = XGetRGBColormaps(d, top, &gsc, &ng, map);
        printf("ext.wm.rgb=%d,%d,%d,%d,%d\n", gr != 0, ng,
               gsc && ng > 0 &&
                   gsc[0].colormap ==
                       DefaultColormap(d, DefaultScreen(d)),
               gsc && ng > 0 && gsc[0].red_max == 255,
               gsc && ng > 0 && gsc[0].green_max == 255);
        if (gsc) XFree(gsc);
    }
    {
        XSetWindowAttributes hswa;
        memset(&hswa, 0, sizeof hswa);
        hswa.override_redirect = True;
        Window hw = XCreateWindow(d, DefaultRootWindow(d), 0, 0, 50, 50, 0,
                                  CopyFromParent, InputOutput,
                                  CopyFromParent, CWOverrideRedirect, &hswa);
        char hname[] = "DifferentialName";
        XTextProperty htp;
        memset(&htp, 0, sizeof htp);
        htp.value = (unsigned char *)hname;
        htp.encoding = XA_STRING;
        htp.format = 8;
        htp.nitems = 16;
        XSetWMName(d, hw, &htp);
        XSync(d, False);
        XTextProperty hgot;
        memset(&hgot, 0, sizeof hgot);
        int hgn = XGetWMName(d, hw, &hgot);
        printf("ext.name.wm=%d,%d,%lu,%d\n", hgn != 0, hgot.value != NULL,
               (unsigned long)hgot.nitems,
               hgot.value && strncmp((char *)hgot.value,
                                     "DifferentialName", 16) == 0);
        if (hgot.value) XFree(hgot.value);
        char iname[] = "DiffIcon";
        XTextProperty hitp;
        memset(&hitp, 0, sizeof hitp);
        hitp.value = (unsigned char *)iname;
        hitp.encoding = XA_STRING;
        hitp.format = 8;
        hitp.nitems = 8;
        XSetWMIconName(d, hw, &hitp);
        XSync(d, False);
        memset(&hgot, 0, sizeof hgot);
        int hig = XGetWMIconName(d, hw, &hgot);
        printf("ext.name.icon=%d,%d,%lu,%d\n", hig != 0, hgot.value != NULL,
               (unsigned long)hgot.nitems,
               hgot.value && strncmp((char *)hgot.value, "DiffIcon", 8) == 0);
        if (hgot.value) XFree(hgot.value);
        XSizeHints nh;
        memset(&nh, 0, sizeof nh);
        nh.flags = PSize | PPosition;
        nh.width = 140; nh.height = 80;
        nh.x = 11; nh.y = 12;
        int snh = XSetNormalHints(d, hw, &nh);
        XSync(d, False);
        XSizeHints ngh;
        memset(&ngh, 0, sizeof ngh);
        int gngh = XGetNormalHints(d, hw, &ngh);
        printf("ext.hints.normal=%d,%d,%ld,%d,%d,%d,%d\n", snh != 0,
               gngh != 0, (long)ngh.flags, ngh.width, ngh.height,
               ngh.x, ngh.y);
        XSizeHints szh;
        memset(&szh, 0, sizeof szh);
        szh.flags = PMinSize | PMaxSize;
        szh.min_width = 20; szh.min_height = 21;
        szh.max_width = 300; szh.max_height = 301;
        int ssz = XSetSizeHints(d, hw, &szh, XA_WM_SIZE_HINTS);
        XSync(d, False);
        XSizeHints gsz;
        memset(&gsz, 0, sizeof gsz);
        int gszok = XGetSizeHints(d, hw, &gsz, XA_WM_SIZE_HINTS);
        printf("ext.hints.size=%d,%d,%ld,%d,%d,%d,%d\n", ssz != 0,
               gszok != 0, (long)gsz.flags, gsz.min_width, gsz.min_height,
               gsz.max_width, gsz.max_height);
        XDestroyWindow(d, hw);
    }
    {
        Atom fsel = XInternAtom(d, "MW_DIFF_XFIXES_SEL", False);
        int fevb = 0, ferb = 0;
        int fok = XFixesQueryExtension(d, &fevb, &ferb);
        XFixesSelectSelectionInput(d, top, fsel,
                                   XFixesSetSelectionOwnerNotifyMask);
        XSync(d, False);
        XSetSelectionOwner(d, fsel, top, CurrentTime);
        XSync(d, False);
        XEvent fsev;
        memset(&fsev, 0, sizeof fsev);
        int fgot = XCheckTypedWindowEvent(d, top,
                                          fevb + XFixesSelectionNotify,
                                          &fsev);
        XFixesSelectionNotifyEvent *fx =
            (XFixesSelectionNotifyEvent *)&fsev;
        printf("ext.fixes.selnotify=%d,%d,%d,%d,%d\n", fok != 0, fgot,
               fsev.type == fevb + XFixesSelectionNotify,
               fx->selection == fsel, fx->owner == top);
        XSetSelectionOwner(d, fsel, None, CurrentTime);
        XSync(d, False);
        XFixesSelectSelectionInput(d, top, fsel, 0);
    }
}

static void probe_drawing(Display *d, Window top)
{
    int scr = DefaultScreen(d);
    unsigned int depth = (unsigned int)DefaultDepth(d, scr);
    Pixmap pm = XCreatePixmap(d, top, 64, 36, depth);
    GC gc = XCreateGC(d, pm, 0, NULL);
    XSetFunction(d, gc, GXcopy);
    XSetForeground(d, gc, 0UL);
    XFillRectangle(d, pm, gc, 0, 0, 64, 36);
    XSync(d, False);
    fingerprint_image(d, pm, 64, 36, "draw.blank");
    XSetForeground(d, gc, 0xffffffUL);
    XDrawPoint(d, pm, gc, 2, 2);
    XPoint pts[3] = { { 5, 2 }, { 7, 2 }, { 9, 2 } };
    XDrawPoints(d, pm, gc, pts, 3, CoordModeOrigin);
    XSync(d, False);
    fingerprint_image(d, pm, 64, 36, "draw.points");
    XDrawLine(d, pm, gc, 12, 2, 30, 2);
    XSync(d, False);
    fingerprint_image(d, pm, 64, 36, "draw.lineh");
    XDrawLine(d, pm, gc, 12, 6, 30, 16);
    XSync(d, False);
    fingerprint_image(d, pm, 64, 36, "draw.linediag");
    XDrawRectangle(d, pm, gc, 4, 12, 20, 12);
    XSync(d, False);
    fingerprint_image(d, pm, 64, 36, "draw.rect");
    XRectangle rs[2] = { { 30, 12, 8, 6 }, { 42, 20, 12, 8 } };
    XFillRectangles(d, pm, gc, rs, 2);
    XSync(d, False);
    fingerprint_image(d, pm, 64, 36, "draw.fillrects");
    XPoint poly[3] = { { 2, 27 }, { 14, 27 }, { 8, 34 } };
    XFillPolygon(d, pm, gc, poly, 3, Convex, CoordModeOrigin);
    XSync(d, False);
    fingerprint_image(d, pm, 64, 36, "draw.fillpoly");
    int darc = XDrawArc(d, pm, gc, 30, 4, 16, 12, 0, 360 * 64);
    XSync(d, False);
    printf("draw.arc.ret=%d\n", darc != 0);
    bbox_image(d, pm, 64, 36, "draw.arc.bbox");
    /* Reset before measuring the filled arc pixels independently. */
    XSetForeground(d, gc, 0UL);
    XFillRectangle(d, pm, gc, 0, 0, 64, 36);
    XSetForeground(d, gc, 0xffffffUL);
    int farc = XFillArc(d, pm, gc, 48, 4, 12, 12, 0, 180 * 64);
    XSync(d, False);
    printf("draw.fillarc.ret=%d\n", farc != 0);
    fingerprint_image(d, pm, 64, 36, "draw.fillarc");

    /* Core fixed-font text and image text (XDrawImageString also paints the
     * character cell background). */
    XSetForeground(d, gc, 0UL);
    XFillRectangle(d, pm, gc, 0, 0, 64, 36);
    XSetForeground(d, gc, 0xffffffUL);
    XFontStruct *dfont = XLoadQueryFont(d, "fixed");
    if (dfont) {
        XSetFont(d, gc, dfont->fid);
        XDrawString(d, pm, gc, 2, 12, "Hello", 5);
        XDrawImageString(d, pm, gc, 2, 28, "Ag@i", 4);
        XSync(d, False);
        fingerprint_image(d, pm, 64, 36, "draw.text");
        static const XChar2b s16[6] = {
            { 0, 'H' }, { 0, 'e' }, { 0, 'l' }, { 0, 'l' },
            { 0, 'o' }, { 0, 0xe9 }
        };
        XSetForeground(d, gc, 0UL);
        XFillRectangle(d, pm, gc, 0, 0, 64, 36);
        XSetForeground(d, gc, 0xffffffUL);
        XDrawString16(d, pm, gc, 2, 14, s16, 6);
        XSync(d, False);
        fingerprint_image(d, pm, 64, 36, "draw.text16");
        XSetForeground(d, gc, 0UL);
        XFillRectangle(d, pm, gc, 0, 0, 64, 36);
        XSetForeground(d, gc, 0xffffffUL);
        XDrawImageString16(d, pm, gc, 2, 30, s16, 6);
        XSync(d, False);
        fingerprint_image(d, pm, 64, 36, "draw.imgtext16");
        setlocale(LC_ALL, "C");
        char **fmiss = NULL;
        int fnmiss = 0;
        char *fdefs = NULL;
        XFontSet dfs = XCreateFontSet(d, "fixed", &fmiss, &fnmiss, &fdefs);
        if (dfs) {
            XSetForeground(d, gc, 0UL);
            XFillRectangle(d, pm, gc, 0, 0, 64, 36);
            XSetForeground(d, gc, 0xffffffUL);
            XmbDrawString(d, pm, dfs, gc, 2, 14, "Hello", 5);
            XSync(d, False);
            fingerprint_image(d, pm, 64, 36, "draw.fs.mb");
            XSetForeground(d, gc, 0UL);
            XFillRectangle(d, pm, gc, 0, 0, 64, 36);
            XSetForeground(d, gc, 0xffffffUL);
            Xutf8DrawString(d, pm, dfs, gc, 2, 14, "Ag\xc3\xa9", 4);
            XSync(d, False);
            fingerprint_image(d, pm, 64, 36, "draw.fs.u8");
            XSetForeground(d, gc, 0UL);
            XFillRectangle(d, pm, gc, 0, 0, 64, 36);
            XSetForeground(d, gc, 0xffffffUL);
            wchar_t ws[4] = { L'W', L'i', L'd', L'e' };
            XwcDrawString(d, pm, dfs, gc, 2, 14, ws, 4);
            XSync(d, False);
            fingerprint_image(d, pm, 64, 36, "draw.fs.wc");
            XFreeFontSet(d, dfs);
        } else {
            printf("draw.fs=none\n");
        }
        if (fmiss) XFreeStringList(fmiss);
        XFreeFont(d, dfont);
    } else {
        printf("draw.text=no-font\n");
    }

    /* XCopyPlane from a 1-bit bitmap with foreground/background colours. */
    static const char bits[2] = { 0x05, 0x02 };
    Pixmap bm = XCreateBitmapFromData(d, top, bits, 8, 2);
    Pixmap pm2 = XCreatePixmap(d, top, 20, 10, depth);
    GC gc2 = XCreateGC(d, pm2, 0, NULL);
    XSetForeground(d, gc2, 0x101010UL);
    XFillRectangle(d, pm2, gc2, 0, 0, 20, 10);
    XSetForeground(d, gc2, 0x00ff00UL);
    XSetBackground(d, gc2, 0x0000ffUL);
    int cp = XCopyPlane(d, bm, pm2, gc2, 0, 0, 8, 2, 4, 3, 1);
    XSync(d, False);
    printf("draw.copyplane.ok=%d\n", cp != 0);
    fingerprint_image(d, pm2, 20, 10, "draw.copyplane");
    XFreeGC(d, gc2);
    XFreePixmap(d, pm2);
    XFreePixmap(d, bm);

    /* XPutImage from a caller-constructed XImage. */
    unsigned char *ibuf = (unsigned char *)calloc(16u * 8u, 4u);
    XImage *xi = XCreateImage(d, DefaultVisual(d, scr), depth, ZPixmap, 0,
                              (char *)ibuf, 16, 8, 32, 16 * 4);
    if (xi) {
        for (int y = 0; y < 8; y++)
            for (int x = 0; x < 16; x++)
                XPutPixel(xi, x, y,
                          ((x + y) % 3) == 0 ? 0x112233UL : 0x445566UL);
        Pixmap pm3 = XCreatePixmap(d, top, 24, 12, depth);
        GC gc3 = XCreateGC(d, pm3, 0, NULL);
        XSetForeground(d, gc3, 0UL);
        XFillRectangle(d, pm3, gc3, 0, 0, 24, 12);
        int pr = XPutImage(d, pm3, gc3, xi, 0, 0, 3, 2, 16, 8);
        XSync(d, False);
        printf("draw.putimage.ok=%d\n", pr != 0);
        fingerprint_image(d, pm3, 24, 12, "draw.putimage");
        XFreeGC(d, gc3);
        XFreePixmap(d, pm3);
        XDestroyImage(xi);
    } else printf("draw.putimage.create=0\n");

    XFreeGC(d, gc);
    XFreePixmap(d, pm);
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
    GC gd = XCreateGC(d, pm, 0, NULL);
    XGCValues dv;
    memset(&dv, 0, sizeof dv);
    int dgres = XGetGCValues(d, gd, GCForeground | GCBackground | GCFont |
                                      GCTile | GCStipple | GCGraphicsExposures,
                             &dv);
    XGCValues dv2, dv3;
    memset(&dv2, 0, sizeof dv2);
    memset(&dv3, 0, sizeof dv3);
    int dgdash = XGetGCValues(d, gd, GCDashList, &dv2);
    int dgclip = XGetGCValues(d, gd, GCClipMask, &dv3);
    printf("gc.defaults=%d,%lu,%lu,%d,%d,%d,%d,%d,%d,%d\n", dgres,
           dv.foreground, dv.background, dv.font == (Font)~0UL,
           dv.tile == (Pixmap)~0UL, dv.stipple == (Pixmap)~0UL,
           dv.graphics_exposures, dgdash, dgclip, dgres != 0);
    XFreeGC(d, gd);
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
    Status ub = (uok == Success)
                    ? Xutf8TextPropertyToTextList(d, &utp, &uback, &nuback)
                    : -1;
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

    /* ---------------------------------------------------- extended probes */

    /* Window background, border, cursor and clear operations. */
    int bgs = XSetWindowBackground(d, top, 0x223344UL);
    int bds = XSetWindowBorder(d, top, 0x556677UL);
    XSync(d, False);
    Pixmap bgpm = XCreatePixmap(d, top, 4, 4, DefaultDepth(d, s));
    int bgps = XSetWindowBackgroundPixmap(d, top, bgpm);
    int bgpn = XSetWindowBackgroundPixmap(d, top, None);
    int bdps = XSetWindowBorderPixmap(d, top, bgpm);
    int bdpn = XSetWindowBorderPixmap(d, top, None);
    XSync(d, False);
    printf("win.setters=%d,%d,%d,%d,%d,%d\n", bgs, bds, bgps, bgpn, bdps,
           bdpn);
    XFreePixmap(d, bgpm);

    Cursor cur = XCreateFontCursor(d, XC_left_ptr);
    printf("cursor.font=%d\n", cur != None);
    int defcok = XDefineCursor(d, top, cur);
    int undefcok = XUndefineCursor(d, top);
    XSync(d, False);
    printf("cursor.define=%d,%d\n", defcok, undefcok);
    if (cur != None) printf("cursor.free=%d\n", XFreeCursor(d, cur));

    int clrwin = XClearWindow(d, top);
    int clrarea = XClearArea(d, top, 1, 2, 10, 20, False);
    XSync(d, False);
    printf("win.clear=%d,%d\n", clrwin, clrarea);
    print_win_attrs(d, top, "top.after-style");

    /* Selection ownership and conversion request event. */
    Atom dsel = XInternAtom(d, "MW_DIFF_SELECTION", False);
    Atom dtgt = XInternAtom(d, "STRING", False);
    Atom dprop = XInternAtom(d, "MW_DIFF_SEL_PROP", False);
    XSetSelectionOwner(d, dsel, top, CurrentTime);
    printf("sel.owner=%d,%d\n", XGetSelectionOwner(d, dsel) == top,
           XGetSelectionOwner(d, XInternAtom(d, "MW_DIFF_NO_SEL", False)) == None);
    int conv = XConvertSelection(d, dsel, dtgt, dprop, top, CurrentTime);
    XSync(d, False);
    XEvent sev;
    memset(&sev, 0, sizeof sev);
    int got_sr = 0;
    for (int tries = 0; tries < 100 && !got_sr; tries++) {
        if (XCheckTypedWindowEvent(d, top, SelectionRequest, &sev)) {
            got_sr = 1;
            break;
        }
        XSync(d, False);
    }
    printf("sel.convert=%d,%d", conv, got_sr);
    if (got_sr) {
        printf(",%d,%d,%d,%d", sev.xselectionrequest.selection == dsel,
               sev.xselectionrequest.target == dtgt,
               sev.xselectionrequest.property == dprop,
               sev.xselectionrequest.requestor == top);
    }
    putchar('\n');
    XSetSelectionOwner(d, dsel, None, CurrentTime);
    printf("sel.unset=%d\n", XGetSelectionOwner(d, dsel) == None);

    /* Synthetic event delivery of several core event types. */
    Atom ev_atom = XInternAtom(d, "MW_DIFF_EVENT_ATOM", False);
    XEvent ev;
    memset(&ev, 0, sizeof ev);
    ev.xkey.type = KeyPress;
    ev.xkey.display = d;
    ev.xkey.window = top;
    ev.xkey.root = root;
    ev.xkey.subwindow = c1;
    ev.xkey.time = 123456;
    ev.xkey.x = 7; ev.xkey.y = 8;
    ev.xkey.x_root = 17; ev.xkey.y_root = 18;
    ev.xkey.state = ShiftMask | ControlMask;
    ev.xkey.keycode = 42;
    ev.xkey.same_screen = True;
    int send_key = XSendEvent(d, top, False, 0, &ev);
    XSync(d, False);
    XEvent gev;
    memset(&gev, 0, sizeof gev);
    int got_key = XCheckTypedWindowEvent(d, top, KeyPress, &gev);
    printf("event.key=%d,%d,%d,%d,%d,%d,%d,%u,%u,%lu\n", send_key, got_key,
           gev.type, gev.xkey.send_event, gev.xkey.display == d,
           gev.xkey.window == top, gev.xkey.subwindow == c1,
           gev.xkey.keycode, gev.xkey.state, (unsigned long)gev.xkey.time);

    memset(&ev, 0, sizeof ev);
    ev.xbutton.type = ButtonPress;
    ev.xbutton.display = d;
    ev.xbutton.window = top;
    ev.xbutton.root = root;
    ev.xbutton.x = 11; ev.xbutton.y = 12;
    ev.xbutton.state = Mod1Mask;
    ev.xbutton.button = 3;
    ev.xbutton.same_screen = True;
    int send_btn = XSendEvent(d, top, False, 0, &ev);
    XSync(d, False);
    memset(&gev, 0, sizeof gev);
    int got_btn = XCheckTypedWindowEvent(d, top, ButtonPress, &gev);
    printf("event.button=%d,%d,%d,%d,%d,%d,%d,%d\n", send_btn, got_btn,
           gev.type, gev.xbutton.send_event, gev.xbutton.window == top,
           gev.xbutton.x, gev.xbutton.y, gev.xbutton.button);

    memset(&ev, 0, sizeof ev);
    ev.xmotion.type = MotionNotify;
    ev.xmotion.display = d;
    ev.xmotion.window = top;
    ev.xmotion.root = root;
    ev.xmotion.x = 21; ev.xmotion.y = 22;
    ev.xmotion.state = Button1Mask;
    ev.xmotion.is_hint = NotifyNormal;
    ev.xmotion.same_screen = True;
    int send_mot = XSendEvent(d, top, False, 0, &ev);
    XSync(d, False);
    memset(&gev, 0, sizeof gev);
    int got_mot = XCheckTypedWindowEvent(d, top, MotionNotify, &gev);
    printf("event.motion=%d,%d,%d,%d,%d,%d,%d\n", send_mot, got_mot,
           gev.type, gev.xmotion.send_event, gev.xmotion.window == top,
           gev.xmotion.x, gev.xmotion.y);

    memset(&ev, 0, sizeof ev);
    ev.xexpose.type = Expose;
    ev.xexpose.display = d;
    ev.xexpose.window = top;
    ev.xexpose.x = 3; ev.xexpose.y = 4;
    ev.xexpose.width = 20; ev.xexpose.height = 15;
    ev.xexpose.count = 2;
    int send_exp = XSendEvent(d, top, False, 0, &ev);
    XSync(d, False);
    memset(&gev, 0, sizeof gev);
    int got_exp = XCheckTypedWindowEvent(d, top, Expose, &gev);
    printf("event.expose=%d,%d,%d,%d,%d,%d,%d,%d,%d\n", send_exp, got_exp,
           gev.type, gev.xexpose.send_event, gev.xexpose.x, gev.xexpose.y,
           gev.xexpose.width, gev.xexpose.height, gev.xexpose.count);

    memset(&ev, 0, sizeof ev);
    ev.xconfigure.type = ConfigureNotify;
    ev.xconfigure.display = d;
    ev.xconfigure.event = top;
    ev.xconfigure.window = top;
    ev.xconfigure.x = 13; ev.xconfigure.y = 14;
    ev.xconfigure.width = 80; ev.xconfigure.height = 70;
    ev.xconfigure.border_width = 5;
    ev.xconfigure.above = c1;
    ev.xconfigure.override_redirect = True;
    int send_cfg = XSendEvent(d, top, False, 0, &ev);
    XSync(d, False);
    memset(&gev, 0, sizeof gev);
    int got_cfg = XCheckTypedWindowEvent(d, top, ConfigureNotify, &gev);
    printf("event.configure=%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d\n",
           send_cfg, got_cfg, gev.type, gev.xconfigure.send_event,
           gev.xconfigure.window == top, gev.xconfigure.x, gev.xconfigure.y,
           gev.xconfigure.width, gev.xconfigure.height,
           gev.xconfigure.border_width, gev.xconfigure.above == c1,
           gev.xconfigure.override_redirect);

    memset(&ev, 0, sizeof ev);
    ev.xproperty.type = PropertyNotify;
    ev.xproperty.display = d;
    ev.xproperty.window = top;
    ev.xproperty.atom = ev_atom;
    ev.xproperty.time = 777;
    ev.xproperty.state = PropertyNewValue;
    int send_pn = XSendEvent(d, top, False, 0, &ev);
    XSync(d, False);
    memset(&gev, 0, sizeof gev);
    int got_pn = XCheckTypedWindowEvent(d, top, PropertyNotify, &gev);
    printf("event.property=%d,%d,%d,%d,%d,%ld,%d\n", send_pn, got_pn,
           gev.type, gev.xproperty.send_event, gev.xproperty.atom == ev_atom,
           gev.xproperty.time, gev.xproperty.state);

    /* Event queue ordering, peeking and predicate matching. */
    Atom qa1 = XInternAtom(d, "MW_DIFF_QUEUE_1", False);
    Atom qa2 = XInternAtom(d, "MW_DIFF_QUEUE_2", False);
    XEvent qe1, qe2;
    memset(&qe1, 0, sizeof qe1);
    memset(&qe2, 0, sizeof qe2);
    qe1.xclient.type = ClientMessage;
    qe1.xclient.window = top;
    qe1.xclient.message_type = qa1;
    qe1.xclient.format = 32;
    qe1.xclient.data.l[0] = 111;
    qe2.xclient.type = ClientMessage;
    qe2.xclient.window = top;
    qe2.xclient.message_type = qa2;
    qe2.xclient.format = 32;
    qe2.xclient.data.l[0] = 222;
    XPutBackEvent(d, &qe1);
    XPutBackEvent(d, &qe2);
    XEvent peek;
    memset(&peek, 0, sizeof peek);
    printf("queue.queued=%d,%d,%d\n",
           XEventsQueued(d, QueuedAlready) >= 2,
           XEventsQueued(d, QueuedAfterFlush) >= 2,
           XEventsQueued(d, QueuedAfterReading) >= 2);
    int peek_ret = XPeekEvent(d, &peek) != 0;
    printf("queue.peek=%d,%d,%d,%d\n", peek_ret, peek.type,
           peek.xclient.message_type == qa2, peek.xclient.data.l[0] == 222);
    memset(&gev, 0, sizeof gev);
    int got_peekif = XPeekIfEvent(d, &gev, match_client_msg, (XPointer)&qa1);
    printf("queue.peekif=%d,%d,%d\n", got_peekif, gev.type,
           gev.xclient.message_type == qa1);
    memset(&gev, 0, sizeof gev);
    int got_checkif = XCheckIfEvent(d, &gev, match_client_msg, (XPointer)&qa1);
    printf("queue.checkif=%d,%d,%d,%ld\n", got_checkif, gev.type,
           gev.xclient.message_type == qa1, gev.xclient.data.l[0]);
    memset(&gev, 0, sizeof gev);
    int got_checkif2 = XCheckIfEvent(d, &gev, match_client_msg, (XPointer)&qa2);
    printf("queue.checkif2=%d,%d,%d,%ld\n", got_checkif2, gev.type,
           gev.xclient.message_type == qa2, gev.xclient.data.l[0]);
    memset(&gev, 0, sizeof gev);
    int got_check3 = XCheckIfEvent(d, &gev, match_client_msg, (XPointer)&qa1);
    printf("queue.empty=%d,%d\n", got_check3, XPending(d));

    /* Color queries, visual info and image round-trips. */
    XColor q3[3];
    memset(q3, 0, sizeof q3);
    q3[0].pixel = alloc1.pixel;
    q3[1].pixel = alloc2.pixel;
    q3[2].pixel = alloc1.pixel;
    XQueryColors(d, DefaultColormap(d, s), q3, 3);
    printf("colour.batch=%u,%u,%u,%u,%u,%u,%d\n",
           q3[0].red, q3[0].green, q3[0].blue,
           q3[1].red, q3[1].green, q3[1].blue, q3[2].red == q3[0].red);

    Visual *vis = DefaultVisual(d, s);
    int vdummy = 0;
    XVisualInfo vtmpl;
    memset(&vtmpl, 0, sizeof vtmpl);
    vtmpl.visualid = XVisualIDFromVisual(vis);
    XVisualInfo *vinfos = XGetVisualInfo(d, VisualIDMask, &vtmpl, &vdummy);
    printf("visual.info=%d,%d", vinfos != NULL, vdummy);
    if (vinfos && vdummy > 0) {
        printf(",%d,%d,%d,%lu,%lu,%lu", vinfos[0].visualid == vtmpl.visualid,
               vinfos[0].class, vinfos[0].depth,
               vinfos[0].red_mask, vinfos[0].green_mask, vinfos[0].blue_mask);
    }
    putchar('\n');
    if (vinfos) XFree(vinfos);
    XVisualInfo vmatch;
    memset(&vmatch, 0, sizeof vmatch);
    int vmok = XMatchVisualInfo(d, s, DefaultDepth(d, s), TrueColor, &vmatch);
    printf("visual.match=%d,%d,%d,%lu,%lu,%lu\n", vmok != 0, vmatch.class,
           vmatch.depth, vmatch.red_mask, vmatch.green_mask, vmatch.blue_mask);

    unsigned int pmdepth = (unsigned int)DefaultDepth(d, DefaultScreen(d));
    Pixmap im_pm = XCreatePixmap(d, top, 40, 30, pmdepth);
    GC im_gc = XCreateGC(d, im_pm, 0, NULL);
    XSetForeground(d, im_gc, 0x102030UL);
    XSetFunction(d, im_gc, GXcopy);
    XFillRectangle(d, im_pm, im_gc, 0, 0, 40, 30);
    XSetForeground(d, im_gc, 0x405060UL);
    XFillRectangle(d, im_pm, im_gc, 10, 5, 20, 15);
    XSync(d, False);
    XImage *im1 = XGetImage(d, im_pm, 0, 0, 40, 30, AllPlanes, ZPixmap);
    printf("image.get=%d\n", im1 != NULL);
    if (im1) {
        printf("image.pixels=%d,%d,%d,%d\n",
               (XGetPixel(im1, 0, 0) & 0xffffffUL) == 0x102030UL,
               (XGetPixel(im1, 10, 5) & 0xffffffUL) == 0x405060UL,
               (XGetPixel(im1, 29, 19) & 0xffffffUL) == 0x405060UL,
               (XGetPixel(im1, 30, 20) & 0xffffffUL) == 0x102030UL);
        unsigned char *ibuf = (unsigned char *)calloc(40u * 30u, 4u);
        XImage *cp = XCreateImage(d, vis, pmdepth, ZPixmap, 0, (char *)ibuf,
                                  40, 30, 32, 40 * 4);
        printf("image.create=%d\n", cp != NULL);
        if (cp) {
            for (int y = 0; y < 30; y++)
                for (int x = 0; x < 40; x++)
                    XPutPixel(cp, x, y, XGetPixel(im1, x, y));
            printf("image.putget=%d,%d\n",
                   (XGetPixel(cp, 10, 5) & 0xffffffUL) == 0x405060UL,
                   (XGetPixel(cp, 0, 0) & 0xffffffUL) == 0x102030UL);
            int addok = XAddPixel(cp, 1);
            printf("image.add=%d,%d\n", addok,
                   (XGetPixel(cp, 0, 0) & 0xffffffUL) == 0x102031UL);
            XImage *sub = XSubImage(cp, 10, 5, 5, 4);
            printf("image.sub=%d", sub != NULL);
            if (sub) {
                printf(",%d,%d", (XGetPixel(sub, 0, 0) & 0xffffffUL) == 0x405061UL,
                       (XGetPixel(sub, 4, 3) & 0xffffffUL) == 0x405061UL);
                XDestroyImage(sub);
            }
            putchar('\n');
            XDestroyImage(cp);
        }
        XDestroyImage(im1);
    }
    Pixmap im_pm2 = XCreatePixmap(d, top, 40, 30, pmdepth);
    GC im_gc2 = XCreateGC(d, im_pm2, 0, NULL);
    XSetFunction(d, im_gc2, GXcopy);
    XSetForeground(d, im_gc2, 0x203040UL);
    XFillRectangle(d, im_pm2, im_gc2, 0, 0, 40, 30);
    XCopyArea(d, im_pm, im_pm2, im_gc2, 10, 5, 20, 15, 2, 3);
    XSync(d, False);
    XImage *im2 = XGetImage(d, im_pm2, 0, 0, 40, 30, AllPlanes, ZPixmap);
    if (im2) {
        printf("image.copyarea=%d,%d,%d\n",
               (XGetPixel(im2, 2, 3) & 0xffffffUL) == 0x405060UL,
               (XGetPixel(im2, 21, 17) & 0xffffffUL) == 0x405060UL,
               (XGetPixel(im2, 22, 18) & 0xffffffUL) == 0x203040UL);
        XDestroyImage(im2);
    } else printf("image.copyarea=none\n");
    XFreeGC(d, im_gc2);
    XFreePixmap(d, im_pm2);
    XFreeGC(d, im_gc);
    XFreePixmap(d, im_pm);

    /* More ICCCM property setters/getters. */
    char *stdargv[] = { (char *)"stdprog", (char *)"-q", (char *)"v" };
    XSizeHints stdsh;
    memset(&stdsh, 0, sizeof stdsh);
    stdsh.flags = PPosition | PSize | PMinSize | PMaxSize;
    stdsh.x = 3; stdsh.y = 4; stdsh.width = 210; stdsh.height = 110;
    stdsh.min_width = 100; stdsh.min_height = 80;
    stdsh.max_width = 500; stdsh.max_height = 400;
    int stdok = XSetStandardProperties(d, top, "StdName", "StdIcon", None,
                                      stdargv, 3, &stdsh);
    XSync(d, False);
    printf("wm.std=%d\n", stdok);
    XTextProperty std_tp;
    memset(&std_tp, 0, sizeof std_tp);
    int stdn = XGetWMName(d, top, &std_tp);
    printf("wm.std.name=%d,%lu,", stdn, (unsigned long)std_tp.nitems);
    if (stdn && std_tp.value)
        printf("%.*s", (int)std_tp.nitems, (char *)std_tp.value);
    putchar('\n');
    if (std_tp.value) XFree(std_tp.value);
    char *stdicon = NULL;
    int stdi = XGetIconName(d, top, &stdicon);
    out_str("wm.std.icon", stdi ? stdicon : "(none)");
    if (stdicon) XFree(stdicon);
    char **stdback = NULL; int stdnargv = 0;
    int stdc = XGetCommand(d, top, &stdback, &stdnargv);
    printf("wm.std.command=%d,%d", stdc, stdnargv);
    for (int i = 0; i < stdnargv; i++)
        printf(",%s", stdback[i] ? stdback[i] : "(null)");
    putchar('\n');
    if (stdback) XFreeStringList(stdback);
    XSizeHints stdgsh; memset(&stdgsh, 0, sizeof stdgsh);
    long stdsupplied = 0;
    int stdshok = XGetWMNormalHints(d, top, &stdgsh, &stdsupplied);
    printf("wm.std.hints=%d,%ld,%d,%d,%d,%d,%d,%d,%d,%d\n", stdshok,
           stdsupplied, (stdgsh.flags & PPosition) != 0,
           (stdgsh.flags & PSize) != 0, (stdgsh.flags & PMinSize) != 0,
           (stdgsh.flags & PMaxSize) != 0, stdgsh.x, stdgsh.y,
           stdgsh.width, stdgsh.height);

    Atom custom_sh = XInternAtom(d, "MW_DIFF_SIZE_HINTS", False);
    XSizeHints csh;
    memset(&csh, 0, sizeof csh);
    csh.flags = PPosition | PSize | PMinSize | PMaxSize | PResizeInc |
                PAspect | PBaseSize | PWinGravity;
    csh.x = 7; csh.y = 8; csh.width = 120; csh.height = 90;
    csh.min_width = 60; csh.min_height = 50;
    csh.max_width = 900; csh.max_height = 800;
    csh.width_inc = 3; csh.height_inc = 4;
    csh.min_aspect.x = 1; csh.min_aspect.y = 2;
    csh.max_aspect.x = 3; csh.max_aspect.y = 4;
    csh.base_width = 20; csh.base_height = 30;
    csh.win_gravity = SouthEastGravity;
    XSetWMSizeHints(d, top, &csh, custom_sh);
    XSync(d, False);
    XSizeHints cshg; memset(&cshg, 0, sizeof cshg);
    long cshsupplied = 0;
    int cshok = XGetWMSizeHints(d, top, &cshg, &cshsupplied, custom_sh);
    printf("wm.sizehints=%d,%ld,%ld,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d\n",
           cshok, cshsupplied, cshg.flags, cshg.x, cshg.y, cshg.width,
           cshg.height, cshg.min_width, cshg.min_height, cshg.max_width,
           cshg.max_height, cshg.width_inc, cshg.height_inc,
           cshg.min_aspect.x, cshg.min_aspect.y, cshg.max_aspect.x,
           cshg.max_aspect.y, cshg.base_width);

    Window cwin[2] = { top, c1 };
    Status cwset = XSetWMColormapWindows(d, top, cwin, 2);
    XSync(d, False);
    Window *cwget = NULL; int ncwget = 0;
    int cwaddr = XGetWMColormapWindows(d, top, &cwget, &ncwget);
    printf("wm.colormapwindows=%d,%d,%d,%d,%d\n", cwset != 0, cwaddr, ncwget,
           cwget && ncwget > 0 && cwget[0] == top,
           cwget && ncwget > 1 && cwget[1] == c1);
    if (cwget) XFree(cwget);

    XIconSize isizes[2];
    memset(isizes, 0, sizeof isizes);
    isizes[0].min_width = 16; isizes[0].min_height = 16;
    isizes[0].max_width = 48; isizes[0].max_height = 48;
    isizes[0].width_inc = 8; isizes[0].height_inc = 8;
    isizes[1].min_width = 24; isizes[1].min_height = 24;
    isizes[1].max_width = 64; isizes[1].max_height = 64;
    isizes[1].width_inc = 4; isizes[1].height_inc = 4;
    int isset = XSetIconSizes(d, top, isizes, 2);
    XSync(d, False);
    XIconSize *iget = NULL; int nisizes = 0;
    int isget = XGetIconSizes(d, top, &iget, &nisizes);
    printf("wm.iconsizes=%d,%d,%d", isset, isget, nisizes);
    if (iget && nisizes >= 2) {
        printf(",%d,%d,%d,%d,%d,%d,%d,%d,%d",
               iget[0].min_width, iget[0].min_height, iget[0].max_width,
               iget[0].max_height, iget[0].width_inc, iget[0].height_inc,
               iget[1].min_width, iget[1].max_height, iget[1].width_inc);
    }
    putchar('\n');
    if (iget) XFree(iget);

    Atom txtprop = XInternAtom(d, "MW_DIFF_TEXT_PROP", False);
    XTextProperty stp;
    unsigned char stxt[] = "text-prop-value";
    stp.value = stxt;
    stp.encoding = XA_STRING;
    stp.format = 8;
    stp.nitems = sizeof stxt - 1;
    XSetTextProperty(d, top, &stp, txtprop);
    XSync(d, False);
    XTextProperty gtp;
    memset(&gtp, 0, sizeof gtp);
    int gtpok = XGetTextProperty(d, top, &gtp, txtprop);
    printf("prop.text=%d,%d,", gtpok, gtp.format);
    if (gtpok && gtp.value)
        printf("%.*s", (int)gtp.nitems, (char *)gtp.value);
    printf(",%lu\n", (unsigned long)gtp.nitems);
    if (gtp.value) XFree(gtp.value);

    /* Xmb/Xutf8 convenience WM property setters. */
    char *mbargv[] = { (char *)"mbprog", (char *)"arg" };
    XSizeHints mbsh;
    memset(&mbsh, 0, sizeof mbsh);
    mbsh.flags = PSize;
    mbsh.width = 111; mbsh.height = 222;
    XmbSetWMProperties(d, top, "MbName", "MbIcon", mbargv, 2, &mbsh,
                       NULL, NULL);
    XSync(d, False);
    XTextProperty mbtp;
    memset(&mbtp, 0, sizeof mbtp);
    int mbn = XGetWMName(d, top, &mbtp);
    printf("wm.mb=%d,%d,%lu,", mbn, mbtp.format,
           (unsigned long)mbtp.nitems);
    if (mbn && mbtp.value)
        printf("%.*s", (int)mbtp.nitems, (char *)mbtp.value);
    putchar('\n');
    if (mbtp.value) XFree(mbtp.value);
    Xutf8SetWMProperties(d, top, "Utf8Name", "Utf8Icon", mbargv, 2, &mbsh,
                         NULL, NULL);
    XSync(d, False);
    memset(&mbtp, 0, sizeof mbtp);
    int u8n = XGetWMName(d, top, &mbtp);
    const char *u8enc = mbtp.encoding != None ? XGetAtomName(d, mbtp.encoding) : NULL;
    printf("wm.utf8=%d,%d,%lu,%s,", u8n, mbtp.format,
           (unsigned long)mbtp.nitems, u8enc ? u8enc : "(null)");
    if (u8n && mbtp.value)
        printf("%.*s", (int)mbtp.nitems, (char *)mbtp.value);
    putchar('\n');
    if (u8enc) XFree((char *)u8enc);
    if (mbtp.value) XFree(mbtp.value);


    /* UTF/Xmb/Xwc text-property conversions. */
    char *mblist[2] = { (char *)"mb-one", (char *)"mb-two" };
    XTextProperty mbtp2;
    memset(&mbtp2, 0, sizeof mbtp2);
    int mbtres = XmbTextListToTextProperty(d, mblist, 2, XStdICCTextStyle,
                                           &mbtp2);
    printf("mb.tp=%d,%d,%lu,", mbtres, mbtp2.format,
           (unsigned long)mbtp2.nitems);
    {
        const char *enc = mbtp2.encoding != None
            ? XGetAtomName(d, mbtp2.encoding) : NULL;
        printf("%s,", enc ? enc : "(null)");
        if (enc) XFree((char *)enc);
        if (mbtp2.value) {
            for (unsigned long i = 0; i < mbtp2.nitems; i++) {
                unsigned char c = mbtp2.value[i];
                if (c >= 32 && c < 127 && c != '\\') putchar(c);
                else printf("\\x%02x", c);
            }
        }
    }
    putchar('\n');
    if (mbtres == Success) {
        char **mback = NULL; int nmback = 0;
        int mbback = XmbTextPropertyToTextList(d, &mbtp2, &mback, &nmback);
        printf("mb.back=%d,%d", mbback, nmback);
        for (int i = 0; i < nmback; i++)
            printf(",%s", mback && mback[i] ? mback[i] : "(null)");
        putchar('\n');
        if (mback) XFreeStringList(mback);
    }
    if (mbtp2.value) XFree(mbtp2.value);

    wchar_t wba[8] = L"wc-one";
    wchar_t wbb[8] = L"wc-two";
    wchar_t *wlist[2] = { wba, wbb };
    XTextProperty wctp;
    memset(&wctp, 0, sizeof wctp);
    int wctres = XwcTextListToTextProperty(d, wlist, 2, XStdICCTextStyle,
                                           &wctp);
    printf("wc.tp=%d,%d,%lu,", wctres, wctp.format,
           (unsigned long)wctp.nitems);
    {
        const char *enc = wctp.encoding != None
            ? XGetAtomName(d, wctp.encoding) : NULL;
        printf("%s,", enc ? enc : "(null)");
        if (enc) XFree((char *)enc);
        if (wctp.value) {
            for (unsigned long i = 0; i < wctp.nitems; i++) {
                unsigned char c = wctp.value[i];
                if (c >= 32 && c < 127 && c != '\\') putchar(c);
                else printf("\\x%02x", c);
            }
        }
    }
    putchar('\n');
    if (wctres == Success) {
        wchar_t **wback = NULL; int nwback = 0;
        int wcback = XwcTextPropertyToTextList(d, &wctp, &wback, &nwback);
        printf("wc.back=%d,%d", wcback, nwback);
        for (int i = 0; i < nwback; i++) {
            printf(",%ls", wback && wback[i] ? wback[i] : L"(null)");
        }
        putchar('\n');
        if (wback) XwcFreeStringList(wback);
    }
    if (wctp.value) XFree(wctp.value);


    /* Text-property encoding selection across all XICCEncodingStyle values. */
    {
        static const char *style_names[5] = {
            "String", "Compound", "Text", "StdICC", "UTF8"
        };
        for (int st = 0; st < 5; st++) {
            char *alist[2] = { (char *)"one", (char *)"two" };
            XTextProperty tp;
            memset(&tp, 0, sizeof tp);
            int rmb = XmbTextListToTextProperty(d, alist, 2,
                                                (XICCEncodingStyle)st, &tp);
            const char *enc = tp.encoding != None
                ? XGetAtomName(d, tp.encoding) : NULL;
            printf("textstyles.mb.%s=%d,%d,%lu,%s\n", style_names[st],
                   rmb, tp.format, (unsigned long)tp.nitems,
                   enc ? enc : "(null)");
            if (enc) XFree((char *)enc);
            if (tp.value) XFree(tp.value);

            memset(&tp, 0, sizeof tp);
            int ru8 = Xutf8TextListToTextProperty(d, alist, 2,
                                                  (XICCEncodingStyle)st, &tp);
            enc = tp.encoding != None ? XGetAtomName(d, tp.encoding) : NULL;
            printf("textstyles.utf8.%s=%d,%d,%lu,%s\n", style_names[st],
                   ru8, tp.format, (unsigned long)tp.nitems,
                   enc ? enc : "(null)");
            if (enc) XFree((char *)enc);
            if (tp.value) XFree(tp.value);

            wchar_t wa[8] = L"one";
            wchar_t wb[8] = L"two";
            wchar_t *wlist[2] = { wa, wb };
            memset(&tp, 0, sizeof tp);
            int rwc = XwcTextListToTextProperty(d, wlist, 2,
                                                (XICCEncodingStyle)st, &tp);
            enc = tp.encoding != None ? XGetAtomName(d, tp.encoding) : NULL;
            printf("textstyles.wc.%s=%d,%d,%lu,%s\n", style_names[st],
                   rwc, tp.format, (unsigned long)tp.nitems,
                   enc ? enc : "(null)");
            if (enc) XFree((char *)enc);
            if (tp.value) XFree(tp.value);
        }

        /* XAllocColor quantisation preserves caller flags. */
        XColor qc;
        memset(&qc, 0, sizeof qc);
        qc.red = 0x1234; qc.green = 0x5678; qc.blue = 0x9abc;
        qc.flags = 0x5a;
        qc.pixel = 77;
        int qa = XAllocColor(d, DefaultColormap(d, s), &qc);
        printf("colour.quantise=%d,%u,%u,%u,%lu,%lu\n", qa,
               qc.red, qc.green, qc.blue, (unsigned long)qc.flags,
               (unsigned long)qc.pixel);
    }

    /* XTextPropertyToStringList rejects non-STRING without touching outputs. */
    {
        XTextProperty ntp;
        unsigned char nv[4] = { 'a', 'b', 'c', 'd' };
        ntp.value = nv;
        ntp.encoding = (Atom)(XA_STRING + 1);
        ntp.format = 8;
        ntp.nitems = 4;
        char **nout = (char **)0x1;
        int ncount = 77;
        int nr = XTextPropertyToStringList(&ntp, &nout, &ncount);
        printf("textprop.nonstring=%d,%d,%d\n", nr,
               nout == (char **)0x1, ncount);
    }

    /* Selection request when the selection has no owner. */
    {
        Atom nosel = XInternAtom(d, "MW_DIFF_NO_OWNER_SEL", False);
        XSetSelectionOwner(d, nosel, None, CurrentTime);
        XSync(d, False);
        int nconv = XConvertSelection(d, nosel, dtgt, dprop, top, CurrentTime);
        XSync(d, False);
        XEvent nsev;
        memset(&nsev, 0, sizeof nsev);
        int got_ns = 0;
        for (int tries = 0; tries < 100 && !got_ns; tries++) {
            if (XCheckTypedWindowEvent(d, top, SelectionNotify, &nsev)) {
                got_ns = 1;
                break;
            }
            XSync(d, False);
        }
        printf("sel.noowner=%d,%d", nconv, got_ns);
        if (got_ns) {
            printf(",%d,%d,%d,%d", nsev.xselection.selection == nosel,
                   nsev.xselection.target == dtgt,
                   nsev.xselection.property == None,
                   nsev.xselection.requestor == top);
        }
        putchar('\n');
    }

    /* Xrm database installed on a temporary Display so replacing its
     * database does not invalidate the main connection's resource database. */
    {
        Display *dd = XOpenDisplay(NULL);
        XrmDatabase sdb = XrmGetStringDatabase(
            "app.width: 123\napp*height: 45\napp.deep.key: yes\n");
        if (dd) XrmSetDatabase(dd, sdb);
        XrmDatabase curdb = dd ? XrmGetDatabase(dd) : NULL;
        char *rtype = NULL;
        XrmValue rv;
        rv.addr = NULL; rv.size = 0;
        Bool rok = curdb ? XrmGetResource(curdb, "app.width", "App.Width",
                                          &rtype, &rv) : False;
        printf("xrm.display=%d,%d,", curdb == sdb, rok != 0);
        if (rok && rv.addr && rv.size) {
            size_t n = rv.size;
            const char *vp = rv.addr;
            if (n && vp[n - 1] == 0) n--;
            for (size_t i = 0; i < n; i++) {
                unsigned char c = (unsigned char)vp[i];
                if (c >= 32 && c < 127 && c != '\\') putchar(c);
                else printf("\\x%02x", c);
            }
        }
        printf(",%s\n", rtype ? rtype : "(null)");
        rv.addr = NULL; rv.size = 0; rtype = NULL;
        Bool rok2 = curdb ? XrmGetResource(curdb, "app.other.height",
                                           "App.Other.Height", &rtype, &rv)
                          : False;
        printf("xrm.display.wild=%d,%d,%u\n", rok2 != 0,
               rv.addr != NULL, (unsigned)rv.size);
        char *gd = dd ? XGetDefault(dd, "app", "width") : NULL;
        printf("xrm.display.default=%d", gd != NULL);
        if (gd) printf(",%s", gd);
        putchar('\n');
        if (dd) XCloseDisplay(dd);
        else XrmDestroyDatabase(sdb);
    }

    /* Pointer/keyboard grab lifecycle on a mapped window. */
    {
        XSetWindowAttributes gwsa;
        memset(&gwsa, 0, sizeof gwsa);
        gwsa.override_redirect = True;
        Window gw = XCreateWindow(d, DefaultRootWindow(d), 0, 0, 60, 60, 0,
                                  CopyFromParent, InputOutput,
                                  CopyFromParent, CWOverrideRedirect, &gwsa);
        XMapWindow(d, gw);
        XSync(d, False);
        int pg = XGrabPointer(d, gw, False, ButtonPressMask,
                              GrabModeAsync, GrabModeAsync, None, None,
                              CurrentTime);
        XSync(d, False);
        int up = XUngrabPointer(d, CurrentTime);
        XSync(d, False);
        int kg = XGrabKeyboard(d, gw, False, GrabModeAsync, GrabModeAsync,
                               CurrentTime);
        XSync(d, False);
        int uk = XUngrabKeyboard(d, CurrentTime);
        XGrabServer(d);
        XUngrabServer(d);
        XSync(d, False);
        printf("ext.grab=%d,%d,%d,%d\n", pg == GrabSuccess, up != 0,
               kg == GrabSuccess, uk != 0);
        XDestroyWindow(d, gw);
    }

    /* Colormap install/select/copy/free operations. */
    {
        XSetWindowAttributes cwsa;
        memset(&cwsa, 0, sizeof cwsa);
        cwsa.override_redirect = True;
        Window cwin = XCreateWindow(d, DefaultRootWindow(d), 0, 0, 20, 20, 0,
                                    CopyFromParent, InputOutput,
                                    CopyFromParent, CWOverrideRedirect, &cwsa);
        Colormap cm = XCreateColormap(d, DefaultRootWindow(d),
                                      DefaultVisual(d, DefaultScreen(d)),
                                      AllocNone);
        XSync(d, False);
        int ins = XInstallColormap(d, cm);
        int uns = XUninstallColormap(d, cm);
        int swc = XSetWindowColormap(d, cwin, cm);
        XSync(d, False);
        XWindowAttributes cwa;
        memset(&cwa, 0, sizeof cwa);
        int gwa = XGetWindowAttributes(d, cwin, &cwa);
        Colormap cp = XCopyColormapAndFree(d, cm);
        XSync(d, False);
        printf("ext.colormap.ops=%d,%d,%d,%d,%d,%d,%d\n", cm != None,
               ins != 0, uns != 0, swc != 0, gwa != 0,
               cwa.colormap == cm, cp != None);
        if (cp != None) XFreeColormap(d, cp);
        printf("ext.colormap.free=%d\n", XFreeColormap(d, cm) != 0);
        XDestroyWindow(d, cwin);
    }

    /* Cut buffers (client-side Xlib display state). */
    {
        int sb0 = XStoreBuffer(d, "buf0", 4, 0);
        int sb1 = XStoreBuffer(d, "buf1", 4, 1);
        int n0 = -1, n1 = -1;
        char *b0 = XFetchBuffer(d, &n0, 0);
        char *b1 = XFetchBuffer(d, &n1, 1);
        printf("cut.buffer=%d,%d,%d,%d,%d,%d,%d,%d\n", sb0 != 0,
               sb1 != 0, b0 != NULL, n0, b0 && n0 == 4 &&
                   strncmp(b0, "buf0", 4) == 0, b1 != NULL, n1,
               b1 && n1 == 4 && strncmp(b1, "buf1", 4) == 0);
        if (b0) XFree(b0);
        if (b1) XFree(b1);
        int sby = XStoreBytes(d, "hello", 5);
        int nby = -1;
        char *by = XFetchBytes(d, &nby);
        printf("cut.bytes=%d,%d,%d,%d\n", sby != 0, by != NULL, nby,
               by && nby == 5 && strncmp(by, "hello", 5) == 0);
        if (by) XFree(by);
    }

    /* Legacy single-colormap property helpers. */
    {
        XSetWindowAttributes scwa;
        memset(&scwa, 0, sizeof scwa);
        scwa.override_redirect = True;
        Window scw = XCreateWindow(d, DefaultRootWindow(d), 0, 0, 20, 20, 0,
                                   CopyFromParent, InputOutput,
                                   CopyFromParent, CWOverrideRedirect, &scwa);
        XStandardColormap sc;
        memset(&sc, 0, sizeof sc);
        sc.colormap = DefaultColormap(d, DefaultScreen(d));
        sc.red_max = 255; sc.red_mult = 65536;
        sc.green_max = 255; sc.green_mult = 256;
        sc.blue_max = 255; sc.blue_mult = 1;
        sc.visualid = DefaultVisual(d, DefaultScreen(d))->visualid;
        Atom prop = XInternAtom(d, "MW_DIFF_STD_CMAP", False);
        XSetStandardColormap(d, scw, &sc, prop);
        XSync(d, False);
        XStandardColormap gs;
        memset(&gs, 0, sizeof gs);
        int gret = XGetStandardColormap(d, scw, &gs, prop);
        printf("cut.stdcmap=%d,%d,%d,%ld\n", gret, gret ? gs.colormap ==
               DefaultColormap(d, DefaultScreen(d)) : 0,
               gret ? (int)gs.red_max : -1, gret ? (long)gs.green_max : -1L);
        XDestroyWindow(d, scw);
    }

    /* More XErrorDB category/key lookups. */
    {
        static const char *keys[] = {
            "0", "1", "2", "3", "4", "8", "9", "10", "11", "16", "17",
            "18", "20", "31", "100", "-1", "03", "3x", ""
        };
        char db[128];
        for (size_t i = 0; i < sizeof keys / sizeof keys[0]; i++) {
            memset(db, 0, sizeof db);
            XGetErrorDatabaseText(d, "XProtoError", keys[i], "DEFAULT",
                                  db, sizeof db);
            char nm[64];
            snprintf(nm, sizeof nm, "errdb.proto.%zu", i);
            out_str(nm, db);
        }
        static const char *rkeys[] = {
            "0", "1", "2", "16", "50", "100", "109", "150", "200", "-1", "x"
        };
        for (size_t i = 0; i < sizeof rkeys / sizeof rkeys[0]; i++) {
            memset(db, 0, sizeof db);
            XGetErrorDatabaseText(d, "XRequest", rkeys[i], "DEFAULT",
                                  db, sizeof db);
            char nm[64];
            snprintf(nm, sizeof nm, "errdb.req.%zu", i);
            out_str(nm, db);
        }
        static const char *mkeys[] = {
            "XError", "MajorCode", "MinorCode", "ResourceID", "Value",
            "AtomID", "ErrorSerial", "CurrentSerial", "NoSuch"
        };
        for (size_t i = 0; i < sizeof mkeys / sizeof mkeys[0]; i++) {
            memset(db, 0, sizeof db);
            XGetErrorDatabaseText(d, "XlibMessage", mkeys[i], "DEFAULT",
                                  db, sizeof db);
            char nm[64];
            snprintf(nm, sizeof nm, "errdb.msg.%zu", i);
            out_str(nm, db);
        }
        memset(db, 0, sizeof db);
        XGetErrorDatabaseText(d, "NoSuchCategory", "key", "DEF",
                              db, sizeof db);
        out_str("errdb.badcat", db);
    }

    /* Size-hint property length/format semantics. */
    {
        Window hw = XCreateSimpleWindow(d, root, 0, 0, 20, 20, 0, 0, 0);
        XSizeHints sh15;
        memset(&sh15, 0, sizeof sh15);
        sh15.flags = PPosition | PSize | PMinSize | PMaxSize |
                     PBaseSize | PWinGravity | 0x400;
        sh15.x = 1; sh15.y = 2; sh15.width = 3; sh15.height = 4;
        sh15.min_width = 5; sh15.min_height = 6;
        sh15.max_width = 7; sh15.max_height = 8;
        sh15.width_inc = 9; sh15.height_inc = 10;
        sh15.min_aspect.x = 11; sh15.min_aspect.y = 12;
        sh15.max_aspect.x = 13; sh15.max_aspect.y = 14;
        sh15.base_width = 15; sh15.base_height = 16;
        sh15.win_gravity = 17;
        XSetNormalHints(d, hw, &sh15);
        XSync(d, False);
        Atom hat; int haf; unsigned long hni = 0, hba = 0;
        unsigned char *hp = NULL;
        XGetWindowProperty(d, hw, XInternAtom(d, "WM_NORMAL_HINTS", False),
                           0, 64, False, AnyPropertyType, &hat, &haf, &hni,
                           &hba, &hp);
        printf("wm.setnormal=%lu,%d\n", hni, haf);
        if (hp) XFree(hp);
        XSizeHints hg;
        memset(&hg, 0x5a, sizeof hg);
        long hsupplied = -1;
        int hok = XGetWMNormalHints(d, hw, &hg, &hsupplied);
        printf("wm.getnormal=%d,%ld,%ld,%d,%d,%d,%d\n", hok, hsupplied,
               hg.flags, hg.x, hg.y, hg.width, hg.height);
        printf("wm.getnormal.extra=%d,%d,%d\n",
               hg.base_width == 0x5a5a5a5a, hg.base_height == 0x5a5a5a5a,
               hg.win_gravity == 0x5a5a5a5a);

        Atom shortp = XInternAtom(d, "MW_DIFF_SHORT_HINTS", False);
        long five[5] = { 0x3ff, 1, 2, 3, 4 };
        XChangeProperty(d, hw, shortp, XA_WM_SIZE_HINTS, 32, PropModeReplace,
                        (const unsigned char *)five, 5);
        XSync(d, False);
        XSizeHints hs;
        memset(&hs, 0x5a, sizeof hs);
        long ssupplied = 777;
        int sok = XGetWMSizeHints(d, hw, &hs, &ssupplied, shortp);
        printf("wm.short=%d,%ld,%d,%d\n", sok, ssupplied,
               hs.flags == 0x5a5a5a5a5a5a5a5aUL, hs.x == 0x5a5a5a5a);

        long fifteen[18];
        for (int i = 0; i < 18; i++) fifteen[i] = i == 0 ? 0x7ff : i + 10;
        XChangeProperty(d, hw, shortp, XA_WM_SIZE_HINTS, 32, PropModeReplace,
                        (const unsigned char *)fifteen, 15);
        XSync(d, False);
        memset(&hs, 0x5a, sizeof hs);
        ssupplied = 777;
        sok = XGetWMSizeHints(d, hw, &hs, &ssupplied, shortp);
        printf("wm.hints15=%d,%ld,%ld,%d,%d,%d,%d\n", sok, ssupplied,
               hs.flags, hs.x, hs.y, hs.max_aspect.y,
               hs.base_width == 0x5a5a5a5a);
        XChangeProperty(d, hw, shortp, XA_WM_SIZE_HINTS, 32, PropModeReplace,
                        (const unsigned char *)fifteen, 18);
        XSync(d, False);
        memset(&hs, 0x5a, sizeof hs);
        ssupplied = 777;
        sok = XGetWMSizeHints(d, hw, &hs, &ssupplied, shortp);
        printf("wm.hints18=%d,%ld,%ld,%d,%d,%d,%d\n", sok, ssupplied,
               hs.flags, hs.x, hs.base_width, hs.base_height,
               hs.win_gravity);
        XDestroyWindow(d, hw);
    }

    /* Property read edge cases on a fresh window. */
    {
        XSetErrorHandler(error_handler);
        XSetWindowAttributes pwa;
        memset(&pwa, 0, sizeof pwa);
        pwa.override_redirect = True;
        Window pw = XCreateWindow(d, root, 0, 0, 20, 20, 0,
                                  CopyFromParent, InputOutput, CopyFromParent,
                                  CWOverrideRedirect, &pwa);
        XSync(d, False);
        int npl = -1;
        Atom *plist = XListProperties(d, pw, &npl);
        printf("prop.empty.list=%d,%d", plist != NULL, npl);
        if (plist) {
            for (int i = 0; i < npl; i++) {
                char *pn = XGetAtomName(d, plist[i]);
                printf(",%s", pn ? pn : "(null)");
                if (pn) XFree(pn);
            }
            XFree(plist);
        }
        putchar('\n');
        Atom ap = XInternAtom(d, "MW_DIFF_EMPTY_PROP", False);
        XChangeProperty(d, pw, ap, XA_STRING, 8, PropModeReplace,
                        (const unsigned char *)"", 0);
        XSync(d, False);
        Atom pat = None; int paf = -1; unsigned long pni = 0, pba = 0;
        unsigned char *pp = NULL;
        int pgr = XGetWindowProperty(d, pw, ap, 0, 0, False, AnyPropertyType,
                                     &pat, &paf, &pni, &pba, &pp);
        printf("prop.zero=%d,%d,%d,%lu,%lu,%d\n", pgr, pat == XA_STRING,
               paf, pni, pba, pp != NULL);
        if (pp) XFree(pp);
        pat = (Atom)0x1234; paf = 77; pni = 88; pba = 99; pp = NULL;
        last_error = 0;
        pgr = XGetWindowProperty(d, pw, ap, 2, 10, False, AnyPropertyType,
                                 &pat, &paf, &pni, &pba, &pp);
        XSync(d, False);
        printf("prop.offset=%d,%d,%lu,%d,%lu,%lu,%d\n", pgr, last_error,
               pat, paf, pni, pba, pp != NULL);
        if (pp) XFree(pp);
        XChangeProperty(d, pw, ap, XA_STRING, 8, PropModeAppend,
                        (const unsigned char *)"app", 3);
        XSync(d, False);
        pat = None; paf = -1; pni = 99; pba = 99; pp = NULL;
        pgr = XGetWindowProperty(d, pw, ap, 0, 10, False, AnyPropertyType,
                                 &pat, &paf, &pni, &pba, &pp);
        printf("prop.append-missing=%d,%d,%d,%lu,%lu,%d,", pgr,
               pat == XA_STRING, paf, pni, pba, pp != NULL);
        if (pp) {
            for (unsigned long i = 0; i < pni; i++) putchar(pp[i]);
            XFree(pp);
        }
        putchar('\n');
        /* Wrong requested type returns actual type, format and size. */
        long card2[2] = { 0x11, 0x22 };
        XChangeProperty(d, pw, ap, XA_CARDINAL, 32, PropModeReplace,
                        (const unsigned char *)card2, 2);
        XSync(d, False);
        pat = None; paf = -1; pni = 99; pba = 99; pp = NULL;
        pgr = XGetWindowProperty(d, pw, ap, 0, 10, False, XA_STRING,
                                 &pat, &paf, &pni, &pba, &pp);
        printf("prop.wrongtype=%d,%d,%d,%lu,%lu,%d\n", pgr,
               pat == XA_CARDINAL, paf, pni, pba, pp != NULL);
        if (pp) XFree(pp);
        /* Missing property. */
        pat = None; paf = -1; pni = 99; pba = 99; pp = NULL;
        Atom missingp = XInternAtom(d, "MW_DIFF_NOT_SET_PROP", False);
        pgr = XGetWindowProperty(d, pw, missingp, 0, 10, False,
                                 AnyPropertyType, &pat, &paf, &pni, &pba,
                                 &pp);
        printf("prop.missing=%d,%d,%d,%lu,%lu,%d\n", pgr, pat == None,
               paf, pni, pba, pp != NULL);
        if (pp) XFree(pp);

        /* Error return/event conventions for property requests. */
        Atom ep = XInternAtom(d, "MW_DIFF_ERR_PROP", False);
        long ev1 = 7;
        XChangeProperty(d, pw, ep, XA_CARDINAL, 32, PropModeReplace,
                        (const unsigned char *)&ev1, 1);
        XSync(d, False);
        last_error = 0;
        int cwr = XChangeProperty(d, pw, ep, XA_CARDINAL, 24, PropModeReplace,
                                  (const unsigned char *)&ev1, 1);
        XSync(d, False);
        printf("prop.err.change-fmt24=%d,%d\n", cwr, last_error);
        last_error = 0;
        cwr = XChangeProperty(d, pw, ep, XA_CARDINAL, 0, PropModeReplace,
                              (const unsigned char *)&ev1, 1);
        XSync(d, False);
        printf("prop.err.change-fmt0=%d,%d\n", cwr, last_error);
        last_error = 0;
        int delr = XDeleteProperty(d, (Window)0x0badc0de, ep);
        XSync(d, False);
        printf("prop.err.delete-badwin=%d,%d\n", delr, last_error);
        pat = (Atom)0x1234; paf = 77; pni = 88; pba = 99; pp = NULL;
        last_error = 0;
        pgr = XGetWindowProperty(d, (Window)0x0badc0de, ep, 0, 1, False,
                                 AnyPropertyType, &pat, &paf, &pni, &pba,
                                 &pp);
        XSync(d, False);
        printf("prop.err.get-badwin=%d,%d,%lu,%d,%lu,%lu,%d\n", pgr,
               last_error, (unsigned long)pat, paf, pni, pba, pp != NULL);
        pat = (Atom)0x1234; paf = 77; pni = 88; pba = 99; pp = NULL;
        last_error = 0;
        pgr = XGetWindowProperty(d, pw, None, 0, 1, False, AnyPropertyType,
                                 &pat, &paf, &pni, &pba, &pp);
        XSync(d, False);
        printf("prop.err.get-none=%d,%d,%lu,%d,%lu,%lu,%d\n", pgr,
               last_error, (unsigned long)pat, paf, pni, pba, pp != NULL);
        pat = (Atom)0x1234; paf = 77; pni = 88; pba = 99; pp = NULL;
        last_error = 0;
        pgr = XGetWindowProperty(d, pw, (Atom)0x123456, 0, 1, False,
                                 AnyPropertyType, &pat, &paf, &pni, &pba,
                                 &pp);
        XSync(d, False);
        printf("prop.err.get-unin=%d,%d,%lu,%d,%lu,%lu,%d\n", pgr,
               last_error, (unsigned long)pat, paf, pni, pba, pp != NULL);
        pat = (Atom)0x1234; paf = 77; pni = 88; pba = 99; pp = NULL;
        last_error = 0;
        pgr = XGetWindowProperty(d, pw, ep, 2, 1, False, AnyPropertyType,
                                 &pat, &paf, &pni, &pba, &pp);
        XSync(d, False);
        printf("prop.err.get-offset=%d,%d,%lu,%d,%lu,%lu,%d\n", pgr,
               last_error, (unsigned long)pat, paf, pni, pba, pp != NULL);
        XDestroyWindow(d, pw);
        XSetErrorHandler(NULL);
    }

    /* Focus and pointer queries after controlled changes. */
    {
        int sf = XSetInputFocus(d, top, RevertToPointerRoot, CurrentTime);
        XSync(d, False);
        Window focus = None; int revert = -1;
        int gf = XGetInputFocus(d, &focus, &revert);
        printf("focus.set=%d,%d,%d,%d\n", sf, gf, focus == top, revert);
        sf = XSetInputFocus(d, top, RevertToParent, CurrentTime);
        XSync(d, False);
        gf = XGetInputFocus(d, &focus, &revert);
        printf("focus.parent=%d,%d,%d,%d\n", sf, gf, focus == top, revert);
        int wp = XWarpPointer(d, None, top, 0, 0, 0, 0, 120, 100);
        XSync(d, False);
        Window qr = None, qc = None;
        int qrx = -1, qry = -1, qwx = -1, qwy = -1;
        unsigned int qmask = 0;
        int qp = XQueryPointer(d, top, &qr, &qc, &qrx, &qry, &qwx, &qwy,
                               &qmask);
        printf("pointer.top=%d,%d,%d,%d,%d,%d,%d,%d,%u\n", wp, qp,
               qr == root, qc == None, qrx, qry, qwx, qwy, qmask);
        qr = None; qc = None; qrx = qry = qwx = qwy = -1; qmask = 0;
        qp = XQueryPointer(d, root, &qr, &qc, &qrx, &qry, &qwx, &qwy,
                           &qmask);
        printf("pointer.root=%d,%d,%d,%d,%d,%d,%u\n", qp, qr == root,
               qrx, qry, qwx, qwy, (unsigned)qmask);
    }

    /* Colormap creation and installed list. */
    {
        XSetErrorHandler(error_handler);
        last_error = 0;
        Colormap cm1 = XCreateColormap(d, root, vis, AllocNone);
        XSync(d, False);
        int err1 = last_error;
        last_error = 0;
        Colormap cm2 = XCreateColormap(d, root, vis, AllocAll);
        XSync(d, False);
        int err2 = last_error;
        printf("colormap.create=%d,%d,%d,%d\n", cm1 != None, err1,
               cm2 != None, err2);
        int ncm = -1;
        Colormap *cms = XListInstalledColormaps(d, top, &ncm);
        int hasdef = 0;
        for (int i = 0; i < ncm && cms; i++)
            if (cms[i] == DefaultColormap(d, s)) hasdef = 1;
        printf("colormap.installed=%d,%d,%d\n", cms != NULL, ncm > 0, hasdef);
        if (cms) XFree(cms);
        if (cm1 != None) printf("colormap.free1=%d\n", XFreeColormap(d, cm1));
        XSetErrorHandler(NULL);
    }


    /* Missing ICCCM property getters'. */
    {
        XSetWindowAttributes mwa;
        memset(&mwa, 0, sizeof mwa);
        mwa.override_redirect = True;
        Window mw = XCreateWindow(d, root, 0, 0, 10, 10, 0,
                                  CopyFromParent, InputOutput, CopyFromParent,
                                  CWOverrideRedirect, &mwa);
        XSync(d, False);
        XSizeHints mh;
        long msupp = 777;
        memset(&mh, 0x5a, sizeof mh);
        int mok = XGetWMNormalHints(d, mw, &mh, &msupp);
        printf("prop.missing.normal=%d,%ld,%d\n", mok, msupp,
               mh.flags == 0x5a5a5a5a5a5a5a5aUL);
        Atom custom = XInternAtom(d, "MW_DIFF_MISSING_HINTS", False);
        msupp = 777;
        memset(&mh, 0x5a, sizeof mh);
        mok = XGetWMSizeHints(d, mw, &mh, &msupp, custom);
        printf("prop.missing.customhints=%d,%ld,%d\n", mok, msupp,
               mh.flags == 0x5a5a5a5a5a5a5a5aUL);
        XTextProperty mtp;
        memset(&mtp, 0x5a, sizeof mtp);
        int mtok = XGetTextProperty(d, mw, &mtp,
                                    XInternAtom(d, "MW_DIFF_MISSING_TEXT",
                                                False));
        printf("prop.missing.text=%d,%d,%d,%lu,%d\n", mtok, mtp.format,
               mtp.encoding == None, (unsigned long)mtp.nitems,
               mtp.value == NULL);
        Atom *mprots = (Atom *)0x1;
        int mnp = 77;
        int mpok = XGetWMProtocols(d, mw, &mprots, &mnp);
        printf("prop.missing.protocols=%d,%d,%d\n", mpok, mprots == NULL, mnp);
        XDestroyWindow(d, mw);
    }

    probe_drawing(d, top);
    probe_extensions(d, top);


    /* Window background clear paints the configured pixel. */
    {
        Window bw = XCreateWindow(d, root, 0, 0, 12, 10, 0,
                                  CopyFromParent, InputOutput, CopyFromParent,
                                  CWOverrideRedirect | CWBackPixel,
                                  &(XSetWindowAttributes){
                                      .override_redirect = True,
                                      .background_pixel = 0x445566UL });
        XMapWindow(d, bw);
        XSync(d, False);
        XClearWindow(d, bw);
        XSync(d, False);
        XImage *bim = XGetImage(d, bw, 0, 0, 12, 10, AllPlanes, ZPixmap);
        printf("win.bgclear=%d,%d,%d\n", bim != NULL,
               bim ? ((XGetPixel(bim, 0, 0) & 0xffffffUL) == 0x445566UL) : -1,
               bim ? ((XGetPixel(bim, 11, 9) & 0xffffffUL) == 0x445566UL) : -1);
        if (bim) XDestroyImage(bim);
        XDestroyWindow(d, bw);
        XSync(d, False);
    }

    /* More WM hints fields and named colour allocation. */
    {
        XWMHints wh;
        memset(&wh, 0, sizeof wh);
        wh.flags = InputHint | StateHint | IconPositionHint | WindowGroupHint |
                   IconWindowHint;
        wh.input = True;
        wh.initial_state = NormalState;
        wh.icon_x = 3; wh.icon_y = 4;
        wh.icon_window = c1;
        wh.window_group = top;
        int swh = XSetWMHints(d, top, &wh);
        XSync(d, False);
        XWMHints *gwh = XGetWMHints(d, top);
        printf("wm.hints3=%d,%d,%d,%d,%d,%d,%d,%d\n", swh != 0, gwh != NULL,
               gwh ? (gwh->flags & InputHint) != 0 : -1,
               gwh ? (gwh->flags & StateHint) != 0 : -1,
               gwh ? (gwh->flags & IconPositionHint) != 0 : -1,
               gwh ? gwh->icon_x : -1, gwh ? gwh->icon_y : -1,
               gwh ? (gwh->window_group == top) : -1);
        if (gwh) XFree(gwh);

        XColor named;
        memset(&named, 0, sizeof named);
        int anok = XAllocNamedColor(d, DefaultColormap(d, s), "navy",
                                    &named, &named);
        printf("colour.allocnamed=%d,%u,%u,%u,%u,%u,%u\n", anok,
               named.red, named.green, named.blue,
               named.pixel != 0, named.flags,
               XAllocNamedColor(d, DefaultColormap(d, s), "bad-colour",
                                &named, &named));
        unsigned long planes[2] = { 0, 0 }, pixels[2] = { 0, 0 };
        int acell = XAllocColorCells(d, DefaultColormap(d, s), False,
                                     planes, 0, pixels, 2);
        printf("colour.alloccells=%d\n", acell);
    }


    /* SelectionClear when ownership moves to another window. */
    {
        Atom sclr = XInternAtom(d, "MW_DIFF_SEL_CLEAR", False);
        XSetSelectionOwner(d, sclr, top, CurrentTime);
        XSync(d, False);
        XSetSelectionOwner(d, sclr, c1, CurrentTime);
        XSync(d, False);
        XEvent sev;
        memset(&sev, 0, sizeof sev);
        int got_sc = XCheckTypedWindowEvent(d, top, SelectionClear, &sev);
        printf("sel.clear=%d,%d,%d,%d,%d\n", got_sc, sev.type,
               sev.xselectionclear.window == top,
               sev.xselectionclear.selection == sclr,
               sev.xselectionclear.serial != 0);
        XSetSelectionOwner(d, sclr, None, CurrentTime);
        XSync(d, False);
    }

    /* Pixmap cursor creation/removal. */
    {
        static const char cb[8] = { 0x0f, 0x0f, 0x0f, 0x0f,
                                    0x0f, 0x0f, 0x0f, 0x0f };
        Pixmap csrc = XCreateBitmapFromData(d, top, cb, 8, 8);
        Pixmap cmask = XCreateBitmapFromData(d, top, cb, 8, 8);
        XColor cfg, cbg;
        memset(&cfg, 0, sizeof cfg);
        memset(&cbg, 0, sizeof cbg);
        cfg.red = 65535; cfg.flags = DoRed | DoGreen | DoBlue;
        Cursor pc = XCreatePixmapCursor(d, csrc, cmask, &cfg, &cbg, 4, 4);
        printf("cursor.pixmap=%d,%d\n", pc != None,
               pc != None ? XFreeCursor(d, pc) : 0);
        XFreePixmap(d, csrc);
        XFreePixmap(d, cmask);
    }

    /* Error codes for bad window operations. */
    XSetErrorHandler(error_handler);
    last_error = 0;
    XWindowAttributes ba_attr;
    int bad_attrs = XGetWindowAttributes(d, 0x0badc0de, &ba_attr);
    XSync(d, False);
    printf("error.getString=%d,%d\n", bad_attrs, last_error);
    last_error = 0;
    {
        XRenderPictFormat *qaf =
            XRenderFindStandardFormat(d, PictStandardARGB32);
        int qn = -1;
        XIndexValue *qiv = qaf
            ? XRenderQueryPictIndexValues(d, qaf, &qn) : NULL;
        XSync(d, False);
        printf("error.renderIndex=%d,%d,%d\n", qiv != NULL, qn,
               last_error);
        if (qiv) XFree(qiv);
    }
    last_error = 0;
    XColor scol;
    memset(&scol, 0, sizeof scol);
    scol.pixel = 0x123456;
    scol.flags = DoRed | DoGreen | DoBlue;
    int sc1 = XStoreColor(d, DefaultColormap(d, s), &scol);
    XSync(d, False);
    int se1 = last_error;
    last_error = 0;
    int sc2 = XStoreNamedColor(d, DefaultColormap(d, s), "red",
                               scol.pixel, DoRed | DoGreen | DoBlue);
    XSync(d, False);
    int se2 = last_error;
    last_error = 0;
    int sc3 = XStoreColors(d, DefaultColormap(d, s), &scol, 1);
    XSync(d, False);
    int se3 = last_error;
    printf("error.storeColor=%d,%d,%d,%d,%d,%d\n",
           sc1, se1, sc2, se2, sc3, se3);
    last_error = 0;
    char *badfp[1] = { (char *)"/tmp" };
    int fpset = XSetFontPath(d, badfp, 1);
    XSync(d, False);
    int fperr = last_error;
    last_error = 0;
    char *okfp[1] = { (char *)"built-ins" };
    int fpset2 = XSetFontPath(d, okfp, 1);
    XSync(d, False);
    int fperr2 = last_error;
    printf("error.fontPath=%d,%d,%d,%d\n", fpset, fperr, fpset2, fperr2);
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
    {
        Window rr2 = None; int gx = 0, gy = 0;
        unsigned int gw = 0, gh = 0, gbw = 0, gd = 0;
        int gres = XGetGeometry(d, (Drawable)0x0badc0de, &rr2, &gx, &gy,
                                &gw, &gh, &gbw, &gd);
        XSync(d, False);
        printf("error.geometry=%d,%d\n", gres, last_error);
    }
    last_error = 0;
    {
        int mres = XMapWindow(d, (Window)0x0badc0de);
        XSync(d, False);
        printf("error.map=%d,%d\n", mres, last_error);
    }
    last_error = 0;
    {
        int fres = XSetInputFocus(d, (Window)0x0badc0de, RevertToParent,
                                  CurrentTime);
        XSync(d, False);
        printf("error.focus=%d,%d\n", fres, last_error);
    }
    last_error = 0;
    {
        XWindowChanges wc;
        memset(&wc, 0, sizeof wc);
        wc.sibling = (Window)0x0badc0de;
        wc.stack_mode = Above;
        int cres = XConfigureWindow(d, c1, CWSibling | CWStackMode, &wc);
        XSync(d, False);
        printf("error.configure-sibling=%d,%d\n", cres, last_error);
    }
    last_error = 0;
    {
        int cres = XConfigureWindow(d, (Window)0x0badc0de, 0, NULL);
        XSync(d, False);
        printf("error.configure-window=%d,%d\n", cres, last_error);
    }
    last_error = 0;
    {
        Atom eprop = XInternAtom(d, "MW_DIFF_ERR_CHANGE", False);
        int cres = XChangeProperty(d, (Window)0x0badc0de, eprop, XA_STRING, 8,
                                   PropModeReplace,
                                   (const unsigned char *)"x", 1);
        XSync(d, False);
        printf("error.changeprop-window=%d,%d\n", cres, last_error);
        XChangeProperty(d, top, eprop, XA_STRING, 8, PropModeReplace,
                        (const unsigned char *)"ab", 2);
        long badv = 1;
        last_error = 0;
        cres = XChangeProperty(d, top, eprop, XA_CARDINAL, 32,
                               PropModeAppend, (const unsigned char *)&badv, 1);
        XSync(d, False);
        printf("error.changeprop-mismatch=%d,%d\n", cres, last_error);
    }
    last_error = 0;
    {
        Window rr3 = None, pr3 = None, *kids3 = NULL;
        unsigned int nk3 = 0;
        int qres = XQueryTree(d, (Window)0x0badc0de, &rr3, &pr3, &kids3, &nk3);
        XSync(d, False);
        printf("error.querytree=%d,%d\n", qres, last_error);
        if (kids3) XFree(kids3);
    }
    /* XInitImage validation, XGetSubImage and display sync/lock APIs. */
    {
        XImage im;
        memset(&im, 0, sizeof im);
        im.width = 8; im.height = 4; im.format = ZPixmap; im.depth = 24;
        im.bits_per_pixel = 32; im.bitmap_unit = 32; im.bitmap_pad = 32;
        im.byte_order = LSBFirst; im.bitmap_bit_order = LSBFirst;
        im.bytes_per_line = 32;
        int ok = XInitImage(&im);
        printf("image.init.ok=%d,%d,%d\n", ok,
               im.f.get_pixel != NULL, im.f.put_pixel != NULL);
        XImage bad;
        memset(&bad, 0, sizeof bad);
        bad.width = 8; bad.height = 4; bad.bits_per_pixel = 32;
        bad.bitmap_unit = 32; bad.bitmap_pad = 32;
        bad.byte_order = LSBFirst; bad.bitmap_bit_order = LSBFirst;
        bad.bytes_per_line = 32;
        bad.format = 999; bad.depth = 24;
        int bfmt = XInitImage(&bad);
        bad.format = ZPixmap; bad.depth = 0;
        int bdep0 = XInitImage(&bad);
        bad.depth = 33;
        int bdep33 = XInitImage(&bad);
        bad.depth = 24; bad.bits_per_pixel = 64;
        int bbpp = XInitImage(&bad);
        bad.bits_per_pixel = -1;
        int bneg = XInitImage(&bad);
        bad.bits_per_pixel = 32; bad.bitmap_unit = 33;
        int bunit = XInitImage(&bad);
        bad.bitmap_unit = 32; bad.bitmap_pad = 7;
        int bpad = XInitImage(&bad);
        bad.bitmap_pad = 32; bad.format = XYBitmap; bad.depth = 24;
        int bxy = XInitImage(&bad);
        bad.depth = 1;
        int bxy1 = XInitImage(&bad);
        printf("image.init.invalid=%d,%d,%d,%d,%d,%d,%d,%d,%d\n",
               bfmt, bdep0, bdep33, bbpp, bneg, bunit, bpad, bxy, bxy1);
    }
    {
        int scr2 = DefaultScreen(d);
        Pixmap spm = XCreatePixmap(d, top, 8, 6, DefaultDepth(d, scr2));
        GC sgc = XCreateGC(d, spm, 0, NULL);
        XSetForeground(d, sgc, 0x102030UL);
        XFillRectangle(d, spm, sgc, 0, 0, 8, 6);
        XSync(d, False);
        XImage *dst = XCreateImage(d, DefaultVisual(d, scr2),
                                   DefaultDepth(d, scr2), ZPixmap, 0,
                                   NULL, 6, 4, 32, 0);
        int subok = 0;
        unsigned long spix = 0, szero = 0;
        if (dst) {
            dst->data = calloc((size_t)dst->bytes_per_line *
                               (size_t)dst->height, 1);
            int di = XInitImage(dst);
            XImage *sr = XGetSubImage(d, spm, 2, 1, 4, 3, AllPlanes, ZPixmap,
                                      dst, 1, 1);
            subok = (sr == dst) && di;
            spix = XGetPixel(dst, 1, 1);
            szero = XGetPixel(dst, 5, 3);
            XDestroyImage(dst);
            printf("image.sub=%d,%lx,%lx\n", subok, spix, szero);
        } else {
            printf("image.sub=none\n");
        }
        XFreeGC(d, sgc);
        XFreePixmap(d, spm);
    }
    {
        Window ww;
        XSetWindowAttributes wwa;
        memset(&wwa, 0, sizeof wwa);
        wwa.override_redirect = True;
        ww = XCreateWindow(d, DefaultRootWindow(d), 0, 0, 20, 20, 0,
                           CopyFromParent, InputOutput, CopyFromParent,
                           CWOverrideRedirect, &wwa);
        XSelectInput(d, ww, PropertyChangeMask);
        XSync(d, False);
        Atom wp = XInternAtom(d, "MW_DIFF_WAIT_PROP", False);
        XEvent wev;
        XChangeProperty(d, ww, wp, XA_STRING, 8, PropModeReplace,
                        (const unsigned char *)"a", 1);
        XSync(d, False);
        memset(&wev, 0, sizeof wev);
        int wret = XWindowEvent(d, ww, PropertyChangeMask, &wev);
        printf("event.wait.window=%d,%d\n", wret,
               wev.type == PropertyNotify);
        XChangeProperty(d, ww, wp, XA_STRING, 8, PropModeReplace,
                        (const unsigned char *)"b", 1);
        XSync(d, False);
        memset(&wev, 0, sizeof wev);
        int mret = XMaskEvent(d, PropertyChangeMask, &wev);
        printf("event.wait.mask=%d,%d\n", mret, wev.type == PropertyNotify);
        XChangeProperty(d, ww, wp, XA_STRING, 8, PropModeReplace,
                        (const unsigned char *)"c", 1);
        XSync(d, False);
        memset(&wev, 0, sizeof wev);
        int iret = XIfEvent(d, &wev, match_property_notify, NULL);
        printf("event.wait.if=%d,%d\n", iret, wev.type == PropertyNotify);
        XChangeProperty(d, ww, wp, XA_STRING, 8, PropModeReplace,
                        (const unsigned char *)"d", 1);
        XSync(d, False);
        int c1 = XCheckMaskEvent(d, KeyPressMask, &wev);
        int c2 = XCheckWindowEvent(d, ww, KeyPressMask, &wev);
        int c3 = XCheckTypedWindowEvent(d, ww, KeyPress, &wev);
        int c4 = XCheckTypedEvent(d, KeyPress, &wev);
        printf("event.wait.check=%d,%d,%d,%d\n", c1, c2, c3, c4);
        int peek = XPeekEvent(d, &wev);
        int peek_prop = wev.type == PropertyNotify;
        int next = XNextEvent(d, &wev);
        printf("event.wait.drain=%d,%d,%d,%d\n", peek, peek_prop, next,
               wev.type == PropertyNotify);
        XDestroyWindow(d, ww);
        XSync(d, False);
    }
    {
        unsigned char bbits[2] = { 0x0f, 0xf0 };
        Pixmap bm = XCreateBitmapFromData(d, top, (const char *)bbits, 8, 2);
        const char *xbm_path = "/tmp/mw_diff_xbm_test.xbm";
        XSync(d, False);
        int wr = XWriteBitmapFile(d, xbm_path, bm, 8, 2, 1, 1);
        printf("bitmap.write=%d,file=", wr);
        FILE *xf = fopen(xbm_path, "rb");
        if (xf) {
            int ch;
            while ((ch = fgetc(xf)) != EOF) {
                if (ch == '\n') printf("\\n");
                else putchar(ch);
            }
            fclose(xf);
        }
        putchar('\n');
        unsigned int bw = 0, bh = 0;
        int bx = -1, by = -1;
        unsigned char *bd = NULL;
        int rd = XReadBitmapFileData(xbm_path, &bw, &bh, &bd, &bx, &by);
        printf("bitmap.read=%d,%u,%u,%d,%d,%d", rd, bw, bh, bx, by,
               bd != NULL && bd[0] == 0x0f && bd[1] == 0xf0);
        if (bd) printf(",%02x%02x", bd[0], bd[1]);
        putchar('\n');
        free(bd);
        unlink(xbm_path);
        XFreePixmap(d, bm);
    }
    {
        /* Core fixed font metrics, XListFonts aliases and Xmb/Xwc/Xutf8
         * extents/per-character rectangles. */
        XFontStruct *ff = XLoadQueryFont(d, "fixed");
        printf("font.fixed.load=%d\n", ff != NULL);
        if (ff) {
            printf("font.fixed.fields=%d,%d,%d,%d,%d,%d,%d,%d\n",
                   ff->direction, ff->ascent, ff->descent,
                   ff->all_chars_exist, ff->default_char,
                   ff->min_bounds.width, ff->min_bounds.ascent,
                   ff->min_bounds.descent);
            printf("font.fixed.bounds=%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d\n",
                   ff->min_bounds.lbearing, ff->min_bounds.rbearing,
                   ff->min_bounds.width, ff->min_bounds.ascent,
                   ff->min_bounds.descent, ff->min_bounds.attributes,
                   ff->max_bounds.lbearing, ff->max_bounds.rbearing,
                   ff->max_bounds.width, ff->max_bounds.ascent,
                   ff->max_bounds.descent, ff->max_bounds.attributes);
            int fdir = 0, fasc = 0, fdesc = 0;
            XCharStruct fover;
            memset(&fover, 0, sizeof fover);
            XTextExtents(ff, "Hello ilW@", 10, &fdir, &fasc, &fdesc, &fover);
            printf("font.fixed.text=%d,%d,%d,%d,%d,%d,%d,%d,%d\n",
                   XTextWidth(ff, "Hello ilW@", 10), fover.lbearing,
                   fover.rbearing, fover.width, fover.ascent,
                   fover.descent, fover.attributes, fasc, fdesc);
            const char *sample = "Hello ilW@";
            printf("font.fixed.chars=");
            for (int i = 0; sample[i]; i++) {
                unsigned int c = (unsigned char)sample[i];
                XCharStruct cs;
                if (ff->per_char && c >= (unsigned)ff->min_char_or_byte2 &&
                    c <= (unsigned)ff->max_char_or_byte2)
                    cs = ff->per_char[c - ff->min_char_or_byte2];
                else
                    cs = ff->max_bounds;
                printf("%s%d:%d,%d,%d,%d,%d", i ? ";" : "", (int)c,
                       cs.lbearing, cs.rbearing, cs.width, cs.ascent,
                       cs.descent);
            }
            putchar('\n');
            XFreeFont(d, ff);
        }
        const char *fpats[] = {
            "*", "fixed", "FIXED", "6*", "cursor",
            "-misc-fixed-medium-r-*-*-14-*-*-*-*-*-*-*",
            "-misc-fixed-medium-r-*-*-13-*-*-*-*-*-*-*",
            "-misc-fixed-medium-r-*-*-0-*-*-*-*-*-*-*",
            "-misc-fixed-medium-r-*-*-*-*-*-*-*-*-*-*",
            "-misc-fixed-medium-r-*-*-14-*-*-101-100-c-0-iso8859-1",
            "-misc-fixed-bold-r-*-*-14-*-*-*-*-*-*-*",
            "-misc-fixed-medium-r-normal--14-*-*-*-*-*-*-*"
        };
        for (size_t fi = 0; fi < sizeof fpats / sizeof fpats[0]; fi++) {
            int fn = -1;
            char **fl = XListFonts(d, fpats[fi], 100, &fn);
            printf("font.list.%zu=%d,%d", fi, fl != NULL, fn);
            if (fl) {
                for (int i = 0; i < fn; i++)
                    printf(",%s", fl[i] ? fl[i] : "(null)");
                XFreeFontNames(fl);
            }
            putchar('\n');
        }
        const char *fload[] = { "fixed", "6x13", "*", "cursor", "FIXED" };
        for (int fi = 0; fi < 5; fi++) {
            XFontStruct *lf = XLoadQueryFont(d, fload[fi]);
            printf("font.load.%d=%d", fi, lf != NULL);
            if (lf) {
                printf(",%d,%d,%d", lf->ascent, lf->descent,
                       lf->max_bounds.width);
                XFreeFont(d, lf);
            }
            putchar('\n');
        }
        char **miss = NULL;
        int nmiss = 0;
        char *defs = NULL;
        XFontSet fs = XCreateFontSet(d, "fixed", &miss, &nmiss, &defs);
        printf("fontset.fixed=%d\n", fs != NULL);
        if (fs) {
            const char *txt = "Hello ilW@";
            XRectangle ink, log;
            memset(&ink, 0, sizeof ink);
            memset(&log, 0, sizeof log);
            int adv = XmbTextExtents(fs, txt, 10, &ink, &log);
            printf("fontset.mb.ext=%d,%d,%d,%d,%d,%d,%d,%d,%d\n", adv,
                   ink.x, ink.y, ink.width, ink.height,
                   log.x, log.y, log.width, log.height);
            memset(&ink, 0, sizeof ink);
            memset(&log, 0, sizeof log);
            adv = XwcTextExtents(fs, L"Hello ilW@", 10, &ink, &log);
            printf("fontset.wc.ext=%d,%d,%d,%d,%d,%d,%d,%d,%d\n", adv,
                   ink.x, ink.y, ink.width, ink.height,
                   log.x, log.y, log.width, log.height);
            memset(&ink, 0, sizeof ink);
            memset(&log, 0, sizeof log);
            adv = Xutf8TextExtents(fs, txt, 10, &ink, &log);
            printf("fontset.u8.ext=%d,%d,%d,%d,%d,%d,%d,%d,%d\n", adv,
                   ink.x, ink.y, ink.width, ink.height,
                   log.x, log.y, log.width, log.height);
            XRectangle pi[16], pl[16], oi, ol;
            memset(pi, 0, sizeof pi);
            memset(pl, 0, sizeof pl);
            memset(&oi, 0, sizeof oi);
            memset(&ol, 0, sizeof ol);
            int nch = -1;
            int pr = XmbTextPerCharExtents(fs, txt, 10, pi, pl, 16,
                                           &nch, &oi, &ol);
            printf("fontset.mb.per=%d,%d,%d,%d,%d,%d", pr, nch,
                   oi.x, oi.y, oi.width, oi.height);
            printf(",%d,%d,%d,%d", ol.x, ol.y, ol.width, ol.height);
            for (int i = 0; i < nch && i < 16; i++)
                printf(";%d,%d,%d,%d,%d,%d,%d,%d",
                       pi[i].x, pi[i].y, pi[i].width, pi[i].height,
                       pl[i].x, pl[i].y, pl[i].width, pl[i].height);
            putchar('\n');
            memset(pi, 0x11, sizeof pi);
            memset(pl, 0x22, sizeof pl);
            memset(&oi, 0x33, sizeof oi);
            memset(&ol, 0x44, sizeof ol);
            nch = -1;
            pr = XmbTextPerCharExtents(fs, "abcd", 4, pi, pl, 2,
                                       &nch, &oi, &ol);
            printf("fontset.per.small=%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d\n",
                   pr, nch, pi[0].x, pl[0].x, oi.x, oi.width,
                   ol.x, ol.width, oi.y, ol.y, ol.height);
            XFontStruct **fl = NULL;
            char **fn = NULL;
            int nfb = XFontsOfFontSet(fs, &fl, &fn);
            printf("fontset.fonts=%d,%d\n", nfb,
                   fl != NULL && fn != NULL && fl[0] != NULL &&
                       fn[0] != NULL);
            XFontSetExtents *ex = XExtentsOfFontSet(fs);
            printf("fontset.accessors=%d", ex != NULL);
            if (ex)
                printf(",%d,%d,%d,%d,%d,%d,%d,%d",
                       ex->max_logical_extent.x, ex->max_logical_extent.y,
                       ex->max_logical_extent.width,
                       ex->max_logical_extent.height,
                       ex->max_ink_extent.x, ex->max_ink_extent.y,
                       ex->max_ink_extent.width, ex->max_ink_extent.height);
            printf(",%d,%d,%d\n", XContextDependentDrawing(fs),
                   XDirectionalDependentDrawing(fs),
                   XContextualDrawing(fs));
            XFreeFontSet(d, fs);
        }
        if (miss) XFreeStringList(miss);
    }
    {
        /* Direct font-name and pattern loading behaviour. */
        static const char *loads[] = {
            "fixed", "6x13", "*", "cursor", "FIXED", "6*", "fix*",
            "*fixed*", "-misc-fixed-*", "-*-fixed-*", "no*", "fixed,*",
            "fixed,6x13",
            "-misc-fixed-medium-r-normal--13-120-75-75-c-70-iso8859-1",
            "-misc-fixed-medium-r-semicondensed--13-120-75-75-c-60-iso8859-1"
        };
        for (size_t i = 0; i < sizeof loads / sizeof loads[0]; i++) {
            XFontStruct *lf = XLoadQueryFont(d, loads[i]);
            printf("font.loadpattern.%zu=%d", i, lf != NULL);
            if (lf) {
                printf(",%d,%d,%d", lf->ascent, lf->descent,
                       lf->max_bounds.width);
                XFreeFont(d, lf);
            }
            putchar('\n');
        }
    }
    {
        /* XCreateFontSet base-name patterns, comma fallback and failure
         * charset reporting. */
        static const char *sets[] = {
            "fixed", "FIXED", "6x13", "cursor", "*", "6*", "fix*",
            "*fixed*", "-misc-fixed-*", "-*-fixed-*", "fixed,*",
            "fixed,6x13", "no-such-font", "no-such-font,fixed",
            "fixed,no-such-font",
            "-misc-fixed-medium-r-normal--13-120-75-75-c-70-iso8859-1",
            "-misc-fixed-medium-r-semicondensed--13-120-75-75-c-60-iso8859-1",
            "-*-helvetica-*-r-*-*-20-*",
            "*6x13", "*x13", "*6x1?", "*13", "*6x13,fixed", "*x13,fixed",
            "-misc-fixed-medium-r-*-*-14-*-*-*-*",
            "-misc-fixed-medium-r-*-*-14-*-*-*-*,*",
            "-misc-fixed-medium-r-*-*-14-*-*-*-*,fixed",
            "-misc-fixed-medium-r-*-*-13-*-*-*-*,*",
            "-misc-fixed-medium-r-*-*-14-*-*-*-*-*-*-*,*"
        };
        for (size_t i = 0; i < sizeof sets / sizeof sets[0]; i++) {
            char **miss = NULL;
            int nm = 0;
            char *defs = NULL;
            XFontSet sfs = XCreateFontSet(d, sets[i], &miss, &nm, &defs);
            printf("fontset.pattern.%zu=%d,%d,", i, sfs != NULL, nm);
            if (miss && nm > 0)
                printf("%s", miss[0] ? miss[0] : "(null)");
            else
                printf("-");
            printf(",%d", defs != NULL);
            if (sfs) {
                printf(",%d,%s", XmbTextEscapement(sfs, "Hello", 5),
                       XBaseFontNameListOfFontSet(sfs));
                XFreeFontSet(d, sfs);
            }
            putchar('\n');
            if (miss) XFreeStringList(miss);
        }
    }
    {
        /* Non-ASCII Xmb/Xutf8/Xwc per-character truncation and skip rules. */
        char **miss = NULL;
        int nm = 0;
        char *defs = NULL;
        XFontSet fs = XCreateFontSet(d, "fixed", &miss, &nm, &defs);
        if (fs) {
            static const char *texts[] = {
                "A\xc3\xa9" "B", "A\xe9" "B", "A\x80" "B",
                "A\xc2\xa0" "B", "Caf\xc3\xa9"
            };
            for (size_t ti = 0; ti < sizeof texts / sizeof texts[0]; ti++) {
                XRectangle ink[16], log[16], oi, ol;
                int nch = -1;
                memset(ink, 0, sizeof ink); memset(log, 0, sizeof log);
                memset(&oi, 0, sizeof oi); memset(&ol, 0, sizeof ol);
                int mr = XmbTextPerCharExtents(fs, texts[ti],
                                               (int)strlen(texts[ti]),
                                               ink, log, 16, &nch, &oi, &ol);
                printf("fontset.nonascii.mb.%zu=%d,%d,%d,%d,%d,%d", ti,
                       mr, nch, oi.x, oi.y, oi.width, oi.height);
                for (int i = 0; i < nch && i < 16; i++)
                    printf(";%d,%d,%d,%d", ink[i].x, ink[i].y,
                           ink[i].width, ink[i].height);
                putchar('\n');
                nch = -1;
                memset(ink, 0, sizeof ink); memset(log, 0, sizeof log);
                memset(&oi, 0, sizeof oi); memset(&ol, 0, sizeof ol);
                int ur = Xutf8TextPerCharExtents(fs, texts[ti],
                                                 (int)strlen(texts[ti]),
                                                 ink, log, 16, &nch, &oi, &ol);
                printf("fontset.nonascii.u8.%zu=%d,%d,%d,%d,%d,%d", ti,
                       ur, nch, oi.x, oi.y, oi.width, oi.height);
                for (int i = 0; i < nch && i < 16; i++)
                    printf(";%d,%d,%d,%d", ink[i].x, ink[i].y,
                           ink[i].width, ink[i].height);
                putchar('\n');
            }
            const wchar_t *wtexts[] = {
                L"A\u00e9B", L"Caf\u00e9", L"A\u00a0B"
            };
            for (size_t ti = 0; ti < 3; ti++) {
                XRectangle ink[16], log[16], oi, ol;
                int nch = -1;
                int wn = (int)wcslen(wtexts[ti]);
                memset(ink, 0, sizeof ink); memset(log, 0, sizeof log);
                memset(&oi, 0, sizeof oi); memset(&ol, 0, sizeof ol);
                int wr = XwcTextPerCharExtents(fs, wtexts[ti], wn,
                                               ink, log, 16, &nch, &oi, &ol);
                printf("fontset.nonascii.wc.%zu=%d,%d,%d,%d,%d,%d", ti,
                       wr, nch, oi.x, oi.y, oi.width, oi.height);
                for (int i = 0; i < nch && i < 16; i++)
                    printf(";%d,%d,%d,%d", ink[i].x, ink[i].y,
                           ink[i].width, ink[i].height);
                putchar('\n');
            }
            XFreeFontSet(d, fs);
        }
        if (miss) XFreeStringList(miss);
    }
    {
        /* Button/key grabs, allow-events, XKB detectable/repeat controls and
         * XFixes region algebra. */
        Window gw;
        XSetWindowAttributes gwa;
        memset(&gwa, 0, sizeof gwa);
        gwa.override_redirect = True;
        gw = XCreateWindow(d, DefaultRootWindow(d), 0, 0, 40, 40, 0,
                           CopyFromParent, InputOutput, CopyFromParent,
                           CWOverrideRedirect, &gwa);
        XMapWindow(d, gw);
        XSync(d, False);
        int gb = XGrabButton(d, Button1, 0, gw, False, ButtonPressMask,
                             GrabModeAsync, GrabModeAsync, None, None);
        XSync(d, False);
        int ub = XUngrabButton(d, Button1, 0, gw);
        XSync(d, False);
        int gkey = XGrabKey(d, 38, 0, gw, True, GrabModeAsync, GrabModeAsync);
        XSync(d, False);
        int ukey = XUngrabKey(d, 38, 0, gw);
        XSync(d, False);
        int allow = XAllowEvents(d, AsyncPointer, CurrentTime);
        XSync(d, False);
        printf("misc.grabs=%d,%d,%d,%d,%d\n", gb, ub, gkey, ukey, allow);

        int imaj = 2, imin = 0;
        Status iv = XIQueryVersion(d, &imaj, &imin);
        printf("ext.xi.version=%d,%d.%d\n", iv, imaj, imin);
        Window xqroot = None, xqchild = None;
        double xqrx = 0, xqry = 0, xqwx = 0, xqwy = 0;
        XIButtonState xqbs;
        XIModifierState xqms;
        XIGroupState xqgs;
        memset(&xqbs, 0, sizeof xqbs);
        memset(&xqms, 0, sizeof xqms);
        memset(&xqgs, 0, sizeof xqgs);
        Bool xqp = XIQueryPointer(d, 2, top, &xqroot, &xqchild,
                                  &xqrx, &xqry, &xqwx, &xqwy,
                                  &xqbs, &xqms, &xqgs);
        printf("ext.xi.queryptr=%d,%d,%d,%d,%d,%d,%d,%d,%d,%d\n",
               xqp != 0, xqroot == DefaultRootWindow(d), xqchild == None,
               xqrx == 130.0, xqry == 110.0, xqwx == 120.0, xqwy == 100.0,
               xqbs.mask_len > 0, xqms.effective == 0, xqgs.effective == 0);
        if (xqbs.mask) XFree(xqbs.mask);
        Window xifocus = None;
        Status xigf = XIGetFocus(d, 3, &xifocus);
        printf("ext.xi.getfocus=%d,%d\n", xigf, xifocus == top);
        int xi_nd = -1;
        XIDeviceInfo *xidi = XIQueryDevice(d, XIAllDevices, &xi_nd);
        int xinames = 0;
        if (xidi) {
            for (int i = 0; i < xi_nd; i++)
                if (xidi[i].name && xidi[i].name[0]) xinames++;
        }
        printf("ext.xi.devices=%d,%d,%d\n", xidi != NULL, xi_nd > 0,
               xinames > 0);
        if (xidi) XIFreeDeviceInfo(xidi);
        Window xiwin = XCreateSimpleWindow(d, DefaultRootWindow(d), 0, 0,
                                           20, 20, 0, 0, 0);
        XSync(d, False);
        unsigned char ximask[XIMaskLen(XI_LASTEVENT)];
        memset(ximask, 0, sizeof ximask);
        XISetMask(ximask, XI_Motion);
        XIEventMask xiem = { XIAllMasterDevices,
                             XIMaskLen(XI_LASTEVENT), ximask };
        last_error = 0;
        int xisel = XISelectEvents(d, xiwin, &xiem, 1);
        XSync(d, False);
        printf("ext.xi.select=%d,%d\n", xisel, last_error);
        int xsn = -1;
        XIEventMask *xsm = XIGetSelectedEvents(d, xiwin, &xsn);
        printf("ext.xi.selected1=%d,%d", xsm != NULL, xsn);
        if (xsm && xsn > 0)
            printf(",%d,%d,%d", xsm[0].deviceid, xsm[0].mask_len,
                   xsm[0].mask ? XIMaskIsSet(xsm[0].mask, XI_Motion) : -1);
        putchar('\n');
        if (xsm) XFree(xsm);
        XIEventMask xiem2 = xiem;
        xiem2.deviceid = 2;
        XISelectEvents(d, xiwin, &xiem2, 1);
        XSync(d, False);
        xsn = -1;
        xsm = XIGetSelectedEvents(d, xiwin, &xsn);
        printf("ext.xi.selected2=%d,%d", xsm != NULL, xsn);
        if (xsm) {
            for (int i = 0; i < xsn; i++)
                printf(",%d:%d", xsm[i].deviceid, xsm[i].mask_len);
            XFree(xsm);
        }
        putchar('\n');
        int xdev = -1;
        int xicp = XIGetClientPointer(d, None, &xdev);
        printf("ext.xi.clientptr=%d,%d,%d\n", xicp, xdev > 0, xdev);
        XDestroyWindow(d, xiwin);
        XSync(d, False);

        const char *ind_names[] = {
            "Caps Lock", "Num Lock", "Scroll Lock", "Shift Lock", "Group 2"
        };
        for (int ii = 0; ii < 5; ii++) {
            Atom ia = XInternAtom(d, ind_names[ii], False);
            int idx = -9;
            Bool st = True, rl = True;
            XkbIndicatorMapRec imap;
            memset(&imap, 0, sizeof imap);
            imap.flags = 7;
            int ir = XkbGetNamedIndicator(d, ia, &idx, &st, &imap, &rl);
            printf("ext.xkb.ind.%d=%d,%d,%d,%d,%d\n", ii, ir, idx,
                   st, rl, imap.flags);
        }
        Atom caps_atom = XInternAtom(d, "Caps Lock", False);
        int cidx = -9;
        Bool cst = False, crl = False;
        int set_true = XkbSetNamedIndicator(d, caps_atom, True, True,
                                            False, NULL);
        XSync(d, False);
        XkbGetNamedIndicator(d, caps_atom, &cidx, &cst, NULL, &crl);
        unsigned int istate = 0;
        XkbGetIndicatorState(d, XkbUseCoreKbd, &istate);
        printf("ext.xkb.indset=%d,%d,%d,%d,%u\n", set_true, cidx, cst,
               crl, istate & 1u);
        XkbSetNamedIndicator(d, caps_atom, True, False, False, NULL);
        XSync(d, False);
        XkbGetNamedIndicator(d, caps_atom, &cidx, &cst, NULL, &crl);
        printf("ext.xkb.indclear=%d,%d\n", cst, crl);

        int kb_client = XkbGetKeyboard(d, XkbClientMapMask, XkbUseCoreKbd) != NULL;
        int kb_allclient = XkbGetKeyboard(d, XkbAllClientInfoMask, XkbUseCoreKbd) != NULL;
        int kb_controls = XkbGetKeyboard(d, XkbControlsMask, XkbUseCoreKbd) != NULL;
        int kb_names = XkbGetKeyboard(d, XkbNamesMask, XkbUseCoreKbd) != NULL;
        int kb_geom = XkbGetKeyboard(d, XkbGeometryMask, XkbUseCoreKbd) != NULL;
        int kb_all = XkbGetKeyboard(d, XkbAllComponentsMask, XkbUseCoreKbd) != NULL;
        printf("ext.xkb.getkb=%d,%d,%d,%d,%d,%d\n", kb_client, kb_allclient,
               kb_controls, kb_names, kb_geom, kb_all);
        unsigned int xpclient = 123;
        Bool xpget = XkbGetPerClientControls(d, &xpclient);
        printf("ext.xkb.controls=%d,%u,%u,%u\n", xpget, xpclient,
               XkbGetXlibControls(d), XkbXlibControlsImplemented());
        unsigned int ara = 0, arb = 0, pcv = 0, dbf = 0, dbc = 0;
        int arset = XkbSetAutoResetControls(d, 0, &ara, &arb);
        int pcset = XkbSetPerClientControls(d, 0, &pcv);
        unsigned int xlset = XkbSetXlibControls(d, 0, 0);
        int dbset = XkbSetDebuggingFlags(d, 0, 0, NULL, 0, 0, &dbf, &dbc);
        printf("ext.xkb.setters=%d,%u,%u,%d,%u,%u,%d,%u,%u\n",
               arset, ara, arb, pcset, pcv, xlset, dbset, dbf, dbc);
        XkbDeviceInfoPtr xdi = XkbAllocDeviceInfo(XkbUseCoreKbd, 10, 2);
        int xdinfo = xdi && xdi->device_spec == XkbUseCoreKbd &&
                     xdi->num_btns == 10 && xdi->sz_leds == 2 &&
                     xdi->btn_acts != NULL && xdi->leds != NULL;
        if (xdi) XkbFreeDeviceInfo(xdi, 0, True);
        XkbDeviceInfoPtr xgi = XkbGetDeviceInfo(d, 0, XkbUseCoreKbd, 0, 0);
        int xginfo = xgi && xgi->device_spec == 3 && xgi->supported == 30 &&
                     xgi->unsupported == 0 && xgi->num_btns == 0 &&
                     xgi->name && strcmp(xgi->name, "Virtual core keyboard") == 0;
        if (xgi) XkbFreeDeviceInfo(xgi, 0, True);
        XkbComponentNamesRec xcn;
        memset(&xcn, 0, sizeof xcn);
        int xmax = 16;
        XkbComponentListPtr xcl = XkbListComponents(d, XkbUseCoreKbd, &xcn,
                                                    &xmax);
        int xclinfo = xcl && xmax == 0 && xcl->num_keymaps == 0 &&
                      xcl->num_keycodes == 0 && xcl->num_types == 0 &&
                      xcl->num_compat == 0 && xcl->num_symbols == 0 &&
                      xcl->num_geometry == 0;
        if (xcl) XkbFreeComponentList(xcl);
        printf("ext.xkb.device=%d,%d,%d\n", xdinfo, xginfo, xclinfo);
        XkbDescPtr xmk = XkbGetMap(d, XkbAllClientInfoMask, XkbUseCoreKbd);
        int xks = -1, xkt = -1, xka = -1, xvmods = -1;
        if (xmk) {
            xks = XkbGetKeySyms(d, 8, 1, xmk);
            xkt = XkbGetKeyTypes(d, 0, 1, xmk);
            xka = XkbGetKeyActions(d, 8, 1, xmk);
            xvmods = XkbGetVirtualMods(d, XkbAllVirtualModsMask, xmk);
        }
        printf("ext.xkb.getkeys=%d,%d,%d,%d\n", xks, xkt, xka, xvmods);
        if (xmk) XkbFreeKeyboard(xmk, XkbAllComponentsMask, True);

        int kmaj = -1, kmin = -1;
        int kver0 = XkbLibraryVersion(&kmaj, &kmin);
        int kmaj2 = XkbMajorVersion, kmin2 = XkbMinorVersion;
        int kver1 = XkbLibraryVersion(&kmaj2, &kmin2);
        int umaj = -1, umin = -1;
        int useext = XkbUseExtension(d, &umaj, &umin);
        XkbDescPtr ak = XkbAllocKeyboard();
        printf("misc.xkbver=%d,%d,%d,%d,%d,%d,%d,%d,%d,%d\n",
               kver0, kmaj, kmin, kver1, kmaj2, kmin2,
               useext, umaj != -1, ak != NULL, umin != -1);
        if (ak) XkbFreeKeyboard(ak, 0, True);

        Bool det_sup = True;
        int dget0 = XkbGetDetectableAutoRepeat(d, &det_sup);
        Bool det_sup0 = det_sup;
        int dset1 = XkbSetDetectableAutoRepeat(d, True, &det_sup);
        Bool det_sup1 = det_sup;
        int dget1 = XkbGetDetectableAutoRepeat(d, &det_sup);
        int dset0 = XkbSetDetectableAutoRepeat(d, False, &det_sup);
        int dget2 = XkbGetDetectableAutoRepeat(d, &det_sup);
        printf("misc.detect=%d,%d,%d,%d,%d,%d,%d,%d,%d\n",
               dget0, det_sup0, dset1, det_sup1, dget1, dset0, dget2,
               det_sup, XkbSetDetectableAutoRepeat(d, False, NULL));
        XSync(d, False);
        unsigned int rdelay = 0, rinterval = 0;
        int arr = XkbGetAutoRepeatRate(d, XkbUseCoreKbd, &rdelay, &rinterval);
        printf("misc.repeat=%d,%u,%u\n", arr, rdelay, rinterval);

        XRectangle fr1 = { 0, 0, 10, 10 };
        XRectangle fr2 = { 5, 5, 10, 10 };
        XserverRegion fa = XFixesCreateRegion(d, &fr1, 1);
        XserverRegion fb = XFixesCreateRegion(d, &fr2, 1);
        XserverRegion fc = XFixesCreateRegion(d, NULL, 0);
        XFixesCopyRegion(d, fc, fa);
        int nr = 0;
        XRectangle *rr = XFixesFetchRegion(d, fc, &nr);
        printf("misc.fixes.copy=%d,%d", fc != None, nr);
        if (rr && nr > 0) printf(",%d,%d", rr[0].x, rr[0].y);
        putchar('\n');
        if (rr) XFree(rr);
        rr = NULL; nr = 0;
        XFixesUnionRegion(d, fa, fb, fc);
        rr = XFixesFetchRegion(d, fc, &nr);
        printf("misc.fixes.union=%d", nr);
        if (rr && nr > 0) printf(",%d,%d", rr[0].x, rr[0].y);
        putchar('\n');
        if (rr) XFree(rr);
        rr = NULL; nr = 0;
        XFixesIntersectRegion(d, fa, fb, fc);
        rr = XFixesFetchRegion(d, fc, &nr);
        printf("misc.fixes.intersect=%d", nr);
        if (rr && nr > 0)
            printf(",%d,%d,%u,%u", rr[0].x, rr[0].y,
                   rr[0].width, rr[0].height);
        putchar('\n');
        if (rr) XFree(rr);
        rr = NULL; nr = 0;
        XFixesSubtractRegion(d, fa, fb, fc);
        rr = XFixesFetchRegion(d, fc, &nr);
        printf("misc.fixes.subtract=%d", nr);
        if (rr && nr > 0)
            printf(",%d,%d,%u,%u", rr[0].x, rr[0].y,
                   rr[0].width, rr[0].height);
        putchar('\n');
        if (rr) XFree(rr);
        XFixesDestroyRegion(d, fa);
        XFixesDestroyRegion(d, fb);
        XFixesDestroyRegion(d, fc);
        XDestroyWindow(d, gw);
        XSync(d, False);
    }
    {
        /* Window region from shape, RandR screen resources, Render gradients
         * and XKB auto-repeat-rate round trip. */
        Window ew;
        XSetWindowAttributes ewa;
        memset(&ewa, 0, sizeof ewa);
        ewa.override_redirect = True;
        ew = XCreateWindow(d, DefaultRootWindow(d), 0, 0, 40, 30, 0,
                           CopyFromParent, InputOutput, CopyFromParent,
                           CWOverrideRedirect, &ewa);
        XMapWindow(d, ew);
        XSync(d, False);
        XserverRegion wr = XFixesCreateRegionFromWindow(
            d, ew, WindowRegionBounding);
        int wnr = 0;
        XRectangle *wr_rects = wr ? XFixesFetchRegion(d, wr, &wnr) : NULL;
        printf("ext.fixes.winregion=%d,%d", wr != None, wnr);
        if (wr_rects && wnr > 0)
            printf(",%d,%d,%u,%u", wr_rects[0].x, wr_rects[0].y,
                   wr_rects[0].width, wr_rects[0].height);
        putchar('\n');
        if (wr_rects) XFree(wr_rects);
        if (wr) XFixesDestroyRegion(d, wr);

        XRRScreenResources *res = XRRGetScreenResources(d, ew);
        int rr_prim_eq = 0, rr_prim_nz = 0;
        int rr_rot = 0, rr_rots = 0;
        int rr_q0 = 0, rr_q0p = -1, rr_q0r = -1, rr_q0i = -1, rr_q0n = -1;
        int rr_q1 = 0, rr_q1p = -1, rr_q1r = -1, rr_q1i = -1, rr_q1n = -1;
        long rr_qv0 = -9, rr_qv1 = -9;
        printf("ext.rr.res=%d", res != NULL);
        if (res) {
            printf(",%d,%d,%d", res->noutput > 0, res->nmode > 0,
                   res->ncrtc > 0);
            if (res->noutput > 0) {
                XRROutputInfo *o = XRRGetOutputInfo(d, res, res->outputs[0]);
                printf(",oo=%d,%d,%d", o != NULL, o ? o->connection : -1,
                       o && o->name && o->nameLen > 0);
                if (o) XRRFreeOutputInfo(o);
                RROutput prim = XRRGetOutputPrimary(d, ew);
                rr_prim_nz = prim != 0;
                for (int i = 0; i < res->noutput; i++)
                    if (prim == res->outputs[i]) rr_prim_eq = 1;
            }
            if (res->ncrtc > 0) {
                XRRCrtcInfo *c = XRRGetCrtcInfo(d, res, res->crtcs[0]);
                printf(",cc=%d,%d", c != NULL,
                       c ? (c->width > 0 && c->height > 0) : 0);
                if (c) {
                    rr_rot = (int)c->rotation;
                    rr_rots = (int)c->rotations;
                    XRRFreeCrtcInfo(c);
                }
            }
            if (res->noutput > 0) {
                int rpn = -1;
                Atom *rp = XRRListOutputProperties(
                    d, res->outputs[0], &rpn);
                Atom rp0 = (rp && rpn > 0) ? rp[0] : None;
                Atom rp1 = (rp && rpn > 1) ? rp[1] : None;
                if (rp) XFree(rp);
                Atom emu = XInternAtom(d, "RANDR Emulation", False);
                Atom nd = XInternAtom(d, "non-desktop", False);
                Atom at0 = 0, at1 = 0;
                int af0 = -1, af1 = -1;
                unsigned long ni0 = 0, ni1 = 0, ba0 = 0, ba1 = 0;
                unsigned char *dd0 = NULL, *dd1 = NULL;
                int rq0 = rp0 != None ? XRRGetOutputProperty(
                    d, res->outputs[0], rp0, 0, 1, False, False,
                    AnyPropertyType, &at0, &af0, &ni0, &ba0, &dd0) : -1;
                int rq1 = rp1 != None ? XRRGetOutputProperty(
                    d, res->outputs[0], rp1, 0, 1, False, False,
                    AnyPropertyType, &at1, &af1, &ni1, &ba1, &dd1) : -1;
                long rv0 = dd0 ? *(long *)dd0 : -9;
                long rv1 = dd1 ? *(long *)dd1 : -9;
                if (dd0) XFree(dd0);
                if (dd1) XFree(dd1);
                printf("ext.rr.props=%d,%d,%d,%d,%ld,%d,%ld",
                       rpn, rp0 == emu, rp1 == nd,
                       rq0 == Success && at0 == XA_INTEGER && af0 == 32 &&
                           ni0 == 1 && ba0 == 0, rv0,
                       rq1 == Success && at1 == XA_INTEGER && af1 == 32 &&
                           ni1 == 1 && ba1 == 0, rv1);
                XRRPropertyInfo *qi0 = rp0 != None
                    ? XRRQueryOutputProperty(d, res->outputs[0], rp0) : NULL;
                if (qi0) {
                    rr_q0 = 1; rr_q0p = qi0->pending; rr_q0r = qi0->range;
                    rr_q0i = qi0->immutable; rr_q0n = qi0->num_values;
                    XFree(qi0);
                }
                XRRPropertyInfo *qi1 = rp1 != None
                    ? XRRQueryOutputProperty(d, res->outputs[0], rp1) : NULL;
                if (qi1) {
                    rr_q1 = 1; rr_q1p = qi1->pending; rr_q1r = qi1->range;
                    rr_q1i = qi1->immutable; rr_q1n = qi1->num_values;
                    if (qi1->values && qi1->num_values >= 2) {
                        rr_qv0 = qi1->values[0];
                        rr_qv1 = qi1->values[1];
                    }
                    XFree(qi1);
                }
            }
            XRRFreeScreenResources(res);
        }
        putchar('\n');
        printf("ext.rr.detail=%d,%d,%d,%u\n", rr_prim_eq, rr_prim_nz,
               rr_rot, (unsigned)rr_rots);
        printf("ext.rr.qprops=%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%ld,%ld\n",
               rr_q0, rr_q0p, rr_q0r, rr_q0i, rr_q0n,
               rr_q1, rr_q1p, rr_q1r, rr_q1i, rr_q1n, rr_qv0, rr_qv1);
        {
            XRRScreenConfiguration *cfg = XRRGetScreenInfo(d, ew);
            int ns = -1, nsh = -1, nrt = -1;
            XRRScreenSize *ss = cfg ? XRRConfigSizes(cfg, &ns) : NULL;
            short *rt = cfg ? XRRConfigRates(cfg, 0, &nrt) : NULL;
            Rotation cur = 0, rots = cfg ? XRRConfigRotations(cfg, &cur) : 0;
            short rate = cfg ? XRRConfigCurrentRate(cfg) : 0;
            XRRScreenSize *shs = XRRSizes(d, DefaultScreen(d), &nsh);
            int nsc = 0;
            Rotation scur = 0;
            Rotation srots = XRRRotations(d, DefaultScreen(d), &scur);
            Time tcur = 0;
            Time st = XRRTimes(d, DefaultScreen(d), &tcur);
            printf("ext.rr.legacy=%d,%d,%d,%d,%u,%u,%d,%d,%d,%u,%d,%d,%d\n",
                   cfg != NULL, ss != NULL && ns > 0, rt != NULL && nrt > 0,
                   rate > 0, (unsigned)rots, (unsigned)cur,
                   shs != NULL, shs != NULL && nsc > 0,
                   XRRRootToScreen(d, DefaultRootWindow(d)) == DefaultScreen(d),
                   (unsigned)srots, scur == cur, st != 0, tcur != 0);
            if (cfg) XRRFreeScreenConfigInfo(cfg);
        }
        {
            XRRScreenResources *sres =
                XRRGetScreenResourcesCurrent(d, DefaultRootWindow(d));
            printf("ext.rr.statehead=%d", sres != NULL);
            if (sres && sres->ncrtc > 0 && sres->noutput > 0) {
                RRCrtc scrtc = sres->crtcs[0];
                RROutput sout = sres->outputs[0];
                RROutput sold = XRRGetOutputPrimary(d, DefaultRootWindow(d));
                XRRSetOutputPrimary(d, DefaultRootWindow(d), None);
                XSync(d, False);
                RROutput snone = XRRGetOutputPrimary(d, DefaultRootWindow(d));
                XRRSetOutputPrimary(d, DefaultRootWindow(d), sout);
                XSync(d, False);
                RROutput sset = XRRGetOutputPrimary(d, DefaultRootWindow(d));
                printf(",prim=%d,%d,%d", snone == None, sset == sout,
                       sold == sout || sold == None);
                XRRSetOutputPrimary(d, DefaultRootWindow(d), sold);
                XSync(d, False);

                int gs = XRRGetCrtcGammaSize(d, scrtc);
                XRRCrtcGamma *gorig = XRRGetCrtcGamma(d, scrtc);
                int gok = 0;
                if (gorig && gs > 1) {
                    XRRCrtcGamma *gnew = XRRAllocGamma(gs);
                    if (gnew) {
                        for (int i = 0; i < gs; i++) {
                            gnew->red[i] = (unsigned short)(i * 257);
                            gnew->green[i] =
                                (unsigned short)(65535 - i * 257);
                            gnew->blue[i] = (unsigned short)(i * 513);
                        }
                        XRRSetCrtcGamma(d, scrtc, gnew);
                        XSync(d, False);
                        XRRCrtcGamma *gafter = XRRGetCrtcGamma(d, scrtc);
                        if (gafter && gafter->size == gs &&
                            gafter->red[gs / 2] ==
                                gnew->red[gs / 2] &&
                            gafter->green[gs - 1] ==
                                gnew->green[gs - 1] &&
                            gafter->blue[gs / 3] ==
                                gnew->blue[gs / 3])
                            gok = 1;
                        if (gafter) XRRFreeGamma(gafter);
                        XRRFreeGamma(gnew);
                    }
                    XRRSetCrtcGamma(d, scrtc, gorig);
                    XSync(d, False);
                }
                printf(",gamma=%d,%d", gs == 256, gok);
                if (gorig) XRRFreeGamma(gorig);

                XRRScreenConfiguration *scfg =
                    XRRGetScreenInfo(d, DefaultRootWindow(d));
                int sc1 = -1, sc2 = -1;
                if (scfg) {
                    short rate = XRRConfigCurrentRate(scfg);
                    sc1 = XRRSetScreenConfig(d, scfg,
                                             DefaultRootWindow(d), 0,
                                             RR_Rotate_0, CurrentTime);
                    sc2 = XRRSetScreenConfigAndRate(d, scfg,
                                                    DefaultRootWindow(d), 0,
                                                    RR_Rotate_0, rate,
                                                    CurrentTime);
                    XRRFreeScreenConfigInfo(scfg);
                }
                RRMode mode = sres->nmode > 0 ? sres->modes[0].id : None;
                int sc3 = XRRSetCrtcConfig(d, sres, scrtc, CurrentTime,
                                           0, 0, mode, RR_Rotate_0,
                                           &sout, 1);
                XSync(d, False);
                printf(",set=%d,%d,%d", sc1 == 0, sc2 == 0, sc3 == 0);

                Atom sprop = XInternAtom(d, "MW_DIFF_OUTPUT_PROP", False);
                Atom stype = XInternAtom(d, "INTEGER", False);
                long pvals[2] = { 33, 44 };
                XRRDeleteOutputProperty(d, sout, sprop);
                XRRConfigureOutputProperty(d, sout, sprop, False, False,
                                           2, pvals);
                XRRChangeOutputProperty(d, sout, sprop, stype, 32,
                                        PropModeReplace,
                                        (unsigned char *)pvals, 2);
                XSync(d, False);
                int np = -1, hasp = 0;
                Atom *lprops = XRRListOutputProperties(d, sout, &np);
                if (lprops) {
                    for (int i = 0; i < np; i++)
                        if (lprops[i] == sprop) hasp = 1;
                    XFree(lprops);
                }
                XRRPropertyInfo *qpi =
                    XRRQueryOutputProperty(d, sout, sprop);
                int qpok = qpi && qpi->num_values == 2 &&
                           qpi->values && qpi->values[0] == 33 &&
                           qpi->values[1] == 44;
                if (qpi) XFree(qpi);
                Atom at = None;
                int af = 0;
                unsigned long ni = 0, ba = 0;
                unsigned char *gp = NULL;
                int gpr = XRRGetOutputProperty(d, sout, sprop, 0, 10,
                                               False, False,
                                               AnyPropertyType, &at, &af,
                                               &ni, &ba, &gp);
                int gpok = gpr == Success && at == stype && af == 32 &&
                           ni == 2 && ba == 0 && gp &&
                           ((long *)gp)[0] == 33 &&
                           ((long *)gp)[1] == 44;
                if (gp) XFree(gp);
                XRRDeleteOutputProperty(d, sout, sprop);
                XSync(d, False);
                int np2 = -1, hasp2 = 0;
                Atom *lprops2 = XRRListOutputProperties(d, sout, &np2);
                if (lprops2) {
                    for (int i = 0; i < np2; i++)
                        if (lprops2[i] == sprop) hasp2 = 1;
                    XFree(lprops2);
                }
                printf(",prop=%d,%d,%d,%d,%d\n", hasp, qpok, gpok,
                       np2 == np - 1, !hasp2);
            } else {
                putchar('\n');
            }
            if (sres) XRRFreeScreenResources(sres);
        }

        XRenderPictFormat *agfmt =
            XRenderFindStandardFormat(d, PictStandardARGB32);
        printf("ext.render.argb32=%d", agfmt != NULL);
        if (agfmt) {
            XRenderColor stops[2] = {
                { 0xffff, 0, 0, 0xffff }, { 0, 0, 0xffff, 0xffff }
            };
            XFixed fs[2] = { 0, 0x10000 };
            XLinearGradient lg = { { 0, 0 }, { 16 << 16, 0 } };
            Picture lgpic = XRenderCreateLinearGradient(d, &lg, fs, stops, 2);
            XRadialGradient rgrad = {
                { 8 << 16, 8 << 16, 8 << 16 },
                { 8 << 16, 8 << 16, 0 }
            };
            Picture rgpic = XRenderCreateRadialGradient(d, &rgrad, fs,
                                                        stops, 2);
            XSync(d, False);
            printf(",%d,%d", lgpic != 0, rgpic != 0);
            if (lgpic) XRenderFreePicture(d, lgpic);
            if (rgpic) XRenderFreePicture(d, rgpic);
        }
        putchar('\n');

        int rdelay = -1, rint = -1;
        int rg1 = XkbGetAutoRepeatRate(d, XkbUseCoreKbd,
                                       (unsigned *)&rdelay,
                                       (unsigned *)&rint);
        int rset = XkbSetAutoRepeatRate(d, XkbUseCoreKbd, 250, 40);
        XSync(d, False);
        int rdelay2 = -1, rint2 = -1;
        int rg2 = XkbGetAutoRepeatRate(d, XkbUseCoreKbd,
                                       (unsigned *)&rdelay2,
                                       (unsigned *)&rint2);
        XkbSetAutoRepeatRate(d, XkbUseCoreKbd, (unsigned)rdelay,
                             (unsigned)rint);
        XSync(d, False);
        printf("ext.xkb.arrset=%d,%d,%d,%d,%d,%d,%d\n",
               rg1, rdelay, rint, rset, rdelay2, rint2, rg2);

        int mon_n = 0;
        XRRMonitorInfo *mons = XRRGetMonitors(d, ew, True, &mon_n);
        printf("ext.rr.monitors=%d,%d", mons != NULL, mon_n > 0);
        if (mons && mon_n > 0) printf(",%d", mons[0].primary);
        putchar('\n');
        if (mons) XRRFreeMonitors(mons);

        Damage dmg = XDamageCreate(d, ew, XDamageReportRawRectangles);
        XSync(d, False);
        XserverRegion dreg = XFixesCreateRegion(d, NULL, 0);
        XserverRegion dout = XFixesCreateRegion(d, NULL, 0);
        XDamageAdd(d, ew, dreg);
        XDamageSubtract(d, dmg, None, dout);
        XSync(d, False);
        printf("ext.damage.ops=%d\n", dmg != 0);
        XDamageDestroy(d, dmg);
        XFixesDestroyRegion(d, dreg);
        XFixesDestroyRegion(d, dout);
        XDestroyWindow(d, ew);
        XSync(d, False);
    }
    {
        /* XSync extension values/counters/alarms and XShm image creation. */
        int sev = 0, serr = 0, smaj = 0, smin = 0;
        int sq = XSyncQueryExtension(d, &sev, &serr);
        int si = XSyncInitialize(d, &smaj, &smin);
        printf("ext.sync.version=%d,%d,%d,%d\n", sq, si, smaj, smin);
        XSyncValue sa, sb, sc, ss, smaxv, sminv;
        int sov = 0, sov2 = 0;
        XSyncIntToValue(&sa, -5);
        XSyncIntsToValue(&sb, 3, 2);
        XSyncValueAdd(&sc, sa, sb, &sov);
        printf("ext.sync.val=%u,%d,%d,%u,%d,%d\n",
               XSyncValueLow32(sa), XSyncValueHigh32(sa),
               XSyncValueIsNegative(sa), XSyncValueLow32(sc),
               XSyncValueHigh32(sc), sov);
        XSyncValueSubtract(&ss, sb, sa, &sov2);
        printf("ext.sync.sub=%u,%d,%d\n", XSyncValueLow32(ss),
               XSyncValueHigh32(ss), sov2);
        XSyncMaxValue(&smaxv); XSyncMinValue(&sminv);
        printf("ext.sync.bounds=%u,%d,%u,%d\n",
               XSyncValueLow32(smaxv), XSyncValueHigh32(smaxv),
               XSyncValueLow32(sminv), XSyncValueHigh32(sminv));
        XSyncCounter cnt = XSyncCreateCounter(d, sa);
        XSyncValue qv;
        memset(&qv, 0, sizeof qv);
        int qr = XSyncQueryCounter(d, cnt, &qv);
        printf("ext.sync.counter=%d,%d,%u,%d\n", cnt != 0, qr,
               XSyncValueLow32(qv), XSyncValueHigh32(qv));
        int sr = XSyncSetCounter(d, cnt, sb);
        XSyncChangeCounter(d, cnt, sa);
        XSyncQueryCounter(d, cnt, &qv);
        printf("ext.sync.cset=%d,%u,%d,%d\n", sr,
               XSyncValueLow32(qv), XSyncValueHigh32(qv),
               XSyncDestroyCounter(d, cnt));
        XSyncAlarmAttributes attr, out;
        memset(&attr, 0, sizeof attr);
        XSyncIntToValue(&attr.trigger.wait_value, 10);
        attr.trigger.counter = cnt;
        attr.trigger.value_type = XSyncAbsolute;
        attr.trigger.test_type = XSyncPositiveComparison;
        XSyncAlarm al = XSyncCreateAlarm(d, XSyncCAValue | XSyncCATestType,
                                         &attr);
        memset(&out, 0, sizeof out);
        int ar = XSyncQueryAlarm(d, al, &out);
        printf("ext.sync.alarm=%d,%d,%d,%u\n", al != 0, ar,
               out.trigger.test_type, XSyncValueLow32(out.trigger.wait_value));
        XSyncAlarmAttributes chg;
        memset(&chg, 0, sizeof chg);
        XSyncIntToValue(&chg.trigger.wait_value, 15);
        int chg_ok = XSyncChangeAlarm(d, al, XSyncCAValue, &chg);
        int chg_q = XSyncQueryAlarm(d, al, &out);
        printf("ext.sync.alarmchange=%d,%d,%u\n", chg_ok, chg_q,
               XSyncValueLow32(out.trigger.wait_value));
        printf("ext.sync.alarmd=%d\n", XSyncDestroyAlarm(d, al));
        int spr = -1;
        int spg = XSyncGetPriority(d, None, &spr);
        int sps = XSyncSetPriority(d, None, 5);
        printf("ext.sync.prio=%d,%d,%d\n", spg, spr, sps);
        int nsys = -1;
        XSyncSystemCounter *sysc = XSyncListSystemCounters(d, &nsys);
        int has_idle = 0, has_server = 0, has_dev = 0, resok = 1;
        if (sysc) {
            for (int i = 0; i < nsys; i++) {
                if (sysc[i].name && strcmp(sysc[i].name, "IDLETIME") == 0)
                    has_idle = 1;
                if (sysc[i].name && strcmp(sysc[i].name, "SERVERTIME") == 0)
                    has_server = 1;
                if (sysc[i].name &&
                    strncmp(sysc[i].name, "DEVICEIDLETIME", 14) == 0)
                    has_dev++;
                if (XSyncValueLow32(sysc[i].resolution) != 4 ||
                    XSyncValueHigh32(sysc[i].resolution) != 0)
                    resok = 0;
            }
            XSyncFreeSystemCounterList(sysc);
        }
        printf("ext.sync.sys=%d,%d,%d,%d,%d,%d\n", sysc != NULL, nsys,
               has_idle, has_server, has_dev, resok);
        XSyncValue av;
        XSyncIntToValue(&av, 0);
        XSyncCounter ac = XSyncCreateCounter(d, av);
        XSyncWaitCondition wc;
        memset(&wc, 0, sizeof wc);
        wc.trigger.counter = ac;
        wc.trigger.value_type = XSyncAbsolute;
        wc.trigger.test_type = XSyncPositiveComparison;
        wc.trigger.wait_value = av;
        wc.event_threshold = av;
        int aw = XSyncAwait(d, &wc, 1);
        printf("ext.sync.await=%d,%d\n", aw, XSyncDestroyCounter(d, ac));
        XSyncFence sf = XSyncCreateFence(d, DefaultRootWindow(d), False);
        Bool sft = True;
        int sfq1 = XSyncQueryFence(d, sf, &sft);
        int sftr = XSyncTriggerFence(d, sf);
        int sfq2 = XSyncQueryFence(d, sf, &sft);
        int sfaw = XSyncAwaitFence(d, &sf, 1);
        int sfrs = XSyncResetFence(d, sf);
        int sfq3 = XSyncQueryFence(d, sf, &sft);
        int sfds = XSyncDestroyFence(d, sf);
        printf("ext.sync.fence=%d,%d,%d,%d,%d,%d,%d,%d,%d,%d\n",
               sf != None, sfq1, sftr, sfq2, sft, sfaw, sfrs, sfq3, sft,
               sfds);

        XShmSegmentInfo shi;
        memset(&shi, 0, sizeof shi);
        XImage *shi_img = XShmCreateImage(d, DefaultVisual(d, DefaultScreen(d)),
                                          24, ZPixmap, NULL, &shi, 16, 16);
        printf("ext.shm.create=%d", shi_img != NULL);
        if (shi_img) {
            printf(",%u,%u,%d,%d", shi_img->width, shi_img->height,
                   shi_img->depth, shi_img->bytes_per_line);
            XDestroyImage(shi_img);
        }
        putchar('\n');
        int shmid = shmget(IPC_PRIVATE, 8u * 4u * 4u, IPC_CREAT | 0600);
        void *shmaddr = shmid >= 0 ? shmat(shmid, NULL, 0) : NULL;
        int shmput = 0;
        unsigned long shmpix = 0;
        if (shmaddr && shmaddr != (void *)-1) {
            memset(shmaddr, 0, 8u * 4u * 4u);
            XShmSegmentInfo psi;
            memset(&psi, 0, sizeof psi);
            psi.shmid = shmid;
            psi.shmaddr = shmaddr;
            psi.readOnly = False;
            XImage *pi = XShmCreateImage(d,
                DefaultVisual(d, DefaultScreen(d)), 24, ZPixmap,
                (char *)shmaddr, &psi, 8, 4);
            int att = XShmAttach(d, &psi);
            XSync(d, False);
            if (pi && att) {
                for (int yy = 0; yy < 4; yy++)
                    for (int xx = 0; xx < 8; xx++)
                        XPutPixel(pi, xx, yy, 0x123456UL);
                Pixmap spm = XCreatePixmap(d, DefaultRootWindow(d), 8, 4, 24);
                GC sgc = XCreateGC(d, spm, 0, NULL);
                XSetForeground(d, sgc, 0);
                XFillRectangle(d, spm, sgc, 0, 0, 8, 4);
                shmput = XShmPutImage(d, spm, sgc, pi, 0, 0, 0, 0,
                                      8, 4, False);
                XSync(d, False);
                XImage *got = XGetImage(d, spm, 0, 0, 8, 4,
                                        AllPlanes, ZPixmap);
                if (got) {
                    shmpix = XGetPixel(got, 1, 1) & 0xffffffUL;
                    XDestroyImage(got);
                }
                int shmget = XShmGetImage(d, spm, pi, 0, 0, AllPlanes);
                unsigned long shmgetpix = shmget
                    ? (XGetPixel(pi, 2, 2) & 0xffffffUL) : 0;
                printf("ext.shm.get=%d,%d,%06lx\n", shmget,
                       shmgetpix == 0x123456UL, shmgetpix);
                XFreeGC(d, sgc);
                XFreePixmap(d, spm);
            }
            if (pi) XDestroyImage(pi);
            XShmDetach(d, &psi);
            XSync(d, False);
            shmdt(shmaddr);
        }
        if (shmid >= 0) shmctl(shmid, IPC_RMID, NULL);
        printf("ext.shm.put=%d,%d,%06lx\n", shmid >= 0, shmput, shmpix);
    }
    {
        const char *badpath = "/tmp/mw_diff_xbm_invalid.xbm";
        FILE *bf = fopen(badpath, "w");
        if (bf) {
            fputs("#define bad_width 8\n#define bad_height 2\n"
                  "static unsigned char bad_bits[] = { 0xaa, 0x55 };\n",
                  bf);
            fclose(bf);
        }
        unsigned int bw = 77, bh = 88;
        int bx = 55, by = 66;
        unsigned char *bd = (unsigned char *)(uintptr_t)0x1234;
        int br = XReadBitmapFileData(badpath, &bw, &bh, &bd, &bx, &by);
        printf("xbm.oneline=%d,%u,%u,%d,%d,%d\n", br, bw, bh, bx, by,
               bd != (unsigned char *)(uintptr_t)0x1234);
        bf = fopen(badpath, "w");
        if (bf) {
            fputs("#define bad_width 8\n#define bad_height 2\n"
                  "static unsigned char bad_bits[] = {\n 0xaa};\n", bf);
            fclose(bf);
        }
        bw = 77; bh = 88; bx = 55; by = 66; bd = NULL;
        br = XReadBitmapFileData(badpath, &bw, &bh, &bd, &bx, &by);
        printf("xbm.short=%d,%u,%u,%d,%d,%d\n", br, bw, bh, bx, by,
               bd != NULL);
        free(bd);
        unlink(badpath);
    }
    {
        int (*prevsync)(Display *) = XSynchronize(d, True);
        XSync(d, False);
        int (*prev_after)(Display *) = XSetAfterFunction(d, NULL);
        XSync(d, False);
        int (*prev_after2)(Display *) = XSynchronize(d, False);
        (void)prev_after2;
        XLockDisplay(d);
        XUnlockDisplay(d);
        printf("sync.api=%d,%d,%d\n", prevsync == NULL,
               prev_after != NULL, prev_after2 != NULL);
    }
    {
        int (*io_old)(Display *) = XSetIOErrorHandler(probe_io_error_handler);
        int (*io_restored)(Display *) = XSetIOErrorHandler(io_old);
        XSetIOErrorExitHandler(d, NULL, NULL);
        printf("error.iohandler=%d,%d\n", io_old != NULL,
               io_restored == probe_io_error_handler);
    }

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
