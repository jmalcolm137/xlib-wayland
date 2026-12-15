/* xmb.c — the internationalized text and output-method entry points of
 * libX11 (Xmb/Xwc/Xutf8 drawing, metrics, and XOM/XOC stubs).  Motif's text
 * widgets call these, so they must exist and behave sensibly; we back them
 * with the same font objects and drawing code as the core Xlib API.
 */
#include "mw_safe.h"
#include "internal.h"
#include <X11/Xatom.h>

#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <langinfo.h>
#include <wchar.h>

struct _XOM { Display *_Unchecked _Nullable display; };
struct _XOC { struct _XOM *_Unchecked _Nullable om; };

static MwXFont *fs_font(XFontSet fs) {__unsafe {  return (MwXFont *)fs;  }}

static unsigned int utf8_next(const char **sp, const char *end)
{__unsafe { 
    const unsigned char *__single p = (const unsigned char *)mw_cstr(*sp);
    uint32_t cp = mw_utf8_next(&p, (const unsigned char *)mw_cstr(end));
    *sp = (const char *)p;
    return cp;
 }}

static int utf8_text_width(XFontSet fs, _Xconst char *s, int n)
{__unsafe { 
    MwXFont *__single f = ((MwXFont *__single)(fs_font(fs)));
    if (!f || !f->rfont) return n * 6;
    if (n < 0) n = (int)strlen(s);
    return mw_font_text_width_utf8(f->rfont, s, n);
 }}

static int wc_text_width(XFontSet fs, _Xconst wchar_t *s, int n)
{__unsafe { 
    MwXFont *__single f = ((MwXFont *__single)(fs_font(fs)));
    if (!f || !f->rfont) return n * 6;
    int total = 0;
    for (int i = 0; i < n; i++) total += mw_font_char_width(f->rfont, (unsigned)((const wchar_t *__unsafe_indexable)(s))[i]);
    return total;
 }}

static void mb_draw(Display *d, Drawable dr, XFontSet fs, GC gc,
                    int x, int y, _Xconst char *str, int n, int image)
{__unsafe { 
    /* The fontset names the font, and XDrawString derives everything -- the
     * advance, XTextWidth, the caller's layout -- from the GC's font.  Motif
     * lays a widget's line out from the fontset (its fontList) but draws it
     * with XmbDrawString while the GC still carries some other font, so the
     * two disagreed: the drawn advance came out wider than the measured width,
     * and the widget then erased everything past the measured extent, wiping
     * the tail of every line that ran longer than the (too small) measurement.
     * Borrow the fontset's font for the duration of the draw so the pixels and
     * the metrics always describe the same font. */
    MwXFont *__single ff = ((MwXFont *__single)(gc ? fs_font(fs) : NULL));
    Font     of = 0;
    MwXFont *__single ox = ((MwXFont *__single)(NULL));
    if (ff && ff->rfont) {
        of = gc->font; ox = gc->xfont;
        gc->font = ff->id; gc->xfont = ff;
    }
    mw_draw_utf8(d, dr, gc, x, y, str, n, image);
    if (ff && ff->rfont) { gc->font = of; gc->xfont = ox; }
 }}

/* ------------------------------------------------------------------ Xmb */

void XmbDrawString(Display *d, Drawable dr, XFontSet fs, GC gc, int x, int y,
                   _Xconst char *s, int n)
{__unsafe {  mb_draw(d, dr, fs, gc, x, y, s, n, 0);  }}

void XmbDrawImageString(Display *d, Drawable dr, XFontSet fs, GC gc, int x, int y,
                        _Xconst char *s, int n)
{__unsafe {  mb_draw(d, dr, fs, gc, x, y, s, n, 1);  }}

int XmbTextEscapement(XFontSet fs, _Xconst char *s, int n)
{__unsafe {  return utf8_text_width(fs, s, n);  }}

int XmbTextExtents(XFontSet fs, _Xconst char *s, int n,
                   XRectangle *ink, XRectangle *logical)
{__unsafe { 
    int w = utf8_text_width(fs, s, n);
    MwXFont *__single f = ((MwXFont *__single)(fs_font(fs)));
    int asc = f ? f->ascent : 10, desc = f ? f->descent : 3;
    /* ink and logical are both optional; CDE's DtTerm calls this with a NULL
     * ink and a non-NULL logical, so they must be filled independently. */
    XRectangle e = { 0, (short)-asc, (unsigned short)w,
                     (unsigned short)(asc + desc) };
    if (ink) *ink = e;
    if (logical) *logical = e;
    return w;
 }}

/* Shared tail of the PerCharExtents calls.  The per-character arrays hold
 * nink entries; the overall ink/logical returns are single rectangles.  As in
 * libX11, a buffer too small for every character fails with 0. */
static void per_char_put(XRectangle *ink, XRectangle *logical, int nink,
                         int i, int xoff, int cw, int asc, int desc)
{__unsafe { 
    if (i >= nink) return;
    XRectangle r = { (short)xoff, (short)-asc, (unsigned short)cw,
                     (unsigned short)(asc + desc) };
    if (ink) ((XRectangle *__unsafe_indexable)(ink))[i] = r;
    if (logical) ((XRectangle *__unsafe_indexable)(logical))[i] = r;
 }}

static int per_char_finish(int count, int nink, int width, int asc, int desc,
                           int *num, XRectangle *ink_ret,
                           XRectangle *logical_ret)
{__unsafe { 
    if (num) *num = count;
    XRectangle all = { 0, (short)-asc, (unsigned short)width,
                       (unsigned short)(asc + desc) };
    if (ink_ret) *ink_ret = all;
    if (logical_ret) *logical_ret = all;
    return count > nink ? 0 : 1;
 }}

int XmbTextPerCharExtents(XFontSet fs, _Xconst char *s, int n, XRectangle *ink,
                          XRectangle *logical, int nink, int *num,
                          XRectangle *ink_ret, XRectangle *logical_ret)
{__unsafe { 
    MwXFont *__single f = ((MwXFont *__single)(fs_font(fs)));
    int asc = f ? f->ascent : 10, desc = f ? f->descent : 3;
    int count = 0, xoff = 0;
    const char *__single p = mw_cstr(s), *end = ((const char *)mw_forge((( (const char *__unsafe_indexable)(s)) + ((n < 0 ? (int)strlen(s) : n)))));
    while (p < end) {
        unsigned int ch = utf8_next(&p, end);
        int cw = f && f->rfont ? mw_font_char_width(f->rfont, ch) : 6;
        per_char_put(ink, logical, nink, count, xoff, cw, asc, desc);
        xoff += cw; count++;
    }
    return per_char_finish(count, nink, xoff, asc, desc, num, ink_ret,
                           logical_ret);
 }}

/* ------------------------------------------------------------------ Xwc */

/* Wide text goes through the same UTF-8 path as Xmb, so it is drawn with
 * the fontset's font -- the one XwcTextEscapement measures with. */
static void wc_draw(Display *d, Drawable dr, XFontSet fs, GC gc, int x, int y,
                    _Xconst wchar_t *s, int n, int image)
{__unsafe { 
    if (n <= 0) return;
    char *__single buf = mw_v(malloc((size_t)n * 4 + 1));
    if (!buf) return;
    int o = 0;
    for (int i = 0; i < n; i++)
        o += (int)mw_utf8_put(((unsigned char *)mw_forge((( (unsigned char *__unsafe_indexable)((unsigned char *)buf)) + (o)))), (uint32_t)((const wchar_t *__unsafe_indexable)(s))[i]);
    mb_draw(d, dr, fs, gc, x, y, buf, o, image);
    free(buf);
 }}

void XwcDrawString(Display *d, Drawable dr, XFontSet fs, GC gc, int x, int y,
                   _Xconst wchar_t *s, int n)
{__unsafe {  wc_draw(d, dr, fs, gc, x, y, s, n, 0);  }}

void XwcDrawImageString(Display *d, Drawable dr, XFontSet fs, GC gc, int x, int y,
                        _Xconst wchar_t *s, int n)
{__unsafe {  wc_draw(d, dr, fs, gc, x, y, s, n, 1);  }}

int XwcTextEscapement(XFontSet fs, _Xconst wchar_t *s, int n)
{__unsafe {  return wc_text_width(fs, s, n);  }}

int XwcTextExtents(XFontSet fs, _Xconst wchar_t *s, int n,
                   XRectangle *ink, XRectangle *logical)
{__unsafe { 
    int w = wc_text_width(fs, s, n);
    MwXFont *__single f = ((MwXFont *__single)(fs_font(fs)));
    int asc = f ? f->ascent : 10, desc = f ? f->descent : 3;
    XRectangle e = { 0, (short)-asc, (unsigned short)w,
                     (unsigned short)(asc+desc) };
    if (ink) *ink = e;
    if (logical) *logical = e;
    return w;
 }}

int XwcTextPerCharExtents(XFontSet fs, _Xconst wchar_t *s, int n, XRectangle *ink,
                          XRectangle *logical, int nink, int *num,
                          XRectangle *ink_ret, XRectangle *logical_ret)
{__unsafe { 
    MwXFont *__single f = ((MwXFont *__single)(fs_font(fs)));
    int asc = f ? f->ascent : 10, desc = f ? f->descent : 3, xoff = 0;
    for (int i = 0; i < n; i++) {
        int cw = f && f->rfont ? mw_font_char_width(f->rfont, (unsigned)((const wchar_t *__unsafe_indexable)(s))[i]) : 6;
        per_char_put(ink, logical, nink, i, xoff, cw, asc, desc);
        xoff += cw;
    }
    return per_char_finish(n, nink, xoff, asc, desc, num, ink_ret,
                           logical_ret);
 }}

/* ---------------------------------------------------------------- Xutf8 */

void Xutf8DrawString(Display *d, Drawable dr, XFontSet fs, GC gc, int x, int y,
                     _Xconst char *s, int n)
{__unsafe {  mb_draw(d, dr, fs, gc, x, y, s, n, 0);  }}

void Xutf8DrawImageString(Display *d, Drawable dr, XFontSet fs, GC gc,
                          int x, int y, _Xconst char *s, int n)
{__unsafe {  mb_draw(d, dr, fs, gc, x, y, s, n, 1);  }}

int Xutf8TextEscapement(XFontSet fs, _Xconst char *s, int n)
{__unsafe {  return utf8_text_width(fs, s, n);  }}

int Xutf8TextExtents(XFontSet fs, _Xconst char *s, int n,
                     XRectangle *ink, XRectangle *logical)
{__unsafe {  return XmbTextExtents(fs, s, n, ink, logical);  }}

int Xutf8TextPerCharExtents(XFontSet fs, _Xconst char *s, int n, XRectangle *ink,
                            XRectangle *logical, int nink, int *num,
                            XRectangle *ink_ret, XRectangle *logical_ret)
{__unsafe {  return XmbTextPerCharExtents(fs, s, n, ink, logical, nink, num, ink_ret, logical_ret);  }}

/* XmbResetIC/Xutf8ResetIC/XwcResetIC live in xim.c: resetting an input context
 * also has to tear down the Wayland preedit and flush it as committed text. */

/* ------------------------------------------------------------- OM / OC */

XOM XOpenOM(Display *d, struct _XrmHashBucketRec *db, _Xconst char *res_name,
            _Xconst char *res_class)
{__unsafe { 
    (void)db; (void)res_name; (void)res_class;
    struct _XOM *__single om = ((struct _XOM *__single)(calloc(1, sizeof *om)));
    if (!om) return NULL;
    om->display = d;
    return om;
 }}

Status XCloseOM(XOM om) {__unsafe {  free(om); return 1;  }}
Display *XDisplayOfOM(XOM om) {__unsafe {  return om ? om->display : NULL;  }}
char *XLocaleOfOM(XOM om) {__unsafe {  (void)om; return (char *)"C";  }}
char *XGetOMValues(XOM om, ...) {__unsafe {  (void)om; return NULL;  }}
char *XSetOMValues(XOM om, ...) {__unsafe {  (void)om; return NULL;  }}

XOC XCreateOC(XOM om, ...)
{__unsafe { 
    struct _XOC *__single oc = ((struct _XOC *__single)(calloc(1, sizeof *oc)));
    if (!oc) return NULL;
    oc->om = om;
    return oc;
 }}
void XDestroyOC(XOC oc) {__unsafe {  free(oc);  }}
XOM XOMOfOC(XOC oc) {__unsafe {  return oc ? oc->om : NULL;  }}
char *XGetOCValues(XOC oc, ...) {__unsafe {  (void)oc; return NULL;  }}
char *XSetOCValues(XOC oc, ...) {__unsafe {  (void)oc; return NULL;  }}

/* --------------------------------------------------- wc text properties */

/* As in libX11: the strings NUL-separated, nitems not counting the final
 * NUL, and the encoding by `style` -- XStringStyle is Latin-1 STRING (a
 * character outside it fails the conversion: XNoMemory is not right, so the
 * count of unconvertible characters is returned, as libX11 does);
 * everything else here is UTF8_STRING. */
int XwcTextListToTextProperty(Display *d, wchar_t **list, int count,
                              XICCEncodingStyle style, XTextProperty *tp)
{__unsafe { 
    size_t total = 0;
    for (int i = 0; i < count; i++) total += (((wchar_t * *__unsafe_indexable)(list))[i] ? wcslen(((wchar_t * *__unsafe_indexable)(list))[i]) : 0) * 4 + 1;
    unsigned char *__single buf = ((unsigned char *__single)(calloc(total + 1, 1)));
    if (!buf) return XNoMemory;
    bool latin1 = style == XStringStyle;
    int unconvertible = 0;
    size_t o = 0;
    for (int i = 0; i < count; i++) {
        for (const wchar_t *w = ((wchar_t * *__unsafe_indexable)(list))[i]; w && *w; ({ const wchar_t * __mw_old = (w); (w) = ((const wchar_t *)mw_forge((( (const wchar_t *__unsafe_indexable)(w)) + (1)))); __mw_old; })) {
            unsigned int c = (unsigned int)*w;
            if (latin1) {
                if (c > 0xFF) { c = '?'; unconvertible++; }
                ((unsigned char *__unsafe_indexable)(buf))[o++] = (unsigned char)c;
            } else {
                o += mw_utf8_put(((unsigned char *)mw_forge((( (unsigned char *__unsafe_indexable)(buf)) + (o)))), c);
            }
        }
        if (i + 1 < count) ((unsigned char *__unsafe_indexable)(buf))[o++] = 0;
    }
    tp->value = buf;
    tp->encoding = latin1 ? XA_STRING
                          : (d ? XInternAtom(d, "UTF8_STRING", False) : XA_STRING);
    tp->format = 8;
    tp->nitems = o;
    return unconvertible;
 }}

int XwcTextPropertyToTextList(Display *d, const XTextProperty *tp,
                              wchar_t ***list, int *count)
{__unsafe { 
    if (!tp || !list || !count) return XConverterNotFound;
    if (tp->format != 8 && tp->nitems) return XConverterNotFound;
    bool utf8 = d && tp->encoding == XInternAtom(d, "UTF8_STRING", True);
    /* NUL-separated, and the last string need not end in a NUL (WM_NAME as
     * XStoreName writes it). */
    int n = 1;
    for (unsigned long i = 0; i < tp->nitems; i++) if (((unsigned char *__unsafe_indexable)(tp->value))[i] == 0) n++;
    wchar_t **__single v = ((wchar_t **__single)(calloc((size_t)n + 1, sizeof(wchar_t *))));
    if (!v) return XNoMemory;
    int i = 0;
    unsigned long start = 0;
    for (unsigned long k = 0; k <= tp->nitems; k++) {
        if (k < tp->nitems && ((unsigned char *__unsafe_indexable)(tp->value))[k] != 0) continue;
        if (k == tp->nitems && start == k && k != 0) break;   /* ended in NUL */
        const char *p = ((const char *)mw_forge((( (const char *__unsafe_indexable)((const char *)tp->value)) + (start))));
        const char *end = ((const char *)mw_forge((( (const char *__unsafe_indexable)((const char *)tp->value)) + (k))));
        wchar_t *__single w = ((wchar_t *__single)(calloc((size_t)(k - start) + 1, sizeof(wchar_t))));
        if (!w) { XwcFreeStringList(v); return XNoMemory; }
        int j = 0;
        while (p < end)
            ((wchar_t *__unsafe_indexable)(w))[j++] = utf8 ? (wchar_t)utf8_next(&p, end)
                          : (wchar_t)(unsigned char)*({ const char *__mw_old = (p); (p) = ((const char *)mw_forge((( (const char *__unsafe_indexable)(p)) + (1)))); __mw_old; });      /* Latin-1 */
        ((wchar_t * *__unsafe_indexable)(v))[i++] = w;
        start = k + 1;
    }
    ((wchar_t * *__unsafe_indexable)(v))[i] = NULL;
    *list = v;
    *count = i;
    return Success;
 }}

void XwcFreeStringList(wchar_t **list)
{__unsafe { 
    if (!list) return;
    for (wchar_t **__single p = ((wchar_t **__single)(list)); *p; ({ wchar_t ** __mw_old = (p); (p) = ((wchar_t **)mw_forge((( (wchar_t * *__unsafe_indexable)(p)) + (1)))); __mw_old; })) free(*p);
    free(list);
 }}

void XmbDrawText(Display *d, Drawable dr, GC gc, int x, int y,
                 XmbTextItem *items, int nitems)
{__unsafe { 
    if (!items) return;
    for (int i = 0; i < nitems; i++) {
        x += ((XmbTextItem *__unsafe_indexable)(items))[i].delta;
        if (((XmbTextItem *__unsafe_indexable)(items))[i].font_set && ((XmbTextItem *__unsafe_indexable)(items))[i].chars && ((XmbTextItem *__unsafe_indexable)(items))[i].nchars > 0) {
            XmbDrawString(d, dr, ((XmbTextItem *__unsafe_indexable)(items))[i].font_set, gc, x, y,
                          ((XmbTextItem *__unsafe_indexable)(items))[i].chars, ((XmbTextItem *__unsafe_indexable)(items))[i].nchars);
            x += XmbTextEscapement(((XmbTextItem *__unsafe_indexable)(items))[i].font_set,
                                   ((XmbTextItem *__unsafe_indexable)(items))[i].chars, ((XmbTextItem *__unsafe_indexable)(items))[i].nchars);
        }
    }
 }}

void XwcDrawText(Display *d, Drawable dr, GC gc, int x, int y,
                 XwcTextItem *items, int nitems)
{__unsafe { 
    if (!items) return;
    for (int i = 0; i < nitems; i++) {
        x += ((XwcTextItem *__unsafe_indexable)(items))[i].delta;
        if (((XwcTextItem *__unsafe_indexable)(items))[i].font_set && ((XwcTextItem *__unsafe_indexable)(items))[i].chars && ((XwcTextItem *__unsafe_indexable)(items))[i].nchars > 0) {
            XwcDrawString(d, dr, ((XwcTextItem *__unsafe_indexable)(items))[i].font_set, gc, x, y,
                          ((XwcTextItem *__unsafe_indexable)(items))[i].chars, ((XwcTextItem *__unsafe_indexable)(items))[i].nchars);
            x += XwcTextEscapement(((XwcTextItem *__unsafe_indexable)(items))[i].font_set,
                                   ((XwcTextItem *__unsafe_indexable)(items))[i].chars, ((XwcTextItem *__unsafe_indexable)(items))[i].nchars);
        }
    }
 }}

void Xutf8DrawText(Display *d, Drawable dr, GC gc, int x, int y,
                   XmbTextItem *items, int nitems)
{__unsafe { 
    if (!items) return;
    for (int i = 0; i < nitems; i++) {
        x += ((XmbTextItem *__unsafe_indexable)(items))[i].delta;
        if (((XmbTextItem *__unsafe_indexable)(items))[i].font_set && ((XmbTextItem *__unsafe_indexable)(items))[i].chars && ((XmbTextItem *__unsafe_indexable)(items))[i].nchars > 0) {
            Xutf8DrawString(d, dr, ((XmbTextItem *__unsafe_indexable)(items))[i].font_set, gc, x, y,
                            ((XmbTextItem *__unsafe_indexable)(items))[i].chars, ((XmbTextItem *__unsafe_indexable)(items))[i].nchars);
            x += Xutf8TextEscapement(((XmbTextItem *__unsafe_indexable)(items))[i].font_set,
                                     ((XmbTextItem *__unsafe_indexable)(items))[i].chars, ((XmbTextItem *__unsafe_indexable)(items))[i].nchars);
        }
    }
 }}

char *XLocaleOfFontSet(XFontSet font_set)
{__unsafe { 
    (void)font_set;
    return (char *)"C";
 }}

Bool XContextDependentDrawing(XFontSet font_set) {__unsafe {  (void)font_set; return False;  }}
Bool XContextualDrawing(XFontSet font_set)       {__unsafe {  (void)font_set; return False;  }}
Bool XDirectionalDependentDrawing(XFontSet font_set) {__unsafe {  (void)font_set; return False;  }}

const char *XDefaultString(void) {__unsafe {  return "";  }}

/* ---------------------------------------- multibyte / UTF-8 text properties
 *
 * The Xmb pair takes and returns text in the locale's encoding (UTF-8 in a
 * UTF-8 locale, else Latin-1 bytes); the Xutf8 pair always UTF-8.  On the
 * property side, as in libX11: STRING is Latin-1, and XStdICCTextStyle uses
 * it when every character fits.  Where libX11 would fall back to
 * COMPOUND_TEXT for other characters we use UTF8_STRING (no Compound Text
 * encoder here); COMPOUND_TEXT made only of Latin-1 -- which is just Latin-1
 * bytes -- is produced and read.  Both directions return Success, or the
 * number of characters that could not be converted (replaced by '?'). */

static bool locale_is_utf8(void)
{__unsafe { 
    const char *__single cs = mw_cstr(nl_langinfo(CODESET));
    return cs && (!strcmp(cs, "UTF-8") || !strcmp(cs, "utf8"));
 }}

/* Decode one character of `p` in the given input encoding. */
static unsigned int text_next(const char **p, const char *end, bool utf8)
{__unsafe { 
    if (utf8) return utf8_next(p, end);
    return (unsigned char)*({ const char *__mw_old = (*p); (*p) = ((const char *)mw_forge((( (const char *__unsafe_indexable)(*p)) + (1)))); __mw_old; });
 }}

static int text_list_to_property(Display *d, char **list, int count,
                                 XICCEncodingStyle style, XTextProperty *tp,
                                 bool utf8_in)
{__unsafe { 
    if (!tp) return XNoMemory;
    bool all_latin1 = true;
    size_t total = 1;
    for (int i = 0; i < count; i++) {
        const char *p = ((char * *__unsafe_indexable)(list))[i] ? ((char * *__unsafe_indexable)(list))[i] : "";
        const char *end = ((const char *)mw_forge((( (const char *__unsafe_indexable)(p)) + (strlen(p)))));
        total += (size_t)(end - p) * 4 + 1;
        while (p < end)
            if (text_next(&p, end, utf8_in) > 0xFF) all_latin1 = false;
    }
    bool latin1_out;
    Atom enc;
    switch (style) {
    case XStringStyle:
        latin1_out = true;  enc = XA_STRING; break;
    case XStdICCTextStyle:
        latin1_out = all_latin1;
        enc = all_latin1 ? XA_STRING : XInternAtom(d, "UTF8_STRING", False);
        break;
    case XCompoundTextStyle:
        latin1_out = all_latin1;
        enc = XInternAtom(d, all_latin1 ? "COMPOUND_TEXT" : "UTF8_STRING", False);
        break;
    case XTextStyle:          /* the locale's own encoding */
        latin1_out = !locale_is_utf8();
        enc = latin1_out ? XA_STRING : XInternAtom(d, "UTF8_STRING", False);
        break;
    default:                  /* XUTF8StringStyle */
        latin1_out = false; enc = XInternAtom(d, "UTF8_STRING", False); break;
    }
    unsigned char *__single buf = ((unsigned char *__single)(calloc(total, 1)));
    if (!buf) return XNoMemory;
    int unconvertible = 0;
    size_t o = 0;
    for (int i = 0; i < count; i++) {
        const char *p = ((char * *__unsafe_indexable)(list))[i] ? ((char * *__unsafe_indexable)(list))[i] : "";
        const char *end = ((const char *)mw_forge((( (const char *__unsafe_indexable)(p)) + (strlen(p)))));
        while (p < end) {
            unsigned int c = text_next(&p, end, utf8_in);
            if (latin1_out) {
                if (c > 0xFF) { c = '?'; unconvertible++; }
                ((unsigned char *__unsafe_indexable)(buf))[o++] = (unsigned char)c;
            } else {
                o += mw_utf8_put(((unsigned char *)mw_forge((( (unsigned char *__unsafe_indexable)(buf)) + (o)))), c);
            }
        }
        if (i + 1 < count) ((unsigned char *__unsafe_indexable)(buf))[o++] = 0;
    }
    tp->value = buf;
    tp->encoding = enc;
    tp->format = 8;
    tp->nitems = o;
    return unconvertible;
 }}

static int text_property_to_list(Display *d, const XTextProperty *tp,
                                 char ***list, int *count, bool utf8_out)
{__unsafe { 
    if (!tp || !list || !count) return XConverterNotFound;
    *list = NULL;
    *count = 0;
    if (tp->nitems && (tp->format != 8 || !tp->value)) return XConverterNotFound;
    Atom utf8_atom = d ? XInternAtom(d, "UTF8_STRING", True) : None;
    Atom ct_atom = d ? XInternAtom(d, "COMPOUND_TEXT", True) : None;
    bool utf8_in;
    if (tp->encoding == XA_STRING || (ct_atom && tp->encoding == ct_atom))
        utf8_in = false;               /* Latin-1 (Compound Text's default set) */
    else if (utf8_atom && tp->encoding == utf8_atom)
        utf8_in = true;
    else if (tp->nitems == 0)
        utf8_in = true;
    else
        return XConverterNotFound;

    /* NUL-separated; the last string need not end in a NUL.  A STRING
     * property need not be NUL-terminated at all (a Motif drop's property is
     * exactly the served bytes). */
    int n = 1;
    for (unsigned long i = 0; i < tp->nitems; i++) if (((unsigned char *__unsafe_indexable)(tp->value))[i] == 0) n++;
    char **__single v = ((char **__single)(calloc((size_t)n + 1, sizeof(char *))));
    if (!v) return XNoMemory;
    int i = 0, unconvertible = 0;
    unsigned long start = 0;
    for (unsigned long k = 0; k <= tp->nitems; k++) {
        if (k < tp->nitems && ((unsigned char *__unsafe_indexable)(tp->value))[k] != 0) continue;
        if (k == tp->nitems && start == k && k != 0) break;   /* ended in NUL */
        const char *p = ((const char *)mw_forge((( (const char *__unsafe_indexable)((const char *)tp->value)) + (start))));
        const char *end = ((const char *)mw_forge((( (const char *__unsafe_indexable)((const char *)tp->value)) + (k))));
        unsigned char *__single s = ((unsigned char *__single)(malloc((size_t)(k - start) * 4 + 1)));
        if (!s) { XFreeStringList(v); return XNoMemory; }
        size_t o = 0;
        while (p < end) {
            unsigned int c = text_next(&p, end, utf8_in);
            if (utf8_out) {
                o += mw_utf8_put(((unsigned char *)mw_forge((( (unsigned char *__unsafe_indexable)(s)) + (o)))), c);
            } else {
                if (c > 0xFF) { c = '?'; unconvertible++; }
                ((unsigned char *__unsafe_indexable)(s))[o++] = (unsigned char)c;
            }
        }
        ((unsigned char *__unsafe_indexable)(s))[o] = 0;
        ((char * *__unsafe_indexable)(v))[i++] = (char *)s;
        start = k + 1;
    }
    ((char * *__unsafe_indexable)(v))[i] = NULL;
    *list = v;
    *count = i;
    return unconvertible;
 }}

int XmbTextListToTextProperty(Display *d, char **list, int count,
                              XICCEncodingStyle style, XTextProperty *tp)
{__unsafe {  return text_list_to_property(d, list, count, style, tp, locale_is_utf8());  }}

int Xutf8TextListToTextProperty(Display *d, char **list, int count,
                                XICCEncodingStyle style, XTextProperty *tp)
{__unsafe {  return text_list_to_property(d, list, count, style, tp, true);  }}

int XmbTextPropertyToTextList(Display *d, const XTextProperty *tp, char ***list,
                              int *count)
{__unsafe {  return text_property_to_list(d, tp, list, count, locale_is_utf8());  }}

int Xutf8TextPropertyToTextList(Display *d, const XTextProperty *tp, char ***list,
                                int *count)
{__unsafe {  return text_property_to_list(d, tp, list, count, true);  }}
