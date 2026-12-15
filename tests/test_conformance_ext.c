/* test_conformance_ext.c — X11 behavioral conformance tests for Xft, XRender,
 * XComposite, XFixes, and Xext (Shape/Sync/SHM). */
#include "mw_safe.h"
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/Xft/Xft.h>
#include <X11/extensions/Xrender.h>
#include <X11/extensions/Xcomposite.h>
#include <X11/extensions/Xfixes.h>
#include <X11/extensions/shape.h>
#include <X11/extensions/sync.h>
#include <X11/extensions/XShm.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "harness.h"

/* --------------------------------------------------------------------- Xft */

static void check_xft(Display *d, Window w)
{__unsafe { 
    int s = XDefaultScreen(d);
    CHECK(XftGetVersion() >= 20000);
    CHECK(XftInit(NULL));
    CHECK(XftInitFtLibrary());
    CHECK(XftDefaultHasRender(d));

    FcPattern *__single parsed = ((FcPattern *__single)(XftNameParse("monospace-12:bold")));
    CHECK(parsed != NULL);
    if (parsed) {
        char buf[256];
        CHECK(XftNameUnparse(parsed, buf, sizeof buf));
        CHECK(buf[0] != '\0');
        FcPatternDestroy(parsed);
    }

    FcPattern *__single xlfd = ((FcPattern *__single)(XftXlfdParse("-misc-fixed-medium-r-normal--14-130-75-75-c-70-iso8859-1",
                                   False, False)));
    CHECK(xlfd != NULL);
    if (xlfd) FcPatternDestroy(xlfd);

    XftFont *__single font = ((XftFont *__single)(XftFontOpenName(d, s, "monospace-14")));
    CHECK(font != NULL);
    if (!font) return;

    XftFont *__single copy = ((XftFont *__single)(XftFontCopy(d, font)));
    CHECK(copy == font);

    FT_Face face = XftLockFace(font);
    CHECK(face != NULL);
    XftUnlockFace(font);

    CHECK(XftCharExists(d, font, 'A'));
    FT_UInt gA = XftCharIndex(d, font, 'A');
    CHECK(gA != 0);

    XGlyphInfo ext8, ext16, ext32, extu8, extu16, extg;
    const FcChar8 s8[] = "Hello";
    const FcChar16 s16[] = { 'H', 'e', 'l', 'l', 'o' };
    const FcChar32 s32[] = { 'H', 'e', 'l', 'l', 'o' };
    const FcChar8 u16le[] = { 'H', 0, 'i', 0 };
    XftTextExtents8(d, font, s8, 5, &ext8);
    XftTextExtents16(d, font, s16, 5, &ext16);
    XftTextExtents32(d, font, s32, 5, &ext32);
    XftTextExtentsUtf8(d, font, s8, 5, &extu8);
    XftTextExtentsUtf16(d, font, u16le, FcEndianLittle, 4, &extu16);
    XftGlyphExtents(d, font, &gA, 1, &extg);
    CHECK(ext8.xOff > 0 && ext16.xOff == ext8.xOff && ext32.xOff == ext8.xOff &&
          extu8.xOff == ext8.xOff && extu16.xOff > 0 && extg.xOff > 0);

    Pixmap pm = XCreatePixmap(d, w, 128, 128, 24);
    XftDraw *__single draw = ((XftDraw *__single)(XftDrawCreate(d, pm, XDefaultVisual(d, s), XDefaultColormap(d, s))));
    CHECK(draw != NULL);

    XftColor fg, bg;
    XRenderColor rc_fg = { 0xffff, 0x0000, 0x0000, 0xffff };
    CHECK(XftColorAllocValue(d, XDefaultVisual(d, s), XDefaultColormap(d, s), &rc_fg, &fg));
    CHECK(XftColorAllocName(d, XDefaultVisual(d, s), XDefaultColormap(d, s), "white", &bg));

    XftDrawRect(draw, &bg, 0, 0, 128, 128);
    XRectangle clipr = { 0, 0, 120, 120 };
    CHECK(XftDrawSetClipRectangles(draw, 0, 0, &clipr, 1));
    XftDrawSetSubwindowMode(draw, IncludeInferiors);

    XftDrawString8(draw, &fg, font, 4, 20, s8, 5);
    XftDrawString16(draw, &fg, font, 4, 36, s16, 5);
    XftDrawString32(draw, &fg, font, 4, 52, s32, 5);
    XftDrawStringUtf8(draw, &fg, font, 4, 68, s8, 5);
    XftDrawStringUtf16(draw, &fg, font, 4, 84, u16le, FcEndianLittle, 4);

    XftDrawGlyphs(draw, &fg, font, 4, 100, &gA, 1);
    XftGlyphSpec gspec = { gA, 20, 100 };
    XftDrawGlyphSpec(draw, &fg, font, &gspec, 1);
    XftGlyphFontSpec gfspec = { font, gA, 36, 100 };
    XftDrawGlyphFontSpec(draw, &fg, &gfspec, 1);

    /* Render-level text entry points */
    Picture dst_pic = XftDrawPicture(draw);
    Picture src_pic = XftDrawSrcPicture(draw, &fg);
    CHECK(dst_pic != None && src_pic != None);
    const FcChar8 s16be[] = { 0, 'A', 0, 'B' };
    const FcChar8 s16le[] = { 'A', 0, 'B', 0 };
    const FcChar8 s32be[] = { 0, 0, 0, 'A' };
    const FcChar8 s32le[] = { 'A', 0, 0, 0 };
    XftTextRender8(d, PictOpOver, src_pic, font, dst_pic, 0, 0, 60, 20, s8, 2);
    XftTextRender16(d, PictOpOver, src_pic, font, dst_pic, 0, 0, 60, 36, s16, 2);
    XftTextRender16BE(d, PictOpOver, src_pic, font, dst_pic, 0, 0, 60, 52, s16be, 2);
    XftTextRender16LE(d, PictOpOver, src_pic, font, dst_pic, 0, 0, 60, 68, s16le, 2);
    XftTextRender32(d, PictOpOver, src_pic, font, dst_pic, 0, 0, 60, 84, s32, 1);
    XftTextRender32BE(d, PictOpOver, src_pic, font, dst_pic, 0, 0, 60, 100, s32be, 1);
    XftTextRender32LE(d, PictOpOver, src_pic, font, dst_pic, 0, 0, 80, 100, s32le, 1);
    XftTextRenderUtf8(d, PictOpOver, src_pic, font, dst_pic, 0, 0, 80, 20, s8, 2);
    XftTextRenderUtf16(d, PictOpOver, src_pic, font, dst_pic, 0, 0, 80, 36, u16le, FcEndianLittle, 4);

    Region creg = XCreateRegion();
    XUnionRectWithRegion(&clipr, creg, creg);
    CHECK(XftDrawSetClip(draw, creg));
    CHECK(XftDrawSetClip(draw, NULL));
    XDestroyRegion(creg);

    XftColorFree(d, XDefaultVisual(d, s), XDefaultColormap(d, s), &fg);
    XftColorFree(d, XDefaultVisual(d, s), XDefaultColormap(d, s), &bg);
    XftDrawDestroy(draw);
    XFreePixmap(d, pm);
    XftFontClose(d, copy);
    XftFontClose(d, font);
 }}

/* ----------------------------------------------------------------- XRender */

static void check_xrender(Display *d, Window w)
{__unsafe { 
    XRenderColor rc;
    CHECK(XRenderParseColor(d, "rgb:ff/80/00", &rc) != 0);
    CHECK((rc.red >> 8) == 0xff && (rc.green >> 8) == 0x80 && (rc.blue >> 8) == 0x00);

    XRenderPictFormat *__single fmt24 = ((XRenderPictFormat *__single)(XRenderFindStandardFormat(d, PictStandardRGB24)));
    XRenderPictFormat *__single fmtA8 = ((XRenderPictFormat *__single)(XRenderFindStandardFormat(d, PictStandardA8)));
    CHECK(fmt24 != NULL && fmtA8 != NULL);
    if (!fmt24 || !fmtA8) return;

    Pixmap pm = XCreatePixmap(d, w, 64, 64, 24);
    Picture dst = XRenderCreatePicture(d, pm, fmt24, 0, NULL);
    CHECK(dst != None);

    /* Fill rectangles */
    XRenderColor black = { 0, 0, 0, 0xffff };
    XRenderColor green = { 0, 0xffff, 0, 0xffff };
    XRectangle rfill[2] = { { 0, 0, 64, 64 }, { 2, 2, 10, 10 } };
    XRenderFillRectangle(d, PictOpSrc, dst, &black, 0, 0, 64, 64);
    XRenderFillRectangles(d, PictOpSrc, dst, &green, ((XRectangle *)mw_forge(&((XRectangle *__unsafe_indexable)(rfill))[1])), 1);

    /* Linear, Radial, and Conical gradients */
    XFixed stops[2] = { XDoubleToFixed(0.0), XDoubleToFixed(1.0) };
    XRenderColor cols[2] = {
        { 0xffff, 0, 0, 0xffff },
        { 0, 0, 0xffff, 0xffff }
    };
    XLinearGradient lg = { { XDoubleToFixed(0), XDoubleToFixed(0) },
                           { XDoubleToFixed(32), XDoubleToFixed(0) } };
    Picture p_lin = XRenderCreateLinearGradient(d, &lg, stops, cols, 2);
    CHECK(p_lin != None);
    XRenderComposite(d, PictOpSrc, p_lin, None, dst, 0, 0, 0, 0, 0, 16, 32, 16);

    XRadialGradient rg = { { XDoubleToFixed(8), XDoubleToFixed(8), XDoubleToFixed(0) },
                           { XDoubleToFixed(8), XDoubleToFixed(8), XDoubleToFixed(8) } };
    Picture p_rad = XRenderCreateRadialGradient(d, &rg, stops, cols, 2);
    CHECK(p_rad != None);
    XRenderComposite(d, PictOpOver, p_rad, None, dst, 0, 0, 0, 0, 32, 16, 16, 16);

    XConicalGradient cg = { { XDoubleToFixed(8), XDoubleToFixed(8) }, XDoubleToFixed(0) };
    Picture p_con = XRenderCreateConicalGradient(d, &cg, stops, cols, 2);
    CHECK(p_con != None);
    XRenderComposite(d, PictOpOver, p_con, None, dst, 0, 0, 0, 0, 48, 16, 16, 16);

    /* Trapezoids & Triangles with solid fill */
    Picture solid = XRenderCreateSolidFill(d, ((XRenderColor *)mw_forge(&((XRenderColor *__unsafe_indexable)(cols))[0])));
    CHECK(solid != None);
    XTrapezoid trap = {
        XDoubleToFixed(36), XDoubleToFixed(52),
        { { XDoubleToFixed(4), XDoubleToFixed(36) }, { XDoubleToFixed(4), XDoubleToFixed(52) } },
        { { XDoubleToFixed(20), XDoubleToFixed(36) }, { XDoubleToFixed(20), XDoubleToFixed(52) } }
    };
    XRenderCompositeTrapezoids(d, PictOpOver, solid, dst, fmtA8, 0, 0, &trap, 1);

    XTriangle tri = {
        { XDoubleToFixed(30), XDoubleToFixed(36) },
        { XDoubleToFixed(50), XDoubleToFixed(36) },
        { XDoubleToFixed(40), XDoubleToFixed(56) }
    };
    XRenderCompositeTriangles(d, PictOpOver, solid, dst, fmtA8, 0, 0, &tri, 1);

    /* Filter + Transform */
    XTransform ident = {{ { XDoubleToFixed(1), 0, 0 },
                          { 0, XDoubleToFixed(1), 0 },
                          { 0, 0, XDoubleToFixed(1) } }};
    XRenderSetPictureTransform(d, p_lin, &ident);
    XRenderSetPictureFilter(d, p_lin, "bilinear", NULL, 0);

    /* GlyphSet add + composite + free */
    GlyphSet gs = XRenderCreateGlyphSet(d, fmtA8);
    CHECK(gs != None);
    Glyph gid = 65;
    XGlyphInfo gi = { 4, 4, 0, 4, 5, 0 };
    unsigned char gbits[16];
    mw_memset(gbits, 0xff, sizeof gbits);
    XRenderAddGlyphs(d, gs, &gid, &gi, 1, (char *)gbits, sizeof gbits);
    const char str[] = { 65 };
    XRenderCompositeString8(d, PictOpOver, solid, dst, fmtA8, gs, 0, 0, 2, 60, str, 1);
    XRenderFreeGlyphs(d, gs, &gid, 1);
    XRenderFreeGlyphSet(d, gs);

    /* Verify rendered pixels */
    XSync(d, False);
    XImage *__single img = ((XImage *__single)(XGetImage(d, pm, 0, 0, 64, 64, AllPlanes, ZPixmap)));
    CHECK(img != NULL);
    if (img) {
        CHECK((XGetPixel(img, 5, 5) & 0xffffffUL) == 0x00ff00UL); /* green fill */
        unsigned long grad_l = XGetPixel(img, 1, 20);
        unsigned long grad_r = XGetPixel(img, 30, 20);
        CHECK(((grad_l >> 16) & 0xff) > 200); /* red start */
        CHECK((grad_r & 0xff) > 200);         /* blue end */
        CHECK(((XGetPixel(img, 12, 44) >> 16) & 0xff) > 200); /* red trapezoid */
        XDestroyImage(img);
    }

    XRenderFreePicture(d, solid);
    XRenderFreePicture(d, p_con);
    XRenderFreePicture(d, p_rad);
    XRenderFreePicture(d, p_lin);
    XRenderFreePicture(d, dst);
    XFreePixmap(d, pm);
 }}

/* ----------------------------------------------------- XComposite & XFixes */

static void check_xcomposite_and_xfixes(Display *d, Window w)
{__unsafe { 
    int ev = 0, err = 0, maj = 0, min = 0;
    CHECK(XCompositeQueryExtension(d, &ev, &err));
    CHECK(XCompositeQueryVersion(d, &maj, &min) && maj == 0 && min >= 4);
    CHECK(XCompositeVersion() >= 400);

    XCompositeRedirectWindow(d, w, CompositeRedirectAutomatic);
    XCompositeRedirectSubwindows(d, w, CompositeRedirectManual);
    XserverRegion bc = XCompositeCreateRegionFromBorderClip(d, w);
    CHECK(bc != None);
    if (bc) XFixesDestroyRegion(d, bc);
    Pixmap np = XCompositeNameWindowPixmap(d, w);
    if (np != None) XFreePixmap(d, np);
    Window ov = XCompositeGetOverlayWindow(d, w);
    CHECK(ov != None);
    XCompositeReleaseOverlayWindow(d, w);
    XCompositeUnredirectSubwindows(d, w, CompositeRedirectManual);
    XCompositeUnredirectWindow(d, w, CompositeRedirectAutomatic);

    /* XFixes region algebra */
    XRectangle r1[1] = { { 0, 0, 20, 20 } };
    XRectangle r2[1] = { { 10, 0, 20, 20 } };
    XserverRegion a = XFixesCreateRegion(d, r1, 1);
    XserverRegion b = XFixesCreateRegion(d, r2, 1);
    XserverRegion out = XFixesCreateRegion(d, NULL, 0);
    CHECK(a && b && out);

    XFixesCopyRegion(d, out, a);
    XFixesUnionRegion(d, out, a, b);
    XRectangle bounds;
    int n = 0;
    XRectangle *__single rects = ((XRectangle *__single)(XFixesFetchRegionAndBounds(d, out, &n, &bounds)));
    CHECK(rects && n >= 1 && bounds.x == 0 && bounds.width == 30 && bounds.height == 20);
    XFree(rects);

    XFixesIntersectRegion(d, out, a, b);
    rects = XFixesFetchRegionAndBounds(d, out, &n, &bounds);
    CHECK(rects && n == 1 && bounds.x == 10 && bounds.width == 10);
    XFree(rects);

    XFixesSubtractRegion(d, out, a, b);
    rects = XFixesFetchRegionAndBounds(d, out, &n, &bounds);
    CHECK(rects && n == 1 && bounds.x == 0 && bounds.width == 10);
    XFree(rects);

    XFixesTranslateRegion(d, out, 5, 7);
    rects = XFixesFetchRegionAndBounds(d, out, &n, &bounds);
    CHECK(rects && bounds.x == 5 && bounds.y == 7);
    XFree(rects);

    XFixesInvertRegion(d, out, ((XRectangle *)mw_forge(&((XRectangle *__unsafe_indexable)(r1))[0])), out);
    XFixesRegionExtents(d, out, a);
    XFixesExpandRegion(d, out, a, 2, 2, 2, 2);
    XFixesSetRegion(d, out, r1, 1);

    /* Window / GC / Picture region helpers */
    XserverRegion rw = XFixesCreateRegionFromWindow(d, w, ShapeBounding);
    CHECK(rw != None);
    XFixesSetWindowShapeRegion(d, w, ShapeBounding, 0, 0, a);
    GC gc = XCreateGC(d, w, 0, NULL);
    XserverRegion rg = XFixesCreateRegionFromGC(d, gc);
    CHECK(rg != None);
    XFreeGC(d, gc);

    /* Nested cursor hide/show & disconnect mode */
    XFixesHideCursor(d, w);
    XFixesHideCursor(d, w);
    XFixesShowCursor(d, w);
    XFixesShowCursor(d, w);
    XFixesSetClientDisconnectMode(d, XFixesClientDisconnectFlagTerminate);
    CHECK(XFixesGetClientDisconnectMode(d) == XFixesClientDisconnectFlagTerminate);
    XFixesSetClientDisconnectMode(d, XFixesClientDisconnectFlagDefault);

    XFixesDestroyRegion(d, rg);
    XFixesDestroyRegion(d, rw);
    XFixesDestroyRegion(d, out);
    XFixesDestroyRegion(d, b);
    XFixesDestroyRegion(d, a);
 }}

/* ----------------------------------------------------- Xext (Shape/Sync) */

static void check_xext(Display *d, Window w)
{__unsafe { 
    /* Shape all 5 ops + CombineShape from shaped window */
    Window w2 = XCreateSimpleWindow(d, XDefaultRootWindow(d), 0, 0, 50, 50, 0, 0, 0);
    XRectangle r1 = { 0, 0, 20, 20 };
    XRectangle r2 = { 10, 0, 20, 20 };
    XShapeCombineRectangles(d, w, ShapeBounding, 0, 0, &r1, 1, ShapeSet, Unsorted);
    XShapeCombineRectangles(d, w, ShapeBounding, 0, 0, &r2, 1, ShapeUnion, Unsorted);
    XShapeCombineRectangles(d, w, ShapeBounding, 0, 0, &r2, 1, ShapeIntersect, Unsorted);
    XRectangle r3 = { 10, 0, 5, 20 };
    XShapeCombineRectangles(d, w, ShapeBounding, 0, 0, &r3, 1, ShapeSubtract, Unsorted);
    XShapeCombineRectangles(d, w, ShapeBounding, 0, 0, &r2, 1, ShapeInvert, Unsorted);

    /* CombineShape from shaped window w into w2 */
    XShapeCombineShape(d, w2, ShapeBounding, 2, 3, w, ShapeBounding, ShapeSet);
    Bool bs = False, cs = False;
    int xb = 0, yb = 0, xc = 0, yc = 0;
    unsigned wb = 0, hb = 0, wc = 0, hc = 0;
    CHECK(XShapeQueryExtents(d, w2, &bs, &xb, &yb, &wb, &hb, &cs, &xc, &yc, &wc, &hc));
    CHECK(bs && xb >= 2 && yb >= 3);
    XDestroyWindow(d, w2);

    /* XSync counters, alarms, fences, system counters */
    int nsc = -1;
    XSyncSystemCounter *__single sc = ((XSyncSystemCounter *__single)(XSyncListSystemCounters(d, &nsc)));
    CHECK(nsc >= 0);
    if (sc) XSyncFreeSystemCounterList(sc);

    XSyncValue init, delta, got;
    XSyncIntToValue(&init, 10);
    XSyncIntToValue(&delta, 5);
    XSyncCounter ctr = XSyncCreateCounter(d, init);
    CHECK(ctr != None);
    CHECK(XSyncQueryCounter(d, ctr, &got) && XSyncValueLow32(got) == 10);
    CHECK(XSyncChangeCounter(d, ctr, delta) != 0);
    CHECK(XSyncQueryCounter(d, ctr, &got) && XSyncValueLow32(got) == 15);
    XSyncIntToValue(&init, 42);
    CHECK(XSyncSetCounter(d, ctr, init) != 0);
    CHECK(XSyncQueryCounter(d, ctr, &got) && XSyncValueLow32(got) == 42);

    XSyncAlarmAttributes aa;
    mw_memset(&aa, 0, sizeof aa);
    aa.trigger.counter = ctr;
    aa.trigger.value_type = XSyncAbsolute;
    XSyncIntToValue(&aa.trigger.wait_value, 100);
    aa.trigger.test_type = XSyncPositiveComparison;
    XSyncAlarm al = XSyncCreateAlarm(d, XSyncCACounter | XSyncCAValue, &aa);
    CHECK(al != None);
    XSyncAlarmAttributes qaa;
    CHECK(XSyncQueryAlarm(d, al, &qaa) != 0);
    CHECK(XSyncChangeAlarm(d, al, XSyncCAValue, &aa) != 0);
    CHECK(XSyncDestroyAlarm(d, al) != 0);
    CHECK(XSyncDestroyCounter(d, ctr) != 0);

    XSyncFence fence = XSyncCreateFence(d, w, False);
    CHECK(fence != None);
    Bool trig = True;
    CHECK(XSyncQueryFence(d, fence, &trig) && !trig);
    CHECK(XSyncTriggerFence(d, fence) != 0);
    CHECK(XSyncQueryFence(d, fence, &trig) && trig);
    CHECK(XSyncResetFence(d, fence) != 0);
    CHECK(XSyncQueryFence(d, fence, &trig) && !trig);
    CHECK(XSyncDestroyFence(d, fence) != 0);

    /* SHM version/format/event base */
    int smaj = 0, smin = 0; Bool pix = True;
    CHECK(XShmQueryVersion(d, &smaj, &smin, &pix) && smaj == 1);
    CHECK(XShmPixmapFormat(d) == ZPixmap);
    /* XShmGetImage rejects NULL, empty, or negative bytes_per_line safely */
    Window shm_root = XDefaultRootWindow(d);
    CHECK(XShmGetImage(d, shm_root, NULL, 0, 0, AllPlanes) == False);
    XImage bad_shm;
    mw_memset(&bad_shm, 0, sizeof bad_shm);
    bad_shm.width = 4; bad_shm.height = 4; bad_shm.bytes_per_line = -16;
    char dummy_buf[64];
    bad_shm.data = dummy_buf;
    CHECK(XShmGetImage(d, shm_root, &bad_shm, 0, 0, AllPlanes) == False);
    bad_shm.bytes_per_line = 16; bad_shm.width = 0;
    CHECK(XShmGetImage(d, shm_root, &bad_shm, 0, 0, AllPlanes) == False);
    CHECK(XShmGetEventBase(d) > 0);
 }}

int main(void)
{__unsafe { 
    Display *__single d = ((Display *__single)(XOpenDisplay(NULL)));
    if (!d) return mw_no_display();
    Window w = XCreateSimpleWindow(d, XDefaultRootWindow(d), 0, 0, 128, 128, 0, 0, 0);

    check_xft(d, w);
    check_xrender(d, w);
    check_xcomposite_and_xfixes(d, w);
    check_xext(d, w);

    XDestroyWindow(d, w);
    XCloseDisplay(d);
    return mw_test_done();
 }}
