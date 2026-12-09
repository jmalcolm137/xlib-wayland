/* xft.c — a small Xft implementation over the shim's own font path.
 *
 * Xft normally draws through the X Render extension: it uploads glyphs to the
 * server and composites them.  The shim rasterises text with
 * FreeType/fontconfig/cairo (see src/raster/raster_cairo.c) and implements the
 * Render extension on that same backend (src/xlib/render.c), so the Xft entry
 * points Motif uses are served from the raster font path through the mw_xft_*
 * bridge and the Render-level picture entry points hand out real Render
 * pictures.  The public structures (XftFont, XftColor, XftDraw) match Xft's
 * headers, so callers see the same ABI.
 *
 * This is deliberately a subset: it covers what a Motif application calls to
 * draw and measure strings, plus the picture accessors Render-drawing clients
 * (xclock's clock face, for one) use, and the Render-level glyph entry points
 * Pango's Xft renderer calls.  It does not upload glyphs to a server; those
 * Render-level entry points draw through the destination picture's drawable on
 * the same raster path.
 */
#pragma GCC visibility push(default)
#include <X11/Xft/Xft.h>
#include <X11/extensions/Xrender.h>
#pragma GCC visibility pop
#include <fontconfig/fcprivate.h>

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "xftbridge.h"
#include "utf8.h"

struct _XftDraw {
    Display    *dpy;
    Drawable    drawable;
    Visual     *visual;      /* for the Render picture format, or NULL */
    Colormap    colormap;
    int         subwindow_mode;
    Picture     picture;     /* cached XftDrawPicture(), None until asked */
    Picture     src_picture; /* cached XftDrawSrcPicture(), None until asked */
    unsigned long src_pixel; /* colour the cached source was built for */
    XRectangle *clip;        /* rectangles in drawable coordinates, or NULL */
    int         nclip;
};

/* The public XftFont is the first member so an XftFont* can be cast to this. */
typedef struct {
    XftFont pub;
    void   *raster;
    int     ref;
} MwXftFont;

static unsigned xft_argb(const XftColor *c)
{
    unsigned a = c->color.alpha >> 8;
    unsigned r = c->color.red   >> 8;
    unsigned g = c->color.green >> 8;
    unsigned b = c->color.blue  >> 8;
    if (!a) a = 0xff;                       /* unset alpha means opaque */
    if (!r && !g && !b) {                   /* caller set only the pixel */
        unsigned long px = c->pixel & 0xffffff;
        r = (unsigned)(px >> 16) & 0xff;
        g = (unsigned)(px >> 8) & 0xff;
        b = (unsigned)px & 0xff;
    }
    return (a << 24) | (r << 16) | (g << 8) | b;
}

/* ------------------------------------------------ character conversion */

static int utf8_put(unsigned int c, char *o)
{
    return (int)mw_utf8_put((unsigned char *)o, c);
}

/* Convert 8/16/32-bit characters to UTF-8.  The 8-bit form is Latin-1. */
static char *to_utf8(const void *s, int len, int bits, int *out_len)
{
    *out_len = 0;
    if (len < 0 || len > INT_MAX / 4 - 1) return NULL;
    if (bits == 8) {
        char *o = malloc((size_t)len * 2 + 1);
        if (!o) return NULL;
        int n = 0;
        for (int i = 0; i < len; i++)
            n += utf8_put(((const unsigned char *)s)[i], o + n);
        o[n] = 0; *out_len = n;
        return o;
    }
    char *o = malloc((size_t)len * 4 + 1);
    if (!o) return NULL;
    int n = 0;
    for (int i = 0; i < len; i++) {
        unsigned int c = (bits == 16) ? ((const unsigned short *)s)[i]
                                      : ((const unsigned int *)s)[i];
        n += utf8_put(c, o + n);
    }
    o[n] = 0; *out_len = n;
    return o;
}

/* UTF-16 of len bytes to UCS-4; NULL on malformed input. */
static FcChar32 *utf16_to_ucs4(const FcChar8 *s, FcEndian endian, int len,
                               int *n)
{
    *n = 0;
    if (!s || len < 0) return NULL;
    FcChar32 *u = malloc(((size_t)len / 2 + 1) * sizeof *u);
    if (!u) return NULL;
    while (len > 1) {
        int used = FcUtf16ToUcs4(s, endian, &u[*n], len);
        if (used <= 0) { free(u); *n = 0; return NULL; }
        (*n)++;
        s += used;
        len -= used;
    }
    return u;
}

static char *utf16_to_utf8(const FcChar8 *s, FcEndian endian, int len,
                           int *out_len)
{
    int n;
    FcChar32 *u = utf16_to_ucs4(s, endian, len, &n);
    *out_len = 0;
    if (!u) return NULL;
    char *o = to_utf8(u, n, 32, out_len);
    free(u);
    return o;
}

/* ------------------------------------------------------------- draws */

XftDraw *XftDrawCreate(Display *dpy, Drawable drawable, Visual *visual,
                       Colormap colormap)
{
    XftDraw *d = calloc(1, sizeof *d);
    if (d) {
        d->dpy = dpy;
        d->drawable = drawable;
        d->visual = visual;
        d->colormap = colormap;
        d->subwindow_mode = ClipByChildren;
    }
    return d;
}

XftDraw *XftDrawCreateBitmap(Display *dpy, Pixmap bitmap)
{ return XftDrawCreate(dpy, bitmap, NULL, None); }

XftDraw *XftDrawCreateAlpha(Display *dpy, Pixmap pixmap, int depth)
{
    (void)depth;
    return XftDrawCreate(dpy, pixmap, NULL, None);
}

static void drop_pictures(XftDraw *draw)
{
    if (draw->picture)     XRenderFreePicture(draw->dpy, draw->picture);
    if (draw->src_picture) XRenderFreePicture(draw->dpy, draw->src_picture);
    draw->picture = draw->src_picture = None;
}

/* The cached pictures name the old drawable; the clip carries over. */
void XftDrawChange(XftDraw *draw, Drawable drawable)
{
    if (!draw) return;
    if (draw->picture) {
        XRenderFreePicture(draw->dpy, draw->picture);
        draw->picture = None;
    }
    draw->drawable = drawable;
}

Display *XftDrawDisplay(XftDraw *draw) { return draw ? draw->dpy : NULL; }
Drawable XftDrawDrawable(XftDraw *draw) { return draw ? draw->drawable : None; }
Colormap XftDrawColormap(XftDraw *draw) { return draw ? draw->colormap : None; }
Visual *XftDrawVisual(XftDraw *draw) { return draw ? draw->visual : NULL; }

void XftDrawSetSubwindowMode(XftDraw *draw, int mode)
{
    if (!draw || mode == draw->subwindow_mode) return;
    draw->subwindow_mode = mode;
    if (draw->picture) {
        XRenderPictureAttributes pa;
        pa.subwindow_mode = mode;
        XRenderChangePicture(draw->dpy, draw->picture, CPSubwindowMode, &pa);
    }
}

void XftDrawDestroy(XftDraw *draw)
{
    if (!draw) return;
    drop_pictures(draw);
    free(draw->clip);
    free(draw);
}

void XftDrawRect(XftDraw *draw, _Xconst XftColor *color, int x, int y,
                 unsigned int width, unsigned int height)
{
    if (!draw || !color) return;
    mw_xft_fill_rect(draw->dpy, draw->drawable, x, y, width, height,
                     xft_argb(color), draw->clip, draw->nclip);
}

Bool XftDrawSetClip(XftDraw *draw, Region r)
{
    if (!draw) return False;
    free(draw->clip);
    draw->clip = NULL;
    draw->nclip = 0;
    if (!r) return True;
    /* A Region's rectangles are private; its bounding box is all a caller can
     * ask for portably.  Motif clips to single rectangles in practice. */
    XRectangle box;
    XClipBox(r, &box);
    draw->clip = malloc(sizeof box);
    if (!draw->clip) return False;
    draw->clip[0] = box;
    draw->nclip = 1;
    return True;
}

Bool XftDrawSetClipRectangles(XftDraw *draw, int xOrigin, int yOrigin,
                              _Xconst XRectangle *rects, int n)
{
    if (!draw) return False;
    free(draw->clip);
    draw->clip = NULL;
    draw->nclip = 0;
    if (!rects || n <= 0) return True;
    draw->clip = malloc(sizeof(XRectangle) * (size_t)n);
    if (!draw->clip) return False;
    for (int i = 0; i < n; i++) {
        draw->clip[i] = rects[i];
        draw->clip[i].x = (short)(draw->clip[i].x + xOrigin);
        draw->clip[i].y = (short)(draw->clip[i].y + yOrigin);
    }
    draw->nclip = n;
    return True;
}

static void draw_string(XftDraw *draw, _Xconst XftColor *color, XftFont *pub,
                        int x, int y, const void *s, int len, int bits)
{
    if (!draw || !color || !pub || len <= 0) return;
    const char *u = s;
    int n = len;
    char *conv = NULL;
    if (bits) { conv = to_utf8(s, len, bits, &n); if (!conv) return; u = conv; }
    mw_xft_draw_utf8(draw->dpy, draw->drawable, ((MwXftFont *)pub)->raster,
                     x, y, u, n, xft_argb(color), draw->clip, draw->nclip);
    free(conv);
}

void XftDrawString8(XftDraw *draw, _Xconst XftColor *color, XftFont *pub,
                    int x, int y, _Xconst XftChar8 *string, int len)
{ draw_string(draw, color, pub, x, y, string, len, 8); }

void XftDrawString16(XftDraw *draw, _Xconst XftColor *color, XftFont *pub,
                     int x, int y, _Xconst XftChar16 *string, int len)
{ draw_string(draw, color, pub, x, y, string, len, 16); }

void XftDrawString32(XftDraw *draw, _Xconst XftColor *color, XftFont *pub,
                     int x, int y, _Xconst XftChar32 *string, int len)
{ draw_string(draw, color, pub, x, y, string, len, 32); }

void XftDrawStringUtf8(XftDraw *draw, _Xconst XftColor *color, XftFont *pub,
                       int x, int y, _Xconst FcChar8 *string, int len)
{ draw_string(draw, color, pub, x, y, string, len, 0); }

void XftDrawStringUtf16(XftDraw *draw, _Xconst XftColor *color, XftFont *pub,
                        int x, int y, _Xconst FcChar8 *string, FcEndian endian,
                        int len)
{
    int n;
    char *u = utf16_to_utf8(string, endian, len, &n);
    if (!u) return;
    draw_string(draw, color, pub, x, y, u, n, 0);
    free(u);
}

/* ---------------------------------------------------------------- fonts */

FcPattern *XftFontMatch(Display *dpy, int screen, _Xconst FcPattern *pattern,
                        FcResult *result)
{
    (void)dpy; (void)screen;
    FcPattern *p = pattern ? FcPatternDuplicate(pattern) : FcPatternCreate();
    if (!p) { if (result) *result = FcResultNoMatch; return NULL; }
    FcConfigSubstitute(NULL, p, FcMatchPattern);
    FcDefaultSubstitute(p);
    FcPattern *match = FcFontMatch(NULL, p, result);
    FcPatternDestroy(p);
    return match;
}

XftFont *XftFontOpenPattern(Display *dpy, FcPattern *pattern)
{
    (void)dpy;
    if (getenv("MW_TRACE")) {
        FcChar8 *fam = NULL; double px = 0;
        if (pattern) {
            FcPatternGetString(pattern, FC_FAMILY, 0, &fam);
            FcPatternGetDouble(pattern, FC_PIXEL_SIZE, 0, &px);
        }
        fprintf(stderr, "MW: XftFontOpenPattern family=%s px=%.1f\n",
                fam ? (char *)fam : "(null)", px);
    }
    if (!pattern) return NULL;
    double px = 0;
    FcPatternGetDouble(pattern, FC_PIXEL_SIZE, 0, &px);
    MwXftFont *f = calloc(1, sizeof *f);
    if (!f) return NULL;
    f->ref = 1;
    f->raster = mw_xft_font_open(pattern, px > 0 ? (int)(px + 0.5) : 0, 1);
    if (!f->raster) { free(f); return NULL; }
    f->pub.ascent  = mw_xft_ascent(f->raster);
    f->pub.descent = mw_xft_descent(f->raster);
    f->pub.height  = f->pub.ascent + f->pub.descent;
    f->pub.max_advance_width = mw_xft_max_advance(f->raster);
    f->pub.charset = NULL;
    f->pub.pattern = pattern;      /* Xft takes ownership of the pattern */
    return &f->pub;
}

void XftFontClose(Display *dpy, XftFont *pub)
{
    (void)dpy;
    if (!pub) return;
    MwXftFont *f = (MwXftFont *)pub;
    if (--f->ref > 0) return;
    mw_xft_font_close(f->raster);
    if (pub->pattern) FcPatternDestroy(pub->pattern);
    free(f);
}

XftFont *XftFontCopy(Display *dpy, XftFont *pub)
{
    (void)dpy;
    if (pub) ((MwXftFont *)pub)->ref++;
    return pub;
}

XftFont *XftFontOpenName(Display *dpy, int screen, _Xconst char *name)
{
    FcPattern *pat = FcNameParse((const FcChar8 *)name);
    if (!pat) return NULL;
    FcResult res;
    FcPattern *match = XftFontMatch(dpy, screen, pat, &res);
    FcPatternDestroy(pat);
    if (!match) return NULL;
    /* XftFontOpenPattern only takes ownership of the pattern on success. */
    XftFont *font = XftFontOpenPattern(dpy, match);
    if (!font) FcPatternDestroy(match);
    return font;
}

XftFont *XftFontOpen(Display *dpy, int screen, ...)
{
    va_list ap;
    va_start(ap, screen);
    FcPattern *pat = FcPatternVaBuild(NULL, ap);
    va_end(ap);
    if (!pat) return NULL;
    FcResult res;
    FcPattern *match = XftFontMatch(dpy, screen, pat, &res);
    FcPatternDestroy(pat);
    if (!match) return NULL;
    /* XftFontOpenPattern only takes ownership of the pattern on success. */
    XftFont *font = XftFontOpenPattern(dpy, match);
    if (!font) FcPatternDestroy(match);
    return font;
}

Bool XftCharExists(Display *dpy, XftFont *pub, FcChar32 ucs4)
{
    (void)dpy;
    if (!pub) return False;
    if (pub->pattern) {
        FcCharSet *cs = NULL;
        if (FcPatternGetCharSet(pub->pattern, FC_CHARSET, 0, &cs) == FcResultMatch)
            return FcCharSetHasChar(cs, ucs4);
    }
    return mw_xft_char_width(((MwXftFont *)pub)->raster, ucs4) != 0;
}

/* ------------------------------------------------------------ extents */

static void set_extents(XftFont *pub, const char *u, int n, XGlyphInfo *extents)
{
    memset(extents, 0, sizeof *extents);
    if (!pub) return;
    int w = mw_xft_text_width(((MwXftFont *)pub)->raster, u, n);
    if (w < 0) w = 0;
    extents->width  = (unsigned short)w;
    extents->height = (unsigned short)pub->height;
    extents->x      = 0;
    extents->y      = (short)pub->ascent;
    /* Xft reports the advance in xOff (callers lay text out from it); leaving it
     * zero made every string measure as zero wide. */
    extents->xOff   = (short)w;
    extents->yOff   = 0;
}

static void text_extents(Display *dpy, XftFont *pub, const void *s, int len,
                         int bits, XGlyphInfo *extents)
{
    (void)dpy;
    if (!extents) return;
    if (!pub) { memset(extents, 0, sizeof *extents); return; }
    if (!bits) {
        set_extents(pub, s, len, extents);
        return;
    }
    int n;
    char *u = to_utf8(s, len, bits, &n);
    if (!u) { memset(extents, 0, sizeof *extents); return; }
    set_extents(pub, u, n, extents);
    free(u);
}

void XftTextExtents8(Display *dpy, XftFont *pub, _Xconst FcChar8 *string,
                     int len, XGlyphInfo *extents)
{ text_extents(dpy, pub, string, len, 8, extents); }

void XftTextExtents16(Display *dpy, XftFont *pub, _Xconst XftChar16 *string,
                      int len, XGlyphInfo *extents)
{ text_extents(dpy, pub, string, len, 16, extents); }

void XftTextExtents32(Display *dpy, XftFont *pub, _Xconst XftChar32 *string,
                      int len, XGlyphInfo *extents)
{ text_extents(dpy, pub, string, len, 32, extents); }

void XftTextExtentsUtf8(Display *dpy, XftFont *pub, _Xconst FcChar8 *string,
                        int len, XGlyphInfo *extents)
{ text_extents(dpy, pub, string, len, 0, extents); }

void XftTextExtentsUtf16(Display *dpy, XftFont *pub, _Xconst FcChar8 *string,
                         FcEndian endian, int len, XGlyphInfo *extents)
{
    int n;
    char *u = utf16_to_utf8(string, endian, len, &n);
    if (!u) { if (extents) memset(extents, 0, sizeof *extents); return; }
    text_extents(dpy, pub, u, n, 0, extents);
    free(u);
}

/* ------------------------------------------------------------- colours */

Bool XftColorAllocValue(Display *dpy, Visual *visual, Colormap cmap,
                        _Xconst XRenderColor *color, XftColor *result)
{
    (void)visual;
    if (!color || !result) return False;
    result->color = *color;
    XColor xc;
    xc.red = color->red; xc.green = color->green; xc.blue = color->blue;
    xc.flags = DoRed | DoGreen | DoBlue;
    if (XAllocColor(dpy, cmap, &xc)) {
        result->pixel = xc.pixel;
    } else {
        result->pixel = (unsigned long)((color->red >> 8) << 16 |
                                        (color->green >> 8) << 8 |
                                        (color->blue >> 8));
    }
    return True;
}

Bool XftColorAllocName(Display *dpy, _Xconst Visual *visual, Colormap cmap,
                       _Xconst char *name, XftColor *result)
{
    (void)visual;
    if (!name || !result) return False;
    XColor xc, exact;
    if (!XAllocNamedColor(dpy, cmap, name, &xc, &exact)) return False;
    result->pixel = xc.pixel;
    result->color.red = xc.red;
    result->color.green = xc.green;
    result->color.blue = xc.blue;
    result->color.alpha = 0xffff;
    return True;
}

void XftColorFree(Display *dpy, Visual *visual, Colormap cmap, XftColor *color)
{
    (void)visual;
    if (color) XFreeColors(dpy, cmap, &color->pixel, 1, 0);
}

/* ------------------------------------------------ names, glyphs, default */

FcPattern *XftNameParse(_Xconst char *name)
{ return FcNameParse((const FcChar8 *)name); }

FcBool XftNameUnparse(FcPattern *pat, char *dest, int len)
{
    FcChar8 *s = FcNameUnparse(pat);
    if (!s) return False;
    if (dest && len > 0) {
        strncpy(dest, (const char *)s, (size_t)len - 1);
        dest[len - 1] = 0;
    }
    free(s);
    return True;
}

/* One XLFD field up to the next '-': "*" is -1, empty is 0. */
static const char *xlfd_int(const char *p, int *val)
{
    *val = 0;
    if (*p == '*') {
        *val = -1;
        p++;
    } else {
        while (*p >= '0' && *p <= '9') {
            if (*val < 100000) *val = *val * 10 + (*p - '0');
            p++;
        }
    }
    return *p == '-' ? p : NULL;
}

static void xlfd_add_string(FcPattern *pat, const char *object,
                            const char *s, size_t n)
{
    if (!n || (n == 1 && *s == '*')) return;
    char *v = strndup(s, n);
    if (!v) return;
    FcPatternAddString(pat, object, (const FcChar8 *)v);
    free(v);
}

static int xlfd_weight(const char *s, size_t n)
{
    static const struct { const char *name; int weight; } weights[] = {
        { "thin", FC_WEIGHT_THIN }, { "extralight", FC_WEIGHT_EXTRALIGHT },
        { "light", FC_WEIGHT_LIGHT }, { "book", FC_WEIGHT_BOOK },
        { "regular", FC_WEIGHT_REGULAR }, { "normal", FC_WEIGHT_NORMAL },
        { "medium", FC_WEIGHT_MEDIUM }, { "demibold", FC_WEIGHT_DEMIBOLD },
        { "semibold", FC_WEIGHT_SEMIBOLD }, { "bold", FC_WEIGHT_BOLD },
        { "extrabold", FC_WEIGHT_EXTRABOLD }, { "black", FC_WEIGHT_BLACK },
        { "heavy", FC_WEIGHT_HEAVY },
    };
    for (size_t i = 0; i < sizeof weights / sizeof *weights; i++)
        if (strlen(weights[i].name) == n &&
            !strncasecmp(s, weights[i].name, n))
            return weights[i].weight;
    return -1;
}

FcPattern *XftXlfdParse(_Xconst char *xlfd_orig, Bool ignore_scalable,
                        Bool complete)
{
    (void)complete;
    const char *p = xlfd_orig, *field[14];
    int pixel = 0, point = 0, resx, resy, avg;
    if (!p || *p != '-') return NULL;
    /* foundry family weight slant setwidth style pixel point resx resy
     * spacing average registry encoding */
    for (int i = 0; i < 14; i++) {
        field[i] = ++p;
        switch (i) {
        case 6:  p = xlfd_int(p, &pixel); break;
        case 7:  p = xlfd_int(p, &point); break;
        case 8:  p = xlfd_int(p, &resx); break;
        case 9:  p = xlfd_int(p, &resy); break;
        case 11: p = xlfd_int(p, &avg); break;
        case 13: if (strchr(p, '-')) return NULL; p = p + strlen(p); break;
        default: p = strchr(p, '-'); break;
        }
        if (!p) return NULL;
    }
    (void)resx; (void)resy; (void)avg;
    if (pixel == 0 && point == 0 && ignore_scalable) return NULL;

    FcPattern *pat = FcPatternCreate();
    if (!pat) return NULL;
#define FLEN(i) ((size_t)(field[(i) + 1] - field[i] - 1))
    xlfd_add_string(pat, FC_FOUNDRY, field[0], FLEN(0));
    xlfd_add_string(pat, FC_FAMILY, field[1], FLEN(1));
    int weight = xlfd_weight(field[2], FLEN(2));
    if (weight >= 0) FcPatternAddInteger(pat, FC_WEIGHT, weight);
    if (FLEN(3) == 1) {
        switch (field[3][0]) {
        case 'r': case 'R': FcPatternAddInteger(pat, FC_SLANT, FC_SLANT_ROMAN); break;
        case 'i': case 'I': FcPatternAddInteger(pat, FC_SLANT, FC_SLANT_ITALIC); break;
        case 'o': case 'O': FcPatternAddInteger(pat, FC_SLANT, FC_SLANT_OBLIQUE); break;
        }
    }
    if (pixel > 0) FcPatternAddDouble(pat, FC_PIXEL_SIZE, (double)pixel);
    if (point > 0) FcPatternAddDouble(pat, FC_SIZE, point / 10.0);
    if (FLEN(10) == 1) {
        switch (field[10][0]) {
        case 'p': case 'P': FcPatternAddInteger(pat, FC_SPACING, FC_PROPORTIONAL); break;
        case 'm': case 'M': FcPatternAddInteger(pat, FC_SPACING, FC_MONO); break;
        case 'c': case 'C': FcPatternAddInteger(pat, FC_SPACING, FC_CHARCELL); break;
        }
    }
#undef FLEN
    return pat;
}

XftFont *XftFontOpenXlfd(Display *dpy, int screen, _Xconst char *xlfd)
{
    FcPattern *pat = XftXlfdParse(xlfd, False, False);
    if (!pat) return NULL;
    FcResult res;
    FcPattern *match = XftFontMatch(dpy, screen, pat, &res);
    FcPatternDestroy(pat);
    if (!match) return NULL;
    XftFont *font = XftFontOpenPattern(dpy, match);
    if (!font) FcPatternDestroy(match);
    return font;
}

/* XftListFonts(dpy, screen, pattern elements..., NULL, object names..., NULL) */
FcFontSet *XftListFonts(Display *dpy, int screen, ...)
{
    (void)dpy; (void)screen;
    va_list ap;
    FcPattern *pat;
    FcObjectSet *os;
    const char *first;
    va_start(ap, screen);
    FcPatternVapBuild(pat, NULL, ap);
    if (!pat) { va_end(ap); return NULL; }
    first = va_arg(ap, const char *);
    FcObjectSetVapBuild(os, first, ap);
    va_end(ap);
    FcFontSet *fs = os ? FcFontList(NULL, pat, os) : NULL;
    FcPatternDestroy(pat);
    if (os) FcObjectSetDestroy(os);
    return fs;
}

int XftGetVersion(void) { return XftVersion; }

/* Glyphs are rasterised on demand from the FreeType face, so there is no
 * glyph cache to fill: nothing is ever missing. */
FcBool XftFontCheckGlyph(Display *dpy, XftFont *pub, FcBool need_bitmaps,
                         FT_UInt glyph, FT_UInt *missing, int *nmissing)
{
    (void)dpy; (void)pub; (void)need_bitmaps; (void)glyph; (void)missing;
    (void)nmissing;
    return FcFalse;
}

void XftFontLoadGlyphs(Display *dpy, XftFont *pub, FcBool need_bitmaps,
                       _Xconst FT_UInt *glyphs, int nglyph)
{
    (void)dpy; (void)pub; (void)need_bitmaps; (void)glyphs; (void)nglyph;
}

void XftFontUnloadGlyphs(Display *dpy, XftFont *pub,
                         _Xconst FT_UInt *glyphs, int nglyph)
{
    (void)dpy; (void)pub; (void)glyphs; (void)nglyph;
}

FT_UInt XftCharIndex(Display *dpy, XftFont *pub, FcChar32 ucs4)
{
    (void)dpy;
    if (!pub) return 0;
    return (FT_UInt)mw_xft_char_index(((MwXftFont *)pub)->raster, ucs4);
}

FT_Face XftLockFace(XftFont *pub)
{
    if (!pub) return NULL;
    return (FT_Face)mw_xft_face(((MwXftFont *)pub)->raster);
}

void XftUnlockFace(XftFont *pub) { (void)pub; }

Bool XftDefaultSet(Display *dpy, FcPattern *defaults)
{
    (void)dpy;
    /* fontconfig's own defaults already apply; accept and discard the caller's
     * so applications that set defaults do not fail. */
    if (defaults) FcPatternDestroy(defaults);
    return True;
}

void XftDefaultSubstitute(Display *dpy, int screen, FcPattern *pattern)
{
    (void)dpy; (void)screen;
    if (pattern) FcDefaultSubstitute(pattern);
}

static void draw_glyph_run(XftDraw *draw, _Xconst XftColor *color,
                           XftFont *pub, const unsigned int *glyphs,
                           const int *xs, const int *ys, int n);

void XftDrawCharSpec(XftDraw *draw, _Xconst XftColor *color, XftFont *pub,
                     _Xconst XftCharSpec *chars, int len)
{
    if (!draw || !color || !pub || !chars || len <= 0) return;
    unsigned int sgl[64];
    int sxs[64], sys[64];
    unsigned int *gl = len <= 64 ? sgl : malloc((size_t)len * sizeof *gl);
    int *xs = len <= 64 ? sxs : malloc((size_t)len * sizeof *xs);
    int *ys = len <= 64 ? sys : malloc((size_t)len * sizeof *ys);
    if (!gl || !xs || !ys) {
        if (gl != sgl) free(gl);
        if (xs != sxs) free(xs);
        if (ys != sys) free(ys);
        return;
    }
    for (int i = 0; i < len; i++) {
        gl[i] = XftCharIndex(draw->dpy, pub, chars[i].ucs4);
        xs[i] = chars[i].x;
        ys[i] = chars[i].y;
    }
    draw_glyph_run(draw, color, pub, gl, xs, ys, len);
    if (gl != sgl) free(gl);
    if (xs != sxs) free(xs);
    if (ys != sys) free(ys);
}

/* The Render-level picture entry points.  Xft clients that draw through Render
 * (xclock's clock face, for one) call XftDrawPicture()/XftDrawSrcPicture() and
 * hand the results to XRenderComposite*.  The shim now implements the Render
 * extension on its raster backend, so these can hand out real pictures rather
 * than None -- with None every such client composited against picture 0 and
 * drew nothing. */
Picture XftDrawPicture(XftDraw *draw)
{
    if (!draw) return None;
    if (draw->picture) return draw->picture;
    if (!draw->visual) return None;
    XRenderPictFormat *fmt = XRenderFindVisualFormat(draw->dpy, draw->visual);
    if (!fmt) return None;
    XRenderPictureAttributes pa;
    pa.subwindow_mode = draw->subwindow_mode;
    draw->picture = XRenderCreatePicture(draw->dpy, draw->drawable, fmt,
                                         CPSubwindowMode, &pa);
    return draw->picture;
}

Picture XftDrawSrcPicture(XftDraw *draw, _Xconst XftColor *color)
{
    if (!draw || !color) return None;
    if (draw->src_picture && draw->src_pixel == color->pixel)
        return draw->src_picture;
    if (draw->src_picture) {
        XRenderFreePicture(draw->dpy, draw->src_picture);
        draw->src_picture = None;
    }
    XRenderColor rc = color->color;
    if (!rc.alpha && !rc.red && !rc.green && !rc.blue) {
        /* The caller set only the pixel; split it into components. */
        unsigned long px = color->pixel;
        rc.red   = (unsigned short)((px >> 16) & 0xff) * 0x101;
        rc.green = (unsigned short)((px >> 8) & 0xff) * 0x101;
        rc.blue  = (unsigned short)(px & 0xff) * 0x101;
        rc.alpha = 0xffff;
    }
    draw->src_picture = XRenderCreateSolidFill(draw->dpy, &rc);
    draw->src_pixel = color->pixel;
    return draw->src_picture;
}

/* ---------------------------------------------------- glyph-level drawing
 *
 * Xft's glyph APIs come in two families.  The *draw-level* ones take an
 * XftDraw, an XftFont and a colour, and composite straight onto a drawable:
 * those are implemented here on the shim's cairo font path.  The *Render-level*
 * ones (XftGlyphSpecRender, XftGlyphFontSpecRender, XftCharSpecRender, ...)
 * take Render Pictures -- a source and a destination -- and are the way a
 * Render-backed Xft composites glyphs.  We implement them by drawing the run
 * through the destination picture's drawable on the raster path above, using
 * the source's colour when it is a solid fill; Pango's legacy Xft renderer
 * takes this path when it has a source Picture.
 */

static int ft_glyph_advance(XftFont *pub, FT_UInt glyph)
{
    if (!pub || !glyph) return 0;
    FT_Face face = (FT_Face)mw_xft_face(((MwXftFont *)pub)->raster);
    if (!face) return 0;
    if (FT_Load_Glyph(face, glyph, FT_LOAD_NO_HINTING | FT_LOAD_NO_BITMAP) != 0)
        return 0;
    return (int)((face->glyph->metrics.horiAdvance + 63) / 64);
}

Bool XftDefaultHasRender(Display *dpy)
{
    /* Whether Xft may draw through the Render extension.  It may: this shim
     * implements Render, and the Render-level glyph entry points below are
     * implemented on the raster path.  Pango's legacy Xft renderer draws
     * nothing when this returns false, so reporting the truth matters.
     * XQueryExtension honours the MW_RENDER=0 kill switch. */
    int major, first_event, first_error;
    if (!dpy) return False;
    return XQueryExtension(dpy, "RENDER", &major, &first_event, &first_error);
}

void XftGlyphExtents(Display *dpy, XftFont *pub, _Xconst FT_UInt *glyphs,
                     int nglyphs, XGlyphInfo *extents)
{
    (void)dpy;
    if (!extents) return;
    memset(extents, 0, sizeof *extents);
    if (!pub || !glyphs || nglyphs <= 0) return;
    int w = 0;
    for (int i = 0; i < nglyphs; i++)
        w += ft_glyph_advance(pub, glyphs[i]);
    if (w < 0) w = 0;
    extents->width  = (unsigned short)w;
    extents->height = (unsigned short)pub->height;
    extents->x      = 0;
    extents->y      = (short)pub->ascent;
    extents->xOff   = (short)w;
    extents->yOff   = 0;
}

static void draw_glyph_run(XftDraw *draw, _Xconst XftColor *color,
                           XftFont *pub, const FT_UInt *glyphs,
                           const int *xs, const int *ys, int n)
{
    if (!draw || !color || !pub || !glyphs || n <= 0) return;
    mw_xft_draw_glyphs(draw->dpy, draw->drawable,
                       ((MwXftFont *)pub)->raster, glyphs, xs, ys, n,
                       xft_argb(color), draw->clip, draw->nclip);
}

void XftDrawGlyphs(XftDraw *draw, _Xconst XftColor *color, XftFont *pub,
                   int x, int y, _Xconst FT_UInt *glyphs, int nglyphs)
{
    if (!draw || !color || !pub || !glyphs || nglyphs <= 0) return;
    int *xs = malloc(sizeof(int) * (size_t)nglyphs);
    int *ys = malloc(sizeof(int) * (size_t)nglyphs);
    if (!xs || !ys) { free(xs); free(ys); return; }
    int px = x;
    for (int i = 0; i < nglyphs; i++) {
        xs[i] = px;
        ys[i] = y;
        px += ft_glyph_advance(pub, glyphs[i]);
    }
    draw_glyph_run(draw, color, pub, glyphs, xs, ys, nglyphs);
    free(xs);
    free(ys);
}

void XftDrawGlyphSpec(XftDraw *draw, _Xconst XftColor *color, XftFont *pub,
                      _Xconst XftGlyphSpec *glyphs, int len)
{
    if (!draw || !color || !pub || !glyphs || len <= 0) return;
    unsigned int *gl = malloc(sizeof(unsigned int) * (size_t)len);
    int *xs = malloc(sizeof(int) * (size_t)len);
    int *ys = malloc(sizeof(int) * (size_t)len);
    if (!gl || !xs || !ys) { free(gl); free(xs); free(ys); return; }
    for (int i = 0; i < len; i++) {
        gl[i] = glyphs[i].glyph;
        xs[i] = glyphs[i].x;
        ys[i] = glyphs[i].y;
    }
    draw_glyph_run(draw, color, pub, gl, xs, ys, len);
    free(gl);
    free(xs);
    free(ys);
}

void XftDrawGlyphFontSpec(XftDraw *draw, _Xconst XftColor *color,
                          _Xconst XftGlyphFontSpec *glyphs, int len)
{
    if (!draw || !color || !glyphs || len <= 0) return;
    unsigned int sgl[64];
    int sxs[64], sys[64];
    int i = 0;
    while (i < len) {
        XftFont *pub = glyphs[i].font;
        int j = i + 1;
        while (j < len && glyphs[j].font == pub) j++;
        int n = j - i;
        unsigned int *gl = n <= 64 ? sgl : malloc((size_t)n * sizeof *gl);
        int *xs = n <= 64 ? sxs : malloc((size_t)n * sizeof *xs);
        int *ys = n <= 64 ? sys : malloc((size_t)n * sizeof *ys);
        if (gl && xs && ys) {
            for (int k = 0; k < n; k++) {
                gl[k] = glyphs[i + k].glyph;
                xs[k] = glyphs[i + k].x;
                ys[k] = glyphs[i + k].y;
            }
            draw_glyph_run(draw, color, pub, gl, xs, ys, n);
        }
        if (gl != sgl) free(gl);
        if (xs != sxs) free(xs);
        if (ys != sys) free(ys);
        i = j;
    }
}

void XftDrawCharFontSpec(XftDraw *draw, _Xconst XftColor *color,
                         _Xconst XftCharFontSpec *chars, int len)
{
    if (!draw || !color || !chars || len <= 0) return;
    unsigned int sgl[64];
    int sxs[64], sys[64];
    int i = 0;
    while (i < len) {
        XftFont *pub = chars[i].font;
        int j = i + 1;
        while (j < len && chars[j].font == pub) j++;
        int n = j - i;
        unsigned int *gl = n <= 64 ? sgl : malloc((size_t)n * sizeof *gl);
        int *xs = n <= 64 ? sxs : malloc((size_t)n * sizeof *xs);
        int *ys = n <= 64 ? sys : malloc((size_t)n * sizeof *ys);
        if (gl && xs && ys) {
            for (int k = 0; k < n; k++) {
                gl[k] = XftCharIndex(draw->dpy, pub, chars[i + k].ucs4);
                xs[k] = chars[i + k].x;
                ys[k] = chars[i + k].y;
            }
            draw_glyph_run(draw, color, pub, gl, xs, ys, n);
        }
        if (gl != sgl) free(gl);
        if (xs != sxs) free(xs);
        if (ys != sys) free(ys);
        i = j;
    }
}

/* ---------------------------------------------------------------- init */
int XftInit(_Xconst char *config) { (void)config; return 1; }
FcBool XftInitFtLibrary(void) { return 1; }

/* ------------------------------------------------ Render-level entry points
 *
 * These composite glyphs through Render Pictures rather than an XftDraw.  The
 * shim's Render pictures know their drawable, so a run is drawn with the same
 * raster path the draw-level API uses; the source is used as the text colour
 * when it is a solid fill.  (Render also implements CreateGlyphSet/AddGlyphs/
 * CompositeGlyphs, but Xft does not need them here.)
 */
static unsigned render_argb(Display *dpy, Picture src)
{
    unsigned short rgba[4];
    if (!mw_render_picture_solid(dpy, (XID)src, rgba))
        return 0xff000000u;              /* no usable source: opaque black */
    unsigned a = rgba[3] >> 8, r = rgba[0] >> 8, g = rgba[1] >> 8, b = rgba[2] >> 8;
    if (!a) a = 0xff;
    return (a << 24) | (r << 16) | (g << 8) | b;
}

static void render_glyph_run(Display *dpy, Picture dst, XftFont *pub,
                             const unsigned int *glyphs, const int *xs,
                             const int *ys, int n, unsigned argb)
{
    if (!dst || !pub || !glyphs || n <= 0) return;
    unsigned long dr;
    if (!mw_render_picture_drawable(dpy, (XID)dst, &dr)) return;
    mw_xft_draw_glyphs(dpy, dr, ((MwXftFont *)pub)->raster, glyphs, xs, ys, n,
                       argb, NULL, 0);
}

void XftGlyphSpecRender(Display *dpy, int op, Picture src, XftFont *pub,
                        Picture dst, int srcx, int srcy,
                        _Xconst XftGlyphSpec *glyphs, int nglyphs)
{
    (void)op; (void)srcx; (void)srcy;
    /* The shim drains Render requests lazily; the Picture was created by an
     * earlier request, so process it before looking it up. */
    mw_render_finish(dpy);
    if (!pub || !glyphs || nglyphs <= 0) return;
    unsigned int *gl = malloc(sizeof(unsigned int) * (size_t)nglyphs);
    int *xs = malloc(sizeof(int) * (size_t)nglyphs);
    int *ys = malloc(sizeof(int) * (size_t)nglyphs);
    if (!gl || !xs || !ys) { free(gl); free(xs); free(ys); return; }
    for (int i = 0; i < nglyphs; i++) {
        gl[i] = glyphs[i].glyph;
        xs[i] = glyphs[i].x;
        ys[i] = glyphs[i].y;
    }
    render_glyph_run(dpy, dst, pub, gl, xs, ys, nglyphs, render_argb(dpy, src));
    free(gl); free(xs); free(ys);
}

void XftCharSpecRender(Display *dpy, int op, Picture src, XftFont *pub,
                       Picture dst, int srcx, int srcy,
                       _Xconst XftCharSpec *chars, int len)
{
    (void)op; (void)srcx; (void)srcy;
    /* The shim drains Render requests lazily; the Picture was created by an
     * earlier request, so process it before looking it up. */
    mw_render_finish(dpy);
    if (!pub || !chars || len <= 0) return;
    unsigned argb = render_argb(dpy, src);
    for (int i = 0; i < len; i++) {
        unsigned int g = XftCharIndex(dpy, pub, chars[i].ucs4);
        int x = chars[i].x, y = chars[i].y;
        render_glyph_run(dpy, dst, pub, &g, &x, &y, 1, argb);
    }
}

void XftGlyphFontSpecRender(Display *dpy, int op, Picture src, Picture dst,
                            int srcx, int srcy,
                            _Xconst XftGlyphFontSpec *glyphs, int nglyphs)
{
    (void)op; (void)srcx; (void)srcy;
    /* The shim drains Render requests lazily; the Picture was created by an
     * earlier request, so process it before looking it up. */
    mw_render_finish(dpy);
    if (!glyphs || nglyphs <= 0) return;
    unsigned argb = render_argb(dpy, src);
    for (int i = 0; i < nglyphs; i++) {
        unsigned int g = glyphs[i].glyph;
        int x = glyphs[i].x, y = glyphs[i].y;
        render_glyph_run(dpy, dst, glyphs[i].font, &g, &x, &y, 1, argb);
    }
}

void XftCharFontSpecRender(Display *dpy, int op, Picture src, Picture dst,
                           int srcx, int srcy,
                           _Xconst XftCharFontSpec *chars, int len)
{
    (void)op; (void)srcx; (void)srcy;
    /* The shim drains Render requests lazily; the Picture was created by an
     * earlier request, so process it before looking it up. */
    mw_render_finish(dpy);
    if (!chars || len <= 0) return;
    unsigned argb = render_argb(dpy, src);
    for (int i = 0; i < len; i++) {
        XftFont *pub = chars[i].font;
        unsigned int g = XftCharIndex(dpy, pub, chars[i].ucs4);
        int x = chars[i].x, y = chars[i].y;
        render_glyph_run(dpy, dst, pub, &g, &x, &y, 1, argb);
    }
}

void XftGlyphRender(Display *dpy, int op, Picture src, XftFont *pub,
                    Picture dst, int srcx, int srcy, int x, int y,
                    _Xconst FT_UInt *glyphs, int nglyphs)
{
    (void)op; (void)srcx; (void)srcy;
    mw_render_finish(dpy);
    if (!pub || !glyphs || nglyphs <= 0) return;
    int *xs = malloc(sizeof(int) * (size_t)nglyphs);
    int *ys = malloc(sizeof(int) * (size_t)nglyphs);
    if (!xs || !ys) { free(xs); free(ys); return; }
    for (int i = 0; i < nglyphs; i++) {
        xs[i] = x;
        ys[i] = y;
        x += ft_glyph_advance(pub, glyphs[i]);
    }
    render_glyph_run(dpy, dst, pub, glyphs, xs, ys, nglyphs,
                     render_argb(dpy, src));
    free(xs);
    free(ys);
}

/* The XftTextRender* family: characters to glyph indices, then
 * XftGlyphRender.  `get` reads character i of the string. */
static void text_render(Display *dpy, int op, Picture src, XftFont *pub,
                        Picture dst, int srcx, int srcy, int x, int y,
                        const void *string, int len,
                        FcChar32 (*get)(const void *, int))
{
    if (!pub || !string || len <= 0) { mw_render_finish(dpy); return; }
    FT_UInt *gl = malloc(sizeof *gl * (size_t)len);
    if (!gl) return;
    for (int i = 0; i < len; i++)
        gl[i] = XftCharIndex(dpy, pub, get(string, i));
    XftGlyphRender(dpy, op, src, pub, dst, srcx, srcy, x, y, gl, len);
    free(gl);
}

static FcChar32 get8(const void *s, int i)
{ return ((const FcChar8 *)s)[i]; }
static FcChar32 get16(const void *s, int i)
{ return ((const FcChar16 *)s)[i]; }
static FcChar32 get32(const void *s, int i)
{ return ((const FcChar32 *)s)[i]; }
static FcChar32 get16be(const void *s, int i)
{ const FcChar8 *b = (const FcChar8 *)s + i * 2; return (FcChar32)b[0] << 8 | b[1]; }
static FcChar32 get16le(const void *s, int i)
{ const FcChar8 *b = (const FcChar8 *)s + i * 2; return (FcChar32)b[1] << 8 | b[0]; }
static FcChar32 get32be(const void *s, int i)
{
    const FcChar8 *b = (const FcChar8 *)s + i * 4;
    return (FcChar32)b[0] << 24 | (FcChar32)b[1] << 16 | (FcChar32)b[2] << 8 | b[3];
}
static FcChar32 get32le(const void *s, int i)
{
    const FcChar8 *b = (const FcChar8 *)s + i * 4;
    return (FcChar32)b[3] << 24 | (FcChar32)b[2] << 16 | (FcChar32)b[1] << 8 | b[0];
}

void XftTextRender8(Display *dpy, int op, Picture src, XftFont *pub,
                    Picture dst, int srcx, int srcy, int x, int y,
                    _Xconst FcChar8 *string, int len)
{ text_render(dpy, op, src, pub, dst, srcx, srcy, x, y, string, len, get8); }

void XftTextRender16(Display *dpy, int op, Picture src, XftFont *pub,
                     Picture dst, int srcx, int srcy, int x, int y,
                     _Xconst FcChar16 *string, int len)
{ text_render(dpy, op, src, pub, dst, srcx, srcy, x, y, string, len, get16); }

void XftTextRender16BE(Display *dpy, int op, Picture src, XftFont *pub,
                       Picture dst, int srcx, int srcy, int x, int y,
                       _Xconst FcChar8 *string, int len)
{ text_render(dpy, op, src, pub, dst, srcx, srcy, x, y, string, len, get16be); }

void XftTextRender16LE(Display *dpy, int op, Picture src, XftFont *pub,
                       Picture dst, int srcx, int srcy, int x, int y,
                       _Xconst FcChar8 *string, int len)
{ text_render(dpy, op, src, pub, dst, srcx, srcy, x, y, string, len, get16le); }

void XftTextRender32(Display *dpy, int op, Picture src, XftFont *pub,
                     Picture dst, int srcx, int srcy, int x, int y,
                     _Xconst FcChar32 *string, int len)
{ text_render(dpy, op, src, pub, dst, srcx, srcy, x, y, string, len, get32); }

void XftTextRender32BE(Display *dpy, int op, Picture src, XftFont *pub,
                       Picture dst, int srcx, int srcy, int x, int y,
                       _Xconst FcChar8 *string, int len)
{ text_render(dpy, op, src, pub, dst, srcx, srcy, x, y, string, len, get32be); }

void XftTextRender32LE(Display *dpy, int op, Picture src, XftFont *pub,
                       Picture dst, int srcx, int srcy, int x, int y,
                       _Xconst FcChar8 *string, int len)
{ text_render(dpy, op, src, pub, dst, srcx, srcy, x, y, string, len, get32le); }

/* The UTF forms take len in bytes. */
void XftTextRenderUtf8(Display *dpy, int op, Picture src, XftFont *pub,
                       Picture dst, int srcx, int srcy, int x, int y,
                       _Xconst FcChar8 *string, int len)
{
    if (!string || len <= 0) { mw_render_finish(dpy); return; }
    FcChar32 *u = malloc(sizeof *u * (size_t)len);
    if (!u) return;
    int n = 0;
    while (len > 0) {
        int used = FcUtf8ToUcs4(string, &u[n], len);
        if (used <= 0) break;
        n++;
        string += used;
        len -= used;
    }
    text_render(dpy, op, src, pub, dst, srcx, srcy, x, y, u, n, get32);
    free(u);
}

void XftTextRenderUtf16(Display *dpy, int op, Picture src, XftFont *pub,
                        Picture dst, int srcx, int srcy, int x, int y,
                        _Xconst FcChar8 *string, FcEndian endian, int len)
{
    int n;
    FcChar32 *u = utf16_to_ucs4(string, endian, len, &n);
    if (!u) { mw_render_finish(dpy); return; }
    text_render(dpy, op, src, pub, dst, srcx, srcy, x, y, u, n, get32);
    free(u);
}

/* ----------------------------------------------------------- XftFontInfo */

struct _XftFontInfo {
    FcPattern *pattern;
    FcChar32   hash;
};

XftFontInfo *XftFontInfoCreate(Display *dpy, _Xconst FcPattern *pattern)
{
    (void)dpy;
    if (!pattern) return NULL;
    XftFontInfo *fi = calloc(1, sizeof *fi);
    if (!fi) return NULL;
    fi->pattern = FcPatternDuplicate(pattern);
    if (!fi->pattern) { free(fi); return NULL; }
    fi->hash = FcPatternHash(fi->pattern);
    return fi;
}

void XftFontInfoDestroy(Display *dpy, XftFontInfo *fi)
{
    (void)dpy;
    if (!fi) return;
    if (fi->pattern) FcPatternDestroy(fi->pattern);
    free(fi);
}

FcChar32 XftFontInfoHash(_Xconst XftFontInfo *fi)
{
    return fi ? fi->hash : 0;
}

FcBool XftFontInfoEqual(_Xconst XftFontInfo *a, _Xconst XftFontInfo *b)
{
    if (a == b) return FcTrue;
    if (!a || !b) return FcFalse;
    return FcPatternEqual(a->pattern, b->pattern);
}

XftFont *XftFontOpenInfo(Display *dpy, FcPattern *pattern, XftFontInfo *fi)
{
    if (pattern)
        return XftFontOpenPattern(dpy, pattern);
    if (!fi || !fi->pattern) return NULL;
    FcPattern *dup = FcPatternDuplicate(fi->pattern);
    if (!dup) return NULL;
    XftFont *f = XftFontOpenPattern(dpy, dup);
    if (!f) FcPatternDestroy(dup);
    return f;
}
