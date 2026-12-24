/* test_differential_core_extra.c — exhaustive core Xlib behavioural comparison
 * against real Xorg (display/screen accessors, window/cursor/colormap/saveset,
 * geometry/ICCCM, XOM/XOC/Xmb/Xwc/Xutf8 drawing & extents, extension hooks,
 * connection watches, 16-bit text, GraphicsExpose).
 *
 * Compiled once against system Xorg libX11 and once against xlib-wayland;
 * both runs must emit byte-identical output. */
#include <X11/Xlib.h>
#include <X11/Xlibint.h>
#include <X11/Xutil.h>
#include <X11/Xatom.h>
#include <X11/Xresource.h>
#include <X11/keysym.h>
#include <X11/cursorfont.h>
#include <locale.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

static int last_err;
static int err_handler(Display *d, XErrorEvent *ev)
{
    (void)d;
    last_err = ev->error_code;
    return 0;
}

static int dummy_io_err(Display *d) { (void)d; return 0; }
static void dummy_io_exit(Display *d, void *u) { (void)d; (void)u; }
static void dummy_watch(Display *d, XPointer cd, int fd, Bool opening, XPointer *wd)
{
    (void)d; (void)cd; (void)fd; (void)opening; (void)wd;
}
static void dummy_im_cb(Display *d, XPointer cd, XPointer call_d)
{
    (void)d; (void)cd; (void)call_d;
}
static int dummy_gc_hook(Display *d, GC gc, XExtCodes *c)
{
    (void)d; (void)gc; (void)c; return 0;
}
static int dummy_font_hook(Display *d, XFontStruct *fs, XExtCodes *c)
{
    (void)d; (void)fs; (void)c; return 0;
}
static Bool dummy_if_pred(Display *d, XEvent *ev, XPointer arg)
{
    (void)d;
    return ev->type == ClientMessage && ev->xclient.data.l[0] == *(long *)arg;
}

static void check_screen_display(Display *d, int s)
{
    Screen *scr = XDefaultScreenOfDisplay(d);
    printf("scr.basic=%d,%d,%d,%d,%d,%d,%d\n",
           scr != NULL,
           XDisplayOfScreen(scr) == d,
           XScreenNumberOfScreen(scr) == s,
           XDefaultDepthOfScreen(scr) == DefaultDepth(d, s),
           XDefaultColormapOfScreen(scr) == DefaultColormap(d, s),
           XDefaultGCOfScreen(scr) == DefaultGC(d, s),
           XDefaultVisualOfScreen(scr) == DefaultVisual(d, s));
    printf("scr.caps=%d,%d,%d,%d,%d,%d,%d\n",
           XCellsOfScreen(scr) > 0,
           XPlanesOfScreen(scr) == DefaultDepth(d, s),
           XDisplayCells(d, s) == XCellsOfScreen(scr),
           XDisplayPlanes(d, s) == XPlanesOfScreen(scr),
           XWidthMMOfScreen(scr) > 0,
           XHeightMMOfScreen(scr) > 0,
           XConnectionNumber(d) >= 0);
    printf("scr.misc=%d,%d,%d,%d,%d\n",
           XDoesBackingStore(scr) >= 0,
           XDoesSaveUnders(scr) == True || XDoesSaveUnders(scr) == False,
           XMaxCmapsOfScreen(scr) >= XMinCmapsOfScreen(scr),
           XEventMaskOfScreen(scr) >= 0,
           XVendorRelease(d) >= 0);
    (void)XDisplayMotionBufferSize(d);
    XNoOp(d);
    XSync(d, False);
    printf("scr.qlen=%d\n", XQLength(d) >= 0);
    (void)XScreenResourceString(scr);
}

static void check_window_cursor_cmap(Display *d, Window root, int s)
{
    XSetWindowAttributes swa = {0};
    swa.override_redirect = True;
    swa.event_mask = StructureNotifyMask | PropertyChangeMask;
    Window w = XCreateWindow(d, root, 0, 0, 50, 50, 1, CopyFromParent,
                             InputOutput, CopyFromParent,
                             CWOverrideRedirect | CWEventMask, &swa);

    /* Border width, border pixmap, colormap, cursor */
    XSetWindowBorderWidth(d, w, 3);
    Pixmap bp = XCreatePixmap(d, w, 4, 4, DefaultDepth(d, s));
    XSetWindowBorderPixmap(d, w, bp);
    Colormap cm = XCreateColormap(d, root, DefaultVisual(d, s), AllocNone);
    Colormap cm2 = XCopyColormapAndFree(d, cm);
    XSetWindowColormap(d, w, cm2);
    XInstallColormap(d, cm2);
    int ncm = 0;
    Colormap *cms = XListInstalledColormaps(d, w, &ncm);
    printf("cmap.ops=%d,%d\n", cm2 != None, cms != NULL && ncm >= 0);
    if (cms) XFree(cms);
    XUninstallColormap(d, cm2);
    XSetWindowColormap(d, w, DefaultColormap(d, s));
    XFreeColormap(d, cm2);
    XFreeColormap(d, cm);

    /* Glyph cursor & recolor & undefine */
    XFontStruct *cf = XLoadQueryFont(d, "cursor");
    XColor fg = { 0, 0xFFFF, 0, 0, 7, 0 }, bg = { 0, 0, 0, 0xFFFF, 7, 0 };
    Cursor gc = None;
    if (cf) {
        gc = XCreateGlyphCursor(d, cf->fid, cf->fid, XC_left_ptr, XC_left_ptr + 1, &fg, &bg);
        if (gc != None) {
            XRecolorCursor(d, gc, &bg, &fg);
            XDefineCursor(d, w, gc);
            XUndefineCursor(d, w);
            XFreeCursor(d, gc);
        }
        XFreeFont(d, cf);
    }
    printf("cursor.glyph=%d\n", gc != None);

    /* SaveSet, CloseDownMode, AllowEvents, AutoRepeat */
    XAddToSaveSet(d, w);
    XChangeSaveSet(d, w, SetModeDelete);
    XRemoveFromSaveSet(d, w);
    XSetCloseDownMode(d, DestroyAll);
    XAllowEvents(d, AsyncBoth, CurrentTime);
    XAutoRepeatOn(d);

    /* XGetGeometry confirms border_width == 3 */
    Window r = 0; int gx = 0, gy = 0;
    unsigned int gw = 0, gh = 0, gbw = 0, gd = 0;
    XGetGeometry(d, w, &r, &gx, &gy, &gw, &gh, &gbw, &gd);
    printf("win.bw=%u\n", gbw);

    /* XGeometry, XSetNormalHints/XGetNormalHints, XSetTextProperty/XGetTextProperty */
    int rx = 0, ry = 0, rw = 0, rh = 0;
    int gm = XGeometry(d, s, "20x10+5+6", "10x10+0+0", 2, 8, 16, 4, 4, &rx, &ry, &rw, &rh);
    printf("geom.old=%d,%d,%d,%d,%d\n", gm, rx, ry, rw, rh);

    XSizeHints sh = {0};
    sh.flags = PPosition | PSize | PMinSize;
    sh.x = 3; sh.y = 4; sh.width = 80; sh.height = 60;
    sh.min_width = 20; sh.min_height = 15;
    XSetNormalHints(d, w, &sh);
    XSizeHints gsh = {0};
    Status nh_ok = XGetNormalHints(d, w, &gsh);
    printf("icccm.nh=%d,%d,%d,%d,%d\n", nh_ok != 0, gsh.x, gsh.y, gsh.width, gsh.height);

    XTextProperty tp = {0}, gtp = {0};
    char *slist[1] = { (char *)"textprop-val" };
    XStringListToTextProperty(slist, 1, &tp);
    Atom tpa = XInternAtom(d, "MW_DIFF_TP", False);
    XSetTextProperty(d, w, &tp, tpa);
    Status tp_ok = XGetTextProperty(d, w, &gtp, tpa);
    printf("icccm.tp=%d,%d,%lu,%.*s\n", tp_ok != 0, gtp.format, gtp.nitems,
           (int)gtp.nitems, gtp.value ? (char *)gtp.value : "");
    if (tp.value) XFree(tp.value);
    if (gtp.value) XFree(gtp.value);

    /* XSetWMName/XGetWMName, XSetWMIconName/XGetWMIconName */
    XTextProperty wn_in = {0}, wn_out = {0};
    char *wns[1] = { (char *)"wm-name-1" };
    XStringListToTextProperty(wns, 1, &wn_in);
    XSetWMName(d, w, &wn_in);
    Status wn_ok = XGetWMName(d, w, &wn_out);
    XSetWMIconName(d, w, &wn_in);
    XTextProperty wi_out = {0};
    Status wi_ok = XGetWMIconName(d, w, &wi_out);
    printf("icccm.wmname=%d,%.*s,icon=%d,%.*s\n",
           wn_ok != 0, (int)wn_out.nitems, wn_out.value ? (char *)wn_out.value : "",
           wi_ok != 0, (int)wi_out.nitems, wi_out.value ? (char *)wi_out.value : "");
    if (wn_in.value) XFree(wn_in.value);
    if (wn_out.value) XFree(wn_out.value);
    if (wi_out.value) XFree(wi_out.value);

    /* XFreeColors on default TrueColor colormap */
    XColor c = {0};
    XParseColor(d, DefaultColormap(d, s), "green", &c);
    XAllocColor(d, DefaultColormap(d, s), &c);
    XFreeColors(d, DefaultColormap(d, s), &c.pixel, 1, 0);

    XFreePixmap(d, bp);
    XDestroyWindow(d, w);
    XSync(d, False);
}

static void check_events_locale_hooks(Display *d, Window root)
{
    XSetWindowAttributes swa = {0};
    swa.override_redirect = True;
    swa.event_mask = PropertyChangeMask;
    Window w = XCreateWindow(d, root, 0, 0, 20, 20, 0, CopyFromParent,
                             InputOutput, CopyFromParent,
                             CWOverrideRedirect | CWEventMask, &swa);
    XSync(d, True);

    /* XMaskEvent & XWindowEvent & XIfEvent */
    Atom a = XInternAtom(d, "MW_DIFF_EV_A", False);
    XChangeProperty(d, w, a, XA_STRING, 8, PropModeReplace, (unsigned char *)"1", 1);
    XSync(d, False);
    XEvent ev = {0};
    XMaskEvent(d, PropertyChangeMask, &ev);
    int me_ok = (ev.type == PropertyNotify && ev.xproperty.atom == a);

    XChangeProperty(d, w, a, XA_STRING, 8, PropModeReplace, (unsigned char *)"2", 1);
    XSync(d, False);
    XWindowEvent(d, w, PropertyChangeMask, &ev);
    int we_ok = (ev.type == PropertyNotify && ev.xproperty.atom == a);

    XEvent cm = {0};
    cm.xclient.type = ClientMessage; cm.xclient.window = w;
    cm.xclient.format = 32; cm.xclient.data.l[0] = 777;
    XSendEvent(d, w, False, 0, &cm);
    XSync(d, False);
    long want = 777;
    XIfEvent(d, &ev, dummy_if_pred, (XPointer)&want);
    printf("ev.blocking=%d,%d,%d\n", me_ok, we_ok, ev.xclient.data.l[0] == 777);

    /* XRebindKeysym, XRefreshKeyboardMapping, XSupportsLocale, XSetLocaleModifiers */
    unsigned char rebound[] = "hello";
    XRebindKeysym(d, XK_F12, NULL, 0, rebound, 5);
    XMappingEvent mev = {0};
    mev.type = MappingNotify; mev.display = d; mev.request = MappingKeyboard;
    mev.first_keycode = 8; mev.count = 1;
    XRefreshKeyboardMapping(&mev);
    printf("locale.ok=%d,%d\n", XSupportsLocale() != 0, XSetLocaleModifiers("@im=none") != NULL);

    /* IO error handlers & FlushGC */
    XIOErrorHandler prev_io = XSetIOErrorHandler(dummy_io_err);
    XSetIOErrorHandler(prev_io);
    XSetIOErrorExitHandler(d, dummy_io_exit, NULL);
    XFlushGC(d, DefaultGC(d, DefaultScreen(d)));

    /* Connection watches & internal connection numbers */
    Status cw_add = XAddConnectionWatch(d, dummy_watch, NULL);
    int *fds = NULL; int nfds = 0;
    Status ic_ok = XInternalConnectionNumbers(d, &fds, &nfds);
    if (fds) XFree(fds);
    XRemoveConnectionWatch(d, dummy_watch, NULL);
    printf("conn.watch=%d,%d\n", cw_add != 0, ic_ok != 0);

    /* Extension hooks (XInitExtension + XESet*) */
    XExtCodes *ec = XInitExtension(d, "MW_NONEXISTENT_EXT_999");
    printf("ext.nonexist=%d\n", ec == NULL);
    XExtCodes *xe = XAddExtension(d);
    if (xe) {
        XEDataObject obj;
        obj.display = d;
        (void)XEHeadOfExtensionList(obj);
        (void)XESetCreateGC(d, xe->extension, dummy_gc_hook);
        (void)XESetCopyGC(d, xe->extension, dummy_gc_hook);
        (void)XESetFlushGC(d, xe->extension, dummy_gc_hook);
        (void)XESetFreeGC(d, xe->extension, dummy_gc_hook);
        (void)XESetCreateFont(d, xe->extension, dummy_font_hook);
        (void)XESetFreeFont(d, xe->extension, dummy_font_hook);
        (void)XESetCreateGC(d, xe->extension, NULL);
        (void)XESetCopyGC(d, xe->extension, NULL);
        (void)XESetFlushGC(d, xe->extension, NULL);
        (void)XESetFreeGC(d, xe->extension, NULL);
        (void)XESetCreateFont(d, xe->extension, NULL);
        (void)XESetFreeFont(d, xe->extension, NULL);
    }
    printf("ext.add=%d\n", xe != NULL);

    /* ListHosts & IM instantiate callback */
    int nhosts = 0; Bool state = False;
    XHostAddress *hosts = XListHosts(d, &nhosts, &state);
    if (hosts) XFree(hosts);
    Bool im_reg = XRegisterIMInstantiateCallback(d, NULL, NULL, NULL, dummy_im_cb, NULL);
    Bool im_unreg = XUnregisterIMInstantiateCallback(d, NULL, NULL, NULL, dummy_im_cb, NULL);
    printf("im.cb=%d,%d\n", im_reg != 0, im_unreg != 0);

    XDestroyWindow(d, w);
    XSync(d, False);
}

static void check_om_oc_multibyte(Display *d, Window root, int s)
{
    XOM om = XOpenOM(d, NULL, NULL, NULL);
    printf("om.open=%d", om != NULL);
    if (om) {
        printf(",dpy=%d,loc=%d", XDisplayOfOM(om) == d, XLocaleOfOM(om) != NULL);
        XOC oc = XCreateOC(om, XNBaseFontName, "fixed", NULL);
        printf(",oc=%d", oc != NULL);
        if (oc) {
            printf(",omof=%d", XOMOfOC(oc) == om);
            XDestroyOC(oc);
        }
        XCloseOM(om);
    }
    putchar('\n');

    char **missing = NULL; int nmiss = 0; char *defstr = NULL;
    XFontSet fs = XCreateFontSet(d, "fixed", &missing, &nmiss, &defstr);
    if (missing) XFreeStringList(missing);
    printf("fs.create=%d\n", fs != NULL);
    if (fs) {
        XRectangle ink = {0}, log = {0};
        int mb_adv = XmbTextExtents(fs, "Hello", 5, &ink, &log);
        int wc_adv = XwcTextExtents(fs, L"Hello", 5, &ink, &log);
        int u8_adv = Xutf8TextExtents(fs, "Hello", 5, &ink, &log);

        XRectangle inks[8], logs[8];
        int nchars = 0;
        XRectangle ov_ink = {0}, ov_log = {0};
        Status mb_pc = XmbTextPerCharExtents(fs, "Hi", 2, inks, logs, 8, &nchars, &ov_ink, &ov_log);
        Status wc_pc = XwcTextPerCharExtents(fs, L"Hi", 2, inks, logs, 8, &nchars, &ov_ink, &ov_log);
        Status u8_pc = Xutf8TextPerCharExtents(fs, "Hi", 2, inks, logs, 8, &nchars, &ov_ink, &ov_log);
        printf("fs.ext=%d,%d,%d,pc=%d,%d,%d\n",
               mb_adv > 0, wc_adv > 0, u8_adv > 0,
               mb_pc != 0, wc_pc != 0, u8_pc != 0);

        /* Draw strings & text items with mb/wc/utf8 */
        Pixmap pm = XCreatePixmap(d, root, 48, 48, DefaultDepth(d, s));
        GC gc = XCreateGC(d, pm, 0, NULL);
        XSetForeground(d, gc, 0x000000);
        XFillRectangle(d, pm, gc, 0, 0, 48, 48);
        XSetForeground(d, gc, 0xFFFFFF);
        XSetBackground(d, gc, 0x112233);
        XmbDrawString(d, pm, fs, gc, 2, 12, "A", 1);
        XwcDrawString(d, pm, fs, gc, 14, 12, L"B", 1);
        Xutf8DrawString(d, pm, fs, gc, 26, 12, "C", 1);
        XmbDrawImageString(d, pm, fs, gc, 2, 26, "D", 1);
        XwcDrawImageString(d, pm, fs, gc, 14, 26, L"E", 1);
        Xutf8DrawImageString(d, pm, fs, gc, 26, 26, "F", 1);

        XmbTextItem mbti = { (char *)"G", 1, 0, fs };
        XwcTextItem wcti = { (wchar_t *)L"H", 1, 0, fs };
        XmbDrawText(d, pm, gc, 2, 40, &mbti, 1);
        XwcDrawText(d, pm, gc, 14, 40, &wcti, 1);
        Xutf8DrawText(d, pm, gc, 26, 40, &mbti, 1);
        XSync(d, False);

        XImage *im = XGetImage(d, pm, 0, 0, 48, 48, AllPlanes, ZPixmap);
        int any_bg = 0;
        if (im) {
            for (int y = 14; y < 30; y++)
                for (int x = 2; x < 12; x++)
                    if ((XGetPixel(im, x, y) & 0xFFFFFFUL) == 0x112233) any_bg = 1;
            XDestroyImage(im);
        }
        printf("fs.draw_bg=%d\n", any_bg);
        XFreeGC(d, gc);
        XFreePixmap(d, pm);
        XFreeFontSet(d, fs);
    }
}

static void check_16bit_and_gexpose(Display *d, Window root, int s)
{
    int depth = DefaultDepth(d, s);
    Pixmap pm = XCreatePixmap(d, root, 32, 32, depth);
    GC gc = XCreateGC(d, pm, 0, NULL);

    /* 16-bit text metrics & drawing */
    XFontStruct *fs = XLoadQueryFont(d, "fixed");
    if (fs) {
        XChar2b s16[2] = { { 0, 'A' }, { 0, 'B' } };
        int w16 = XTextWidth16(fs, s16, 2);
        int dir = 0, asc = 0, desc = 0;
        XCharStruct ov = {0};
        XTextExtents16(fs, s16, 2, &dir, &asc, &desc, &ov);
        XSetFont(d, gc, fs->fid);
        XSetForeground(d, gc, 0xFFFFFF);
        XSetBackground(d, gc, 0x334455);
        XDrawString16(d, pm, gc, 2, 14, s16, 2);
        XDrawImageString16(d, pm, gc, 2, 28, s16, 2);
        printf("text16=%d,%d\n", w16 > 0, ov.width == w16);
        XFreeFont(d, fs);
    }

    /* XCopyArea clipped out-of-bounds source emits GraphicsExpose */
    XSync(d, True);
    XSetGraphicsExposures(d, gc, True);
    XCopyArea(d, pm, pm, gc, 24, 0, 16, 16, 0, 0);
    XSync(d, False);
    XEvent ev;
    int got_ge = XCheckTypedEvent(d, GraphicsExpose, &ev);
    printf("copy.gexpose=%d\n", got_ge);

    XFreeGC(d, gc);
    XFreePixmap(d, pm);
}

int main(void)
{
    setlocale(LC_ALL, "C");
    Display *d = XOpenDisplay(NULL);
    if (!d) return 77;
    XSetErrorHandler(err_handler);
    int s = DefaultScreen(d);
    Window root = RootWindow(d, s);

    check_screen_display(d, s);
    check_window_cursor_cmap(d, root, s);
    check_events_locale_hooks(d, root);
    check_om_oc_multibyte(d, root, s);
    check_16bit_and_gexpose(d, root, s);

    XCloseDisplay(d);
    return 0;
}
