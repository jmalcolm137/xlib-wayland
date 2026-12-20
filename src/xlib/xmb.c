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


/* Per-character core-font metrics for Xmb/Xwc/Xutf8 extent queries.  For
 * the built-in fixed font these are the public XFontStruct's per_char cells
 * (6-pixel advance, glyph ink/ascent exactly as Xorg reports); other core
 * fonts still use the struct's table, with a graceful fallback when the
 * fontset is NULL in defensive test calls. */
static void xmb_char_info(MwXFont *_Nullable f, unsigned int cp,
                          XCharStruct *out)
{
    memset(out, 0, sizeof *out);
    if (!f) {
        out->width = 6;
        out->rbearing = 6;
        out->ascent = 10;
        out->descent = 3;
        return;
    }
    XFontStruct *__single _Nullable fs = f->fs;
    if (fs) {
        if (fs->per_char && (int)cp >= (int)fs->min_char_or_byte2 &&
            (int)cp <= (int)fs->max_char_or_byte2) {
            mw_xfont_char_info(fs, cp, out);
        } else {
            *out = fs->max_bounds;
        }
        return;
    }
    int w = f->rfont ? mw_font_char_width(f->rfont, cp) : 0;
    out->width = (short)w;
    out->rbearing = (short)w;
    out->ascent = (short)f->ascent;
    out->descent = (short)f->descent;
}

typedef struct {
    int adv;
    int left, top, right, bottom;
    int asc, desc;
    bool any;
} MwTextBox;

static void box_reset(MwTextBox *b, MwXFont *_Nullable f)
{
    memset(b, 0, sizeof *b);
    b->asc = f ? f->ascent : 10;
    b->desc = f ? f->descent : 3;
}

static void box_add(MwTextBox *b, MwXFont *_Nullable f, unsigned int cp,
                    int pen_x, XRectangle *_Nullable ink_pc,
                    XRectangle *_Nullable log_pc)
{
    XCharStruct cs;
    xmb_char_info(f, cp, &cs);
    int iw = (int)cs.rbearing - (int)cs.lbearing;
    int ih = (int)cs.ascent + (int)cs.descent;
    if (iw < 0) iw = 0;
    if (ih < 0) ih = 0;
    int ix = pen_x + (int)cs.lbearing;
    int iy = -(int)cs.ascent;
    if (ink_pc) {
        ink_pc->x = (short)ix;
        ink_pc->y = (short)iy;
        ink_pc->width = (unsigned short)iw;
        ink_pc->height = (unsigned short)ih;
    }
    if (log_pc) {
        log_pc->x = (short)pen_x;
        log_pc->y = (short)-b->asc;
        log_pc->width = (unsigned short)cs.width;
        log_pc->height = (unsigned short)(b->asc + b->desc);
    }
    if (!b->any) {
        b->left = ix; b->top = iy; b->right = ix + iw; b->bottom = iy + ih;
        b->any = true;
    } else {
        if (ix < b->left) b->left = ix;
        if (ix + iw > b->right) b->right = ix + iw;
        if (iy < b->top) b->top = iy;
        if (iy + ih > b->bottom) b->bottom = iy + ih;
    }
    b->adv += cs.width;
}

static void box_overall(const MwTextBox *b, XRectangle *_Nullable ink,
                        XRectangle *_Nullable log)
{
    if (ink) {
        if (b->any) {
            ink->x = (short)b->left;
            ink->y = (short)b->top;
            ink->width = (unsigned short)(b->right - b->left);
            ink->height = (unsigned short)(b->bottom - b->top);
        } else {
            ink->x = ink->y = 0;
            ink->width = ink->height = 0;
        }
    }
    if (log) {
        log->x = 0;
        log->y = (short)-b->asc;
        log->width = (unsigned short)b->adv;
        log->height = (unsigned short)(b->asc + b->desc);
    }
}

enum MwMetricMode { MW_METRIC_MB = 0, MW_METRIC_UTF8 = 1 };

/* Real libX11's core-font font-set metrics only consume the ASCII part of
 * Xmb/Xutf8 strings: Xmb stops before the first non-ASCII multibyte byte,
 * while Xutf8 skips stray UTF-8 continuation bytes (0x80..0xBF) and stops
 * before a non-ASCII lead byte.  Preserve those truncation rules here. */
static bool metric_next(const char *__bidi_indexable p, size_t *pos,
                        size_t limit, enum MwMetricMode mode,
                        unsigned int *cp)
{
    while (*pos < limit) {
        unsigned char c = (unsigned char)p[*pos];
        if (c < 0x80) {
            *cp = c;
            (*pos)++;
            return true;
        }
        if (mode == MW_METRIC_UTF8 && c >= 0x80 && c < 0xC0) {
            (*pos)++;
            continue;
        }
        return false;
    }
    return false;
}

static MwTextBox metric_box_n(MwXFont *_Nullable f,
                              const char *__sized_by_or_null(n) s, int n,
                              enum MwMetricMode mode)
{
    MwTextBox b;
    box_reset(&b, f);
    if (!s || n <= 0) return b;
    const char *__bidi_indexable p = s;
    size_t pos = 0, limit = (size_t)n;
    int pen = 0;
    unsigned int cp = 0;
    while (metric_next(p, &pos, limit, mode, &cp)) {
        box_add(&b, f, cp, pen, NULL, NULL);
        XCharStruct cs;
        xmb_char_info(f, cp, &cs);
        pen += cs.width;
    }
    return b;
}

static int metric_width_n(MwXFont *_Nullable f,
                          const char *__sized_by_or_null(n) s, int n,
                          enum MwMetricMode mode)
{
    return metric_box_n(f, s, n, mode).adv;
}

static MwTextBox metric_box(MwXFont *_Nullable f,
                            const char *__null_terminated s, int n,
                            enum MwMetricMode mode)
{
    int len = n < 0 ? (int)strlen(s) : n;
    if (len < 0) len = 0;
    return metric_box_n(f, __null_terminated_to_indexable(s), len, mode);
}

static MwTextBox wc_box(MwXFont *_Nullable f,
                        const wchar_t *__counted_by_or_null(n) s, int n)
{
    MwTextBox b;
    box_reset(&b, f);
    if (!s || n <= 0) return b;
    int pen = 0;
    for (int i = 0; i < n; i++) {
        unsigned int cp = (unsigned int)s[i];
        if (cp >= 0x80) continue;   /* core fontset skips unsupported wchars */
        box_add(&b, f, cp, pen, NULL, NULL);
        XCharStruct cs;
        xmb_char_info(f, cp, &cs);
        pen += cs.width;
    }
    return b;
}

static int mb_text_width(XFontSet fs, const char *__null_terminated s, int n)
{
    return metric_box(mw_fontset_xfont(fs), s, n, MW_METRIC_MB).adv;
}

static int utf8_text_width(XFontSet fs, const char *__null_terminated s, int n)
{
    return metric_box(mw_fontset_xfont(fs), s, n, MW_METRIC_UTF8).adv;
}

static int wc_text_width(XFontSet fs, const wchar_t *__counted_by_or_null(n) s, int n)
{
    return wc_box(mw_fontset_xfont(fs), s, n).adv;
}

static void mb_draw(Display *d, Drawable dr, XFontSet fs, GC gc,
                    int x, int y, const char *__sized_by(n) str, int n,
                    enum MwMetricMode mode, int image)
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
    if (!str || n <= 0) return;
    if (!fs) {
        mw_draw_utf8(d, dr, gc, x, y, str, n, image);
        return;
    }
    unsigned char stack[256];
    unsigned char *__bidi_indexable filtered = stack;
    if ((size_t)n > sizeof stack) {
        filtered = malloc((size_t)n);
        if (!filtered) return;
    }
    const char *__bidi_indexable p = str;
    size_t pos = 0;
    int o = 0;
    unsigned int cp = 0;
    while (metric_next(p, &pos, (size_t)n, mode, &cp))
        filtered[o++] = (unsigned char)cp;

    MwXFont *ff = gc ? mw_fontset_xfont(fs) : NULL;
    Font     of = 0;
    MwXFont *ox = NULL;
    if (ff && ff->rfont) {
        of = gc->font; ox = gc->xfont;
        gc->font = ff->id; gc->xfont = ff;
    }
    if (o > 0)
        mw_draw_utf8(d, dr, gc, x, y, (const char *)filtered, o, image);
    if (ff && ff->rfont) { gc->font = of; gc->xfont = ox; }
    if (filtered != stack) free(filtered);
}

/* ------------------------------------------------------------------ Xmb */

void XmbDrawString(Display *d, Drawable dr, XFontSet fs, GC gc, int x, int y,
                   _Xconst char *__null_terminated s, int n)
{  mb_draw(d, dr, fs, gc, x, y, __null_terminated_to_indexable(s), n,
          MW_METRIC_MB, 0);  }

void XmbDrawImageString(Display *d, Drawable dr, XFontSet fs, GC gc, int x, int y,
                        _Xconst char *__null_terminated s, int n)
{  mb_draw(d, dr, fs, gc, x, y, __null_terminated_to_indexable(s), n,
          MW_METRIC_MB, 1);  }

int XmbTextEscapement(XFontSet fs, _Xconst char *__null_terminated s, int n)
{  return mb_text_width(fs, s, n);  }

int XmbTextExtents(XFontSet fs, _Xconst char *__null_terminated s, int n,
                   XRectangle *_Nullable ink, XRectangle *_Nullable logical)
{
    MwTextBox b = metric_box(mw_fontset_xfont(fs), s, n, MW_METRIC_MB);
    box_overall(&b, ink, logical);
    return b.adv;
}

static int metric_per_char_extents(MwXFont *_Nullable f,
                                   const char *__bidi_indexable p, size_t limit,
                                   enum MwMetricMode mode,
                                   XRectangle *__counted_by_or_null(nink) _Nullable ink,
                                   XRectangle *__counted_by_or_null(nink) _Nullable logical,
                                   int nink, int *_Nullable num,
                                   XRectangle *_Nullable ink_ret,
                                   XRectangle *_Nullable logical_ret)
{
    MwTextBox b;
    box_reset(&b, f);
    int count = 0, pen = 0;
    size_t pos = 0;
    unsigned int cp = 0;
    while (metric_next(p, &pos, limit, mode, &cp)) {
        box_add(&b, f, cp, pen, NULL, NULL);
        XCharStruct cs;
        xmb_char_info(f, cp, &cs);
        pen += cs.width;
        count++;
    }
    if (num) *num = count;
    if (count > nink) {
        /* As in libX11, a too-small buffer fails without touching the
         * per-character arrays or overall rectangles, but reports the
         * required character count in *num. */
        return 0;
    }
    XRectangle overall_ink, overall_log;
    box_overall(&b, &overall_ink, &overall_log);
    MwTextBox b2;
    box_reset(&b2, f);
    pos = 0; pen = 0; int idx = 0;
    while (metric_next(p, &pos, limit, mode, &cp)) {
        XRectangle ir, lr;
        box_add(&b2, f, cp, pen, &ir, &lr);
        if (ink && idx < nink) ink[idx] = ir;
        if (logical && idx < nink) logical[idx] = lr;
        XCharStruct cs;
        xmb_char_info(f, cp, &cs);
        pen += cs.width;
        idx++;
    }
    if (ink_ret) *ink_ret = overall_ink;
    if (logical_ret) *logical_ret = overall_log;
    return 1;
}

static int mb_per_char_extents(MwXFont *_Nullable f,
                               const char *__null_terminated s, int n,
                               enum MwMetricMode mode,
                               XRectangle *__counted_by_or_null(nink) _Nullable ink,
                               XRectangle *__counted_by_or_null(nink) _Nullable logical,
                               int nink, int *_Nullable num,
                               XRectangle *_Nullable ink_ret,
                               XRectangle *_Nullable logical_ret)
{
    int len = n < 0 ? (s ? (int)strlen(s) : 0) : n;
    const char *__bidi_indexable p = s ? __null_terminated_to_indexable(s) : "";
    return metric_per_char_extents(f, p, len > 0 ? (size_t)len : 0, mode,
                                   ink, logical, nink, num,
                                   ink_ret, logical_ret);
}

int XmbTextPerCharExtents(XFontSet fs, _Xconst char *__null_terminated s, int n,
                          XRectangle *__counted_by_or_null(nink) _Nullable ink,
                          XRectangle *__counted_by_or_null(nink) _Nullable logical,
                          int nink, int *_Nullable num,
                          XRectangle *_Nullable ink_ret,
                          XRectangle *_Nullable logical_ret)
{
    return mb_per_char_extents(mw_fontset_xfont(fs), s, n, MW_METRIC_MB,
                               ink, logical, nink, num, ink_ret, logical_ret);
}

/* ------------------------------------------------------------------ Xwc */

/* Wide text goes through the same UTF-8 path as Xmb, so it is drawn with
 * the fontset's font -- the one XwcTextEscapement measures with. */
static void wc_draw(Display *d, Drawable dr, XFontSet fs, GC gc, int x, int y,
                    _Xconst wchar_t *__counted_by_or_null(n) s, int n, int image)
{
    if (n <= 0 || !s) return;
    unsigned char *__bidi_indexable buf = malloc((size_t)n + 1);
    if (!buf) return;
    size_t o = 0;
    for (int i = 0; i < n; i++) {
        unsigned int cp = (unsigned int)s[i];
        if (cp < 0x80) buf[o++] = (unsigned char)cp;
    }
    buf[o] = 0;
    mb_draw(d, dr, fs, gc, x, y, (const char *)buf, (int)o,
            MW_METRIC_MB, image);
    free(buf);
}

void XwcDrawString(Display *d, Drawable dr, XFontSet fs, GC gc, int x, int y,
                   _Xconst wchar_t *__counted_by_or_null(n) s, int n)
{  wc_draw(d, dr, fs, gc, x, y, s, n, 0);  }

void XwcDrawImageString(Display *d, Drawable dr, XFontSet fs, GC gc, int x, int y,
                        _Xconst wchar_t *__counted_by_or_null(n) s, int n)
{  wc_draw(d, dr, fs, gc, x, y, s, n, 1);  }

int XwcTextEscapement(XFontSet fs, _Xconst wchar_t *__counted_by_or_null(n) s, int n)
{  return wc_text_width(fs, s, n);  }

int XwcTextExtents(XFontSet fs, _Xconst wchar_t *__counted_by_or_null(n) s, int n,
                   XRectangle *_Nullable ink, XRectangle *_Nullable logical)
{
    MwTextBox b = wc_box(mw_fontset_xfont(fs), s, n);
    box_overall(&b, ink, logical);
    return b.adv;
}

int XwcTextPerCharExtents(XFontSet fs, _Xconst wchar_t *__counted_by_or_null(n) s,
                          int n,
                          XRectangle *__counted_by_or_null(nink) _Nullable ink,
                          XRectangle *__counted_by_or_null(nink) _Nullable logical,
                          int nink, int *_Nullable num,
                          XRectangle *_Nullable ink_ret,
                          XRectangle *_Nullable logical_ret)
{
    MwXFont *_Nullable f = mw_fontset_xfont(fs);
    int count = 0;
    if (s && n > 0)
        for (int i = 0; i < n; i++)
            if ((unsigned int)s[i] < 0x80) count++;
    if (num) *num = count;
    if (count > nink)
        return 0;
    MwTextBox b;
    box_reset(&b, f);
    int pen = 0, idx = 0;
    for (int i = 0; i < n && s; i++) {
        unsigned int cp = (unsigned int)s[i];
        if (cp >= 0x80) continue;
        XRectangle ir, lr;
        box_add(&b, f, cp, pen, &ir, &lr);
        if (ink && idx < nink) ink[idx] = ir;
        if (logical && idx < nink) logical[idx] = lr;
        XCharStruct cs;
        xmb_char_info(f, cp, &cs);
        pen += cs.width;
        idx++;
    }
    box_overall(&b, ink_ret, logical_ret);
    return 1;
}

/* ---------------------------------------------------------------- Xutf8 */

void Xutf8DrawString(Display *d, Drawable dr, XFontSet fs, GC gc, int x, int y,
                     _Xconst char *__null_terminated s, int n)
{  mb_draw(d, dr, fs, gc, x, y, __null_terminated_to_indexable(s), n,
          MW_METRIC_UTF8, 0);  }

void Xutf8DrawImageString(Display *d, Drawable dr, XFontSet fs, GC gc,
                          int x, int y, _Xconst char *__null_terminated s, int n)
{  mb_draw(d, dr, fs, gc, x, y, __null_terminated_to_indexable(s), n,
          MW_METRIC_UTF8, 1);  }

int Xutf8TextEscapement(XFontSet fs, _Xconst char *__null_terminated s, int n)
{  return utf8_text_width(fs, s, n);  }

int Xutf8TextExtents(XFontSet fs, _Xconst char *__null_terminated s, int n,
                     XRectangle *_Nullable ink, XRectangle *_Nullable logical)
{
    MwTextBox b = metric_box(mw_fontset_xfont(fs), s, n, MW_METRIC_UTF8);
    box_overall(&b, ink, logical);
    return b.adv;
}

int Xutf8TextPerCharExtents(XFontSet fs, _Xconst char *__null_terminated s, int n,
                            XRectangle *__counted_by_or_null(nink) _Nullable ink,
                            XRectangle *__counted_by_or_null(nink) _Nullable logical,
                            int nink, int *_Nullable num,
                            XRectangle *_Nullable ink_ret,
                            XRectangle *_Nullable logical_ret)
{
    return mb_per_char_extents(mw_fontset_xfont(fs), s, n, MW_METRIC_UTF8,
                               ink, logical, nink, num, ink_ret, logical_ret);
}

/* XmbResetIC/Xutf8ResetIC/XwcResetIC live in xim.c: resetting an input context
 * also has to tear down the Wayland preedit and flush it as committed text. */

/* ------------------------------------------------------------- OM / OC */

XOM _Nullable XOpenOM(Display *d, struct _XrmHashBucketRec *db,
                      _Xconst char *res_name, _Xconst char *res_class)
{
    (void)db; (void)res_name; (void)res_class;
    struct _XOM *__single om = calloc(1, sizeof *om);
    if (!om) return NULL;
    om->display = d;
    return om;
}

Status XCloseOM(XOM om) {  free(om); return 1;  }
Display *_Nullable XDisplayOfOM(XOM om) {  return om ? om->display : NULL;  }
char *_Nullable XLocaleOfOM(XOM om) {  (void)om; static _Thread_local char loc[] = "C"; return loc;  }
char *_Nullable XGetOMValues(XOM om, ...)
{
    (void)om;
    va_list ap;
    va_start(ap, om);
    const char *__null_terminated key = mw_va_read(&ap, MW_VA_KEY).key;
    va_end(ap);
    return key ? mw_abi_str(key) : NULL;
 }
char *_Nullable XSetOMValues(XOM om, ...)
{
    (void)om;
    va_list ap;
    va_start(ap, om);
    const char *__null_terminated key = mw_va_read(&ap, MW_VA_KEY).key;
    va_end(ap);
    return key ? mw_abi_str(key) : NULL;
 }

XOC _Nullable XCreateOC(XOM om, ...)
{
    /* Real Xlib requires an XNBaseFontName attribute; a missing/null base
     * name leaves no XOC to create.  The varargs are read through the shared
     * audited XIM/Xt varargs block (xim.c), keeping this file escape-free. */
    if (!om) return NULL;
    va_list ap;
    va_start(ap, om);
    const char *__null_terminated base_name = NULL;
    const char *__null_terminated key;
    while ((key = mw_va_read(&ap, MW_VA_KEY).key) != NULL) {
        if (strcmp(key, XNBaseFontName) == 0) {
            const char *__null_terminated base =
                mw_va_read(&ap, MW_VA_KEY).key;
            if (!base) break;
            base_name = base;
        } else {
            break;
        }
    }
    va_end(ap);
    if (!base_name) return NULL;
    struct _XOC *__single oc = calloc(1, sizeof *oc);
    if (!oc) return NULL;
    oc->om = om;
    char *__null_terminated saved = mw_strdup(base_name);
    if (!saved) { free(oc); return NULL; }
    oc->base_font = saved;
    return oc;
}
void XDestroyOC(XOC oc)
{
    if (!oc) return;
    free(oc->base_font);
    free(oc);
 }
XOM _Nullable XOMOfOC(XOC oc) {  return oc ? oc->om : NULL;  }
char *_Nullable XGetOCValues(XOC oc, ...)
{
    va_list ap;
    va_start(ap, oc);
    const char *__null_terminated key = mw_va_read(&ap, MW_VA_KEY).key;
    if (key && strcmp(key, XNBaseFontName) == 0) {
        char *__null_terminated _Nullable *__single out =
            mw_va_read(&ap, MW_VA_CSTR_OUT).cstr_out;
        if (out && oc) *out = oc->base_font;
        va_end(ap);
        return NULL;
    }
    va_end(ap);
    return key ? mw_abi_str(key) : NULL;
 }
char *_Nullable XSetOCValues(XOC oc, ...)
{
    (void)oc;
    va_list ap;
    va_start(ap, oc);
    const char *__null_terminated key = mw_va_read(&ap, MW_VA_KEY).key;
    /* Both XNBaseFontName (read-only) and unknown attributes report the
     * attribute name as the error result in real Xlib. */
    va_end(ap);
    return key ? mw_abi_str(key) : NULL;
 }

/* --------------------------------------------------- wc text properties */

/* The public XTextProperty carries value as a raw unsigned char * plus
 * nitems, with no Safe C bounds annotation in the system header.  The
 * NUL-separated property conversions below use the shared xlib byte/list
 * views and the terminated wide-string contract, keeping indexing checked. */

static size_t wc_len(const wchar_t *__null_terminated _Nullable w)
{
    return w ? wcslen(w) : 0;
}

/* As in libX11: the strings NUL-separated, nitems not counting the final
 * NUL, and the encoding by `style` -- XStringStyle is Latin-1 STRING (a
 * character outside it fails the conversion: XNoMemory is not right, so the
 * count of unconvertible characters is returned, as libX11 does);
 * everything else here is UTF8_STRING. */
static bool locale_is_utf8(void);

int XwcTextListToTextProperty(
    Display *d,
    wchar_t *__null_terminated _Nullable *__counted_by(count) list,
    int count, XICCEncodingStyle style, XTextProperty *tp)
{
    size_t total = 0;
    bool all_latin1 = true;
    for (int i = 0; i < count; i++) {
        const wchar_t *__null_terminated _Nullable w = list[i];
        size_t len = wc_len(w);
        total += len * 4 + 1;
        if (w) {
            const wchar_t *__bidi_indexable wv =
                __null_terminated_to_indexable(w);
            for (size_t k = 0; k < len; k++)
                if ((unsigned int)wv[k] > 0xFF) all_latin1 = false;
        }
    }
    unsigned char *__bidi_indexable buf = calloc(total + 1, 1);
    if (!buf) return XNoMemory;
    bool latin1;
    Atom enc;
    switch (style) {
    case XStringStyle:
        latin1 = true; enc = XA_STRING; break;
    case XStdICCTextStyle:
        latin1 = all_latin1;
        enc = all_latin1 ? XA_STRING : XInternAtom(d, "UTF8_STRING", False);
        break;
    case XCompoundTextStyle:
        latin1 = all_latin1;
        enc = XInternAtom(d, all_latin1 ? "COMPOUND_TEXT" : "UTF8_STRING", False);
        break;
    case XTextStyle:
        latin1 = !locale_is_utf8();
        enc = latin1 ? XA_STRING : XInternAtom(d, "UTF8_STRING", False);
        break;
    default:
        latin1 = false; enc = XInternAtom(d, "UTF8_STRING", False); break;
    }
    int unconvertible = 0;
    size_t o = 0;
    for (int i = 0; i < count; i++) {
        const wchar_t *__null_terminated _Nullable w = list[i];
        if (w) {
            size_t len = wcslen(w);
            const wchar_t *__bidi_indexable wv =
                __null_terminated_to_indexable(w);
            for (size_t k = 0; k < len; k++) {
                unsigned int c = (unsigned int)wv[k];
                if (latin1) {
                    if (c > 0xFF) { c = '?'; unconvertible++; }
                    buf[o++] = (unsigned char)c;
                } else {
                    o += mw_utf8_put(&buf[o], c);
                }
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

int XwcTextPropertyToTextList(
    Display *d, _Xconst XTextProperty *tp,
    wchar_t *__null_terminated *__null_terminated _Nullable *list,
    int *count)
{
    if (!tp || !list || !count) return XConverterNotFound;
    if (tp->format != 8 && tp->nitems) return XConverterNotFound;
    const unsigned char *__bidi_indexable val = mw_xlib_text_bytes(tp->value, tp->nitems);
    bool utf8 = d && tp->encoding == XInternAtom(d, "UTF8_STRING", True);
    /* NUL-separated, and the last string need not end in a NUL (WM_NAME as
     * XStoreName writes it). */
    int n = 1;
    for (unsigned long i = 0; i < tp->nitems; i++)
        if (val[i] == 0) n++;
    wchar_t *__null_terminated _Nullable *__bidi_indexable v =
        calloc((size_t)n + 1, sizeof(wchar_t *));
    if (!v) return XNoMemory;
    int i = 0;
    unsigned long start = 0;
    for (unsigned long k = 0; k <= tp->nitems; k++) {
        if (k < tp->nitems && val[k] != 0) continue;
        if (k == tp->nitems && start == k && k != 0) break;   /* ended in NUL */
        wchar_t *__bidi_indexable w =
            calloc((size_t)(k - start) + 1, sizeof(wchar_t));
        if (!w) {
            for (int q = 0; q < i; q++)
                free(v[q]);
            free(v);
            return XNoMemory;
        }
        size_t off = start;
        int j = 0;
        while (off < k) {
            if (utf8) {
                const unsigned char *__bidi_indexable p = &val[off];
                const unsigned char *__bidi_indexable end = &val[k];
                uint32_t cp = mw_utf8_next(&p, end);
                size_t next = (size_t)(p - val);
                if (next <= off) next = off + 1;
                w[j++] = (wchar_t)cp;
                off = next;
            } else {
                w[j++] = (wchar_t)(unsigned char)val[off++];
            }
        }
        v[i++] = mw_xlib_wcsstr(w);
        start = k + 1;
    }
    v[i] = NULL;
    *list = mw_xlib_wcslist(&v[0]);
    *count = i;
    return Success;
}

void XwcFreeStringList(
    wchar_t *__null_terminated *__null_terminated _Nullable list)
{
    if (!list) return;
    for (wchar_t *__null_terminated *__bidi_indexable p =
             __null_terminated_to_indexable(list); *p; p++)
        free(*p);
    free(list);
 }

void XmbDrawText(Display *d, Drawable dr, GC gc, int x, int y,
                 XmbTextItem *__counted_by_or_null(nitems) items, int nitems)
{
    if (!items) return;
    for (int i = 0; i < nitems; i++) {
        x += items[i].delta;
        if (items[i].font_set && items[i].chars && items[i].nchars > 0) {
            mb_draw(d, dr, items[i].font_set, gc, x, y,
                    items[i].chars, items[i].nchars, MW_METRIC_MB, 0);
            x += metric_width_n(mw_fontset_xfont(items[i].font_set),
                                items[i].chars, items[i].nchars,
                                MW_METRIC_MB);
        }
    }
 }

void XwcDrawText(Display *d, Drawable dr, GC gc, int x, int y,
                 XwcTextItem *__counted_by_or_null(nitems) items, int nitems)
{
    if (!items) return;
    for (int i = 0; i < nitems; i++) {
        x += items[i].delta;
        if (items[i].font_set && items[i].chars && items[i].nchars > 0) {
            wc_draw(d, dr, items[i].font_set, gc, x, y,
                    items[i].chars, items[i].nchars, 0);
            x += wc_text_width(items[i].font_set, items[i].chars,
                               items[i].nchars);
        }
    }
 }

void Xutf8DrawText(Display *d, Drawable dr, GC gc, int x, int y,
                   XmbTextItem *__counted_by_or_null(nitems) items, int nitems)
{
    if (!items) return;
    for (int i = 0; i < nitems; i++) {
        x += items[i].delta;
        if (items[i].font_set && items[i].chars && items[i].nchars > 0) {
            mb_draw(d, dr, items[i].font_set, gc, x, y,
                    items[i].chars, items[i].nchars, MW_METRIC_UTF8, 0);
            x += metric_width_n(mw_fontset_xfont(items[i].font_set),
                                items[i].chars, items[i].nchars,
                                MW_METRIC_UTF8);
        }
    }
 }

char *XLocaleOfFontSet(XFontSet font_set)
{
    (void)font_set;
    static _Thread_local char loc[] = "C";
    return loc;
 }

Bool XContextDependentDrawing(XFontSet font_set) {  (void)font_set; return False;  }
Bool XContextualDrawing(XFontSet font_set)       {  (void)font_set; return False;  }
Bool XDirectionalDependentDrawing(XFontSet font_set) {  (void)font_set; return False;  }

const char *XDefaultString(void) {  return "";  }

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

/* Decode one character at byte offset *off in base[0..limit). */
static unsigned int text_next_at(const unsigned char *__bidi_indexable base,
                                 size_t limit, size_t *off, bool utf8)
{
    if (*off >= limit) return 0;
    if (utf8) {
        const unsigned char *__bidi_indexable p = &base[*off];
        const unsigned char *__bidi_indexable e = &base[limit];
        uint32_t cp = mw_utf8_next(&p, e);
        size_t next = (size_t)(p - base);
        if (next <= *off) next = *off + 1;
        *off = next;
        return cp;
    }
    unsigned char c = base[*off];
    (*off)++;
    return c;
}

static int text_list_to_property(
    Display *d,
    char *__null_terminated _Nullable *__counted_by(count) list, int count,
    XICCEncodingStyle style, XTextProperty *tp, bool utf8_in)
{
    if (!tp) return XNoMemory;
    bool all_latin1 = true;
    size_t total = 1;
    for (int i = 0; i < count; i++) {
        char *__null_terminated _Nullable si = list[i];
        const char *__null_terminated p = si ? si : "";
        size_t len = strlen(p);
        total += len * 4 + 1;
        const unsigned char *__bidi_indexable base =
            (const unsigned char *)__null_terminated_to_indexable(p);
        size_t off = 0;
        while (off < len)
            if (text_next_at(base, len, &off, utf8_in) > 0xFF)
                all_latin1 = false;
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
    unsigned char *__bidi_indexable buf = calloc(total, 1);
    if (!buf) return XNoMemory;
    int unconvertible = 0;
    size_t o = 0;
    for (int i = 0; i < count; i++) {
        char *__null_terminated _Nullable si = list[i];
        const char *__null_terminated p = si ? si : "";
        size_t len = strlen(p);
        const unsigned char *__bidi_indexable base =
            (const unsigned char *)__null_terminated_to_indexable(p);
        size_t off = 0;
        while (off < len) {
            unsigned int c = text_next_at(base, len, &off, utf8_in);
            if (latin1_out) {
                if (c > 0xFF) { c = '?'; unconvertible++; }
                buf[o++] = (unsigned char)c;
            } else {
                o += mw_utf8_put(&buf[o], c);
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

static int text_property_to_list(Display *d, _Xconst XTextProperty *tp,
                                 char **__null_terminated _Nullable *list,
                                 int *_Nullable count,
                                 bool utf8_out)
{
    if (!tp || !list || !count) return XConverterNotFound;
    *list = NULL;
    *count = 0;
    if (tp->nitems && (tp->format != 8 || !tp->value)) return XConverterNotFound;
    const unsigned char *__bidi_indexable val = mw_xlib_text_bytes(tp->value, tp->nitems);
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
    for (unsigned long i = 0; i < tp->nitems; i++)
        if (val[i] == 0) n++;
    char *_Nullable *__bidi_indexable v =
        calloc((size_t)n + 1, sizeof(char *));
    if (!v) return XNoMemory;
    int i = 0, unconvertible = 0;
    unsigned long start = 0;
    for (unsigned long k = 0; k <= tp->nitems; k++) {
        if (k < tp->nitems && val[k] != 0) continue;
        if (k == tp->nitems && start == k && k != 0) break;   /* ended in NUL */
        char *__bidi_indexable s = malloc((size_t)(k - start) * 4 + 1);
        if (!s) {
            for (int q = 0; q < i; q++)
                free(v[q]);
            free(v);
            return XNoMemory;
        }
        size_t o = 0;
        size_t off = start;
        const unsigned char *__single base = &val[0];
        while (off < k) {
            unsigned int c = text_next_at(base, k, &off, utf8_in);
            if (utf8_out) {
                o += mw_utf8_put((unsigned char *)&s[o], c);
            } else {
                if (c > 0xFF) { c = '?'; unconvertible++; }
                s[o++] = (unsigned char)c;
            }
        }
        s[o] = 0;
        v[i++] = s;
        start = k + 1;
    }
    v[i] = NULL;
    *list = mw_xlib_strlist_nullable(&v[0]);
    *count = i;
    return unconvertible;
}

int XmbTextListToTextProperty(
    Display *d, char *__null_terminated _Nullable *__counted_by(count) list,
    int count, XICCEncodingStyle style, XTextProperty *tp)
{  return text_list_to_property(d, list, count, style, tp, locale_is_utf8());  }

int Xutf8TextListToTextProperty(
    Display *d, char *__null_terminated _Nullable *__counted_by(count) list,
    int count, XICCEncodingStyle style, XTextProperty *tp)
{  return text_list_to_property(d, list, count, style, tp, true);  }

int XmbTextPropertyToTextList(Display *d, _Xconst XTextProperty *tp,
                              char **__null_terminated _Nullable *list,
                              int *_Nullable count)
{  return text_property_to_list(d, tp, list, count, locale_is_utf8());  }

int Xutf8TextPropertyToTextList(Display *d, _Xconst XTextProperty *tp,
                                char **__null_terminated _Nullable *list,
                                int *_Nullable count)
{  return text_property_to_list(d, tp, list, count, true);  }
