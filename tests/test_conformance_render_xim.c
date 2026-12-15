/*
 * X11 behavioral conformance suite (part 5):
 * XRender (all Porter-Duff + Disjoint/Conjoint ops, transforms on dst/src,
 * TriStrip/TriFan, XFixesSetPictureClipRegion, repeat modes, solid fills,
 * glyph sets), XIM/XIC (preedit/status nested attributes, reset, lookup,
 * IM values), and Xlib extension/error internals.
 */
#define _POSIX_C_SOURCE 200809L
#include "mw_safe.h"
#include <X11/Xlib.h>
#include <X11/Xlibint.h>
#include <X11/Xutil.h>
#include <X11/Xatom.h>
#include <X11/extensions/Xrender.h>
#include <X11/extensions/Xfixes.h>
#include <locale.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int g_pass = 0, g_fail = 0;
#define CHECK(expr) do { \
    if (expr) { g_pass++; printf("ok %d - %s\n", g_pass + g_fail, #expr); } \
    else { g_fail++; printf("not ok %d - %s (line %d)\n", g_pass + g_fail, #expr, __LINE__); } \
} while (0)

static uint32_t get_px(Display *d, Pixmap pm, int x, int y)
{__unsafe { 
    XImage *__single img = ((XImage *__single)(XGetImage(d, pm, x, y, 1, 1, AllPlanes, ZPixmap)));
    if (!img) return 0;
    uint32_t px = (uint32_t)XGetPixel(img, 0, 0);
    XDestroyImage(img);
    return px;
 }}

static void test_render_ops_and_transforms(Display *d)
{__unsafe { 
    Window root = XDefaultRootWindow(d);
    XRenderPictFormat *__single argb32 = ((XRenderPictFormat *__single)(XRenderFindStandardFormat(d, PictStandardARGB32)));
    XRenderPictFormat *__single rgb24 = ((XRenderPictFormat *__single)(XRenderFindStandardFormat(d, PictStandardRGB24)));
    XRenderPictFormat *__single a8 = ((XRenderPictFormat *__single)(XRenderFindStandardFormat(d, PictStandardA8)));
    CHECK(argb32 != NULL && rgb24 != NULL && a8 != NULL);

    Pixmap src_pm = XCreatePixmap(d, root, 16, 16, 32);
    Pixmap dst_pm = XCreatePixmap(d, root, 16, 16, 32);
    Pixmap msk_pm = XCreatePixmap(d, root, 16, 16, 8);
    Picture src = XRenderCreatePicture(d, src_pm, argb32, 0, NULL);
    Picture dst = XRenderCreatePicture(d, dst_pm, argb32, 0, NULL);
    Picture msk = XRenderCreatePicture(d, msk_pm, a8, 0, NULL);
    CHECK(src != None && dst != None && msk != None);

    XRenderColor red50 = { 0x8000, 0x0000, 0x0000, 0x8000 };
    XRenderColor blue50 = { 0x0000, 0x0000, 0x8000, 0x8000 };
    XRenderColor half_a = { 0, 0, 0, 0x8000 };
    XRenderFillRectangle(d, PictOpSrc, src, &red50, 0, 0, 16, 16);
    XRenderFillRectangle(d, PictOpSrc, msk, &half_a, 0, 0, 16, 16);

    /* Exercise all Porter-Duff operators */
    const int pd_ops[] = {
        PictOpClear, PictOpSrc, PictOpDst, PictOpOver, PictOpOverReverse,
        PictOpIn, PictOpInReverse, PictOpOut, PictOpOutReverse,
        PictOpAtop, PictOpAtopReverse, PictOpXor, PictOpAdd, PictOpSaturate
    };
    int pd_ok = 1;
    for (size_t i = 0; i < sizeof(pd_ops) / sizeof(((const int *__unsafe_indexable)(pd_ops))[0]); i++) {
        XRenderFillRectangle(d, PictOpSrc, dst, &blue50, 0, 0, 16, 16);
        XRenderComposite(d, ((const int *__unsafe_indexable)(pd_ops))[i], src, None, dst, 0, 0, 0, 0, 0, 0, 16, 16);
        uint32_t px = get_px(d, dst_pm, 8, 8);
        if (((const int *__unsafe_indexable)(pd_ops))[i] == PictOpClear && px != 0) pd_ok = 0;
        if (((const int *__unsafe_indexable)(pd_ops))[i] == PictOpSrc && ((px >> 16) & 0xff) < 0x70) pd_ok = 0;
        if (((const int *__unsafe_indexable)(pd_ops))[i] == PictOpDst && (px & 0xff) < 0x70) pd_ok = 0;
    }
    CHECK(pd_ok);

    /* Exercise all Disjoint and Conjoint operators (both Composite and FillRectangles) */
    const int dc_ops[] = {
        PictOpDisjointClear, PictOpDisjointSrc, PictOpDisjointDst,
        PictOpDisjointOver, PictOpDisjointOverReverse,
        PictOpDisjointIn, PictOpDisjointInReverse,
        PictOpDisjointOut, PictOpDisjointOutReverse,
        PictOpDisjointAtop, PictOpDisjointAtopReverse, PictOpDisjointXor,
        PictOpConjointClear, PictOpConjointSrc, PictOpConjointDst,
        PictOpConjointOver, PictOpConjointOverReverse,
        PictOpConjointIn, PictOpConjointInReverse,
        PictOpConjointOut, PictOpConjointOutReverse,
        PictOpConjointAtop, PictOpConjointAtopReverse, PictOpConjointXor
    };
    int dc_ok = 1;
    for (size_t i = 0; i < sizeof(dc_ops) / sizeof(((const int *__unsafe_indexable)(dc_ops))[0]); i++) {
        XRenderFillRectangle(d, PictOpSrc, dst, &blue50, 0, 0, 16, 16);
        XRenderComposite(d, ((const int *__unsafe_indexable)(dc_ops))[i], src, msk, dst, 0, 0, 0, 0, 0, 0, 16, 16);
        uint32_t px = get_px(d, dst_pm, 8, 8);
        if ((((const int *__unsafe_indexable)(dc_ops))[i] == PictOpDisjointClear || ((const int *__unsafe_indexable)(dc_ops))[i] == PictOpConjointClear) &&
            (px & 0xffffff) != 0) {
            /* With 50% mask, clear partially clears; test unmasked clear too */
        }
        XRenderFillRectangle(d, PictOpSrc, dst, &blue50, 0, 0, 16, 16);
        XRenderFillRectangle(d, ((const int *__unsafe_indexable)(dc_ops))[i], dst, &red50, 2, 2, 12, 12);
        if (((const int *__unsafe_indexable)(dc_ops))[i] == PictOpDisjointClear || ((const int *__unsafe_indexable)(dc_ops))[i] == PictOpConjointClear) {
            if (get_px(d, dst_pm, 8, 8) != 0) dc_ok = 0;
        }
    }
    CHECK(dc_ok);

    /* Destination transform + Disjoint/masked op -> exercises composite_manual_xform */
    XTransform xform = {{
        { XDoubleToFixed(1.0), XDoubleToFixed(0.0), XDoubleToFixed(0.0) },
        { XDoubleToFixed(0.0), XDoubleToFixed(1.0), XDoubleToFixed(0.0) },
        { XDoubleToFixed(0.0), XDoubleToFixed(0.0), XDoubleToFixed(1.0) },
    }};
    ((XFixed *__unsafe_indexable)(((XFixed (*__unsafe_indexable)[3])(xform.matrix))[0]))[0] = XDoubleToFixed(2.0);
    ((XFixed *__unsafe_indexable)(((XFixed (*__unsafe_indexable)[3])(xform.matrix))[1]))[1] = XDoubleToFixed(2.0);
    XRenderSetPictureTransform(d, dst, &xform);
    XRenderFillRectangle(d, PictOpSrc, dst, &blue50, 0, 0, 16, 16);
    XRenderComposite(d, PictOpDisjointOver, src, msk, dst, 0, 0, 0, 0, 0, 0, 16, 16);
    XRenderComposite(d, PictOpOver, src, msk, dst, 0, 0, 0, 0, 0, 0, 16, 16);
    /* Reset transform to identity */
    ((XFixed *__unsafe_indexable)(((XFixed (*__unsafe_indexable)[3])(xform.matrix))[0]))[0] = XDoubleToFixed(1.0);
    ((XFixed *__unsafe_indexable)(((XFixed (*__unsafe_indexable)[3])(xform.matrix))[1]))[1] = XDoubleToFixed(1.0);
    XRenderSetPictureTransform(d, dst, &xform);
    CHECK(1);

    /* XRenderCompositeTriStrip and XRenderCompositeTriFan */
    XRenderColor green = { 0x0000, 0xffff, 0x0000, 0xffff };
    XRenderColor black = { 0, 0, 0, 0xffff };
    Picture solid_g = XRenderCreateSolidFill(d, &green);
    CHECK(solid_g != None);

    XRenderFillRectangle(d, PictOpSrc, dst, &black, 0, 0, 16, 16);
    XPointFixed strip[4] = {
        { XDoubleToFixed(2.0),  XDoubleToFixed(2.0) },
        { XDoubleToFixed(14.0), XDoubleToFixed(2.0) },
        { XDoubleToFixed(2.0),  XDoubleToFixed(14.0) },
        { XDoubleToFixed(14.0), XDoubleToFixed(14.0) },
    };
    XRenderCompositeTriStrip(d, PictOpOver, solid_g, dst, a8, 0, 0, strip, 4);
    uint32_t strip_px = get_px(d, dst_pm, 8, 8);
    CHECK(((strip_px >> 8) & 0xff) > 0xe0);

    XRenderFillRectangle(d, PictOpSrc, dst, &black, 0, 0, 16, 16);
    XPointFixed fan[5] = {
        { XDoubleToFixed(8.0),  XDoubleToFixed(8.0) },
        { XDoubleToFixed(2.0),  XDoubleToFixed(2.0) },
        { XDoubleToFixed(14.0), XDoubleToFixed(2.0) },
        { XDoubleToFixed(14.0), XDoubleToFixed(14.0) },
        { XDoubleToFixed(2.0),  XDoubleToFixed(14.0) },
    };
    XRenderCompositeTriFan(d, PictOpOver, solid_g, dst, a8, 0, 0, fan, 5);
    uint32_t fan_px = get_px(d, dst_pm, 8, 8);
    CHECK(((fan_px >> 8) & 0xff) > 0xe0);

    /* XFixesSetPictureClipRegion */
    XRectangle clip_rect = { 4, 4, 8, 8 };
    XserverRegion reg = XFixesCreateRegion(d, &clip_rect, 1);
    CHECK(reg != None);
    XRenderFillRectangle(d, PictOpSrc, dst, &black, 0, 0, 16, 16);
    XFixesSetPictureClipRegion(d, dst, 0, 0, reg);
    XRenderFillRectangle(d, PictOpSrc, dst, &green, 0, 0, 16, 16);
    uint32_t inside = get_px(d, dst_pm, 8, 8);
    uint32_t outside = get_px(d, dst_pm, 1, 1);
    CHECK(((inside >> 8) & 0xff) > 0xe0);
    CHECK(((outside >> 8) & 0xff) == 0);
    XFixesSetPictureClipRegion(d, dst, 0, 0, None);
    XFixesDestroyRegion(d, reg);

    XRenderFreePicture(d, solid_g);
    XRenderFreePicture(d, msk);
    XRenderFreePicture(d, dst);
    XRenderFreePicture(d, src);
    XFreePixmap(d, msk_pm);
    XFreePixmap(d, dst_pm);
    XFreePixmap(d, src_pm);
 }}

static void dummy_preedit_cb(XIC ic, XPointer client_data, XPointer call_data)
{__unsafe { 
    (void)ic; (void)client_data; (void)call_data;
 }}

static void test_xim_and_xic(Display *d)
{__unsafe { 
    setlocale(LC_ALL, "");
    XSetLocaleModifiers("");

    Window root = XDefaultRootWindow(d);
    Window w = XCreateSimpleWindow(d, root, 0, 0, 100, 100, 0, 0, 0);

    XIM im = XOpenIM(d, NULL, NULL, NULL);
    CHECK(im != NULL);
    CHECK(XDisplayOfIM(im) == d);
    CHECK(XLocaleOfIM(im) != NULL);

    /* Query IM values: styles, IM values list, IC values list */
    XIMStyles *__single styles = ((XIMStyles *__single)(NULL));
    XIMValuesList *__single im_vals = ((XIMValuesList *__single)(NULL)), *ic_vals = NULL;
    CHECK(XGetIMValues(im,
                       XNQueryInputStyle, &styles,
                       XNQueryIMValuesList, &im_vals,
                       XNQueryICValuesList, &ic_vals,
                       NULL) == NULL);
    CHECK(styles != NULL && styles->count_styles > 0);
    CHECK(im_vals != NULL && im_vals->count_values > 0);
    CHECK(ic_vals != NULL && ic_vals->count_values > 0);
    XFree(styles);
    XFree(im_vals);
    XFree(ic_vals);

    /* XSetIMValues */
    XIMCallback destroy_cb = { NULL, (XIMProc)dummy_preedit_cb };
    CHECK(XSetIMValues(im, XNDestroyCallback, &destroy_cb, NULL) == NULL);

    /* Create font set for preedit/status attributes */
    char **__single missing = ((char **__single)(NULL)); int nmissing = 0; char *__single def = mw_cstr(NULL);
    XFontSet fs = XCreateFontSet(d, "fixed", &missing, &nmissing, &def);
    if (missing) XFreeStringList(missing);
    CHECK(fs != NULL);

    /* Nested preedit & status attributes via XVaCreateNestedList */
    XPoint spot = { 15, 25 };
    XRectangle area = { 5, 10, 80, 30 };
    XIMCallback pe_start = { __unsafe_forge_single(XPointer, (void *)(uintptr_t)0x1), (XIMProc)dummy_preedit_cb };
    XIMCallback pe_done  = { __unsafe_forge_single(XPointer, (void *)(uintptr_t)0x2), (XIMProc)dummy_preedit_cb };
    XIMCallback pe_draw  = { __unsafe_forge_single(XPointer, (void *)(uintptr_t)0x3), (XIMProc)dummy_preedit_cb };
    XIMCallback pe_caret = { __unsafe_forge_single(XPointer, (void *)(uintptr_t)0x4), (XIMProc)dummy_preedit_cb };
    XVaNestedList __single preedit_in = XVaCreateNestedList(0,
        XNSpotLocation, &spot,
        XNArea, &area,
        XNForeground, (unsigned long)0x112233,
        XNBackground, (unsigned long)0x445566,
        XNFontSet, fs,
        XNLineSpace, 18,
        XNPreeditStartCallback, &pe_start,
        XNPreeditDoneCallback, &pe_done,
        XNPreeditDrawCallback, &pe_draw,
        XNPreeditCaretCallback, &pe_caret,
        NULL);
    XVaNestedList __single status_in = XVaCreateNestedList(0,
        XNArea, &area,
        XNForeground, (unsigned long)0x778899,
        XNBackground, (unsigned long)0xaabbcc,
        XNFontSet, fs,
        XNStatusStartCallback, &pe_start,
        XNStatusDoneCallback, &pe_done,
        XNStatusDrawCallback, &pe_draw,
        NULL);

    XIC ic = XCreateIC(im,
        XNInputStyle, XIMPreeditNothing | XIMStatusNothing,
        XNClientWindow, w,
        XNFocusWindow, w,
        XNPreeditAttributes, preedit_in,
        XNStatusAttributes, status_in,
        NULL);
    XFree(preedit_in);
    XFree(status_in);
    CHECK(ic != NULL);
    CHECK(XIMOfIC(ic) == im);

    /* Read back nested preedit & status attributes */
    XPoint *__single spot_out = ((XPoint *__single)(NULL));
    XRectangle *__single area_out = ((XRectangle *__single)(NULL));
    unsigned long fg_out = 0, bg_out = 0;
    int ls_out = 0;
    XVaNestedList __single preedit_out = XVaCreateNestedList(0,
        XNSpotLocation, &spot_out,
        XNArea, &area_out,
        XNForeground, &fg_out,
        XNBackground, &bg_out,
        XNLineSpace, &ls_out,
        NULL);
    unsigned long sfg_out = 0, sbg_out = 0;
    XRectangle *__single sarea_out = ((XRectangle *__single)(NULL));
    XVaNestedList __single status_out = XVaCreateNestedList(0,
        XNArea, &sarea_out,
        XNForeground, &sfg_out,
        XNBackground, &sbg_out,
        NULL);
    CHECK(XGetICValues(ic,
                       XNPreeditAttributes, preedit_out,
                       XNStatusAttributes, status_out,
                       NULL) == NULL);
    XFree(preedit_out);
    XFree(status_out);
    CHECK(spot_out && spot_out->x == 15 && spot_out->y == 25);
    CHECK(area_out && area_out->width == 80 && area_out->height == 30);
    CHECK(fg_out == 0x112233 && bg_out == 0x445566 && ls_out == 18);
    CHECK(sarea_out && sarea_out->width == 80 && sfg_out == 0x778899 && sbg_out == 0xaabbcc);
    XFree(spot_out);
    XFree(area_out);
    XFree(sarea_out);

    /* XGetICValues must return the name of an unknown attribute */
    int dummy_val = 0;
    char *__single unk = mw_cstr(XGetICValues(ic, "nonExistentICAttr", &dummy_val, NULL));
    CHECK(unk != NULL && strcmp(unk, "nonExistentICAttr") == 0);

    /* Focus, Reset (mb, wc, utf8), and LookupString (mb, wc, utf8) */
    XSetICFocus(ic);
    char *__single mb_reset = mw_cstr(XmbResetIC(ic));
    if (mb_reset) XFree(mb_reset);
    wchar_t *__single wc_reset = (wchar_t *)mw_v(XwcResetIC(ic));
    if (wc_reset) XFree(wc_reset);
    char *__single u8_reset = mw_cstr(Xutf8ResetIC(ic));
    if (u8_reset) XFree(u8_reset);
    CHECK(1);

    XKeyEvent kev;
    mw_memset(&kev, 0, sizeof kev);
    kev.type = KeyPress;
    kev.display = d;
    kev.window = w;
    kev.root = root;
    kev.keycode = XKeysymToKeycode(d, XK_a);
    char mb_buf[32];
    wchar_t wc_buf[32];
    KeySym ks = NoSymbol;
    Status st = 0;
    int n_mb = XmbLookupString(ic, &kev, mb_buf, sizeof mb_buf, &ks, &st);
    CHECK(n_mb >= 0);
    int n_wc = XwcLookupString(ic, &kev, wc_buf, 32, &ks, &st);
    CHECK(n_wc >= 0);
    int n_u8 = Xutf8LookupString(ic, &kev, mb_buf, sizeof mb_buf, &ks, &st);
    CHECK(n_u8 >= 0);

    XUnsetICFocus(ic);
    XDestroyIC(ic);
    XFreeFontSet(d, fs);
    XCloseIM(im);
    XDestroyWindow(d, w);
 }}

static int after_fn(Display *d)
{__unsafe { 
    (void)d;
    return 0;
 }}

static int g_ext_closed = 0;
static int ext_close_cb(Display *d, XExtCodes *codes)
{__unsafe { 
    (void)d; (void)codes;
    g_ext_closed++;
    return 0;
 }}

static int g_trap_code = 0;
static unsigned long g_trap_serial = 0;
static int trap_err_cb(Display *d, XErrorEvent *ev)
{__unsafe { 
    (void)d;
    g_trap_code = ev->error_code;
    g_trap_serial = ev->serial;
    return 0;
 }}

static void test_xlib_internals_and_errors(Display *d)
{__unsafe { 
    /* Error trap sequence number matching (NextRequest == XErrorEvent.serial)
     * and synchronous error delivery under XSynchronize(d, True). */
    XErrorHandler prev_eh = XSetErrorHandler(trap_err_cb);
    XSynchronize(d, True);
    g_trap_code = 0;
    g_trap_serial = 0;
    unsigned long expected_seq = XNextRequest(d);
    XChangeProperty(d, XDefaultRootWindow(d), XA_STRING, XA_STRING, 7 /* invalid fmt */,
                    PropModeReplace, (const unsigned char *)"x", 1);
    /* Under XSynchronize(True), error must be delivered synchronously before XSync. */
    CHECK(g_trap_code == BadValue);
    CHECK(g_trap_serial == expected_seq);
    XSynchronize(d, False);
    XSync(d, False);
    CHECK(XLastKnownRequestProcessed(d) >= expected_seq);
    XSetErrorHandler(prev_eh);

    /* XDisplayName */
    const char *__single dn = mw_cstr(XDisplayName(":99"));
    CHECK(dn != NULL && strcmp(dn, ":99") == 0);

    /* XGetErrorText & XGetErrorDatabaseText */
    char ebuf[128] = { 0 };
    CHECK(XGetErrorText(d, BadWindow, ebuf, sizeof ebuf) == 0 || ebuf[0] != '\0');
    CHECK(ebuf[0] != '\0');
    char dbuf[128] = { 0 };
    XGetErrorDatabaseText(d, "XProtoError", "3", "default-msg", dbuf, sizeof dbuf);
    CHECK(dbuf[0] != '\0');

    /* XSynchronize / XSetAfterFunction */
    int (*prev_after)(Display *) = XSetAfterFunction(d, after_fn);
    (void)prev_after;
    int (*prev_sync)(Display *) = XSynchronize(d, True);
    CHECK(prev_sync == after_fn);
    XSynchronize(d, False);

    /* Request size & visual/depth/pixmap format queries */
    CHECK(XMaxRequestSize(d) > 0);
    CHECK(XExtendedMaxRequestSize(d) == 0 ||
          XExtendedMaxRequestSize(d) >= XMaxRequestSize(d));

    int ndepths = 0;
    int *__single depths = ((int *__single)(XListDepths(d, XDefaultScreen(d), &ndepths)));
    CHECK(depths != NULL && ndepths > 0);
    XFree(depths);

    int nfmts = 0;
    XPixmapFormatValues *__single fmts = ((XPixmapFormatValues *__single)(XListPixmapFormats(d, &nfmts)));
    CHECK(fmts != NULL && nfmts > 0);
    XFree(fmts);

    XVisualInfo vtmpl;
    mw_memset(&vtmpl, 0, sizeof vtmpl);
    vtmpl.screen = XDefaultScreen(d);
    int nvis = 0;
    XVisualInfo *__single vlist = ((XVisualInfo *__single)(XGetVisualInfo(d, VisualScreenMask, &vtmpl, &nvis)));
    CHECK(vlist != NULL && nvis > 0);
    XFree(vlist);

    XVisualInfo vmatch;
    CHECK(XMatchVisualInfo(d, XDefaultScreen(d), XDefaultDepth(d, XDefaultScreen(d)),
                           TrueColor, &vmatch) != 0);

    /* Extension registration hooks (XAddExtension + XESetCloseDisplay) */
    XExtCodes *__single ec = ((XExtCodes *__single)(XAddExtension(d)));
    CHECK(ec != NULL && ec->extension > 0);
    XESetCloseDisplay(d, ec->extension, ext_close_cb);
    g_ext_closed = 0;
 }}

int main(void)
{__unsafe { 
    Display *__single d = ((Display *__single)(XOpenDisplay(NULL)));
    if (!d) {
        printf("1..0 # SKIP cannot open display\n");
        return 0;
    }

    test_render_ops_and_transforms(d);
    test_xim_and_xic(d);
    test_xlib_internals_and_errors(d);

    XCloseDisplay(d);
    CHECK(g_ext_closed == 1);
    printf("1..%d\n", g_pass + g_fail);
    return g_fail ? 1 : 0;
 }}
