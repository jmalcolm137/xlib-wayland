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
#include "mw_safe.h"
#include <fontconfig/fontconfig.h>
#include <X11/Xft/Xft.h>
#include <X11/extensions/Xrender.h>
#pragma GCC visibility pop

#include <stdarg.h>
#include <stdbool.h>
#include "fc_vap.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "xftbridge.h"
#include "utf8.h"

struct _XftDraw {
    Display    *_Unchecked dpy;
    Drawable    drawable;
    Visual     *_Unchecked _Nullable visual;      /* for the Render picture format, or NULL */
    Colormap    colormap;
    int         subwindow_mode;
    Picture     picture;     /* cached XftDrawPicture(), None until asked */
    Picture     src_picture; /* cached XftDrawSrcPicture(), None until asked */
    unsigned long src_pixel; /* colour the cached source was built for */
    XRectangle *_Unchecked _Nullable clip;        /* rectangles in drawable coordinates, or NULL */
    int         nclip;
};

/* The public XftFont is the first member; active wrappers are indexed by the
 * public member address so no prefix-pointer conversion is needed. */
typedef struct MwXftFont {
    XftFont pub;
    struct MwFont *_Unchecked raster;
    int     ref;
    int     antialias;
    int     rgba;
    int     spacing;
    int     char_width;
    int     load_flags;
    bool    minspace;
    bool    transform;
    struct MwXftFont *_Nullable next;
} MwXftFont;

static MwXftFont *_Nullable mw_xft_fonts;

static MwXftFont *__single mw_xft_impl(XftFont *pub)
{
    for (struct MwXftFont *f = mw_xft_fonts; f; f = f->next)
        if ((const void *)&f->pub == (const void *)pub)
            return f;
    abort();
}

static FT_Face _Nullable xft_face(XftFont *pub)
{
    return mw_xft_face(mw_xft_impl(pub)->raster);
}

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

/* Convert 8/16/32-bit characters to UTF-8.  The 8-bit form is Latin-1. */
static char *__sized_by_or_null(*out_len) _Nullable
to_utf8(const void *s, int len, int bits, int *out_len)
{
    *out_len = 0;
    if (len < 0 || len > INT_MAX / 4 - 1) return NULL;
    size_t mul = bits == 8 ? 2 : 4;
    if ((size_t)len > SIZE_MAX / mul - 1) return NULL;
    size_t cap = (size_t)len * mul + 1;
    char *__single _Nullable o = malloc(cap);
    if (!o) return NULL;
    unsigned char *__bidi_indexable ov = mw_xlib_bytes_mut(o, cap);
    int n = 0;
    if (bits == 8) {
        const unsigned char *__bidi_indexable in =
            mw_xlib_text_bytes(s, (size_t)len);
        for (int i = 0; i < len; i++) {
            unsigned char ch = in[(size_t)i];
            n += (int)mw_utf8_put(ov + (size_t)n, ch);
        }
        ov[(size_t)n] = 0;
        *out_len = n;
        return o;
    }
    size_t unit = bits == 16 ? 2 : 4;
    if ((size_t)len > SIZE_MAX / unit) { free(o); return NULL; }
    const unsigned char *__bidi_indexable in =
        mw_xlib_text_bytes(s, (size_t)len * unit);
    for (int i = 0; i < len; i++) {
        unsigned int c;
        if (bits == 16) {
            uint16_t v16 = 0;
            _Slice(const unsigned char, sp, in, (size_t)i * 2, 2);
            (void)sp_n;
            memcpy(&v16, sp, sizeof v16);
            c = v16;
        } else {
            uint32_t v32 = 0;
            _Slice(const unsigned char, sp, in, (size_t)i * 4, 4);
            (void)sp_n;
            memcpy(&v32, sp, sizeof v32);
            c = v32;
        }
        n += (int)mw_utf8_put(ov + (size_t)n, c);
    }
    ov[(size_t)n] = 0;
    *out_len = n;
    return o;
}

/* UTF-16 of len bytes to UCS-4; NULL on malformed input. */
static FcChar32 *_Nullable utf16_to_ucs4(const FcChar8 *s,
                                         FcEndian endian, int len,
                                         int *n)
{
    *n = 0;
    if (!s || len < 0) return NULL;
    size_t slots = (size_t)len / 2 + 1;
    if (slots > SIZE_MAX / sizeof(FcChar32)) return NULL;
    FcChar32 *__single _Nullable u = malloc(slots * sizeof *u);
    if (!u) return NULL;
    FcChar32 *__bidi_indexable uv = mw_xlib_u32_mut(u, slots);
    if (len > 0) {
        const unsigned char *__bidi_indexable raw =
            mw_xlib_text_bytes((const void *)s, (size_t)len);
        size_t off = 0;
        while (len > 1) {
            _Slice(const unsigned char, sp, raw, off, (size_t)len);
            (void)sp_n;
            FcChar32 val = 0;
            int used = FcUtf16ToUcs4(sp, endian, &val, len);
            if (used <= 0) { free(u); *n = 0; return NULL; }
            uv[(size_t)*n] = val;
            (*n)++;
            off += (size_t)used;
            len -= used;
        }
    }
    return u;
}

static char *__sized_by_or_null(*out_len) _Nullable
utf16_to_utf8(const FcChar8 *s, FcEndian endian, int len, int *out_len)
{
    int n = 0;
    FcChar32 *__single _Nullable u = utf16_to_ucs4(s, endian, len, &n);
    *out_len = 0;
    if (!u) return NULL;
    char *__single _Nullable o = to_utf8(u, n, 32, out_len);
    free(u);
    return o;
}

/* ------------------------------------------------------------- draws */

XftDraw *_Nullable XftDrawCreate(Display *dpy, Drawable drawable, Visual *visual,
                       Colormap colormap)
{ 
    XftDraw *__single d = ((XftDraw *__single)(calloc(1, sizeof *d)));
    if (d) {
        d->dpy = dpy;
        d->drawable = drawable;
        d->visual = visual;
        d->colormap = colormap;
        d->subwindow_mode = ClipByChildren;
    }
    return d;
 }

XftDraw *_Nullable XftDrawCreateBitmap(Display *dpy, Pixmap bitmap)
{  return XftDrawCreate(dpy, bitmap, NULL, None);  }

XftDraw *_Nullable XftDrawCreateAlpha(Display *dpy, Pixmap pixmap, int depth)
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

Display *_Nullable XftDrawDisplay(XftDraw *draw) {  return draw ? draw->dpy : NULL;  }
Drawable XftDrawDrawable(XftDraw *draw) {  return draw ? draw->drawable : None;  }
Colormap XftDrawColormap(XftDraw *draw) {  return draw ? draw->colormap : None;  }
Visual *_Nullable XftDrawVisual(XftDraw *draw) {  return draw ? draw->visual : NULL;  }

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
    XRectangle *__bidi_indexable clip = malloc(sizeof box);
    if (!clip) return False;
    clip[0] = box;
    draw->clip = clip;
    draw->nclip = 1;
    return True;
 }

Bool XftDrawSetClipRectangles(XftDraw *draw, int xOrigin, int yOrigin,
                              _Xconst XRectangle *__counted_by_or_null(n) rects,
                              int n)
{ 
    if (!draw) return False;
    free(draw->clip);
    draw->clip = NULL;
    draw->nclip = 0;
    if (!rects || n <= 0) return True;
    XRectangle *__bidi_indexable clip = malloc(sizeof(XRectangle) * (size_t)n);
    if (!clip) return False;
    for (int i = 0; i < n; i++) {
        clip[i] = rects[i];
        clip[i].x = (short)(clip[i].x + xOrigin);
        clip[i].y = (short)(clip[i].y + yOrigin);
    }
    draw->clip = clip;
    draw->nclip = n;
    return True;
 }

static void draw_utf8(XftDraw *draw, _Xconst XftColor *color, XftFont *pub,
                      int x, int y, const char *__sized_by(len) s, int len)
{
    if (!draw || !color || !pub || !s || len <= 0) return;
    mw_xft_draw_utf8(draw->dpy, draw->drawable, mw_xft_impl(pub)->raster,
                     x, y, s, len, xft_argb(color), draw->clip, draw->nclip);
 }

static void draw_string(XftDraw *draw, _Xconst XftColor *color, XftFont *pub,
                        int x, int y, const void *s, int len, int bits)
{
    if (!draw || !color || !pub || len <= 0) return;
    int n = len;
    char *__single _Nullable conv = to_utf8(s, len, bits, &n);
    if (!conv) return;
    draw_utf8(draw, color, pub, x, y, conv, n);
    free(conv);
 }

void XftDrawString8(XftDraw *draw, _Xconst XftColor *color, XftFont *pub,
                    int x, int y,
                    _Xconst XftChar8 *__counted_by_or_null(len) string,
                    int len)
{  draw_string(draw, color, pub, x, y, string, len, 8);  }

void XftDrawString16(XftDraw *draw, _Xconst XftColor *color, XftFont *pub,
                     int x, int y,
                     _Xconst XftChar16 *__counted_by_or_null(len) string,
                     int len)
{  draw_string(draw, color, pub, x, y, string, len, 16);  }

void XftDrawString32(XftDraw *draw, _Xconst XftColor *color, XftFont *pub,
                     int x, int y,
                     _Xconst XftChar32 *__counted_by_or_null(len) string,
                     int len)
{  draw_string(draw, color, pub, x, y, string, len, 32);  }

void XftDrawStringUtf8(XftDraw *draw, _Xconst XftColor *color, XftFont *pub,
                       int x, int y,
                       _Xconst FcChar8 *__counted_by_or_null(len) string,
                       int len)
{  draw_utf8(draw, color, pub, x, y, (const char *)string, len);  }

void XftDrawStringUtf16(XftDraw *draw, _Xconst XftColor *color, XftFont *pub,
                        int x, int y,
                        _Xconst FcChar8 *__counted_by_or_null(len) string,
                        FcEndian endian, int len)
{ 
    int n = 0;
    char *__single _Nullable u = utf16_to_utf8(string, endian, len, &n);
    if (!u) return;
    draw_utf8(draw, color, pub, x, y, u, n);
    free(u);
 }

/* ---------------------------------------------------------------- fonts */

FcPattern *_Nullable XftFontMatch(Display *dpy, int screen, _Xconst FcPattern *pattern,
                        FcResult *result)
{ 
    (void)dpy; (void)screen;
    FcPattern *__single p = ((FcPattern *__single)(pattern ? FcPatternDuplicate(pattern) : FcPatternCreate()));
    if (!p) { if (result) *result = FcResultNoMatch; return NULL; }
    FcConfigSubstitute(NULL, p, FcMatchPattern);
    XftDefaultSubstitute(dpy, screen, p);
    FcPattern *__single match = ((FcPattern *__single)(FcFontMatch(NULL, p, result)));
    FcPatternDestroy(p);
    return match;
 }

static void xft_fill_info(MwXftFont *f, const FcPattern *pattern)
{
    FcBool antialias = True, hinting = True, embolden = False;
    FcBool autohint = False, minshape = False, embedded = False;
    FcBool vertical = False, global_advance = True;
    int rgba = FC_RGBA_UNKNOWN;
    int hint_style = FC_HINT_FULL;
    int spacing = FC_PROPORTIONAL;
    int char_width = 0;
    if (pattern) {
        (void)FcPatternGetBool(pattern, FC_ANTIALIAS, 0, &antialias);
        (void)FcPatternGetBool(pattern, FC_HINTING, 0, &hinting);
        (void)FcPatternGetBool(pattern, FC_EMBOLDEN, 0, &embolden);
        (void)FcPatternGetBool(pattern, FC_AUTOHINT, 0, &autohint);
        (void)FcPatternGetBool(pattern, FC_MINSPACE, 0, &minshape);
        (void)FcPatternGetBool(pattern, "embeddedbitmap", 0, &embedded);
        (void)FcPatternGetBool(pattern, FC_VERTICAL_LAYOUT, 0, &vertical);
        (void)FcPatternGetBool(pattern, FC_GLOBAL_ADVANCE, 0, &global_advance);
        (void)FcPatternGetInteger(pattern, FC_RGBA, 0, &rgba);
        (void)FcPatternGetInteger(pattern, FC_HINT_STYLE, 0, &hint_style);
        (void)FcPatternGetInteger(pattern, FC_SPACING, 0, &spacing);
        (void)FcPatternGetInteger(pattern, FC_CHAR_WIDTH, 0, &char_width);
    }
    if (char_width) spacing = FC_MONO;
    int flags = FT_LOAD_DEFAULT | FT_LOAD_COLOR;
    if ((!embedded && antialias)) flags |= FT_LOAD_NO_BITMAP;
    if (!hinting || hint_style == FC_HINT_NONE) flags |= FT_LOAD_NO_HINTING;
    if (antialias) {
        if (FC_HINT_NONE < hint_style && hint_style < FC_HINT_FULL) {
            flags |= FT_LOAD_TARGET_LIGHT;
        } else {
            switch (rgba) {
            case FC_RGBA_RGB:
            case FC_RGBA_BGR:
                flags |= FT_LOAD_TARGET_LCD;
                break;
            case FC_RGBA_VRGB:
            case FC_RGBA_VBGR:
                flags |= FT_LOAD_TARGET_LCD_V;
                break;
            default:
                break;
            }
        }
    } else {
        flags |= FT_LOAD_TARGET_MONO;
    }
    if (vertical) flags |= FT_LOAD_VERTICAL_LAYOUT;
    if (autohint) flags |= FT_LOAD_FORCE_AUTOHINT;
    if (!global_advance) flags |= FT_LOAD_IGNORE_GLOBAL_ADVANCE_WIDTH;
    (void)embolden;
    f->antialias = antialias ? 1 : 0;
    f->rgba = rgba;
    f->spacing = spacing;
    f->char_width = char_width;
    f->load_flags = flags;
    f->minspace = minshape ? true : false;
    f->transform = false;
}

XftFont *_Nullable XftFontOpenPattern(Display *dpy, FcPattern *pattern)
{ 
    (void)dpy;
    if (getenv("MW_TRACE")) {
        FcChar8 *__null_terminated _Nullable fam = NULL; double px = 0;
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
    MwXftFont *__single f = ((MwXftFont *__single)(calloc(1, sizeof *f)));
    if (!f) return NULL;
    f->ref = 1;
    xft_fill_info(f, pattern);
    struct MwFont *__single raster = mw_xft_font_open(pattern, px > 0 ? (int)(px + 0.5) : 0,
                                                      f->antialias);
    if (!raster) { free(f); return NULL; }
    f->raster = raster;
    FT_Face face = mw_xft_face(raster);
    if (face && face->size) {
        f->pub.ascent = (int)(face->size->metrics.ascender >> 6);
        f->pub.descent = -(int)(face->size->metrics.descender >> 6);
        if (f->minspace) f->pub.height = f->pub.ascent + f->pub.descent;
        else f->pub.height = (int)(face->size->metrics.height >> 6);
        if (f->char_width) f->pub.max_advance_width = f->char_width;
        else f->pub.max_advance_width = (int)(face->size->metrics.max_advance >> 6);
    } else {
        f->pub.ascent  = mw_xft_ascent(f->raster);
        f->pub.descent = mw_xft_descent(f->raster);
        f->pub.height  = f->pub.ascent + f->pub.descent;
        f->pub.max_advance_width = mw_xft_max_advance(f->raster);
    }
    f->pub.charset = NULL;
    f->pub.pattern = pattern;      /* Xft takes ownership of the pattern */
    f->next = mw_xft_fonts;
    mw_xft_fonts = f;
    return &f->pub;
 }

void XftFontClose(Display *dpy, XftFont *pub)
{ 
    (void)dpy;
    if (!pub) return;
    MwXftFont *__single f = ((MwXftFont *__single)mw_xft_impl(pub));
    if (--f->ref > 0) return;
    MwXftFont *prev = NULL;
    for (MwXftFont *it = mw_xft_fonts; it; it = it->next) {
        if (it == f) {
            if (prev) prev->next = it->next;
            else mw_xft_fonts = it->next;
            break;
        }
        prev = it;
    }
    mw_xft_font_close(f->raster);
    if (pub->pattern) FcPatternDestroy(pub->pattern);
    free(f);
 }

XftFont *_Nullable XftFontCopy(Display *dpy, XftFont *pub)
{ 
    (void)dpy;
    if (pub) mw_xft_impl(pub)->ref++;
    return pub;
 }

XftFont *_Nullable XftFontOpenName(Display *dpy, int screen, _Xconst char *name)
{ 
    FcPattern *__single pat = ((FcPattern *__single)(FcNameParse((const FcChar8 *)name)));
    if (!pat) return NULL;
    FcResult res;
    FcPattern *__single match = ((FcPattern *__single)(XftFontMatch(dpy, screen, pat, &res)));
    FcPatternDestroy(pat);
    if (!match) return NULL;
    /* XftFontOpenPattern only takes ownership of the pattern on success. */
    XftFont *__single font = ((XftFont *__single)(XftFontOpenPattern(dpy, match)));
    if (!font) FcPatternDestroy(match);
    return font;
 }

XftFont *_Nullable XftFontOpen(Display *dpy, int screen, ...)
{ 
    va_list ap;
    va_start(ap, screen);
    FcPattern *__single pat = ((FcPattern *__single)(FcPatternVaBuild(NULL, ap)));
    va_end(ap);
    if (!pat) return NULL;
    FcResult res;
    FcPattern *__single match = ((FcPattern *__single)(XftFontMatch(dpy, screen, pat, &res)));
    FcPatternDestroy(pat);
    if (!match) return NULL;
    /* XftFontOpenPattern only takes ownership of the pattern on success. */
    XftFont *__single font = ((XftFont *__single)(XftFontOpenPattern(dpy, match)));
    if (!font) FcPatternDestroy(match);
    return font;
 }

Bool XftCharExists(Display *dpy, XftFont *pub, FcChar32 ucs4)
{ 
    (void)dpy;
    if (!pub) return False;
    if (pub->pattern) {
        FcCharSet *__single cs = ((FcCharSet *__single)(NULL));
        if (FcPatternGetCharSet(pub->pattern, FC_CHARSET, 0, &cs) == FcResultMatch)
            return FcCharSetHasChar(cs, ucs4);
    }
    return mw_xft_char_width(mw_xft_impl(pub)->raster, ucs4) != 0;
 }

/* ------------------------------------------------------------ extents */

/* Exact libXft glyph metric computation: hinted load, rasterization mode from
 * the pattern's antialias/rgba settings, rendered bitmap dimensions and the
 * TRUNC(ROUND(advance)) offset. */
static bool xft_glyph_metrics(XftFont *pub, FT_UInt glyph, XGlyphInfo *out)
{
    if (!pub || !out) return false;
    MwXftFont *__single mf = mw_xft_impl(pub);
    FT_Face face = xft_face(pub);
    if (!face || !face->size || !face->num_glyphs) return false;
    if (glyph >= (FT_UInt)face->num_glyphs) return false;
    FT_Int32 flags = mf->load_flags;
    FT_Error err = FT_Load_Glyph(face, glyph, flags);
    if (err) {
        if (flags & FT_LOAD_NO_BITMAP)
            err = FT_Load_Glyph(face, glyph, flags & ~FT_LOAD_NO_BITMAP);
        if (err) return false;
    }
    FT_GlyphSlot slot = face->glyph;
    if (!slot) return false;
    FT_Render_Mode mode = FT_RENDER_MODE_MONO;
    if ((face->face_flags & FT_FACE_FLAG_COLOR) != 0)
        mode = FT_RENDER_MODE_NORMAL;
    if (mf->antialias) {
        switch (mf->rgba) {
        case FC_RGBA_RGB:
        case FC_RGBA_BGR:
            mode = FT_RENDER_MODE_LCD;
            break;
        case FC_RGBA_VRGB:
        case FC_RGBA_VBGR:
            mode = FT_RENDER_MODE_LCD_V;
            break;
        default:
            mode = FT_RENDER_MODE_NORMAL;
            break;
        }
    }
    if (slot->format != FT_GLYPH_FORMAT_BITMAP) {
        if (FT_Render_Glyph(slot, mode) != 0) return false;
    }
    FT_Glyph_Metrics *gm = &slot->metrics;
    int left = (int)(gm->horiBearingX & -64);
    int right = (int)((gm->horiBearingX + gm->width + 63) & -64);
    if (mf->spacing >= FC_CHARCELL && !mf->transform &&
        (right >> 6) > pub->max_advance_width) {
        int adjust = right - (pub->max_advance_width << 6);
        if (adjust > left) adjust = left;
        left -= adjust;
        right -= adjust;
    }
    (void)left;
    (void)right;
    short xoff, yoff;
    if (mf->spacing >= FC_MONO) {
        if (mf->load_flags & FT_LOAD_VERTICAL_LAYOUT) {
            xoff = 0;
            yoff = (short)-(pub->max_advance_width);
        } else {
            short trimmed_x = (short)((slot->advance.x + 32) >> 6);
            xoff = trimmed_x < (short)pub->max_advance_width
                ? trimmed_x : (short)pub->max_advance_width;
            yoff = 0;
        }
    } else {
        xoff = (short)((slot->advance.x + 32) >> 6);
        yoff = (short)(-((slot->advance.y + 32) >> 6));
    }
    FT_Bitmap *bitmap = &slot->bitmap;
    int width = (int)bitmap->width;
    int height = (int)bitmap->rows;
    switch (bitmap->pixel_mode) {
    case FT_PIXEL_MODE_MONO:
        if (mode == FT_RENDER_MODE_MONO) break;
        /* fall through */
    case FT_PIXEL_MODE_GRAY:
    case FT_PIXEL_MODE_BGRA:
        break;
    case FT_PIXEL_MODE_LCD:
        if (mode != FT_RENDER_MODE_LCD) return false;
        width /= 3;
        break;
    case FT_PIXEL_MODE_LCD_V:
        if (mode != FT_RENDER_MODE_LCD_V) return false;
        height /= 3;
        break;
    default:
        return false;
    }
    out->width = (unsigned short)width;
    out->height = (unsigned short)height;
    out->x = (short)(-slot->bitmap_left);
    out->y = (short)(slot->bitmap_top);
    out->xOff = xoff;
    out->yOff = yoff;
    return true;
 }

static void xft_extents_glyphs(Display *dpy, XftFont *pub,
                               const FT_UInt *__bidi_indexable glyphs, int n,
                               XGlyphInfo *extents)
{
    (void)dpy;
    if (!extents) return;
    memset(extents, 0, sizeof *extents);
    if (!pub || !glyphs || n <= 0) return;
    int x = 0, y = 0;
    int ol = 0, ot = 0, orr = 0, ob = 0;
    bool have = false;
    for (int i = 0; i < n; i++) {
        XGlyphInfo g;
        memset(&g, 0, sizeof g);
        if (!xft_glyph_metrics(pub, glyphs[i], &g)) continue;
        int left = x - (int)g.x;
        int top = y - (int)g.y;
        int right = left + (int)g.width;
        int bottom = top + (int)g.height;
        if (!have) {
            ol = left; ot = top; orr = right; ob = bottom; have = true;
        } else {
            if (left < ol) ol = left;
            if (top < ot) ot = top;
            if (right > orr) orr = right;
            if (bottom > ob) ob = bottom;
        }
        x += g.xOff;
        y += g.yOff;
    }
    if (!have) return;
    extents->x = (short)(-ol);
    extents->y = (short)(-ot);
    extents->width = (unsigned short)(orr - ol);
    extents->height = (unsigned short)(ob - ot);
    extents->xOff = (short)x;
    extents->yOff = (short)y;
 }

static void text_extents_utf8(Display *dpy, XftFont *pub,
                              const char *__sized_by(len) s, int len,
                              XGlyphInfo *extents)
{
    if (!extents) return;
    memset(extents, 0, sizeof *extents);
    if (!pub || !s || len <= 0) return;
    FT_UInt *__bidi_indexable glyphs =
        malloc((size_t)len * sizeof *glyphs);
    if (!glyphs) return;
    const unsigned char *__bidi_indexable p =
        mw_xlib_text_bytes((const void *)s, (size_t)len);
    const unsigned char *__bidi_indexable end = p + len;
    int n = 0;
    while (p < end) {
        uint32_t cp = mw_utf8_next(&p, end);
        glyphs[n++] = XftCharIndex(dpy, pub, cp);
    }
    xft_extents_glyphs(dpy, pub, glyphs, n, extents);
    free(glyphs);
 }

static void text_extents(Display *dpy, XftFont *pub, const void *s, int len,
                         int bits, XGlyphInfo *extents)
{
    if (!extents) return;
    memset(extents, 0, sizeof *extents);
    if (!pub || !s || len <= 0) return;
    int n = 0;
    char *__single _Nullable u = to_utf8(s, len, bits, &n);
    if (!u) return;
    text_extents_utf8(dpy, pub, u, n, extents);
    free(u);
 }

void XftTextExtents8(Display *dpy, XftFont *pub,
                     _Xconst FcChar8 *__counted_by_or_null(len) string,
                     int len, XGlyphInfo *extents)
{  text_extents(dpy, pub, string, len, 8, extents);  }

void XftTextExtents16(Display *dpy, XftFont *pub,
                      _Xconst XftChar16 *__counted_by_or_null(len) string,
                      int len, XGlyphInfo *extents)
{  text_extents(dpy, pub, string, len, 16, extents);  }

void XftTextExtents32(Display *dpy, XftFont *pub,
                      _Xconst XftChar32 *__counted_by_or_null(len) string,
                      int len, XGlyphInfo *extents)
{  text_extents(dpy, pub, string, len, 32, extents);  }

void XftTextExtentsUtf8(Display *dpy, XftFont *pub,
                        _Xconst FcChar8 *__counted_by_or_null(len) string,
                        int len, XGlyphInfo *extents)
{  text_extents_utf8(dpy, pub, (const char *)string, len, extents);  }

void XftTextExtentsUtf16(Display *dpy, XftFont *pub,
                         _Xconst FcChar8 *__counted_by_or_null(len) string,
                         FcEndian endian, int len, XGlyphInfo *extents)
{ 
    int n = 0;
    char *__single _Nullable u = utf16_to_utf8(string, endian, len, &n);
    if (!u) { if (extents) memset(extents, 0, sizeof *extents); return; }
    text_extents_utf8(dpy, pub, u, n, extents);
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

FcPattern *_Nullable XftNameParse(_Xconst char *name)
{  return FcNameParse((const FcChar8 *)name);  }

FcBool XftNameUnparse(FcPattern *pat, char *__sized_by_or_null(len) dest,
                      int len)
{
    FcChar8 *__single _Nullable s = FcNameUnparse(pat);
    if (!s) return False;
    char *__null_terminated cs = mw_xlib_cstr((char *)s);
    if (dest && len > 0) {
        const char *__bidi_indexable sp = __null_terminated_to_indexable(cs);
        size_t lim = (size_t)len - 1;
        size_t i = 0;
        for (; i < lim && sp[i]; i++) dest[i] = sp[i];
        dest[i] = 0;
    }
    free(s);
    return True;
 }

/* One XLFD field up to the next '-': "*" is -1, empty is 0. */
static bool xlfd_int_at(const char *__bidi_indexable p, size_t *pos, int *val)
{
    *val = 0;
    size_t i = *pos;
    if (p[i] == '*') {
        *val = -1;
        i++;
    } else {
        while (p[i] >= '0' && p[i] <= '9') {
            if (*val < 100000) *val = *val * 10 + (p[i] - '0');
            i++;
        }
    }
    *pos = i;
    return p[i] == '-';
}

static void xlfd_add_string(FcPattern *pat, const char *__null_terminated object,
                            const char *__sized_by(n) s, size_t n)
{
    if (!n || (n == 1 && s[0] == '*')) return;
    char *__null_terminated _Nullable v = strndup(s, n);
    if (!v) return;
    FcPatternAddString(pat, object, (const FcChar8 *)v);
    free(v);
}

static int xlfd_weight(const char *__sized_by(n) s, size_t n)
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
    for (size_t i = 0; i < sizeof weights / sizeof *weights; i++) {
        if (strlen(weights[i].name) != n) continue;
        const char *__bidi_indexable nm =
            __null_terminated_to_indexable(weights[i].name);
        size_t j = 0;
        while (j < n) {
            unsigned char a = (unsigned char)s[j];
            unsigned char b = (unsigned char)nm[j];
            if (a >= 'A' && a <= 'Z') a = (unsigned char)(a - 'A' + 'a');
            if (a != b) break;
            j++;
        }
        if (j == n) return weights[i].weight;
    }
    return -1;
}

FcPattern *_Nullable XftXlfdParse(_Xconst char *xlfd_orig, Bool ignore_scalable,
                        Bool complete)
{
    (void)complete;
    const char *__bidi_indexable p = __null_terminated_to_indexable(xlfd_orig);
    int pixel = 0, point = 0, resx = 0, resy = 0, avg = 0;
    if (p[0] != '-') return NULL;
    /* foundry family weight slant setwidth style pixel point resx resy
     * spacing average registry encoding */
    size_t field_start[14], field_len[14];
    size_t cur = 1;
    for (int i = 0; i < 14; i++) {
        field_start[i] = cur;
        if (i == 13) {
            size_t j = cur;
            while (p[j] && p[j] != '-') j++;
            if (p[j] == '-') return NULL;
            field_len[i] = j - cur;
            break;
        }
        if (i == 6 || i == 7 || i == 8 || i == 9 || i == 11) {
            size_t pos = cur;
            int val = 0;
            if (!xlfd_int_at(p, &pos, &val)) return NULL;
            field_len[i] = pos - cur;
            cur = pos + 1;
            if (i == 6) pixel = val;
            else if (i == 7) point = val;
            else if (i == 8) resx = val;
            else if (i == 9) resy = val;
            else avg = val;
        } else {
            size_t j = cur;
            while (p[j] && p[j] != '-') j++;
            if (!p[j]) return NULL;
            field_len[i] = j - cur;
            cur = j + 1;
        }
    }
    (void)resx; (void)resy; (void)avg;
    if (pixel == 0 && point == 0 && ignore_scalable) return NULL;

    FcPattern *__single pat = FcPatternCreate();
    if (!pat) return NULL;
    xlfd_add_string(pat, FC_FOUNDRY, p + field_start[0], field_len[0]);
    xlfd_add_string(pat, FC_FAMILY, p + field_start[1], field_len[1]);
    int weight = xlfd_weight(p + field_start[2], field_len[2]);
    if (weight >= 0) FcPatternAddInteger(pat, FC_WEIGHT, weight);
    if (field_len[3] == 1) {
        switch (p[field_start[3]]) {
        case 'r': case 'R': FcPatternAddInteger(pat, FC_SLANT, FC_SLANT_ROMAN); break;
        case 'i': case 'I': FcPatternAddInteger(pat, FC_SLANT, FC_SLANT_ITALIC); break;
        case 'o': case 'O': FcPatternAddInteger(pat, FC_SLANT, FC_SLANT_OBLIQUE); break;
        }
    }
    if (pixel > 0) FcPatternAddDouble(pat, FC_PIXEL_SIZE, (double)pixel);
    if (point > 0) FcPatternAddDouble(pat, FC_SIZE, point / 10.0);
    if (field_len[10] == 1) {
        switch (p[field_start[10]]) {
        case 'p': case 'P': FcPatternAddInteger(pat, FC_SPACING, FC_PROPORTIONAL); break;
        case 'm': case 'M': FcPatternAddInteger(pat, FC_SPACING, FC_MONO); break;
        case 'c': case 'C': FcPatternAddInteger(pat, FC_SPACING, FC_CHARCELL); break;
        }
    }
    return pat;
 }

XftFont *_Nullable XftFontOpenXlfd(Display *dpy, int screen, _Xconst char *xlfd)
{ 
    FcPattern *__single _Nullable pat =
        XftXlfdParse(xlfd, False, False);
    if (!pat) return NULL;
    FcResult res;
    FcPattern *__single _Nullable match = XftFontMatch(dpy, screen, pat, &res);
    FcPatternDestroy(pat);
    if (!match) return NULL;
    XftFont *__single _Nullable font = XftFontOpenPattern(dpy, match);
    if (!font) FcPatternDestroy(match);
    return font;
 }

/* XftListFonts(dpy, screen, pattern elements..., NULL, object names..., NULL) */
FcFontSet *_Nullable XftListFonts(Display *dpy, int screen, ...)
{ 
    (void)dpy; (void)screen;
    va_list ap;
    va_start(ap, screen);
    struct MwFcListArgs fa = mw_fc_list_fonts_args(ap);
    va_end(ap);
    FcPattern *__single _Nullable pat = fa.pat;
    FcObjectSet *__single _Nullable os = fa.os;
    if (!pat) return NULL;
    FcFontSet *__single _Nullable fs = os ? FcFontList(NULL, pat, os) : NULL;
    FcPatternDestroy(pat);
    if (os) FcObjectSetDestroy(os);
    return fs;
 }

int XftGetVersion(void) {  return XftVersion;  }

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
    return (FT_UInt)mw_xft_char_index(mw_xft_impl(pub)->raster, ucs4);
 }

FT_Face _Nullable XftLockFace(XftFont *pub)
{ 
    if (!pub) return NULL;
    return xft_face(pub);
 }

void XftUnlockFace(XftFont *pub) {  (void)pub;  }

Bool XftDefaultSet(Display *dpy, FcPattern *defaults)
{ 
    (void)dpy;
    /* fontconfig's own defaults already apply; accept and discard the caller's
     * so applications that set defaults do not fail. */
    if (defaults) FcPatternDestroy(defaults);
    return True;
 }


static bool xft_default_bool(Display *dpy, const char *__null_terminated object,
                             bool def)
{
    char *raw = dpy ? XGetDefault(dpy, "Xft", object) : NULL;
    if (!raw) return def;
    const char *__null_terminated s = mw_xlib_cstr(raw);
    const char *__bidi_indexable sv = __null_terminated_to_indexable(s);
    char c0 = sv[0];
    if (c0 >= 'A' && c0 <= 'Z') c0 = (char)(c0 - 'A' + 'a');
    if (c0 == 't' || c0 == 'y' || c0 == '1') return true;
    if (c0 == 'f' || c0 == 'n' || c0 == '0') return false;
    if (c0 == 'o') {
        char c1 = sv[1];
        if (c1 >= 'A' && c1 <= 'Z') c1 = (char)(c1 - 'A' + 'a');
        if (c1 == 'n') return true;
    }
    return def;
}

static int xft_default_int(Display *dpy, const char *__null_terminated object,
                           int def)
{
    char *raw = dpy ? XGetDefault(dpy, "Xft", object) : NULL;
    if (!raw) return def;
    const char *__null_terminated s = mw_xlib_cstr(raw);
    int i = 0;
    if (FcNameConstant((const FcChar8 *)s, &i)) return i;
    return (int)strtol(s, NULL, 0);
}

static double xft_default_double(Display *dpy, const char *__null_terminated object,
                                 double def)
{
    char *raw = dpy ? XGetDefault(dpy, "Xft", object) : NULL;
    if (!raw) return def;
    const char *__null_terminated s = mw_xlib_cstr(raw);
    return strtod(s, NULL);
}

static void xft_add_default_bool(FcPattern *pattern, Display *dpy,
                                 const char *object, bool def)
{
    FcBool cur = FcFalse;
    if (FcPatternGetBool(pattern, object, 0, &cur) == FcResultNoMatch)
        FcPatternAddBool(pattern, object,
                         xft_default_bool(dpy, object, def) ? FcTrue : FcFalse);
}

static void xft_add_default_int(FcPattern *pattern, Display *dpy,
                                const char *object, int def)
{
    int cur = 0;
    if (FcPatternGetInteger(pattern, object, 0, &cur) == FcResultNoMatch)
        FcPatternAddInteger(pattern, object, xft_default_int(dpy, object, def));
}

static void xft_add_default_double(FcPattern *pattern, Display *dpy,
                                   const char *object, double def)
{
    double cur = 0;
    if (FcPatternGetDouble(pattern, object, 0, &cur) == FcResultNoMatch)
        FcPatternAddDouble(pattern, object, xft_default_double(dpy, object, def));
}

void XftDefaultSubstitute(Display *dpy, int screen, FcPattern *pattern)
{ 
    if (!pattern) return;
    xft_add_default_bool(pattern, dpy, XFT_RENDER, XftDefaultHasRender(dpy));
    xft_add_default_bool(pattern, dpy, FC_ANTIALIAS, True);
    xft_add_default_bool(pattern, dpy, FC_EMBOLDEN, False);
    xft_add_default_bool(pattern, dpy, FC_HINTING, True);
    xft_add_default_int(pattern, dpy, FC_HINT_STYLE, FC_HINT_FULL);
    xft_add_default_bool(pattern, dpy, FC_AUTOHINT, False);
    xft_add_default_int(pattern, dpy, FC_RGBA, FC_RGBA_UNKNOWN);
    xft_add_default_int(pattern, dpy, FC_LCD_FILTER, FC_LCD_DEFAULT);
    xft_add_default_bool(pattern, dpy, FC_MINSPACE, False);
    double dpi = 96.0;
    if (dpy && screen >= 0 && screen < XScreenCount(dpy) &&
        XDisplayHeightMM(dpy, screen) > 0)
        dpi = (double)XDisplayHeight(dpy, screen) * 25.4 /
              (double)XDisplayHeightMM(dpy, screen);
    xft_add_default_double(pattern, dpy, FC_DPI, dpi);
    xft_add_default_double(pattern, dpy, FC_SCALE, 1.0);
    xft_add_default_int(pattern, dpy, XFT_MAX_GLYPH_MEMORY, 1048576);
    FcDefaultSubstitute(pattern);
 }

static void draw_glyph_run(XftDraw *draw, _Xconst XftColor *color,
                           XftFont *pub,
                           const unsigned int *__counted_by(n) glyphs,
                           const int *__counted_by(n) xs,
                           const int *__counted_by(n) ys, int n);

void XftDrawCharSpec(XftDraw *draw, _Xconst XftColor *color, XftFont *pub,
                     _Xconst XftCharSpec *__counted_by_or_null(len) chars,
                     int len)
{
    if (!draw || !color || !pub || !chars || len <= 0) return;
    unsigned int *__bidi_indexable gl = malloc((size_t)len * sizeof *gl);
    int *__bidi_indexable xs = malloc((size_t)len * sizeof *xs);
    int *__bidi_indexable ys = malloc((size_t)len * sizeof *ys);
    if (!gl || !xs || !ys) {
        free(gl);
        free(xs);
        free(ys);
        return;
    }
    for (int i = 0; i < len; i++) {
        gl[i] = XftCharIndex(draw->dpy, pub, chars[i].ucs4);
        xs[i] = chars[i].x;
        ys[i] = chars[i].y;
    }
    draw_glyph_run(draw, color, pub, gl, xs, ys, len);
    free(gl);
    free(xs);
    free(ys);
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
    XRenderPictFormat *__single fmt = ((XRenderPictFormat *__single)(XRenderFindVisualFormat(draw->dpy, draw->visual)));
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
    if (!pub) return 0;
    XGlyphInfo gi;
    if (!xft_glyph_metrics(pub, glyph, &gi)) return 0;
    return gi.xOff;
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

void XftGlyphExtents(Display *dpy, XftFont *pub,
                     _Xconst FT_UInt *__counted_by_or_null(nglyphs) glyphs,
                     int nglyphs, XGlyphInfo *extents)
{
    (void)dpy;
    if (!extents) return;
    memset(extents, 0, sizeof *extents);
    if (!pub || !glyphs || nglyphs <= 0) return;
    int x = 0, y = 0;
    int ol = 0, ot = 0, orr = 0, ob = 0;
    bool have = false;
    for (int i = 0; i < nglyphs; i++) {
        XGlyphInfo g;
        memset(&g, 0, sizeof g);
        if (!xft_glyph_metrics(pub, glyphs[i], &g)) continue;
        int left = x - (int)g.x;
        int top = y - (int)g.y;
        int right = left + (int)g.width;
        int bottom = top + (int)g.height;
        if (!have) {
            ol = left; ot = top; orr = right; ob = bottom; have = true;
        } else {
            if (left < ol) ol = left;
            if (top < ot) ot = top;
            if (right > orr) orr = right;
            if (bottom > ob) ob = bottom;
        }
        x += g.xOff;
        y += g.yOff;
    }
    if (!have) return;
    extents->x = (short)(-ol);
    extents->y = (short)(-ot);
    extents->width = (unsigned short)(orr - ol);
    extents->height = (unsigned short)(ob - ot);
    extents->xOff = (short)x;
    extents->yOff = (short)y;
 }

static void draw_glyph_run(XftDraw *draw, _Xconst XftColor *color,
                           XftFont *pub,
                           const unsigned int *__counted_by(n) glyphs,
                           const int *__counted_by(n) xs,
                           const int *__counted_by(n) ys, int n)
{ 
    if (!draw || !color || !pub || !glyphs || n <= 0) return;
    mw_xft_draw_glyphs(draw->dpy, draw->drawable,
                       mw_xft_impl(pub)->raster, glyphs, xs, ys, n,
                       xft_argb(color), draw->clip, draw->nclip);
 }

void XftDrawGlyphs(XftDraw *draw, _Xconst XftColor *color, XftFont *pub,
                   int x, int y,
                   _Xconst FT_UInt *__counted_by_or_null(nglyphs) glyphs,
                   int nglyphs)
{
    if (!draw || !color || !pub || !glyphs || nglyphs <= 0) return;
    int *__bidi_indexable xs = malloc(sizeof *xs * (size_t)nglyphs);
    int *__bidi_indexable ys = malloc(sizeof *ys * (size_t)nglyphs);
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
                      _Xconst XftGlyphSpec *__counted_by_or_null(len) glyphs,
                      int len)
{
    if (!draw || !color || !pub || !glyphs || len <= 0) return;
    unsigned int *__bidi_indexable gl = malloc(sizeof *gl * (size_t)len);
    int *__bidi_indexable xs = malloc(sizeof *xs * (size_t)len);
    int *__bidi_indexable ys = malloc(sizeof *ys * (size_t)len);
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
                          _Xconst XftGlyphFontSpec *__counted_by_or_null(len) glyphs,
                          int len)
{
    if (!draw || !color || !glyphs || len <= 0) return;
    int i = 0;
    while (i < len) {
        XftFont *pub = glyphs[i].font;
        int j = i + 1;
        while (j < len && glyphs[j].font == pub) j++;
        int n = j - i;
        unsigned int *__bidi_indexable gl = malloc(sizeof *gl * (size_t)n);
        int *__bidi_indexable xs = malloc(sizeof *xs * (size_t)n);
        int *__bidi_indexable ys = malloc(sizeof *ys * (size_t)n);
        if (gl && xs && ys) {
            for (int k = 0; k < n; k++) {
                gl[k] = glyphs[i + k].glyph;
                xs[k] = glyphs[i + k].x;
                ys[k] = glyphs[i + k].y;
            }
            draw_glyph_run(draw, color, pub, gl, xs, ys, n);
        }
        free(gl);
        free(xs);
        free(ys);
        i = j;
    }
 }

void XftDrawCharFontSpec(XftDraw *draw, _Xconst XftColor *color,
                         _Xconst XftCharFontSpec *__counted_by_or_null(len) chars,
                         int len)
{
    if (!draw || !color || !chars || len <= 0) return;
    int i = 0;
    while (i < len) {
        XftFont *pub = chars[i].font;
        int j = i + 1;
        while (j < len && chars[j].font == pub) j++;
        int n = j - i;
        unsigned int *__bidi_indexable gl = malloc(sizeof *gl * (size_t)n);
        int *__bidi_indexable xs = malloc(sizeof *xs * (size_t)n);
        int *__bidi_indexable ys = malloc(sizeof *ys * (size_t)n);
        if (gl && xs && ys) {
            for (int k = 0; k < n; k++) {
                gl[k] = XftCharIndex(draw->dpy, pub, chars[i + k].ucs4);
                xs[k] = chars[i + k].x;
                ys[k] = chars[i + k].y;
            }
            draw_glyph_run(draw, color, pub, gl, xs, ys, n);
        }
        free(gl);
        free(xs);
        free(ys);
        i = j;
    }
 }

/* ---------------------------------------------------------------- init */
int XftInit(_Xconst char *config) {  (void)config; return 1;  }
FcBool XftInitFtLibrary(void) {  return 1;  }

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
                             const unsigned int *__counted_by(n) glyphs,
                             const int *__counted_by(n) xs,
                             const int *__counted_by(n) ys, int n,
                             unsigned argb)
{
    if (!dst || !pub || !glyphs || n <= 0) return;
    unsigned long dr;
    if (!mw_render_picture_drawable(dpy, (XID)dst, &dr)) return;
    mw_xft_draw_glyphs(dpy, dr, mw_xft_impl(pub)->raster, glyphs, xs, ys, n,
                       argb, NULL, 0);
 }

void XftGlyphSpecRender(Display *dpy, int op, Picture src, XftFont *pub,
                        Picture dst, int srcx, int srcy,
                        _Xconst XftGlyphSpec *__counted_by_or_null(nglyphs) glyphs,
                        int nglyphs)
{
    (void)op; (void)srcx; (void)srcy;
    /* The shim drains Render requests lazily; the Picture was created by an
     * earlier request, so process it before looking it up. */
    mw_render_finish(dpy);
    if (!pub || !glyphs || nglyphs <= 0) return;
    unsigned int *__bidi_indexable gl = malloc(sizeof *gl * (size_t)nglyphs);
    int *__bidi_indexable xs = malloc(sizeof *xs * (size_t)nglyphs);
    int *__bidi_indexable ys = malloc(sizeof *ys * (size_t)nglyphs);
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
                       _Xconst XftCharSpec *__counted_by_or_null(len) chars,
                       int len)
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
                            _Xconst XftGlyphFontSpec *__counted_by_or_null(nglyphs) glyphs,
                            int nglyphs)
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
                           _Xconst XftCharFontSpec *__counted_by_or_null(len) chars,
                           int len)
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
                    _Xconst FT_UInt *__counted_by_or_null(nglyphs) glyphs,
                    int nglyphs)
{
    (void)op; (void)srcx; (void)srcy;
    mw_render_finish(dpy);
    if (!pub || !glyphs || nglyphs <= 0) return;
    int *__bidi_indexable xs = malloc(sizeof *xs * (size_t)nglyphs);
    int *__bidi_indexable ys = malloc(sizeof *ys * (size_t)nglyphs);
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
 * XftGlyphRender.  The ABI passes one untyped string pointer plus an encoding
 * selector, so this single audited reader handles the byte/word unpacking. */
enum {
    XFT_TX_8, XFT_TX_16, XFT_TX_32,
    XFT_TX_16BE, XFT_TX_16LE, XFT_TX_32BE, XFT_TX_32LE
};

static FcChar32 xft_get_char(const unsigned char *__bidi_indexable s, int i,
                             int mode)
{
    switch (mode) {
    case XFT_TX_8:    return (FcChar32)s[(size_t)i];
    case XFT_TX_16: {
        uint16_t v = 0;
        _Slice(const unsigned char, sp, s, (size_t)i * 2, 2);
        (void)sp_n;
        memcpy(&v, sp, sizeof v);
        return (FcChar32)v;
    }
    case XFT_TX_32: {
        uint32_t v = 0;
        _Slice(const unsigned char, sp, s, (size_t)i * 4, 4);
        (void)sp_n;
        memcpy(&v, sp, sizeof v);
        return (FcChar32)v;
    }
    case XFT_TX_16BE:
        return ((FcChar32)s[(size_t)i * 2] << 8) |
               (FcChar32)s[(size_t)i * 2 + 1];
    case XFT_TX_16LE:
        return ((FcChar32)s[(size_t)i * 2 + 1] << 8) |
               (FcChar32)s[(size_t)i * 2];
    case XFT_TX_32BE:
        return ((FcChar32)s[(size_t)i * 4] << 24) |
               ((FcChar32)s[(size_t)i * 4 + 1] << 16) |
               ((FcChar32)s[(size_t)i * 4 + 2] << 8) |
               (FcChar32)s[(size_t)i * 4 + 3];
    case XFT_TX_32LE:
        return ((FcChar32)s[(size_t)i * 4 + 3] << 24) |
               ((FcChar32)s[(size_t)i * 4 + 2] << 16) |
               ((FcChar32)s[(size_t)i * 4 + 1] << 8) |
               (FcChar32)s[(size_t)i * 4];
    }
    return 0;
}

static void text_render(Display *dpy, int op, Picture src, XftFont *pub,
                        Picture dst, int srcx, int srcy, int x, int y,
                        const void *string, int len, int mode)
{
    if (!pub || !string || len <= 0) { mw_render_finish(dpy); return; }
    size_t unit = (mode == XFT_TX_8) ? 1 :
                  (mode == XFT_TX_16 || mode == XFT_TX_16BE ||
                   mode == XFT_TX_16LE) ? 2 : 4;
    if ((size_t)len > SIZE_MAX / (unit * sizeof(int))) return;
    FT_UInt *__bidi_indexable gl = malloc(sizeof *gl * (size_t)len);
    if (!gl) return;
    const unsigned char *__bidi_indexable raw =
        mw_xlib_text_bytes((const void *)string, (size_t)len * unit);
    for (int i = 0; i < len; i++)
        gl[i] = XftCharIndex(dpy, pub, xft_get_char(raw, i, mode));
    XftGlyphRender(dpy, op, src, pub, dst, srcx, srcy, x, y, gl, len);
    free(gl);
 }

void XftTextRender8(Display *dpy, int op, Picture src, XftFont *pub,
                    Picture dst, int srcx, int srcy, int x, int y,
                    _Xconst FcChar8 *__counted_by_or_null(len) string, int len)
{  text_render(dpy, op, src, pub, dst, srcx, srcy, x, y, string, len, XFT_TX_8);  }

void XftTextRender16(Display *dpy, int op, Picture src, XftFont *pub,
                     Picture dst, int srcx, int srcy, int x, int y,
                     _Xconst FcChar16 *__counted_by_or_null(len) string, int len)
{  text_render(dpy, op, src, pub, dst, srcx, srcy, x, y, string, len, XFT_TX_16);  }

void XftTextRender16BE(Display *dpy, int op, Picture src, XftFont *pub,
                       Picture dst, int srcx, int srcy, int x, int y,
                       _Xconst FcChar8 *__counted_by_or_null(len * 2) string, int len)
{  text_render(dpy, op, src, pub, dst, srcx, srcy, x, y, string, len, XFT_TX_16BE);  }

void XftTextRender16LE(Display *dpy, int op, Picture src, XftFont *pub,
                       Picture dst, int srcx, int srcy, int x, int y,
                       _Xconst FcChar8 *__counted_by_or_null(len * 2) string, int len)
{  text_render(dpy, op, src, pub, dst, srcx, srcy, x, y, string, len, XFT_TX_16LE);  }

void XftTextRender32(Display *dpy, int op, Picture src, XftFont *pub,
                     Picture dst, int srcx, int srcy, int x, int y,
                     _Xconst FcChar32 *__counted_by_or_null(len) string, int len)
{  text_render(dpy, op, src, pub, dst, srcx, srcy, x, y, string, len, XFT_TX_32);  }

void XftTextRender32BE(Display *dpy, int op, Picture src, XftFont *pub,
                       Picture dst, int srcx, int srcy, int x, int y,
                       _Xconst FcChar8 *__counted_by_or_null(len * 4) string, int len)
{  text_render(dpy, op, src, pub, dst, srcx, srcy, x, y, string, len, XFT_TX_32BE);  }

void XftTextRender32LE(Display *dpy, int op, Picture src, XftFont *pub,
                       Picture dst, int srcx, int srcy, int x, int y,
                       _Xconst FcChar8 *__counted_by_or_null(len * 4) string, int len)
{  text_render(dpy, op, src, pub, dst, srcx, srcy, x, y, string, len, XFT_TX_32LE);  }

/* The UTF forms take len in bytes. */
void XftTextRenderUtf8(Display *dpy, int op, Picture src, XftFont *pub,
                       Picture dst, int srcx, int srcy, int x, int y,
                       _Xconst FcChar8 *__counted_by_or_null(len) string, int len)
{
    if (!string || len <= 0) { mw_render_finish(dpy); return; }
    FcChar32 *__bidi_indexable u = malloc(sizeof *u * (size_t)len);
    if (!u) return;
    int n = 0, off = 0, rem = len;
    while (rem > 0 && n < len) {
        int used = FcUtf8ToUcs4(string + off, &u[n], rem);
        if (used <= 0) break;
        n++;
        off += used;
        rem -= used;
    }
    text_render(dpy, op, src, pub, dst, srcx, srcy, x, y, u, n, XFT_TX_32);
    free(u);
 }

void XftTextRenderUtf16(Display *dpy, int op, Picture src, XftFont *pub,
                        Picture dst, int srcx, int srcy, int x, int y,
                        _Xconst FcChar8 *__counted_by_or_null(len) string,
                        FcEndian endian, int len)
{
    int n = 0;
    FcChar32 *__single _Nullable u = utf16_to_ucs4(string, endian, len, &n);
    if (!u) { mw_render_finish(dpy); return; }
    text_render(dpy, op, src, pub, dst, srcx, srcy, x, y, u, n, XFT_TX_32);
    free(u);
 }

/* ----------------------------------------------------------- XftFontInfo */

struct _XftFontInfo {
    FcPattern *_Unchecked _Nullable pattern;
    FcChar32   hash;
};

XftFontInfo *_Nullable XftFontInfoCreate(Display *dpy, _Xconst FcPattern *pattern)
{ 
    (void)dpy;
    if (!pattern) return NULL;
    FcChar8 *__null_terminated _Nullable file = NULL;
    if (FcPatternGetString(pattern, FC_FILE, 0, &file) != FcResultMatch)
        return NULL;
    XftFontInfo *__single fi = ((XftFontInfo *__single)(calloc(1, sizeof *fi)));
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

XftFont *_Nullable XftFontOpenInfo(Display *dpy, FcPattern *_Nullable pattern, XftFontInfo *fi)
{ 
    if (pattern)
        return XftFontOpenPattern(dpy, pattern);
    if (!fi || !fi->pattern) return NULL;
    FcPattern *__single _Nullable dup = FcPatternDuplicate(fi->pattern);
    if (!dup) return NULL;
    XftFont *__single _Nullable f = XftFontOpenPattern(dpy, dup);
    if (!f) FcPatternDestroy(dup);
    return f;
 }
