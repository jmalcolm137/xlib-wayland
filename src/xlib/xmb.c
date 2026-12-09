/* xmb.c — the internationalized text and output-method entry points of
 * libX11 (Xmb/Xwc/Xutf8 drawing, metrics, and XOM/XOC stubs).  Motif's text
 * widgets call these, so they must exist and behave sensibly; we back them
 * with the same font objects and drawing code as the core Xlib API.
 */
#include "internal.h"
#include <X11/Xatom.h>

#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <langinfo.h>
#include <wchar.h>

struct _XOM { Display *display; };
struct _XOC { struct _XOM *om; };

static MwXFont *fs_font(XFontSet fs) { return (MwXFont *)fs; }

/* Decode one UTF-8 character; a malformed or truncated sequence yields
 * U+FFFD and consumes one byte (never reading past `end`). */
static unsigned int utf8_next(const char **sp, const char *end)
{
    const unsigned char *s = (const unsigned char *)*sp;
    const unsigned char *e = (const unsigned char *)end;
    if (s >= e) return 0;
    unsigned int c = *s;
    int n = c < 0x80 ? 0 : (c & 0xE0) == 0xC0 ? 1 : (c & 0xF0) == 0xE0 ? 2
          : (c & 0xF8) == 0xF0 ? 3 : -1;
    if (n < 0 || s + 1 + n > e) { *sp = (const char *)(s + 1); return 0xFFFD; }
    unsigned int v = n == 0 ? c : c & (0x3Fu >> n);
    for (int i = 1; i <= n; i++) {
        if ((s[i] & 0xC0) != 0x80) { *sp = (const char *)(s + 1); return 0xFFFD; }
        v = (v << 6) | (s[i] & 0x3F);
    }
    *sp = (const char *)(s + 1 + n);
    return v;
}

static int utf8_text_width(XFontSet fs, _Xconst char *s, int n)
{
    MwXFont *f = fs_font(fs);
    if (!f || !f->rfont) return n * 6;
    if (n < 0) n = (int)strlen(s);
    return mw_font_text_width_utf8(f->rfont, s, n);
}

static int wc_text_width(XFontSet fs, _Xconst wchar_t *s, int n)
{
    MwXFont *f = fs_font(fs);
    if (!f || !f->rfont) return n * 6;
    int total = 0;
    for (int i = 0; i < n; i++) total += mw_font_char_width(f->rfont, (unsigned)s[i]);
    return total;
}

static void mb_draw(Display *d, Drawable dr, XFontSet fs, GC gc,
                    int x, int y, _Xconst char *str, int n, int image)
{
    /* The fontset names the font, and XDrawString derives everything -- the
     * advance, XTextWidth, the caller's layout -- from the GC's font.  Motif
     * lays a widget's line out from the fontset (its fontList) but draws it
     * with XmbDrawString while the GC still carries some other font, so the
     * two disagreed: the drawn advance came out wider than the measured width,
     * and the widget then erased everything past the measured extent, wiping
     * the tail of every line that ran longer than the (too small) measurement.
     * Borrow the fontset's font for the duration of the draw so the pixels and
     * the metrics always describe the same font. */
    MwXFont *ff = gc ? fs_font(fs) : NULL;
    Font     of = 0;
    MwXFont *ox = NULL;
    if (ff && ff->rfont) {
        of = gc->font; ox = gc->xfont;
        gc->font = ff->id; gc->xfont = ff;
    }
    mw_draw_utf8(d, dr, gc, x, y, str, n, image);
    if (ff && ff->rfont) { gc->font = of; gc->xfont = ox; }
}

/* ------------------------------------------------------------------ Xmb */

void XmbDrawString(Display *d, Drawable dr, XFontSet fs, GC gc, int x, int y,
                   _Xconst char *s, int n)
{ mb_draw(d, dr, fs, gc, x, y, s, n, 0); }

void XmbDrawImageString(Display *d, Drawable dr, XFontSet fs, GC gc, int x, int y,
                        _Xconst char *s, int n)
{ mb_draw(d, dr, fs, gc, x, y, s, n, 1); }

int XmbTextEscapement(XFontSet fs, _Xconst char *s, int n)
{ return utf8_text_width(fs, s, n); }

int XmbTextExtents(XFontSet fs, _Xconst char *s, int n,
                   XRectangle *ink, XRectangle *logical)
{
    int w = utf8_text_width(fs, s, n);
    MwXFont *f = fs_font(fs);
    int asc = f ? f->ascent : 10, desc = f ? f->descent : 3;
    /* ink and logical are both optional; CDE's DtTerm calls this with a NULL
     * ink and a non-NULL logical, so they must be filled independently. */
    XRectangle e = { 0, (short)-asc, (unsigned short)w,
                     (unsigned short)(asc + desc) };
    if (ink) *ink = e;
    if (logical) *logical = e;
    return w;
}

/* Shared tail of the PerCharExtents calls.  The per-character arrays hold
 * nink entries; the overall ink/logical returns are single rectangles.  As in
 * libX11, a buffer too small for every character fails with 0. */
static void per_char_put(XRectangle *ink, XRectangle *logical, int nink,
                         int i, int xoff, int cw, int asc, int desc)
{
    if (i >= nink) return;
    XRectangle r = { (short)xoff, (short)-asc, (unsigned short)cw,
                     (unsigned short)(asc + desc) };
    if (ink) ink[i] = r;
    if (logical) logical[i] = r;
}

static int per_char_finish(int count, int nink, int width, int asc, int desc,
                           int *num, XRectangle *ink_ret,
                           XRectangle *logical_ret)
{
    if (num) *num = count;
    XRectangle all = { 0, (short)-asc, (unsigned short)width,
                       (unsigned short)(asc + desc) };
    if (ink_ret) *ink_ret = all;
    if (logical_ret) *logical_ret = all;
    return count > nink ? 0 : 1;
}

int XmbTextPerCharExtents(XFontSet fs, _Xconst char *s, int n, XRectangle *ink,
                          XRectangle *logical, int nink, int *num,
                          XRectangle *ink_ret, XRectangle *logical_ret)
{
    MwXFont *f = fs_font(fs);
    int asc = f ? f->ascent : 10, desc = f ? f->descent : 3;
    int count = 0, xoff = 0;
    const char *p = s, *end = s + (n < 0 ? (int)strlen(s) : n);
    while (p < end) {
        unsigned int ch = utf8_next(&p, end);
        int cw = f && f->rfont ? mw_font_char_width(f->rfont, ch) : 6;
        per_char_put(ink, logical, nink, count, xoff, cw, asc, desc);
        xoff += cw; count++;
    }
    return per_char_finish(count, nink, xoff, asc, desc, num, ink_ret,
                           logical_ret);
}

/* ------------------------------------------------------------------ Xwc */

/* Wide text goes through the same UTF-8 path as Xmb, so it is drawn with
 * the fontset's font -- the one XwcTextEscapement measures with. */
static void wc_draw(Display *d, Drawable dr, XFontSet fs, GC gc, int x, int y,
                    _Xconst wchar_t *s, int n, int image)
{
    if (n <= 0) return;
    char *buf = malloc((size_t)n * 4 + 1);
    if (!buf) return;
    int o = 0;
    for (int i = 0; i < n; i++) {
        unsigned int c = (unsigned int)s[i];
        if (c > 0x10FFFF || (c >= 0xD800 && c <= 0xDFFF)) c = 0xFFFD;
        if (c < 0x80) buf[o++] = (char)c;
        else if (c < 0x800) { buf[o++] = (char)(0xC0|(c>>6)); buf[o++] = (char)(0x80|(c&0x3F)); }
        else if (c < 0x10000) { buf[o++] = (char)(0xE0|(c>>12)); buf[o++] = (char)(0x80|((c>>6)&0x3F)); buf[o++] = (char)(0x80|(c&0x3F)); }
        else { buf[o++] = (char)(0xF0|(c>>18)); buf[o++] = (char)(0x80|((c>>12)&0x3F)); buf[o++] = (char)(0x80|((c>>6)&0x3F)); buf[o++] = (char)(0x80|(c&0x3F)); }
    }
    mb_draw(d, dr, fs, gc, x, y, buf, o, image);
    free(buf);
}

void XwcDrawString(Display *d, Drawable dr, XFontSet fs, GC gc, int x, int y,
                   _Xconst wchar_t *s, int n)
{ wc_draw(d, dr, fs, gc, x, y, s, n, 0); }

void XwcDrawImageString(Display *d, Drawable dr, XFontSet fs, GC gc, int x, int y,
                        _Xconst wchar_t *s, int n)
{ wc_draw(d, dr, fs, gc, x, y, s, n, 1); }

int XwcTextEscapement(XFontSet fs, _Xconst wchar_t *s, int n)
{ return wc_text_width(fs, s, n); }

int XwcTextExtents(XFontSet fs, _Xconst wchar_t *s, int n,
                   XRectangle *ink, XRectangle *logical)
{
    int w = wc_text_width(fs, s, n);
    MwXFont *f = fs_font(fs);
    int asc = f ? f->ascent : 10, desc = f ? f->descent : 3;
    XRectangle e = { 0, (short)-asc, (unsigned short)w,
                     (unsigned short)(asc+desc) };
    if (ink) *ink = e;
    if (logical) *logical = e;
    return w;
}

int XwcTextPerCharExtents(XFontSet fs, _Xconst wchar_t *s, int n, XRectangle *ink,
                          XRectangle *logical, int nink, int *num,
                          XRectangle *ink_ret, XRectangle *logical_ret)
{
    MwXFont *f = fs_font(fs);
    int asc = f ? f->ascent : 10, desc = f ? f->descent : 3, xoff = 0;
    for (int i = 0; i < n; i++) {
        int cw = f && f->rfont ? mw_font_char_width(f->rfont, (unsigned)s[i]) : 6;
        per_char_put(ink, logical, nink, i, xoff, cw, asc, desc);
        xoff += cw;
    }
    return per_char_finish(n, nink, xoff, asc, desc, num, ink_ret,
                           logical_ret);
}

/* ---------------------------------------------------------------- Xutf8 */

void Xutf8DrawString(Display *d, Drawable dr, XFontSet fs, GC gc, int x, int y,
                     _Xconst char *s, int n)
{ mb_draw(d, dr, fs, gc, x, y, s, n, 0); }

void Xutf8DrawImageString(Display *d, Drawable dr, XFontSet fs, GC gc,
                          int x, int y, _Xconst char *s, int n)
{ mb_draw(d, dr, fs, gc, x, y, s, n, 1); }

int Xutf8TextEscapement(XFontSet fs, _Xconst char *s, int n)
{ return utf8_text_width(fs, s, n); }

int Xutf8TextExtents(XFontSet fs, _Xconst char *s, int n,
                     XRectangle *ink, XRectangle *logical)
{ return XmbTextExtents(fs, s, n, ink, logical); }

int Xutf8TextPerCharExtents(XFontSet fs, _Xconst char *s, int n, XRectangle *ink,
                            XRectangle *logical, int nink, int *num,
                            XRectangle *ink_ret, XRectangle *logical_ret)
{ return XmbTextPerCharExtents(fs, s, n, ink, logical, nink, num, ink_ret, logical_ret); }

/* XmbResetIC/Xutf8ResetIC/XwcResetIC live in xim.c: resetting an input context
 * also has to tear down the Wayland preedit and flush it as committed text. */

/* ------------------------------------------------------------- OM / OC */

XOM XOpenOM(Display *d, struct _XrmHashBucketRec *db, _Xconst char *res_name,
            _Xconst char *res_class)
{
    (void)db; (void)res_name; (void)res_class;
    struct _XOM *om = calloc(1, sizeof *om);
    if (!om) return NULL;
    om->display = d;
    return om;
}

Status XCloseOM(XOM om) { free(om); return 1; }
Display *XDisplayOfOM(XOM om) { return om ? om->display : NULL; }
char *XLocaleOfOM(XOM om) { (void)om; return (char *)"C"; }
char *XGetOMValues(XOM om, ...) { (void)om; return NULL; }
char *XSetOMValues(XOM om, ...) { (void)om; return NULL; }

XOC XCreateOC(XOM om, ...)
{
    struct _XOC *oc = calloc(1, sizeof *oc);
    if (!oc) return NULL;
    oc->om = om;
    return oc;
}
void XDestroyOC(XOC oc) { free(oc); }
XOM XOMOfOC(XOC oc) { return oc ? oc->om : NULL; }
char *XGetOCValues(XOC oc, ...) { (void)oc; return NULL; }
char *XSetOCValues(XOC oc, ...) { (void)oc; return NULL; }

/* --------------------------------------------------- wc text properties */

static size_t utf8_put(unsigned char *o, unsigned int c)
{
    if (c > 0x10FFFF || (c >= 0xD800 && c <= 0xDFFF)) c = 0xFFFD;
    if (c < 0x80) { o[0] = (unsigned char)c; return 1; }
    if (c < 0x800) { o[0] = (unsigned char)(0xC0 | (c >> 6));
                     o[1] = (unsigned char)(0x80 | (c & 0x3F)); return 2; }
    if (c < 0x10000) { o[0] = (unsigned char)(0xE0 | (c >> 12));
                       o[1] = (unsigned char)(0x80 | ((c >> 6) & 0x3F));
                       o[2] = (unsigned char)(0x80 | (c & 0x3F)); return 3; }
    o[0] = (unsigned char)(0xF0 | (c >> 18));
    o[1] = (unsigned char)(0x80 | ((c >> 12) & 0x3F));
    o[2] = (unsigned char)(0x80 | ((c >> 6) & 0x3F));
    o[3] = (unsigned char)(0x80 | (c & 0x3F));
    return 4;
}

/* As in libX11: the strings NUL-separated, nitems not counting the final
 * NUL, and the encoding by `style` -- XStringStyle is Latin-1 STRING (a
 * character outside it fails the conversion: XNoMemory is not right, so the
 * count of unconvertible characters is returned, as libX11 does);
 * everything else here is UTF8_STRING. */
int XwcTextListToTextProperty(Display *d, wchar_t **list, int count,
                              XICCEncodingStyle style, XTextProperty *tp)
{
    size_t total = 0;
    for (int i = 0; i < count; i++) total += (list[i] ? wcslen(list[i]) : 0) * 4 + 1;
    unsigned char *buf = calloc(total + 1, 1);
    if (!buf) return XNoMemory;
    bool latin1 = style == XStringStyle;
    int unconvertible = 0;
    size_t o = 0;
    for (int i = 0; i < count; i++) {
        for (const wchar_t *w = list[i]; w && *w; w++) {
            unsigned int c = (unsigned int)*w;
            if (latin1) {
                if (c > 0xFF) { c = '?'; unconvertible++; }
                buf[o++] = (unsigned char)c;
            } else {
                o += utf8_put(buf + o, c);
            }
        }
        if (i + 1 < count) buf[o++] = 0;
    }
    tp->value = buf;
    tp->encoding = latin1 ? XA_STRING
                          : (d ? XInternAtom(d, "UTF8_STRING", False) : XA_STRING);
    tp->format = 8;
    tp->nitems = o;
    return unconvertible;
}

int XwcTextPropertyToTextList(Display *d, const XTextProperty *tp,
                              wchar_t ***list, int *count)
{
    if (!tp || !list || !count) return XConverterNotFound;
    if (tp->format != 8 && tp->nitems) return XConverterNotFound;
    bool utf8 = d && tp->encoding == XInternAtom(d, "UTF8_STRING", True);
    /* NUL-separated, and the last string need not end in a NUL (WM_NAME as
     * XStoreName writes it). */
    int n = 1;
    for (unsigned long i = 0; i < tp->nitems; i++) if (tp->value[i] == 0) n++;
    wchar_t **v = calloc((size_t)n + 1, sizeof(wchar_t *));
    if (!v) return XNoMemory;
    int i = 0;
    unsigned long start = 0;
    for (unsigned long k = 0; k <= tp->nitems; k++) {
        if (k < tp->nitems && tp->value[k] != 0) continue;
        if (k == tp->nitems && start == k && k != 0) break;   /* ended in NUL */
        const char *p = (const char *)tp->value + start;
        const char *end = (const char *)tp->value + k;
        wchar_t *w = calloc((size_t)(k - start) + 1, sizeof(wchar_t));
        if (!w) { XwcFreeStringList(v); return XNoMemory; }
        int j = 0;
        while (p < end)
            w[j++] = utf8 ? (wchar_t)utf8_next(&p, end)
                          : (wchar_t)(unsigned char)*p++;      /* Latin-1 */
        v[i++] = w;
        start = k + 1;
    }
    v[i] = NULL;
    *list = v;
    *count = i;
    return Success;
}

void XwcFreeStringList(wchar_t **list)
{
    if (!list) return;
    for (wchar_t **p = list; *p; p++) free(*p);
    free(list);
}

void XmbDrawText(Display *d, Drawable dr, GC gc, int x, int y,
                 XmbTextItem *items, int nitems)
{
    if (!items) return;
    for (int i = 0; i < nitems; i++) {
        x += items[i].delta;
        if (items[i].font_set && items[i].chars && items[i].nchars > 0) {
            XmbDrawString(d, dr, items[i].font_set, gc, x, y,
                          items[i].chars, items[i].nchars);
            x += XmbTextEscapement(items[i].font_set,
                                   items[i].chars, items[i].nchars);
        }
    }
}

void XwcDrawText(Display *d, Drawable dr, GC gc, int x, int y,
                 XwcTextItem *items, int nitems)
{
    if (!items) return;
    for (int i = 0; i < nitems; i++) {
        x += items[i].delta;
        if (items[i].font_set && items[i].chars && items[i].nchars > 0) {
            XwcDrawString(d, dr, items[i].font_set, gc, x, y,
                          items[i].chars, items[i].nchars);
            x += XwcTextEscapement(items[i].font_set,
                                   items[i].chars, items[i].nchars);
        }
    }
}

void Xutf8DrawText(Display *d, Drawable dr, GC gc, int x, int y,
                   XmbTextItem *items, int nitems)
{
    if (!items) return;
    for (int i = 0; i < nitems; i++) {
        x += items[i].delta;
        if (items[i].font_set && items[i].chars && items[i].nchars > 0) {
            Xutf8DrawString(d, dr, items[i].font_set, gc, x, y,
                            items[i].chars, items[i].nchars);
            x += Xutf8TextEscapement(items[i].font_set,
                                     items[i].chars, items[i].nchars);
        }
    }
}

char *XLocaleOfFontSet(XFontSet font_set)
{
    (void)font_set;
    return (char *)"C";
}

Bool XContextDependentDrawing(XFontSet font_set) { (void)font_set; return False; }
Bool XContextualDrawing(XFontSet font_set)       { (void)font_set; return False; }
Bool XDirectionalDependentDrawing(XFontSet font_set) { (void)font_set; return False; }

const char *XDefaultString(void) { return ""; }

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
{
    const char *cs = nl_langinfo(CODESET);
    return cs && (!strcmp(cs, "UTF-8") || !strcmp(cs, "utf8"));
}

/* Decode one character of `p` in the given input encoding. */
static unsigned int text_next(const char **p, const char *end, bool utf8)
{
    if (utf8) return utf8_next(p, end);
    return (unsigned char)*(*p)++;
}

static int text_list_to_property(Display *d, char **list, int count,
                                 XICCEncodingStyle style, XTextProperty *tp,
                                 bool utf8_in)
{
    if (!tp) return XNoMemory;
    bool all_latin1 = true;
    size_t total = 1;
    for (int i = 0; i < count; i++) {
        const char *p = list[i] ? list[i] : "";
        const char *end = p + strlen(p);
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
    unsigned char *buf = calloc(total, 1);
    if (!buf) return XNoMemory;
    int unconvertible = 0;
    size_t o = 0;
    for (int i = 0; i < count; i++) {
        const char *p = list[i] ? list[i] : "";
        const char *end = p + strlen(p);
        while (p < end) {
            unsigned int c = text_next(&p, end, utf8_in);
            if (latin1_out) {
                if (c > 0xFF) { c = '?'; unconvertible++; }
                buf[o++] = (unsigned char)c;
            } else {
                o += utf8_put(buf + o, c);
            }
        }
        if (i + 1 < count) buf[o++] = 0;
    }
    tp->value = buf;
    tp->encoding = enc;
    tp->format = 8;
    tp->nitems = o;
    return unconvertible;
}

static int text_property_to_list(Display *d, const XTextProperty *tp,
                                 char ***list, int *count, bool utf8_out)
{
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
    for (unsigned long i = 0; i < tp->nitems; i++) if (tp->value[i] == 0) n++;
    char **v = calloc((size_t)n + 1, sizeof(char *));
    if (!v) return XNoMemory;
    int i = 0, unconvertible = 0;
    unsigned long start = 0;
    for (unsigned long k = 0; k <= tp->nitems; k++) {
        if (k < tp->nitems && tp->value[k] != 0) continue;
        if (k == tp->nitems && start == k && k != 0) break;   /* ended in NUL */
        const char *p = (const char *)tp->value + start;
        const char *end = (const char *)tp->value + k;
        unsigned char *s = malloc((size_t)(k - start) * 4 + 1);
        if (!s) { XFreeStringList(v); return XNoMemory; }
        size_t o = 0;
        while (p < end) {
            unsigned int c = text_next(&p, end, utf8_in);
            if (utf8_out) {
                o += utf8_put(s + o, c);
            } else {
                if (c > 0xFF) { c = '?'; unconvertible++; }
                s[o++] = (unsigned char)c;
            }
        }
        s[o] = 0;
        v[i++] = (char *)s;
        start = k + 1;
    }
    v[i] = NULL;
    *list = v;
    *count = i;
    return unconvertible;
}

int XmbTextListToTextProperty(Display *d, char **list, int count,
                              XICCEncodingStyle style, XTextProperty *tp)
{ return text_list_to_property(d, list, count, style, tp, locale_is_utf8()); }

int Xutf8TextListToTextProperty(Display *d, char **list, int count,
                                XICCEncodingStyle style, XTextProperty *tp)
{ return text_list_to_property(d, list, count, style, tp, true); }

int XmbTextPropertyToTextList(Display *d, const XTextProperty *tp, char ***list,
                              int *count)
{ return text_property_to_list(d, tp, list, count, locale_is_utf8()); }

int Xutf8TextPropertyToTextList(Display *d, const XTextProperty *tp, char ***list,
                                int *count)
{ return text_property_to_list(d, tp, list, count, true); }
