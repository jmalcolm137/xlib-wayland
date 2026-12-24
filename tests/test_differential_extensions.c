/* test_differential_extensions.c — display-backed behavioural comparison target
 * for X11 extension libraries (XRender, XFixes, XShape, XShm, XRandR, Xinerama,
 * XComposite, XDamage, Xft, XKB).
 *
 * Compiled once against the system Xorg libraries (run against a real X server)
 * and once against this tree's libraries (run against the headless compositor).
 * Both runs must emit byte-identical output. */
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/XKBlib.h>
#include <X11/extensions/Xrender.h>
#include <X11/extensions/Xfixes.h>
#include <X11/extensions/shape.h>
#include <X11/extensions/XShm.h>
#include <X11/extensions/Xrandr.h>
#include <X11/extensions/Xinerama.h>
#include <X11/extensions/Xcomposite.h>
#include <X11/extensions/Xdamage.h>
#include <X11/Xft/Xft.h>
#include <sys/ipc.h>
#include <sys/shm.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static unsigned long pix(XImage *img, int x, int y)
{
    return XGetPixel(img, x, y) & 0x00FFFFFFUL;
}

static void check_xrender(Display *d, Window root, int s)
{
    int ev = 0, err = 0, maj = 0, min = 0;
    Bool ok = XRenderQueryExtension(d, &ev, &err);
    Bool vok = XRenderQueryVersion(d, &maj, &min);
    printf("xrender.ext=%d,ver=%d,%d.%d\n", ok, vok, maj, min);

    XRenderPictFormat *argb = XRenderFindStandardFormat(d, PictStandardARGB32);
    XRenderPictFormat *rgb24 = XRenderFindStandardFormat(d, PictStandardRGB24);
    XRenderPictFormat *a8 = XRenderFindStandardFormat(d, PictStandardA8);
    XRenderPictFormat *a4 = XRenderFindStandardFormat(d, PictStandardA4);
    XRenderPictFormat *a1 = XRenderFindStandardFormat(d, PictStandardA1);
    XRenderPictFormat *visf = XRenderFindVisualFormat(d, DefaultVisual(d, s));
    printf("xrender.fmts=%d,%d,%d,%d,%d,%d\n",
           argb != NULL, rgb24 != NULL, a8 != NULL,
           a4 != NULL, a1 != NULL, visf != NULL);
    if (!argb || !a8) return;

    Pixmap p1 = XCreatePixmap(d, root, 16, 16, 32);
    Pixmap p2 = XCreatePixmap(d, root, 16, 16, 32);
    Picture pic1 = XRenderCreatePicture(d, p1, argb, 0, NULL);
    Picture pic2 = XRenderCreatePicture(d, p2, argb, 0, NULL);
    XRenderColor red = { 0xFFFF, 0x0000, 0x0000, 0xFFFF };
    XRenderColor half_blue = { 0x0000, 0x0000, 0x8000, 0x8000 };
    XRenderColor black = { 0, 0, 0, 0xFFFF };
    XRenderColor zero = { 0, 0, 0, 0 };

    /* PictOpSrc + PictOpOver */
    XRenderFillRectangle(d, PictOpSrc, pic1, &red, 0, 0, 16, 16);
    XRenderFillRectangle(d, PictOpSrc, pic2, &half_blue, 0, 0, 16, 16);
    XRenderComposite(d, PictOpOver, pic2, None, pic1, 0, 0, 0, 0, 0, 0, 16, 16);
    XSync(d, False);
    XImage *im = XGetImage(d, p1, 0, 0, 16, 16, AllPlanes, ZPixmap);
    if (im) {
        unsigned long px = XGetPixel(im, 4, 4);
        unsigned int a = (px >> 24) & 0xFF, r = (px >> 16) & 0xFF,
                     g = (px >> 8) & 0xFF, b = px & 0xFF;
        printf("xrender.over=a:%u,r_mid:%d,g:%u,b_mid:%d\n",
               a, r >= 126 && r <= 129, g, b >= 126 && b <= 129);
        XDestroyImage(im);
    }

    /* Clip rectangles + PictOpClear */
    XRectangle rclip = { 4, 4, 8, 8 };
    XRenderSetPictureClipRectangles(d, pic1, 0, 0, &rclip, 1);
    XRenderFillRectangle(d, PictOpClear, pic1, &zero, 0, 0, 16, 16);
    XRenderSetPictureClipRectangles(d, pic1, 0, 0, NULL, 0);
    XRenderPictureAttributes pa;
    memset(&pa, 0, sizeof pa);
    pa.clip_mask = None;
    XRenderChangePicture(d, pic1, CPClipMask, &pa);
    XSync(d, False);
    im = XGetImage(d, p1, 0, 0, 16, 16, AllPlanes, ZPixmap);
    if (im) {
        printf("xrender.clip_clear=out_nz:%d,in_z:%d\n",
               (XGetPixel(im, 0, 0) & 0xFFFFFFFFUL) != 0,
               (XGetPixel(im, 6, 6) & 0xFFFFFFFFUL) == 0);
        XDestroyImage(im);
    }

    /* Solid fill */
    Picture solid = XRenderCreateSolidFill(d, &red);
    XRenderComposite(d, PictOpSrc, solid, None, pic1, 0, 0, 0, 0, 0, 0, 16, 16);
    XSync(d, False);
    im = XGetImage(d, p1, 0, 0, 8, 8, AllPlanes, ZPixmap);
    if (im) {
        printf("xrender.solid=0x%08lx\n", XGetPixel(im, 2, 2) & 0xFFFFFFFFUL);
        XDestroyImage(im);
    }
    XRenderFreePicture(d, solid);

    /* RepeatNormal + PictOpAdd */
    Pixmap sp = XCreatePixmap(d, root, 2, 2, 32);
    memset(&pa, 0, sizeof pa);
    pa.repeat = RepeatNormal;
    Picture spic = XRenderCreatePicture(d, sp, argb, CPRepeat, &pa);
    XRenderColor c1 = { 0x4000, 0x0000, 0x0000, 0x8000 };
    XRenderColor c2 = { 0x4000, 0x2000, 0x0000, 0x8000 };
    XRenderFillRectangle(d, PictOpSrc, spic, &c1, 0, 0, 2, 2);
    XRenderFillRectangle(d, PictOpSrc, pic1, &c2, 0, 0, 16, 16);
    XRenderComposite(d, PictOpAdd, spic, None, pic1, 0, 0, 0, 0, 0, 0, 16, 16);
    XSync(d, False);
    im = XGetImage(d, p1, 0, 0, 16, 16, AllPlanes, ZPixmap);
    if (im) {
        unsigned long px = XGetPixel(im, 10, 10);
        unsigned int a = (px >> 24) & 0xFF, r = (px >> 16) & 0xFF, g = (px >> 8) & 0xFF;
        printf("xrender.add_rep=a:%d,r:%d,g:%d\n",
               a >= 254, r >= 126 && r <= 130, g >= 31 && g <= 33);
        XDestroyImage(im);
    }
    XRenderFreePicture(d, spic);
    XFreePixmap(d, sp);

    /* LinearGradient */
    XLinearGradient lg;
    lg.p1.x = XDoubleToFixed(0.0); lg.p1.y = XDoubleToFixed(0.0);
    lg.p2.x = XDoubleToFixed(16.0); lg.p2.y = XDoubleToFixed(0.0);
    XFixed stops[2] = { XDoubleToFixed(0.0), XDoubleToFixed(1.0) };
    XRenderColor gcols[2] = {
        { 0xFFFF, 0x0000, 0x0000, 0xFFFF },
        { 0x0000, 0x0000, 0xFFFF, 0xFFFF }
    };
    Picture gpic = XRenderCreateLinearGradient(d, &lg, stops, gcols, 2);
    XRenderComposite(d, PictOpSrc, gpic, None, pic1, 0, 0, 0, 0, 0, 0, 16, 16);
    XSync(d, False);
    im = XGetImage(d, p1, 0, 0, 16, 16, AllPlanes, ZPixmap);
    if (im) {
        unsigned long p0 = XGetPixel(im, 0, 8), p15 = XGetPixel(im, 15, 8);
        printf("xrender.lingrad=l:%d,r:%d\n",
               ((p0 >> 16) & 0xFF) > 200 && (p0 & 0xFF) < 50,
               ((p15 >> 16) & 0xFF) < 50 && (p15 & 0xFF) > 200);
        XDestroyImage(im);
    }
    XRenderFreePicture(d, gpic);

    /* GlyphSet + CompositeString8 */
    GlyphSet gs = XRenderCreateGlyphSet(d, a8);
    Glyph gid = 65;
    XGlyphInfo gi = { 4, 4, 0, 0, 4, 0 };
    unsigned char gbits[16];
    memset(gbits, 0xFF, sizeof gbits);
    XRenderAddGlyphs(d, gs, &gid, &gi, 1, (char *)gbits, 16);
    XRenderColor green = { 0, 0xFFFF, 0, 0xFFFF };
    XRenderFillRectangle(d, PictOpSrc, pic1, &black, 0, 0, 16, 16);
    Picture src_g = XRenderCreateSolidFill(d, &green);
    char txt[1] = { 65 };
    XRenderCompositeString8(d, PictOpOver, src_g, pic1, NULL, gs, 0, 0, 4, 4, txt, 1);
    XSync(d, False);
    im = XGetImage(d, p1, 0, 0, 16, 16, AllPlanes, ZPixmap);
    if (im) {
        printf("xrender.glyph=in:0x%06lx,out:0x%06lx\n", pix(im, 5, 5), pix(im, 0, 0));
        XDestroyImage(im);
    }
    XRenderFreePicture(d, src_g);
    XRenderFreeGlyphSet(d, gs);

    /* Trapezoids */
    XRenderFillRectangle(d, PictOpSrc, pic1, &black, 0, 0, 16, 16);
    Picture src_r = XRenderCreateSolidFill(d, &red);
    XTrapezoid trap;
    trap.top = XDoubleToFixed(2.0);
    trap.bottom = XDoubleToFixed(10.0);
    trap.left.p1.x = XDoubleToFixed(2.0); trap.left.p1.y = XDoubleToFixed(2.0);
    trap.left.p2.x = XDoubleToFixed(2.0); trap.left.p2.y = XDoubleToFixed(10.0);
    trap.right.p1.x = XDoubleToFixed(10.0); trap.right.p1.y = XDoubleToFixed(2.0);
    trap.right.p2.x = XDoubleToFixed(10.0); trap.right.p2.y = XDoubleToFixed(10.0);
    XRenderCompositeTrapezoids(d, PictOpOver, src_r, pic1, a8, 0, 0, &trap, 1);
    XSync(d, False);
    im = XGetImage(d, p1, 0, 0, 16, 16, AllPlanes, ZPixmap);
    if (im) {
        printf("xrender.trap=in:0x%06lx,out:0x%06lx\n", pix(im, 6, 6), pix(im, 0, 0));
        XDestroyImage(im);
    }
    XRenderFreePicture(d, src_r);

    XRenderFreePicture(d, pic2);
    XRenderFreePicture(d, pic1);
    XFreePixmap(d, p2);
    XFreePixmap(d, p1);
}

static void check_xfixes(Display *d)
{
    int ev = 0, err = 0, maj = 0, min = 0;
    Bool ok = XFixesQueryExtension(d, &ev, &err);
    Bool vok = XFixesQueryVersion(d, &maj, &min);
    printf("xfixes.ext=%d,ver=%d\n", ok, vok && maj >= 4);

    XRectangle r1[2] = { { 0, 0, 10, 10 }, { 20, 0, 10, 10 } };
    XRectangle r2[1] = { { 5, 0, 20, 10 } };
    XserverRegion sr1 = XFixesCreateRegion(d, r1, 2);
    XserverRegion sr2 = XFixesCreateRegion(d, r2, 1);
    XserverRegion out = XFixesCreateRegion(d, NULL, 0);
    int n = 0; XRectangle b = {0};

    XFixesUnionRegion(d, out, sr1, sr2);
    XRectangle *rs = XFixesFetchRegionAndBounds(d, out, &n, &b);
    printf("xfixes.union=n:%d,b:%d,%d,%u,%u\n", n, b.x, b.y, b.width, b.height);
    if (rs) XFree(rs);

    XFixesIntersectRegion(d, out, sr1, sr2);
    rs = XFixesFetchRegionAndBounds(d, out, &n, &b);
    printf("xfixes.isect=n:%d,b:%d,%d,%u,%u\n", n, b.x, b.y, b.width, b.height);
    if (rs) XFree(rs);

    XFixesTranslateRegion(d, out, 3, 4);
    rs = XFixesFetchRegionAndBounds(d, out, &n, &b);
    printf("xfixes.trans=n:%d,b:%d,%d,%u,%u\n", n, b.x, b.y, b.width, b.height);
    if (rs) XFree(rs);

    XRectangle box1 = { 0, 0, 20, 20 }, box2 = { 10, 0, 10, 20 }, invb = { 0, 0, 30, 30 };
    XFixesSetRegion(d, sr1, &box1, 1);
    XFixesSetRegion(d, sr2, &box2, 1);
    XFixesSubtractRegion(d, out, sr1, sr2);
    rs = XFixesFetchRegionAndBounds(d, out, &n, &b);
    printf("xfixes.sub=n:%d,b:%d,%d,%u,%u\n", n, b.x, b.y, b.width, b.height);
    if (rs) XFree(rs);

    XFixesCopyRegion(d, sr2, out);
    XFixesInvertRegion(d, out, &invb, sr1);
    rs = XFixesFetchRegionAndBounds(d, out, &n, &b);
    printf("xfixes.inv=n:%d,b:%d,%d,%u,%u\n", n, b.x, b.y, b.width, b.height);
    if (rs) XFree(rs);

    XFixesDestroyRegion(d, out);
    XFixesDestroyRegion(d, sr2);
    XFixesDestroyRegion(d, sr1);
}

static void check_xshape_and_xshm(Display *d, Window root, int s)
{
    int ev = 0, err = 0, maj = 0, min = 0;
    Bool sok = XShapeQueryExtension(d, &ev, &err);
    Bool svok = XShapeQueryVersion(d, &maj, &min);
    printf("xshape.ext=%d,ver=%d,%d.%d\n", sok, svok, maj, min);

    Window sw = XCreateSimpleWindow(d, root, 0, 0, 50, 50, 0, 0, 0);
    XRectangle sr1 = { 0, 0, 20, 20 }, sr2 = { 10, 0, 20, 20 };
    XShapeCombineRectangles(d, sw, ShapeBounding, 0, 0, &sr1, 1, ShapeSet, Unsorted);
    XShapeCombineRectangles(d, sw, ShapeBounding, 0, 0, &sr2, 1, ShapeUnion, Unsorted);
    int bs = 0, cs = 0, bx = 0, by = 0, cx = 0, cy = 0;
    unsigned int bw = 0, bh = 0, cw = 0, ch = 0;
    XShapeQueryExtents(d, sw, &bs, &bx, &by, &bw, &bh, &cs, &cx, &cy, &cw, &ch);
    printf("xshape.union=%d,%d,%d,%u,%u\n", bs, bx, by, bw, bh);

    XShapeCombineRectangles(d, sw, ShapeBounding, 0, 0, &sr2, 1, ShapeSubtract, Unsorted);
    XShapeOffsetShape(d, sw, ShapeBounding, 5, 6);
    XShapeQueryExtents(d, sw, &bs, &bx, &by, &bw, &bh, &cs, &cx, &cy, &cw, &ch);
    printf("xshape.sub_off=%d,%d,%d,%u,%u\n", bs, bx, by, bw, bh);

    int ord = 0, sn = 0;
    XRectangle *srects = XShapeGetRectangles(d, sw, ShapeBounding, &sn, &ord);
    printf("xshape.rects=n:%d", sn);
    if (srects && sn > 0)
        printf(",%d,%d,%u,%u", srects[0].x, srects[0].y, srects[0].width, srects[0].height);
    putchar('\n');
    if (srects) XFree(srects);

    XShapeCombineMask(d, sw, ShapeBounding, 0, 0, None, ShapeSet);
    XShapeQueryExtents(d, sw, &bs, &bx, &by, &bw, &bh, &cs, &cx, &cy, &cw, &ch);
    printf("xshape.reset=%d\n", bs);
    XDestroyWindow(d, sw);

    /* XShm */
    Bool shmok = XShmQueryExtension(d);
    int shmmaj = 0, shmmin = 0; Bool shmpix = False;
    Bool shmv = XShmQueryVersion(d, &shmmaj, &shmmin, &shmpix);
    printf("xshm.ext=%d,ver=%d,%d.%d\n", shmok, shmv, shmmaj, shmmin);
    if (shmok) {
        int depth = DefaultDepth(d, s);
        XShmSegmentInfo info;
        memset(&info, 0, sizeof info);
        XImage *si = XShmCreateImage(d, DefaultVisual(d, s), depth, ZPixmap,
                                     NULL, &info, 16, 16);
        if (si) {
            info.shmid = shmget(IPC_PRIVATE, (size_t)si->bytes_per_line * (size_t)si->height,
                                IPC_CREAT | 0600);
            info.shmaddr = si->data = shmat(info.shmid, NULL, 0);
            info.readOnly = False;
            Status att = XShmAttach(d, &info);
            XPutPixel(si, 3, 4, 0x00123456);
            Pixmap spm = XCreatePixmap(d, root, 16, 16, depth);
            GC sgc = XCreateGC(d, spm, 0, NULL);
            XShmPutImage(d, spm, sgc, si, 0, 0, 0, 0, 16, 16, False);
            XSync(d, False);
            XImage *rd = XGetImage(d, spm, 0, 0, 16, 16, AllPlanes, ZPixmap);
            printf("xshm.roundtrip=att:%d,px:0x%06lx\n", att, rd ? pix(rd, 3, 4) : 0UL);
            if (rd) XDestroyImage(rd);
            XFreeGC(d, sgc);
            XFreePixmap(d, spm);
            XShmDetach(d, &info);
            XSync(d, False);
            shmdt(info.shmaddr);
            shmctl(info.shmid, IPC_RMID, NULL);
            XDestroyImage(si);
        }
    }
}

static void check_misc_extensions(Display *d, Window root, int s)
{
    int ev = 0, err = 0, maj = 0, min = 0;

    /* XRandR */
    Bool rrok = XRRQueryExtension(d, &ev, &err);
    Bool rrv = XRRQueryVersion(d, &maj, &min);
    XRRScreenResources *sr = XRRGetScreenResourcesCurrent(d, root);
    printf("xrandr=%d,%d,%d,%d\n", rrok, rrv && maj == 1,
           sr != NULL && sr->ncrtc > 0, sr != NULL && sr->noutput > 0);
    if (sr) XRRFreeScreenResources(sr);

    /* Xinerama */
    printf("xinerama=%d,%d\n", XineramaQueryExtension(d, &ev, &err), XineramaIsActive(d));

    /* XComposite */
    printf("xcomposite=%d,%d\n",
           XCompositeQueryExtension(d, &ev, &err),
           XCompositeQueryVersion(d, &maj, &min) != 0);

    /* XDamage on Pixmap */
    int dev = 0, derr = 0;
    Bool dok = XDamageQueryExtension(d, &dev, &derr);
    Bool dv = XDamageQueryVersion(d, &maj, &min) != 0;
    int got_dmg = 0;
    if (dok) {
        Pixmap dpm = XCreatePixmap(d, root, 16, 16, DefaultDepth(d, s));
        GC dgc = XCreateGC(d, dpm, 0, NULL);
        Damage dmg = XDamageCreate(d, dpm, XDamageReportNonEmpty);
        XSync(d, True);
        XFillRectangle(d, dpm, dgc, 0, 0, 8, 8);
        XSync(d, False);
        XEvent xev;
        got_dmg = XCheckTypedEvent(d, dev + XDamageNotify, &xev);
        XDamageSubtract(d, dmg, None, None);
        XDamageDestroy(d, dmg);
        XFreeGC(d, dgc);
        XFreePixmap(d, dpm);
    }
    printf("xdamage=%d,%d,%d\n", dok, dv, got_dmg);

    /* Xft */
    Visual *vis = DefaultVisual(d, s);
    Colormap cm = DefaultColormap(d, s);
    Pixmap xpm = XCreatePixmap(d, root, 16, 16, DefaultDepth(d, s));
    XftColor xfc;
    XRenderColor rc = { 0xFFFF, 0x8000, 0x0000, 0xFFFF };
    Bool xfc_ok = XftColorAllocValue(d, vis, cm, &rc, &xfc);
    XftDraw *xdraw = XftDrawCreate(d, xpm, vis, cm);
    int xft_ok = 0;
    if (xdraw && xfc_ok) {
        XftDrawRect(xdraw, &xfc, 0, 0, 8, 8);
        XSync(d, False);
        XImage *im = XGetImage(d, xpm, 0, 0, 8, 8, AllPlanes, ZPixmap);
        if (im) {
            unsigned long px = pix(im, 4, 4);
            xft_ok = (((px >> 16) & 0xFF) == 0xFF) &&
                     (((px >> 8) & 0xFF) >= 0x7F && ((px >> 8) & 0xFF) <= 0x81) &&
                     ((px & 0xFF) == 0);
            XDestroyImage(im);
        }
    }
    if (xdraw) XftDrawDestroy(xdraw);
    if (xfc_ok) XftColorFree(d, vis, cm, &xfc);
    XFreePixmap(d, xpm);
    printf("xft.rect=%d\n", xft_ok);

    /* XKB */
    int kbw = XkbMajorVersion, kbn = XkbMinorVersion, kop = 0, kev = 0, kerr = 0;
    printf("xkb.ext=%d\n", XkbQueryExtension(d, &kop, &kev, &kerr, &kbw, &kbn));
}

int main(void)
{
    Display *d = XOpenDisplay(NULL);
    if (!d) return 77;
    int s = DefaultScreen(d);
    Window root = RootWindow(d, s);
    check_xrender(d, root, s);
    check_xfixes(d);
    check_xshape_and_xshm(d, root, s);
    check_misc_extensions(d, root, s);
    XCloseDisplay(d);
    return 0;
}
