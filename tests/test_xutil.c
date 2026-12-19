/* test_xutil.c — Xlib utility APIs the other tests did not reach: colours,
 * bitmap files, text properties and input-context values.  Needs a
 * compositor (run by `meson test` through tests/with-compositor.sh). */
#define _GNU_SOURCE
#include "mw_safe.h"
#include "mw_event.h"
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/Xatom.h>
#include <X11/Xlocale.h>
#include <X11/XKBlib.h>

#include <locale.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <wchar.h>

#include "harness.h"

/* TrueColor: a pixel is its colour, XQueryColor reads it back, and storing
 * into the (read-only) default colormap changes nothing. */
static void check_colours(Display *d)
{

    Colormap cm = XDefaultColormap(d, XDefaultScreen(d));
    XColor c = { .red = 0x1200, .green = 0x3400, .blue = 0x5600 };
    CHECK(XAllocColor(d, cm, &c));
    XColor q = { .pixel = c.pixel };
    XQueryColor(d, cm, &q);
    CHECK((q.red >> 8) == 0x12 && (q.green >> 8) == 0x34 && (q.blue >> 8) == 0x56);

    XColor s = { .pixel = c.pixel, .red = 0xffff, .green = 0, .blue = 0,
                 .flags = DoRed | DoGreen | DoBlue };
    XStoreColor(d, cm, &s);
    XStoreColors(d, cm, &s, 1);
    XQueryColor(d, cm, &q);
    CHECK((q.red >> 8) == 0x12 && (q.green >> 8) == 0x34);

    XColor exact, screen;
    CHECK(XLookupColor(d, cm, "navy", &exact, &screen));
    CHECK(exact.red == 0 && exact.green == 0 && (exact.blue >> 8) == 0x80);
    CHECK(XParseColor(d, cm, "#102030", &exact));
    CHECK((exact.red >> 8) == 0x10 && (exact.blue >> 8) == 0x30);
    CHECK(XParseColor(d, cm, "rgb:ff/80/00", &exact));
    CHECK((exact.red >> 8) == 0xff && (exact.green >> 8) == 0x80);
    CHECK(!XParseColor(d, cm, "not-a-colour-name", &exact));
 }

/* XWriteBitmapFile and XReadBitmapFile round-trip a pattern, and
 * XReadBitmapFileData reads the same bits without a display. */
static void check_bitmap_files(Display *d, Window root)
{
    char dir[] = "/tmp/opencode-xbm-XXXXXX", path[256];
    if (!mkdtemp(dir)) { CHECK(!"mkdtemp"); return; }
    snprintf(path, sizeof path, "%s/pat.xbm", dir);

    /* 10x3: a diagonal, with bits past the first byte. */
    static const unsigned char bits[] = { 0x01, 0x02, 0x02, 0x00, 0x04, 0x00 };
    Pixmap bm = XCreateBitmapFromData(d, root, (const char *)bits, 10, 3);
    CHECK(bm != None);
    CHECK(XWriteBitmapFile(d, path, bm, 10, 3, 4, 1) == BitmapSuccess);

    unsigned int w = 0, h = 0;
    int xh = -1, yh = -1;
    unsigned char *__single data = NULL;
    CHECK(XReadBitmapFileData(path, &w, &h, &data, &xh, &yh) == BitmapSuccess);
    CHECK(w == 10 && h == 3 && xh == 4 && yh == 1);
    CHECK(data && data[0] == 0x01);
    if (data) {
        Pixmap from_data = XCreateBitmapFromData(d, root, (const char *)data, 10, 3);
        CHECK(from_data != None);
        XImage *__single dim = XGetImage(d, from_data, 0, 0, 10, 3, 1, XYPixmap);
        CHECK(dim && XGetPixel(dim, 0, 0) && XGetPixel(dim, 9, 0) &&
              XGetPixel(dim, 1, 1) && XGetPixel(dim, 2, 2) && !XGetPixel(dim, 1, 0));
        if (dim) XDestroyImage(dim);
        XFreePixmap(d, from_data);
        XFree(data);
    }

    Pixmap back = None;
    CHECK(XReadBitmapFile(d, root, path, &w, &h, &back, &xh, &yh) == BitmapSuccess);
    CHECK(back != None && w == 10 && h == 3);
    if (back) {
        XImage *__single im = XGetImage(d, back, 0, 0, 10, 3, 1, XYPixmap);
        /* Row 0: bits 0 and 9; row 1: bit 1; row 2: bit 2. */
        CHECK(im && XGetPixel(im, 0, 0) && XGetPixel(im, 9, 0) &&
              XGetPixel(im, 1, 1) && XGetPixel(im, 2, 2) && !XGetPixel(im, 1, 0));
        if (im) XDestroyImage(im);
        XFreePixmap(d, back);
    }
    XFreePixmap(d, bm);

    CHECK(XReadBitmapFileData("/nonexistent/x.xbm", &w, &h, &data, NULL, NULL)
          == BitmapOpenFailed);
    snprintf(path, sizeof path, "%s/bad.xbm", dir);
    FILE *__single f = ((FILE *__single)(fopen(path, "w")));
    if (f) { fputs("this is not an xbm\n", f); fclose(f); }
    CHECK(XReadBitmapFileData(path, &w, &h, &data, NULL, NULL) == BitmapFileInvalid);

    unlink(path);
    snprintf(path, sizeof path, "%s/pat.xbm", dir);
    unlink(path);
    rmdir(dir);
 }

/* Text properties round-trip through every list API, Latin-1 as STRING and
 * anything else as UTF8_STRING or COMPOUND_TEXT. */
static void check_text_properties(Display *d)
{
    char latin0[] = "caf\xc3\xa9", latin1[] = "two";        /* UTF-8 input */
    char *__null_terminated latin[2];
    latin[0] = mw_xlib_cstr(latin0);
    latin[1] = mw_xlib_cstr(latin1);
    const char *__null_terminated latin0t = latin[0];
    static const char wide_src[] = "\xe4\xbd\xa0\xe5\xa5\xbd";  /* 你好 */
    XTextProperty tp;
    char **__single _Nullable out = NULL;
    int n = 0;

    CHECK(Xutf8TextListToTextProperty(d, latin, 2, XStdICCTextStyle, &tp) == Success);
    CHECK(tp.encoding == XA_STRING && tp.format == 8);
    CHECK(tp.nitems == 8 &&
          mw_xlib_text_bytes(tp.value, tp.nitems)[3] == 0xe9);      /* Latin-1, not UTF-8 */
    CHECK(Xutf8TextPropertyToTextList(d, &tp, &out, &n) == Success);
    {
        char *__single *__bidi_indexable ov =
            (out && n > 0) ? mw_xlib_strlist_view(out, (size_t)n) : NULL;
        CHECK(n == 2 && out && ov && ov[0] && ov[1] &&
              strcmp(mw_xlib_cstr(ov[0]), latin0t) == 0 &&
              strcmp(mw_xlib_cstr(ov[1]), "two") == 0);
    }
    if (out) XFreeStringList(mw_xlib_strlist(out));
    out = NULL;
    XFree(tp.value);

    char *__null_terminated cjk[1];
    cjk[0] = mw_abi_cstr(wide_src);
    CHECK(Xutf8TextListToTextProperty(d, cjk, 1, XUTF8StringStyle, &tp) == Success);
    CHECK(tp.encoding == XInternAtom(d, "UTF8_STRING", False));
    CHECK(Xutf8TextPropertyToTextList(d, &tp, &out, &n) == Success);
    {
        char *__single *__bidi_indexable ov =
            (out && n > 0) ? mw_xlib_strlist_view(out, (size_t)n) : NULL;
        CHECK(n == 1 && out && ov && ov[0] &&
              strcmp(mw_xlib_cstr(ov[0]), wide_src) == 0);
    }
    if (out) XFreeStringList(mw_xlib_strlist(out));
    out = NULL;
    XFree(tp.value);

    CHECK(XmbTextListToTextProperty(d, cjk, 1, XStdICCTextStyle, &tp) >= Success);
    CHECK(tp.encoding != XA_STRING);                 /* not representable */
    CHECK(XmbTextPropertyToTextList(d, &tp, &out, &n) >= Success);
    {
        char *__single *__bidi_indexable ov =
            (out && n > 0) ? mw_xlib_strlist_view(out, (size_t)n) : NULL;
        CHECK(n == 1 && out && ov && ov[0] &&
              strcmp(mw_xlib_cstr(ov[0]), wide_src) == 0);
    }
    if (out) XFreeStringList(mw_xlib_strlist(out));
    out = NULL;
    XFree(tp.value);

    wchar_t w1[] = L"wide \u00e9";
    wchar_t *wl[] = { w1 };
    wchar_t **__single _Nullable wout = NULL;
    CHECK(XwcTextListToTextProperty(d, wl, 1, XStdICCTextStyle, &tp) >= Success);
    CHECK(XwcTextPropertyToTextList(d, &tp, &wout, &n) >= Success);
    int wok = (n == 1 && wout != NULL);
    if (wok) {
        wchar_t *__single *__bidi_indexable wv =
            mw_xlib_wcs_list_view(wout, (size_t)n);
        wchar_t *ws = wv[0];
        wok = ws != NULL;
        if (ws) {
            const wchar_t *__bidi_indexable wsv = mw_xlib_wcs_view(ws);
            const wchar_t *__bidi_indexable w1v = mw_xlib_wcs_view(w1);
            if (!wsv || !w1v) {
                wok = 0;
            } else {
                for (int i = 0; wok && i < 8; i++) {
                    wchar_t a = wsv[i];
                    wchar_t b = w1v[i];
                    if (a != b) wok = 0;
                    else if (a == 0) break;
                }
            }
        }
    }
    CHECK(wok);
    if (wout) XwcFreeStringList(mw_xlib_wcslist(wout));
    XFree(tp.value);

    /* The Xlib-classic pair. */
    char plain0[] = "alpha", plain1[] = "beta";
    char *__null_terminated plain[2];
    plain[0] = mw_xlib_cstr(plain0);
    plain[1] = mw_xlib_cstr(plain1);
    CHECK(XStringListToTextProperty(plain, 2, &tp));
    CHECK(XTextPropertyToStringList(&tp, &out, &n));
    {
        char *__single *__bidi_indexable ov =
            (out && n > 0) ? mw_xlib_strlist_view(out, (size_t)n) : NULL;
        CHECK(n == 2 && out && ov && ov[1] &&
              strcmp(mw_xlib_cstr(ov[1]), "beta") == 0);
    }
    if (out) XFreeStringList(mw_xlib_strlist(out));
    XFree(tp.value);
}


/* An input context takes and reports its values. */
static void check_ic_values(Display *d, Window w)
{

    XIM im = XOpenIM(d, NULL, NULL, NULL);
    CHECK(im != NULL);
    if (!im) return;
    XIC ic = XCreateIC(im, XNInputStyle, XIMPreeditNothing | XIMStatusNothing,
                       XNClientWindow, w, NULL);
    CHECK(ic != NULL);
    if (!ic) { XCloseIM(im); return; }

    CHECK(XSetICValues(ic, XNFocusWindow, w, NULL) == NULL);
    Window focus = None;
    CHECK(XGetICValues(ic, XNFocusWindow, &focus, NULL) == NULL);
    CHECK(focus == w);

    XPoint spot = { 12, 34 };
    XVaNestedList __single pre = XVaCreateNestedList(0, XNSpotLocation, &spot, NULL);
    CHECK(XSetICValues(ic, XNPreeditAttributes, pre, NULL) == NULL);
    XFree(pre);

    XIMStyle style = 0;
    CHECK(XGetICValues(ic, XNInputStyle, &style, NULL) == NULL);
    CHECK(style == (XIMPreeditNothing | XIMStatusNothing));

    /* An unknown attribute is named back, as Xlib does. */
    char *__single _Nullable bad = XSetICValues(ic, "noSuchAttribute", 1, NULL);
    CHECK(bad != NULL &&
          strcmp(mw_xlib_cstr(bad), "noSuchAttribute") == 0);

    XSetICFocus(ic);
    XUnsetICFocus(ic);
    XDestroyIC(ic);
    XCloseIM(im);
}


/* libX11-internal, used by XIM servers (ibus-x11); no public header. */
typedef Bool (*FilterFunc)(Display *, Window, XEvent *, XPointer _Nullable);
void _XRegisterFilterByType(Display *, Window, int, int, FilterFunc, XPointer _Nullable);
void _XRegisterFilterByMask(Display *, Window, unsigned long, FilterFunc, XPointer _Nullable);
void _XUnregisterFilter(Display *, Window, FilterFunc, XPointer _Nullable);

static int filtered;
static Bool count_filter(Display *d, Window w, XEvent *ev,
                         XPointer _Nullable data)
{

    (void)d; (void)w; (void)ev;
    filtered++;
    return data != NULL;
}


/* Registered filters claim matching events in XFilterEvent; others pass. */
static void check_filters(Display *d, Window w)
{

    XKeyEvent keyev = { 0 };
    keyev.type = KeyPress;
    keyev.display = d;
    keyev.window = w;
    XEvent *ev = mw_event_from_member(&keyev);
    CHECK(!XFilterEvent(ev, None));

    XPointer marker = mw_abi_str("filter-marker");
    _XRegisterFilterByType(d, w, KeyPress, KeyRelease, count_filter, marker);
    CHECK(XFilterEvent(ev, None) && filtered == 1);
    keyev.type = ButtonPress;
    CHECK(!XFilterEvent(ev, None) && filtered == 1);        /* out of range */
    keyev.type = KeyRelease;
    CHECK(XFilterEvent(ev, w) && filtered == 2);
    CHECK(!XFilterEvent(ev, w + 1) && filtered == 2);       /* other window */
    _XUnregisterFilter(d, w, count_filter, marker);
    CHECK(!XFilterEvent(ev, None) && filtered == 2);

    /* By mask; a filter returning False lets the event through. */
    _XRegisterFilterByMask(d, w, ExposureMask, count_filter, NULL);
    XExposeEvent exev = { 0 };
    exev.type = Expose;
    exev.display = d;
    exev.window = w;
    ev = mw_event_from_member(&exev);
    CHECK(!XFilterEvent(ev, None) && filtered == 3);
    _XUnregisterFilter(d, w, count_filter, NULL);
}


/* The repeat rate is the compositor's (wl_keyboard.repeat_info), and setting
 * it changes this client's repeat. */
static void check_repeat_rate(Display *d)
{

    unsigned int delay = 0, interval = 0;
    CHECK(XkbGetAutoRepeatRate(d, XkbUseCoreKbd, &delay, &interval));
    CHECK(delay > 0 && interval > 0);
    XkbDescPtr desc = XkbGetKeyboard(d, XkbControlsMask, XkbUseCoreKbd);
    if (desc && desc->ctrls)
        CHECK(desc->ctrls->repeat_delay == delay &&
              desc->ctrls->repeat_interval == interval);
    if (desc) XkbFreeKeyboard(desc, 0, True);

    CHECK(XkbSetAutoRepeatRate(d, XkbUseCoreKbd, 300, 40));
    CHECK(XkbGetAutoRepeatRate(d, XkbUseCoreKbd, &delay, &interval));
    CHECK(delay == 300 && interval == 40);
    CHECK(!XkbSetAutoRepeatRate(d, XkbUseCoreKbd, 300, 0));
 }

/* setlocale changes process-global state; initialize explicitly before threads. */
static void init_test_locale(void)
{
    mw_setlocale(LC_ALL, "C.UTF-8");
}

int main(void)
{
    init_test_locale();
    Display *__single d = ((Display *__single)(XOpenDisplay(NULL)));
    if (!d)
        return mw_no_display();
    Window root = XDefaultRootWindow(d);
    Window w = XCreateSimpleWindow(d, root, 0, 0, 50, 50, 0, 0, 0xffffff);

    check_colours(d);
    check_bitmap_files(d, root);
    check_text_properties(d);
    check_ic_values(d, w);
    check_filters(d, w);
    check_repeat_rate(d);

    XDestroyWindow(d, w);
    XCloseDisplay(d);
    return mw_test_done();
}

