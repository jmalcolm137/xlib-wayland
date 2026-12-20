/* render.c — the Render extension, implemented on the shim's raster backend.
 *
 * The shim installs as libX11.so.6, so the ecosystem libXrender binds to us and
 * drives the Render wire protocol through Xlib's internal request/reply
 * machinery.  We intercept those requests at the major opcode XQueryExtension
 * ("RENDER") returns, keep a Picture/GlyphSet object model, and rasterise each
 * operation with cairo (the active backend; see mw_surface_cairo()).
 *
 * This replaces the old "the core protocol fallback is good enough" behaviour:
 * with Render present, cairo-xlib and Xft use their real compositing paths.
 *
 * Requests arrive through mw_render_finish(), called from _XGetRequest (the
 * previous request is complete once the next one starts), from _XReply (the
 * request being answered) and from flush.  Replies are filled by
 * mw_render_reply(); variable reply data is served by mw_render_read().
 */
#include "mw_safe.h"
#include "internal.h"

#include <X11/extensions/render.h>
#include <X11/extensions/renderproto.h>

#include <cairo.h>
#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MW_RENDER_MAJOR 0
#define MW_RENDER_MINOR 11

/* Our PictFormat ids. */
#define FMT_ARGB32 1
#define FMT_RGB24  2
#define FMT_A8     3
#define FMT_A1     4
#define FMT_XRGB32 5
#define FMT_XBGR32 6

/* Render requests arrive as packed legacy wire bytes from libXRender; copy
 * the length-checked fixed header into a local object so field reads use the
 * declared wire struct layout without a raw pointer cast. */
#define REQ_DECL(type, b, len, r) \
    type r##_storage; \
    const type *__single r = NULL; \
    do { \
        if ((len) >= sizeof r##_storage) { \
            _Slice(const unsigned char, r##_slice, (b), 0, sizeof r##_storage); \
            (void)r##_slice_n; \
            memcpy(&r##_storage, r##_slice, sizeof r##_storage); \
            r = &r##_storage; \
        } \
    } while (0)

/* Packed little-endian wire byte accessor for Render request arrays. */
static unsigned req_byte_at(const unsigned char *__counted_by(len) b, size_t len, size_t off)
{
    if (!b || off >= len) return 0;
    return b[off];
}
static int req_i16_at(const unsigned char *__counted_by(len) b, size_t len, size_t off)
{
    if (!b || off + 2 > len) return 0;
    return (short)(req_byte_at(b, len, off) | (req_byte_at(b, len, off + 1) << 8));
}
static unsigned req_u32_at(const unsigned char *__counted_by(len) b, size_t len, size_t off)
{
    if (!b || off + 4 > len) return 0;
    return (unsigned)req_byte_at(b, len, off) |
           ((unsigned)req_byte_at(b, len, off + 1) << 8) |
           ((unsigned)req_byte_at(b, len, off + 2) << 16) |
           ((unsigned)req_byte_at(b, len, off + 3) << 24);
}
static int req_mem_eq(const unsigned char *__counted_by(len) b, size_t len, size_t off,
                      const char *__counted_by(n) s, size_t n)
{
    if (!b || off + n > len) return 0;
    for (size_t i = 0; i < n; i++)
        if (req_byte_at(b, len, off + i) != (unsigned char)s[i]) return 0;
    return 1;
}

/* Formats with no alpha channel: the destination alpha is implicitly 1.0. */
static int fmt_is_opaque(int fmt)
{ 
    return fmt == FMT_RGB24 || fmt == FMT_XRGB32 || fmt == FMT_XBGR32;
 }

static int fmt_legacy(int fmt);
static uint32_t fmt_from_argb(uint32_t v, int fmt);
static uint32_t fmt_dst_rgb(uint32_t v, int fmt);
static void fmt_to_argb(uint32_t *__bidi_indexable px, size_t n, int fmt);

/* Raw pixel/object array accessors used by checked Render paths after their
 * own bounds checks. */
static void glyph_assign(MwGlyph *dst, const MwGlyph *src)
{
    dst->gid = src->gid;
    dst->surface = src->surface;
    dst->w = src->w;
    dst->h = src->h;
    dst->gx = src->gx;
    dst->gy = src->gy;
    dst->gox = src->gox;
    dst->goy = src->goy;
    dst->used = src->used;
}
static void glyph_clear(MwGlyph *g)
{
    g->gid = 0;
    g->surface = NULL;
    g->w = 0; g->h = 0;
    g->gx = 0; g->gy = 0;
    g->gox = 0; g->goy = 0;
    g->used = 0;
}

/* pixman's rectangle list is returned as a raw pointer with a count out-param;
 * access its boxes through this audited indexed accessor. */

/* Typed surface backend handle and pixel-buffer accessors. */
static cairo_surface_t *_Nullable surface_native(MwSurface *s)
{
    return mw_surface_cairo(s);
}
static uint32_t *__bidi_indexable _Nullable surface_pixels(MwSurface *s)
{
    return mw_surface_px_mut(s);
}
/* Typed view of a scratch Cairo image surface's pixel buffer. */
static uint32_t *__bidi_indexable _Nullable image_px(cairo_surface_t *cs)
{
    unsigned char *data = cairo_image_surface_get_data(cs);
    int stride = cairo_image_surface_get_stride(cs);
    int h = cairo_image_surface_get_height(cs);
    if (!data || stride <= 0 || (stride % 4) != 0 || h <= 0) return NULL;
    size_t row_px = (size_t)stride / 4;
    if ((size_t)h > SIZE_MAX / row_px) return NULL;
    return mw_xlib_u32_mut(data, row_px * (size_t)h);
}
int mw_render_opcode(void) {  return 138;  }

static MwRenderPicture *_Nullable pic(Display *d, XID id)
{
    return mw_lookup_picture(d, id);
 }

/* For the Xft Render-level entry points (xft.c): the drawable behind a Picture
 * and, for a solid fill, its colour.  Return non-zero on success. */
int mw_render_picture_drawable(Display *d, XID picture, unsigned long *drawable)
{
    MwRenderPicture *__single p = ((MwRenderPicture *__single)(pic(d, picture)));
    if (!p || p->kind != PK_DRAWABLE) return 0;
    if (drawable) *drawable = p->drawable;
    return 1;
 }

int mw_render_picture_solid(Display *d, XID picture, unsigned short rgba[4])
{
    MwRenderPicture *__single p = ((MwRenderPicture *__single)(pic(d, picture)));
    if (!p || p->kind != PK_SOLID) return 0;
    if (rgba) {
        rgba[0] = p->color.red;
        rgba[1] = p->color.green;
        rgba[2] = p->color.blue;
        rgba[3] = p->color.alpha;
    }
    return 1;
 }

/* XFixesSetPictureClipRegion: the region (None clears the clip) becomes the
 * picture's rectangle clip, as SetPictureClipRectangles would. */
/* Converts a Region rectangle list into pixman clip rectangles through raw
 * rectangle-array indexing. */
void mw_xfixes_set_picture_clip(Display *d, unsigned long picture, int x_origin,
                                int y_origin, Region _Nullable region)
{
    /* XFixes calls are synchronous library entry points while Render requests
     * are buffered; drain earlier Render requests so the picture exists before
     * the clip is installed in wire order. */
    mw_render_drain(d);
    MwRenderPicture *__single p = ((MwRenderPicture *__single)(pic(d, picture)));
    if (!p) return;
    if (p->has_clip) { pixman_region32_fini(&p->clip); p->has_clip = 0; }
    p->has_clip_mask = 0;
    p->clip_mask = None;
    if (!region) return;
    int n = mw_region_rect_count(region);
    pixman_region32_init(&p->clip);
    p->has_clip = 1;
    for (int i = 0; i < n; i++) {
        XRectangle r;
        if (mw_region_rect_at(region, i, &r))
            pixman_region32_union_rect(&p->clip, &p->clip, r.x + x_origin,
                                       r.y + y_origin, r.width, r.height);
    }
 }

/* XFixesCreateRegionFromPicture: the picture's rectangle clip, added to
 * `out`.  Returns 0 for an unknown picture. */
/* Reads pixman clip boxes through the raw box-array accessor. */
int mw_xfixes_picture_clip(Display *d, unsigned long picture, Region out)
{
    mw_render_drain(d);
    MwRenderPicture *__single p = ((MwRenderPicture *__single)(pic(d, picture)));
    if (!p) return 0;
    if (!p->has_clip) return 1;
    int n = 0;
    const pixman_box32_t *__bidi_indexable b =
        mw_pixman_boxes_view(&p->clip, &n);
    for (int i = 0; i < n && b; i++) {
        const pixman_box32_t *box = &b[i];
        XRectangle r = { (short)box->x1, (short)box->y1,
                         (unsigned short)(box->x2 - box->x1),
                         (unsigned short)(box->y2 - box->y1) };
        XUnionRectWithRegion(&r, out, out);
    }
    return 1;
 }

static MwGlyphSet *_Nullable glyphset(Display *d, XID id)
{
    return mw_lookup_glyphset(d, id);
 }

/* --------------------------------------------------------------- geometry */

static double frac(INT32 v) {  return (double)v / 65536.0;  }

static MwSurface *_Nullable pic_surface(Display *d, MwRenderPicture *_Nullable p)
{ 
    if (!p || p->kind != PK_DRAWABLE) return NULL;
    return mw_drawable_surface(d, p->drawable, NULL, NULL, NULL);
 }

static MwWindow *_Nullable pic_window(Display *d, MwRenderPicture *_Nullable p)
{ 
    if (!p || p->kind != PK_DRAWABLE) return NULL;
    return mw_window(d, p->drawable);
 }

/* A destination picture without an alpha channel (the r8g8b8 visual, say) is
 * opaque: the X server treats its destination alpha as 1.0, and rendercheck's
 * reference does the same (color_correct() forces a=1 when the format has no
 * alphaMask).  Our surfaces are always ARGB32, so we force the alpha byte of
 * the touched pixels back to 255 after compositing.  Without this, operators
 * that read the destination alpha -- In, Atop, Out and their reverses -- treat
 * the window as translucent, and the whole r8g8b8 gradient group fails.  RGB is
 * premultiplied, so raising only the alpha byte keeps the colour unchanged,
 * which is exactly what dropping the alpha channel on a real depth-24 drawable
 * does. */
/* Forces destination alpha on raw scaled surface pixel rows. */
static void force_opaque(MwSurface *_Nullable s, int x, int y, int w, int h)
{
    if (!s || w <= 0 || h <= 0) return;
    int sw = mw_surface_width(s), sh = mw_surface_height(s);
    int stride = mw_surface_stride(s) / 4;
    uint32_t *__bidi_indexable _Nullable px = surface_pixels(s);
    if (!px || stride <= 0) return;
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > sw) w = sw - x;
    if (y + h > sh) h = sh - y;
    if (w <= 0 || h <= 0) return;
    cairo_surface_t *_Nullable cs = surface_native(s);
    if (cs) cairo_surface_flush(cs);
    /* x/y/w/h are logical; a HiDPI window surface is `scale` times larger. */
    int sc = mw_surface_scale(s);
    for (int j = 0; j < h * sc; j++) {
        for (int i = 0; i < w * sc; i++) {
            size_t idx = (size_t)(y * sc + j) * stride + (size_t)x * sc + (size_t)i;
            px[idx] |= 0xff000000u;
        }
    }
    if (cs) cairo_surface_mark_dirty(cs);
 }

/* Store a computed pixel at logical (x,y) of a possibly device-scaled
 * surface: the whole scale x scale block of physical pixels. */
/* Stores a logical pixel over a scaled raw destination pixel buffer. */
static inline void put_logical(uint32_t *__bidi_indexable dp, int dstride, int sc, int x, int y,
                               uint32_t v)
{
    for (int j = 0; j < sc; j++)
        for (int i = 0; i < sc; i++)
            dp[(size_t)(y * sc + j) * dstride + (size_t)(x * sc + i)] = v;
 }

/* ------------------------------------------------------------- operators */

static cairo_operator_t cairo_op(int op)
{ 
    switch (op) {
    case PictOpClear:         return CAIRO_OPERATOR_CLEAR;
    case PictOpSrc:           return CAIRO_OPERATOR_SOURCE;
    case PictOpDst:           return CAIRO_OPERATOR_DEST;
    case PictOpOver:          return CAIRO_OPERATOR_OVER;
    case PictOpOverReverse:   return CAIRO_OPERATOR_DEST_OVER;
    case PictOpIn:            return CAIRO_OPERATOR_IN;
    case PictOpInReverse:     return CAIRO_OPERATOR_DEST_IN;
    case PictOpOut:           return CAIRO_OPERATOR_OUT;
    case PictOpOutReverse:    return CAIRO_OPERATOR_DEST_OUT;
    case PictOpAtop:          return CAIRO_OPERATOR_ATOP;
    case PictOpAtopReverse:   return CAIRO_OPERATOR_DEST_ATOP;
    case PictOpXor:           return CAIRO_OPERATOR_XOR;
    case PictOpAdd:           return CAIRO_OPERATOR_ADD;
    case PictOpSaturate:      return CAIRO_OPERATOR_SATURATE;
    default:                  return CAIRO_OPERATOR_OVER;
    }
 }

static cairo_extend_t cairo_extend(int repeat)
{ 
    switch (repeat) {
    case RepeatPad:     return CAIRO_EXTEND_PAD;
    case RepeatReflect: return CAIRO_EXTEND_REFLECT;
    case RepeatNormal:  return CAIRO_EXTEND_REPEAT;
    default:            return CAIRO_EXTEND_NONE;   /* RepeatNone */
    }
 }

static cairo_filter_t cairo_filter(int f)
{ 
    switch (f) {
    case 0: return CAIRO_FILTER_NEAREST;
    case 1: return CAIRO_FILTER_BILINEAR;
    case 3: return CAIRO_FILTER_GOOD;
    case 4: return CAIRO_FILTER_BEST;
    default: return CAIRO_FILTER_BILINEAR;
    }
 }

/* A picture with a transform keeps the "auto" filter (-1) at nearest: Render's
 * default is "good", but rendercheck's transformed-coords tests (a pure 8x
 * scale) expect point sampling, and bilinear blends the boundaries. */
static cairo_filter_t picture_filter(const MwRenderPicture *p)
{ 
    if (p->filter < 0 && p->have_transform) return CAIRO_FILTER_NEAREST;
    return cairo_filter(p->filter);
 }

/* Render colours (solid fills and gradient stops) are premultiplied;
 * cairo_set_source_rgba() wants unpremultiplied components, so undo the
 * premultiplication.  Without this, a translucent destination colour lands one
 * factor of its alpha too dark, and every operator that reads the destination
 * (Dst, Over, Add, InReverse, Saturate, ...) is off by exactly that amount. */
static void rgba_of(cairo_t *cr, const xRenderColor *c)
{ 
    double a = c->alpha / 65535.0;
    double r = c->red / 65535.0, g = c->green / 65535.0, b = c->blue / 65535.0;
    if (a > 0.0) { r /= a; g /= a; b /= a; }
    cairo_set_source_rgba(cr, r, g, b, a);
 }

static void xf_matrix(cairo_matrix_t *m, const xRenderTransform *t)
{ 
    /* Render's 3x3 fixed matrix, column vectors; cairo is row vectors.  The
     * transform is projective: dividing every component by matrix33 gives the
     * affine map cairo can represent.  rendercheck's transform test sets
     * matrix33=8, which must scale the sampling by 1/8. */
    double h = frac(t->matrix33);
    if (h == 0) h = 1;
    m->xx = frac(t->matrix11) / h; m->yx = frac(t->matrix21) / h;
    m->xy = frac(t->matrix12) / h; m->yy = frac(t->matrix22) / h;
    m->x0 = frac(t->matrix13) / h; m->y0 = frac(t->matrix23) / h;
 }

/* Build the source pattern on `cr` for a Composite into dst at (dx,dy),
 * sampling the source at (xs,ys). */
/* Builds Cairo source patterns from raw gradient stop arrays and backend
 * surface handles. */
static void set_source(Display *d, cairo_t *cr, MwRenderPicture *_Nullable src,
                       double dx, double dy, double xs, double ys)
{
    if (!src) { cairo_set_source_rgba(cr, 0, 0, 0, 0); return; }

    if (src->kind == PK_SOLID) {
        rgba_of(cr, &src->color);
        return;
    }
    if (src->kind == PK_LINEAR || src->kind == PK_RADIAL || src->kind == PK_CONICAL) {
        cairo_pattern_t *__single pat = ((cairo_pattern_t *__single)(NULL));
        if (src->kind == PK_LINEAR)
            pat = cairo_pattern_create_linear(frac(src->p1.x), frac(src->p1.y),
                                              frac(src->p2.x), frac(src->p2.y));
        else if (src->kind == PK_RADIAL)
            pat = cairo_pattern_create_radial(frac(src->inner.x), frac(src->inner.y),
                                              frac(src->inner_radius),
                                              frac(src->outer.x), frac(src->outer.y),
                                              frac(src->outer_radius));
        else
            pat = cairo_pattern_create_linear(0, 0, 1, 0);   /* conical approx */
        if (!pat) { cairo_set_source_rgba(cr, 0, 0, 0, 0); return; }
        MwStop *__bidi_indexable stops = src->stops;
        for (int i = 0; i < src->nstops && stops; i++) {
            const MwStop *st = &stops[i];
            double off = frac(st->pos);
            if (off < 0) off = 0;
            if (off > 1) off = 1;
            double a = st->color.alpha / 65535.0;
            double r = st->color.red   / 65535.0;
            double g = st->color.green / 65535.0;
            double b = st->color.blue  / 65535.0;
            if (a > 0) { r /= a; g /= a; b /= a; }
            cairo_pattern_add_color_stop_rgba(pat, off, r, g, b, a);
        }
        cairo_pattern_set_extend(pat, cairo_extend(src->repeat));
        cairo_pattern_set_filter(pat, picture_filter(src));
        cairo_matrix_t m;
        cairo_matrix_init_translate(&m, xs - dx, ys - dy);
        if (src->have_transform) {
            cairo_matrix_t t, r;
            xf_matrix(&t, &src->xf);
            cairo_matrix_multiply(&r, &m, &t);
            m = r;
        }
        cairo_pattern_set_matrix(pat, &m);
        cairo_set_source(cr, pat);
        cairo_pattern_destroy(pat);
        return;
    }

    /* Drawable source. */
    MwSurface *__single s = ((MwSurface *__single)(pic_surface(d, src)));
    cairo_surface_t *_Nullable cs = s ? surface_native(s) : NULL;
    if (!cs) { cairo_set_source_rgba(cr, 0, 0, 0, 0); return; }
    cairo_pattern_t *__single pat = ((cairo_pattern_t *__single)(cairo_pattern_create_for_surface(cs)));
    if (!pat) return;
    cairo_matrix_t m;
    /* Place source pixel (xs,ys) at destination (dx,dy): the pattern matrix
     * maps user space to pattern space, so it translates by (xs-dx, ys-dy). */
    cairo_matrix_init_translate(&m, xs - dx, ys - dy);
    if (src->have_transform) {
        /* The picture transform already maps destination to pattern space, so
         * the cairo pattern matrix is the origin shift composed with it --
         * NOT its inverse.  (Inverting is invisible for the common identity
         * case but scales a source pattern the wrong way: GIMP's 8x8 canvas
         * guide stipple came out compressed at any zoom other than 100%.)
         * Verified against cairo's core path at several zooms. */
        cairo_matrix_t t, r;
        xf_matrix(&t, &src->xf);
        cairo_matrix_multiply(&r, &m, &t);
        m = r;
    }
    cairo_pattern_set_matrix(pat, &m);
    cairo_pattern_set_extend(pat, cairo_extend(src->repeat));
    cairo_pattern_set_filter(pat, picture_filter(src));
    cairo_set_source(cr, pat);
    cairo_pattern_destroy(pat);
 }

/* A picture transform on the destination maps picture coordinates to the
 * drawable (cairo-rotate'd text and scaled drawing rely on it). */
static void apply_dst_transform(cairo_t *cr, MwRenderPicture *dst)
{ 
    if (!dst->have_transform) return;
    cairo_matrix_t m;
    xf_matrix(&m, &dst->xf);
    cairo_transform(cr, &m);
 }

static void apply_dst_clip(cairo_t *cr, MwRenderPicture *dst)
{ 
    if (!dst->has_clip) return;
    int n = 0;
    const pixman_box32_t *__bidi_indexable boxes =
        mw_pixman_boxes_view(&dst->clip, &n);
    for (int i = 0; i < n && boxes; i++) {
        const pixman_box32_t *b = &boxes[i];
        cairo_rectangle(cr, (double)b->x1, (double)b->y1,
                        (double)(b->x2 - b->x1), (double)(b->y2 - b->y1));
    }
    cairo_clip(cr);
 }

/* The Render Disjoint/Conjoint operators are not Porter-Duff ops that cairo
 * exposes: their Fa/Fb weights are non-linear in the source/destination alpha.
 * This mirrors rendercheck's reference (ops.c calc_op) exactly.  Returns 0 for
 * an operator this table doesn't cover. */
static int op_factors(int op, double srca, double dsta, double *Fa, double *Fb)
{ 
    switch (op) {
    /* Porter-Duff (base) family */
    case PictOpClear:         *Fa = 0; *Fb = 0; return 1;
    case PictOpSrc:           *Fa = 1; *Fb = 0; return 1;
    case PictOpDst:           *Fa = 0; *Fb = 1; return 1;
    case PictOpOver:          *Fa = 1; *Fb = 1 - srca; return 1;
    case PictOpOverReverse:   *Fa = 1 - dsta; *Fb = 1; return 1;
    case PictOpIn:            *Fa = dsta; *Fb = 0; return 1;
    case PictOpInReverse:     *Fa = 0; *Fb = srca; return 1;
    case PictOpOut:           *Fa = 1 - dsta; *Fb = 0; return 1;
    case PictOpOutReverse:    *Fa = 0; *Fb = 1 - srca; return 1;
    case PictOpAtop:          *Fa = dsta; *Fb = 1 - srca; return 1;
    case PictOpAtopReverse:   *Fa = 1 - dsta; *Fb = srca; return 1;
    case PictOpXor:           *Fa = 1 - dsta; *Fb = 1 - srca; return 1;
    case PictOpAdd:           *Fa = 1; *Fb = 1; return 1;
    case PictOpSaturate:
        *Fa = srca == 0 ? 1 : fmin(1, (1 - dsta) / srca); *Fb = 1; return 1;
    /* Disjoint family */
    case PictOpDisjointClear:  *Fa = 0; *Fb = 0; return 1;
    case PictOpDisjointSrc:    *Fa = 1; *Fb = 0; return 1;
    case PictOpDisjointDst:    *Fa = 0; *Fb = 1; return 1;
    case PictOpDisjointOver:
        *Fa = 1; *Fb = dsta == 0 ? 1 : fmin(1, (1 - srca) / dsta); return 1;
    case PictOpDisjointOverReverse:
        *Fa = srca == 0 ? 1 : fmin(1, (1 - dsta) / srca); *Fb = 1; return 1;
    case PictOpDisjointIn:
        *Fa = srca == 0 ? 0 : fmax(0, 1 - (1 - dsta) / srca); *Fb = 0; return 1;
    case PictOpDisjointInReverse:
        *Fa = 0; *Fb = dsta == 0 ? 0 : fmax(0, 1 - (1 - srca) / dsta); return 1;
    case PictOpDisjointOut:
        *Fa = srca == 0 ? 1 : fmin(1, (1 - dsta) / srca); *Fb = 0; return 1;
    case PictOpDisjointOutReverse:
        *Fa = 0; *Fb = dsta == 0 ? 1 : fmin(1, (1 - srca) / dsta); return 1;
    case PictOpDisjointAtop:
        *Fa = srca == 0 ? 0 : fmax(0, 1 - (1 - dsta) / srca);
        *Fb = dsta == 0 ? 1 : fmin(1, (1 - srca) / dsta); return 1;
    case PictOpDisjointAtopReverse:
        *Fa = srca == 0 ? 1 : fmin(1, (1 - dsta) / srca);
        *Fb = dsta == 0 ? 0 : fmax(0, 1 - (1 - srca) / dsta); return 1;
    case PictOpDisjointXor:
        *Fa = srca == 0 ? 1 : fmin(1, (1 - dsta) / srca);
        *Fb = dsta == 0 ? 1 : fmin(1, (1 - srca) / dsta); return 1;
    /* Conjoint family */
    case PictOpConjointClear:  *Fa = 0; *Fb = 0; return 1;
    case PictOpConjointSrc:    *Fa = 1; *Fb = 0; return 1;
    case PictOpConjointDst:    *Fa = 0; *Fb = 1; return 1;
    case PictOpConjointOver:
        *Fa = 1; *Fb = dsta == 0 ? 0 : fmax(0, 1 - srca / dsta); return 1;
    case PictOpConjointOverReverse:
        *Fa = srca == 0 ? 0 : fmax(0, 1 - dsta / srca); *Fb = 1; return 1;
    case PictOpConjointIn:
        *Fa = srca == 0 ? 1 : fmin(1, dsta / srca); *Fb = 0; return 1;
    case PictOpConjointInReverse:
        *Fa = 0; *Fb = dsta == 0 ? 1 : fmin(1, srca / dsta); return 1;
    case PictOpConjointOut:
        *Fa = srca == 0 ? 0 : fmax(0, 1 - dsta / srca); *Fb = 0; return 1;
    case PictOpConjointOutReverse:
        *Fa = 0; *Fb = dsta == 0 ? 0 : fmax(0, 1 - srca / dsta); return 1;
    case PictOpConjointAtop:
        *Fa = srca == 0 ? 1 : fmin(1, dsta / srca);
        *Fb = dsta == 0 ? 0 : fmax(0, 1 - srca / dsta); return 1;
    case PictOpConjointAtopReverse:
        *Fa = srca == 0 ? 0 : fmax(0, 1 - dsta / srca);
        *Fb = dsta == 0 ? 1 : fmin(1, srca / dsta); return 1;
    case PictOpConjointXor:
        *Fa = srca == 0 ? 0 : fmax(0, 1 - dsta / srca);
        *Fb = dsta == 0 ? 0 : fmax(0, 1 - srca / dsta); return 1;
    default: return 0;
    }
 }

/* Apply a Disjoint/Conjoint operator between a pre-rasterised source buffer
 * (w x h, premultiplied ARGB32) and the destination picture. */
/* Software Disjoint/Conjoint compositor over raw source/destination pixel
 * buffers and pixman clip boxes. */
static void apply_disjoint(Display *d, MwRenderPicture *dst, int op,
                           const uint32_t *__bidi_indexable sp, int sstride,
                           int xd, int yd, int w, int h)
{
    MwSurface *__single ds = ((MwSurface *__single)(pic_surface(d, dst)));
    if (!ds) return;
    cairo_surface_t *_Nullable dcs = surface_native(ds);
    if (!dcs || !sp) return;
    cairo_surface_flush(dcs);
    uint32_t *__bidi_indexable _Nullable dp = surface_pixels(ds);
    if (!dp) return;
    int dstride = mw_surface_stride(ds) / 4;
    int dsc = mw_surface_scale(ds);            /* HiDPI: physical = logical * dsc */
    int dw = mw_surface_width(ds), dh = mw_surface_height(ds);
    int dsta_opaque = (fmt_is_opaque(dst->format));

    pixman_region32_t clip;
    pixman_region32_init_rect(&clip, xd, yd, (unsigned)w, (unsigned)h);
    if (dst->has_clip)
        pixman_region32_intersect(&clip, &clip, &dst->clip);
    int nboxes = 0;
    const pixman_box32_t *__bidi_indexable boxes =
        mw_pixman_boxes_view(&clip, &nboxes);
    for (int b = 0; b < nboxes && boxes; b++) {
        const pixman_box32_t *box = &boxes[b];
        int x0 = box->x1 < xd ? xd : box->x1;
        int y0 = box->y1 < yd ? yd : box->y1;
        int x1 = box->x2 > xd + w ? xd + w : box->x2;
        int y1 = box->y2 > yd + h ? yd + h : box->y2;
        if (x0 < 0) x0 = 0;
        if (y0 < 0) y0 = 0;
        if (x1 > dw) x1 = dw;
        if (y1 > dh) y1 = dh;
        for (int yy = y0; yy < y1; yy++) {
            for (int xx = x0; xx < x1; xx++) {
                int i = xx - xd, j = yy - yd;
                if (i < 0 || j < 0 || i >= w || j >= h) continue;
                uint32_t sv = sp[(size_t)j * sstride + i];
                uint32_t dv = dp[(size_t)(yy * dsc) * dstride + (size_t)(xx * dsc)];
                uint32_t dcanon = fmt_dst_rgb(dv, dst->format);
                double sa = ((sv >> 24) & 0xff) / 255.0;
                double sr = ((sv >> 16) & 0xff) / 255.0;
                double sg = ((sv >>  8) & 0xff) / 255.0;
                double sb = ((sv      ) & 0xff) / 255.0;
                double da = dsta_opaque ? 1.0 : ((dv >> 24) & 0xff) / 255.0;
                double dr = ((dcanon >> 16) & 0xff) / 255.0;
                double dg = ((dcanon >>  8) & 0xff) / 255.0;
                double db = ((dcanon      ) & 0xff) / 255.0;
                double Fa = 0, Fb = 0;
                op_factors(op, sa, da, &Fa, &Fb);
                double ra = fmin(sa * Fa + da * Fb, 1.0);
                double rr = fmin(sr * Fa + dr * Fb, 1.0);
                double rg = fmin(sg * Fa + dg * Fb, 1.0);
                double rb = fmin(sb * Fa + db * Fb, 1.0);
                uint32_t ra8 = (uint32_t)lround(ra * 255.0);
                uint32_t rr8 = (uint32_t)lround(rr * 255.0);
                uint32_t rg8 = (uint32_t)lround(rg * 255.0);
                uint32_t rb8 = (uint32_t)lround(rb * 255.0);
                if (dsta_opaque) ra8 = 255;
                put_logical(dp, dstride, dsc, xx, yy,
                    fmt_from_argb((ra8 << 24) | (rr8 << 16) | (rg8 << 8) | rb8,
                                  dst->format));
            }
        }
    }
    pixman_region32_fini(&clip);
    cairo_surface_mark_dirty(dcs);
    MwWindow *__single win = ((MwWindow *__single)(pic_window(d, dst)));
    if (win) mw_window_damage(win);
 }

static int is_disjoint_op(int op)
{ 
    return (op >= 0x10 && op <= 0x1b) || (op >= 0x20 && op <= 0x2b);
 }

/* xRGB32/xBGR32 have no alpha channel and xBGR swaps red/blue; convert a
 * rasterised surface between such a picture's layout and our canonical ARGB32,
 * and back when storing. */
static int fmt_legacy(int fmt) {  return fmt == FMT_XRGB32 || fmt == FMT_XBGR32;  }

/* Converts raw legacy pixel arrays in place between ARGB/xRGB/xBGR layouts. */
static void fmt_to_argb(uint32_t *__bidi_indexable px, size_t n, int fmt)
{
    if (fmt == FMT_XRGB32) {
        for (size_t i = 0; i < n; i++) {
            px[i] = 0xff000000u | (px[i] & 0x00ffffffu);
        }
    } else if (fmt == FMT_XBGR32) {
        for (size_t i = 0; i < n; i++) {
            uint32_t v = px[i];
            px[i] = 0xff000000u | ((v & 0xff) << 16) | (v & 0xff00) | ((v >> 16) & 0xff);
        }
    }
 }

static uint32_t fmt_from_argb(uint32_t v, int fmt)
{ 
    if (fmt == FMT_XBGR32)
        return 0xff000000u | ((v & 0xff) << 16) | (v & 0xff00) | ((v >> 16) & 0xff);
    if (fmt == FMT_XRGB32 || fmt == FMT_RGB24) return v | 0xff000000u;
    return v;
 }

/* Canonical 0x00RRGGBB from a destination pixel stored in the given format. */
static uint32_t fmt_dst_rgb(uint32_t v, int fmt)
{ 
    if (fmt == FMT_XBGR32)
        return ((v & 0xff) << 16) | (v & 0xff00) | ((v >> 16) & 0xff);
    return v & 0x00ffffffu;
 }

/* One pixel of the software Render compositor.  sv is the (masked) source, dv
 * the destination, mv the composite mask and cv the picture clip mask; all are
 * premultiplied ARGB32 except cv (alpha only).  Returns the stored pixel. */
static uint32_t manual_op(int op, int component, int dsta_opaque, int dstfmt,
                          uint32_t sv, uint32_t dv,
                          uint32_t mv, int have_mv, uint32_t cv, int have_cv)
{ 
    uint32_t dcanon = fmt_dst_rgb(dv, dstfmt);
    double SR = ((sv >> 16) & 0xff) / 255.0;
    double SG = ((sv >>  8) & 0xff) / 255.0;
    double SB = ((sv      ) & 0xff) / 255.0;
    double SA = ((sv >> 24) & 0xff) / 255.0;
    if (have_cv) {
        double ca = ((cv >> 24) & 0xff) / 255.0;
        SR *= ca; SG *= ca; SB *= ca; SA *= ca;
    }
    double da = dsta_opaque ? 1.0 : ((dv >> 24) & 0xff) / 255.0;
    double DR = ((dcanon >> 16) & 0xff) / 255.0;
    double DG = ((dcanon >>  8) & 0xff) / 255.0;
    double DB = ((dcanon      ) & 0xff) / 255.0;
    double mr = 1, mg = 1, mb = 1, ma = 1;
    if (have_mv) {
        mr = ((mv >> 16) & 0xff) / 255.0;
        mg = ((mv >>  8) & 0xff) / 255.0;
        mb = ((mv      ) & 0xff) / 255.0;
        ma = ((mv >> 24) & 0xff) / 255.0;
    }
    double R, G, B, A, Fa, Fb;
    if (component) {
        op_factors(op, SA * mr, da, &Fa, &Fb);
        R = fmin(SR * mr * Fa + DR * Fb, 1.0);
        op_factors(op, SA * mg, da, &Fa, &Fb);
        G = fmin(SG * mg * Fa + DG * Fb, 1.0);
        op_factors(op, SA * mb, da, &Fa, &Fb);
        B = fmin(SB * mb * Fa + DB * Fb, 1.0);
        op_factors(op, SA * ma, da, &Fa, &Fb);
        A = fmin(SA * ma * Fa + da * Fb, 1.0);
    } else {
        double svr = SR * ma, svg = SG * ma, svb = SB * ma, sva = SA * ma;
        op_factors(op, sva, da, &Fa, &Fb);
        R = fmin(svr * Fa + DR * Fb, 1.0);
        G = fmin(svg * Fa + DG * Fb, 1.0);
        B = fmin(svb * Fa + DB * Fb, 1.0);
        A = fmin(sva * Fa + da * Fb, 1.0);
    }
    uint32_t r8 = (uint32_t)lround(R * 255.0);
    uint32_t g8 = (uint32_t)lround(G * 255.0);
    uint32_t b8 = (uint32_t)lround(B * 255.0);
    uint32_t a8 = (uint32_t)lround(A * 255.0);
    if (dsta_opaque) a8 = 255;
    return fmt_from_argb((a8 << 24) | (r8 << 16) | (g8 << 8) | b8, dstfmt);
 }

/* A software compositor used where cairo cannot express the Render semantics:
 * the Disjoint/Conjoint operators, and component-alpha masks (where the mask's
 * R/G/B/A channels weight the source's R/G/B/A independently).  Mirrors
 * rendercheck's reference (ops.c do_composite) for every operator. */
/* CPClipMask as an ARGB image covering destination [xd,xd+w) x [yd,yd+h):
 * alpha 255 where drawing is allowed.  The protocol names a Pixmap (a depth-1
 * bitmap: bit 0 decides; deeper pixmaps use their alpha); a Picture ID is
 * accepted too, as some clients pass one.  The mask's origin is the clip
 * origin, and outside it nothing is drawn. */
/* A scratch ARGB32 image, or NULL when cairo cannot make one (it returns an
 * error surface with no pixels for a size beyond its limits or on OOM). */
static cairo_surface_t *_Nullable scratch_argb(int w, int h)
{ 
    if (w <= 0 || h <= 0 || w > 32767 || h > 32767) return NULL;
    cairo_surface_t *__single s = ((cairo_surface_t *__single)(cairo_image_surface_create(CAIRO_FORMAT_ARGB32, w, h)));
    if (cairo_surface_status(s) != CAIRO_STATUS_SUCCESS ||
        !cairo_image_surface_get_data(s)) {
        cairo_surface_destroy(s);
        return NULL;
    }
    return s;
 }

/* Builds an ARGB clip-mask image from raw depth-1/depth-32 surface pixels. */
static cairo_surface_t *_Nullable clip_mask_image(Display *d, MwRenderPicture *dst,
                                                  int xd, int yd, int w, int h)
{
    if (!dst->has_clip_mask || w <= 0 || h <= 0) return NULL;
    MwSurface *_Nullable ms = NULL;
    bool bit = false;
    MwRenderPicture *__single cmp = ((MwRenderPicture *__single)(pic(d, dst->clip_mask)));
    if (cmp) {
        ms = pic_surface(d, cmp);
    } else {
        int mw0, mh0, depth = 0;
        ms = mw_drawable_surface(d, dst->clip_mask, &mw0, &mh0, &depth);
        bit = depth == 1;
    }
    cairo_surface_t *__single out = ((cairo_surface_t *__single)(scratch_argb(w, h)));
    if (!out) return NULL;
    uint32_t *__bidi_indexable op = image_px(out);
    if (!op) return NULL;
    int ost = cairo_image_surface_get_stride(out) / 4;
    for (size_t i = 0; i < (size_t)ost * (size_t)h; i++)
        op[i] = 0;
    if (ms) {
        cairo_surface_t *_Nullable cs = surface_native(ms);
        if (cs) {
            cairo_surface_flush(cs);
            const uint32_t *__bidi_indexable mp = image_px(cs);
            if (!mp) { cairo_surface_mark_dirty(out); return out; }
            int mst = cairo_image_surface_get_stride(cs) / 4;
            int sc = mw_surface_scale(ms);
            int mw = mw_surface_width(ms), mh = mw_surface_height(ms);
            for (int j = 0; j < h; j++) {
                int my = yd + j - dst->cm_y;
                if (my < 0 || my >= mh) continue;
                for (int i = 0; i < w; i++) {
                    int mx = xd + i - dst->cm_x;
                    if (mx < 0 || mx >= mw) continue;
                    uint32_t v = mp[(size_t)(my * sc) * mst + (size_t)(mx * sc)];
                    /* Depth 1: bit 0 is the value (Render keeps A1 pixels in
                     * that form too, see a1_normalize). */
                    uint32_t a = bit ? ((v & 1u) ? 0xff : 0) : (v >> 24);
                    op[(size_t)j * ost + i] = a * 0x01010101u;
                }
            }
        }
    }
    cairo_surface_mark_dirty(out);
    return out;
 }

/* Software component-alpha/disjoint compositor over raw Cairo pixel buffers. */
static void composite_manual(Display *d, MwRenderPicture *dst, MwRenderPicture *src,
                             MwRenderPicture *mask, int op,
                             int xs, int ys, int xm, int ym,
                             int xd, int yd, int w, int h)
{
    MwSurface *__single ds = ((MwSurface *__single)(pic_surface(d, dst)));
    if (!ds) return;
    cairo_surface_t *_Nullable dcs = surface_native(ds);
    if (!dcs || w <= 0 || h <= 0) return;
    uint32_t *__bidi_indexable _Nullable dp = surface_pixels(ds);
    if (!dp) return;
    int component = mask && mask->component_alpha;

    cairo_surface_t *__single stmp = ((cairo_surface_t *__single)(scratch_argb(w, h)));
    if (!stmp) return;
    cairo_t *__single sc = ((cairo_t *__single)(cairo_create(stmp)));
    cairo_set_operator(sc, CAIRO_OPERATOR_SOURCE);
    set_source(d, sc, src, 0, 0, xs, ys);
    cairo_paint(sc);
    cairo_destroy(sc);
    cairo_surface_flush(stmp);

    cairo_surface_t *__single mtmp = ((cairo_surface_t *__single)(NULL));
    if (mask) {
        /* Any picture can be a mask -- solid fills and gradients included,
         * not just drawables. */
        mtmp = scratch_argb(w, h);
        if (!mtmp) { cairo_surface_destroy(stmp); return; }
        cairo_t *__single mc = ((cairo_t *__single)(cairo_create(mtmp)));
        cairo_set_operator(mc, CAIRO_OPERATOR_SOURCE);
        set_source(d, mc, mask, 0, 0, xm, ym);
        cairo_paint(mc);
        cairo_destroy(mc);
        cairo_surface_flush(mtmp);
    }

    const uint32_t *__bidi_indexable sp = image_px(stmp);
    if (!sp) {
        if (mtmp) cairo_surface_destroy(mtmp);
        cairo_surface_destroy(stmp);
        return;
    }
    int sstride = cairo_image_surface_get_stride(stmp) / 4;
    if (src && fmt_legacy(src->format)) {
        uint32_t *__bidi_indexable spv = image_px(stmp);
        if (spv) fmt_to_argb(spv, (size_t)w * h, src->format);
    }
    if (mtmp && mask && fmt_legacy(mask->format)) {
        uint32_t *__bidi_indexable mpv = image_px(mtmp);
        if (mpv) fmt_to_argb(mpv, (size_t)w * h, mask->format);
    }
    const uint32_t *__bidi_indexable _Nullable mp_px = mtmp ? image_px(mtmp) : NULL;
    int mstride = mtmp ? cairo_image_surface_get_stride(mtmp) / 4 : 0;

    /* CPClipMask: an alpha clip mask on the destination picture, applied as a
     * multiplier on the source. */
    cairo_surface_t *_Nullable ctmp = clip_mask_image(d, dst, xd, yd, w, h);
    const uint32_t *__bidi_indexable _Nullable cp_px = ctmp ? image_px(ctmp) : NULL;
    int cstride = ctmp ? cairo_image_surface_get_stride(ctmp) / 4 : 0;

    cairo_surface_flush(dcs);
    int dstride = mw_surface_stride(ds) / 4;
    int dsc = mw_surface_scale(ds);            /* HiDPI: physical = logical * dsc */
    int dw = mw_surface_width(ds), dh = mw_surface_height(ds);
    int dsta_opaque = (fmt_is_opaque(dst->format));

    pixman_region32_t clip;
    pixman_region32_init_rect(&clip, xd, yd, (unsigned)w, (unsigned)h);
    if (dst->has_clip)
        pixman_region32_intersect(&clip, &clip, &dst->clip);
    int nboxes = 0;
    const pixman_box32_t *__bidi_indexable boxes =
        mw_pixman_boxes_view(&clip, &nboxes);
    for (int b = 0; b < nboxes && boxes; b++) {
        const pixman_box32_t *box = &boxes[b];
        int x0 = box->x1 < xd ? xd : box->x1;
        int y0 = box->y1 < yd ? yd : box->y1;
        int x1 = box->x2 > xd + w ? xd + w : box->x2;
        int y1 = box->y2 > yd + h ? yd + h : box->y2;
        if (x0 < 0) x0 = 0;
        if (y0 < 0) y0 = 0;
        if (x1 > dw) x1 = dw;
        if (y1 > dh) y1 = dh;
        for (int yy = y0; yy < y1; yy++) {
            for (int xx = x0; xx < x1; xx++) {
                int i = xx - xd, j = yy - yd;
                if (i < 0 || j < 0 || i >= w || j >= h) continue;
                uint32_t sv = sp[(size_t)j * sstride + i];
                uint32_t dv = dp[(size_t)(yy * dsc) * dstride + (size_t)(xx * dsc)];
                uint32_t mv = mp_px ? mp_px[(size_t)j * mstride + i] : 0;
                uint32_t cv = cp_px ? cp_px[(size_t)j * cstride + i] : 0;
                put_logical(dp, dstride, dsc, xx, yy,
                    manual_op(op, component, dsta_opaque, dst->format,
                              sv, dv, mv, mp_px != NULL, cv, cp_px != NULL));
            }
        }
    }
    pixman_region32_fini(&clip);
    if (ctmp) cairo_surface_destroy(ctmp);
    if (mtmp) cairo_surface_destroy(mtmp);
    cairo_surface_destroy(stmp);
    cairo_surface_mark_dirty(dcs);
    MwWindow *__single win = ((MwWindow *__single)(pic_window(d, dst)));
    if (win) mw_window_damage(win);
 }

/* The software compositor when the destination picture carries a transform.
 * Render defines the operation in the destination picture's coordinate space
 * and maps the result through the transform, so read the destination into a
 * picture-space buffer (inverse transform), run the same per-pixel operator,
 * then write the buffer back through the transform.  cairo does the warping. */
/* Transformed software compositor over raw Cairo pixel buffers. */
static void composite_manual_xform(Display *d, MwRenderPicture *dst,
                                   MwRenderPicture *src, MwRenderPicture *mask,
                                   int op, int xs, int ys, int xm, int ym,
                                   int xd, int yd, int w, int h)
{
    MwSurface *__single ds = ((MwSurface *__single)(pic_surface(d, dst)));
    if (!ds) return;
    cairo_surface_t *_Nullable dcs = surface_native(ds);
    if (!dcs || w <= 0 || h <= 0) return;
    int component = mask && mask->component_alpha;

    cairo_matrix_t t, inv;
    xf_matrix(&t, &dst->xf);
    inv = t;
    if (cairo_matrix_invert(&inv) != CAIRO_STATUS_SUCCESS) {
        composite_manual(d, dst, src, mask, op, xs, ys, xm, ym, xd, yd, w, h);
        return;
    }

    cairo_surface_t *__single stmp = ((cairo_surface_t *__single)(scratch_argb(w, h)));
    if (!stmp) return;
    cairo_t *__single sc = ((cairo_t *__single)(cairo_create(stmp)));
    cairo_set_operator(sc, CAIRO_OPERATOR_SOURCE);
    set_source(d, sc, src, 0, 0, xs, ys);
    cairo_paint(sc);
    cairo_destroy(sc);
    cairo_surface_flush(stmp);
    if (src && fmt_legacy(src->format)) {
        uint32_t *__bidi_indexable spv = image_px(stmp);
        if (spv) fmt_to_argb(spv, (size_t)w * h, src->format);
    }

    cairo_surface_t *__single mtmp = ((cairo_surface_t *__single)(NULL));
    if (mask) {
        /* Any picture can be a mask -- solid fills and gradients included,
         * not just drawables. */
        mtmp = scratch_argb(w, h);
        if (!mtmp) { cairo_surface_destroy(stmp); return; }
        cairo_t *__single mc = ((cairo_t *__single)(cairo_create(mtmp)));
        cairo_set_operator(mc, CAIRO_OPERATOR_SOURCE);
        set_source(d, mc, mask, 0, 0, xm, ym);
        cairo_paint(mc);
        cairo_destroy(mc);
        cairo_surface_flush(mtmp);
        if (fmt_legacy(mask->format)) {
            uint32_t *__bidi_indexable mpv = image_px(mtmp);
            if (mpv) fmt_to_argb(mpv, (size_t)w * h, mask->format);
        }
    }

    cairo_surface_t *_Nullable ctmp = clip_mask_image(d, dst, xd, yd, w, h);

    /* The destination, sampled into picture space through the inverse map.
     * ptmp(i,j) must hold dcs(T(xd+i, yd+j)), so the source is offset by
     * -T_linear(xd,yd). */
    double ox = -(t.xx * xd + t.xy * yd);
    double oy = -(t.yx * xd + t.yy * yd);
    cairo_surface_t *__single ptmp = ((cairo_surface_t *__single)(scratch_argb(w, h)));
    if (!ptmp) {
        if (ctmp) cairo_surface_destroy(ctmp);
        if (mtmp) cairo_surface_destroy(mtmp);
        cairo_surface_destroy(stmp);
        return;
    }
    cairo_t *__single pc = ((cairo_t *__single)(cairo_create(ptmp)));
    cairo_set_operator(pc, CAIRO_OPERATOR_SOURCE);
    cairo_set_matrix(pc, &inv);
    cairo_set_source_surface(pc, dcs, ox, oy);
    cairo_pattern_set_filter(cairo_get_source(pc), CAIRO_FILTER_NEAREST);
    cairo_paint(pc);
    cairo_destroy(pc);
    cairo_surface_flush(ptmp);

    const uint32_t *__bidi_indexable sp = image_px(stmp);
    int sstride = cairo_image_surface_get_stride(stmp) / 4;
    const uint32_t *__bidi_indexable _Nullable mp_px = mtmp ? image_px(mtmp) : NULL;
    int mstride = mtmp ? cairo_image_surface_get_stride(mtmp) / 4 : 0;
    const uint32_t *__bidi_indexable _Nullable cp_px = ctmp ? image_px(ctmp) : NULL;
    int cstride = ctmp ? cairo_image_surface_get_stride(ctmp) / 4 : 0;
    uint32_t *__bidi_indexable pp = image_px(ptmp);
    if (!sp || !pp) {
        if (ctmp) cairo_surface_destroy(ctmp);
        if (mtmp) cairo_surface_destroy(mtmp);
        cairo_surface_destroy(ptmp);
        cairo_surface_destroy(stmp);
        return;
    }
    int pstride = cairo_image_surface_get_stride(ptmp) / 4;
    int dsta_opaque = fmt_is_opaque(dst->format);

    for (int j = 0; j < h; j++)
        for (int i = 0; i < w; i++) {
            if (dst->has_clip &&
                !pixman_region32_contains_point(&dst->clip, xd + i, yd + j, NULL))
                continue;
            uint32_t sv = sp[(size_t)j * sstride + i];
            uint32_t dv = pp[(size_t)j * pstride + i];
            uint32_t mv = mp_px ? mp_px[(size_t)j * mstride + i] : 0;
            uint32_t cv = cp_px ? cp_px[(size_t)j * cstride + i] : 0;
            pp[(size_t)j * pstride + i] =
                manual_op(op, component, dsta_opaque, dst->format,
                          sv, dv, mv, mp_px != NULL, cv, cp_px != NULL);
        }
    cairo_surface_mark_dirty(ptmp);

    /* Write the result back through the transform: dst(T(p)) = ptmp(p). */
    cairo_t *__single wc = ((cairo_t *__single)(cairo_create(dcs)));
    cairo_save(wc);
    cairo_set_operator(wc, CAIRO_OPERATOR_SOURCE);
    cairo_set_matrix(wc, &t);
    cairo_rectangle(wc, xd, yd, w, h);
    cairo_clip(wc);
    if (dst->has_clip) {
        int nb = 0;
        const pixman_box32_t *__bidi_indexable bx =
            mw_pixman_boxes_view(&dst->clip, &nb);
        for (int b = 0; b < nb && bx; b++) {
            const pixman_box32_t *box = &bx[b];
            cairo_rectangle(wc, box->x1, box->y1,
                            box->x2 - box->x1, box->y2 - box->y1);
        }
        cairo_clip(wc);
    }
    cairo_set_source_surface(wc, ptmp, xd, yd);
    cairo_pattern_set_filter(cairo_get_source(wc), CAIRO_FILTER_NEAREST);
    cairo_paint(wc);
    cairo_restore(wc);
    cairo_destroy(wc);

    if (ctmp) cairo_surface_destroy(ctmp);
    if (mtmp) cairo_surface_destroy(mtmp);
    cairo_surface_destroy(ptmp);
    cairo_surface_destroy(stmp);
    cairo_surface_mark_dirty(dcs);
    MwWindow *__single win = ((MwWindow *__single)(pic_window(d, dst)));
    if (win) mw_window_damage(win);
 }

/* The core Composite. */
/* An A1 picture shares its pixmap with core drawing, which keeps a bitmap's
 * value in bit 0 (and may leave alpha set for a 0 pixel).  Store Render's
 * coverage the same way -- set pixels all ones, clear ones zero -- so a
 * mask drawn either way reads the same (as a clip mask, a stipple ...). */
/* Normalizes/masks raw A1 pixel words in place. */
static void a1_normalize(MwSurface *_Nullable s, int x, int y, int w, int h)
{
    if (!s || w <= 0 || h <= 0) return;
    int sw = mw_surface_width(s), sh = mw_surface_height(s);
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > sw) w = sw - x;
    if (y + h > sh) h = sh - y;
    if (w <= 0 || h <= 0) return;
    cairo_surface_t *_Nullable cs = surface_native(s);
    if (!cs) return;
    cairo_surface_flush(cs);
    uint32_t *__bidi_indexable _Nullable px = surface_pixels(s);
    int stride = mw_surface_stride(s) / 4, sc = mw_surface_scale(s);
    if (!px || stride <= 0) return;
    for (int j = y * sc; j < (y + h) * sc; j++)
        for (int i = x * sc; i < (x + w) * sc; i++) {
            size_t idx = (size_t)j * stride + (size_t)i;
            px[idx] = (px[idx] >> 24) >= 0x80 ? 0xffffffffu : 0;
        }
    cairo_surface_mark_dirty(cs);
 }

/* Rasterizes Render composite requests across Cairo/manual pixel paths. */
static void do_composite_inner(Display *d, MwRenderPicture *dst,
                               MwRenderPicture *_Nullable src,
                               MwRenderPicture *_Nullable mask, int op,
                               int xs, int ys, int xm, int ym,
                               int xd, int yd, int w, int h);

/* Dispatch entry for Render composite operations. */
static void do_composite(Display *d, MwRenderPicture *dst,
                         MwRenderPicture *_Nullable src,
                         MwRenderPicture *_Nullable mask, int op,
                         int xs, int ys, int xm, int ym,
                         int xd, int yd, int w, int h)
{
    do_composite_inner(d, dst, src, mask, op, xs, ys, xm, ym, xd, yd, w, h);
    if (dst && dst->format == FMT_A1 && dst->kind == PK_DRAWABLE && !dst->have_transform)
        a1_normalize(pic_surface(d, dst), xd, yd, w, h);
 }

static void do_composite_inner(Display *d, MwRenderPicture *dst,
                               MwRenderPicture *_Nullable src,
                               MwRenderPicture *_Nullable mask, int op,
                               int xs, int ys, int xm, int ym,
                               int xd, int yd, int w, int h)
{ 
    if (!dst || w <= 0 || h <= 0) return;
    /* Rendering *to* a gradient/solid picture is a BadDrawable, as on a real
     * server; rendercheck checks for the error. */
    if (dst->kind != PK_DRAWABLE) {
        mw_deliver_error(d, BadDrawable, mw_render_opcode(),
                         X_RenderComposite, dst->id, 0);
        return;
    }
    if (MW_TRACE_RENDER())
        fprintf(stderr, "MW: composite op=%d src=0x%lx(k%d drw=0x%lx fmt=%d) mask=0x%lx k%d op=%d "
                        "src=%d,%d mask=%d,%d dst=%d,%d %dx%d\n",
                op, src ? src->id : 0, src ? src->kind : -1,
                src ? (unsigned long)src->drawable : 0, src ? src->format : -1,
                mask ? (unsigned long)mask->id : 0UL, mask ? mask->kind : -1,
                op, xs, ys, xm, ym, xd, yd, w, h);
    /* Cairo's cairo_mask() computes (src OP dst) LERP_mask dst, which is
     * identical to Render's (src IN mask) OP dst for Over and Add on a plain
     * non-CA, non-opaque, non-legacy drawable mask.  Everything else uses the
     * exact manual path. */
    bool mask_needs_manual = mask && (
        mask->component_alpha ||
        mask->kind != PK_DRAWABLE ||
        mask->have_transform ||
        fmt_legacy(mask->format) ||
        fmt_is_opaque(mask->format) ||
        (op != PictOpOver && op != PictOpAdd));
    if (is_disjoint_op(op) || mask_needs_manual || dst->has_clip_mask ||
        (src && fmt_legacy(src->format)) || fmt_legacy(dst->format)) {
        if (dst->have_transform)
            composite_manual_xform(d, dst, src, mask, op, xs, ys, xm, ym,
                                   xd, yd, w, h);
        else
            composite_manual(d, dst, src, mask, op, xs, ys, xm, ym, xd, yd, w, h);
        return;
    }
    MwSurface *__single ds = ((MwSurface *__single)(pic_surface(d, dst)));
    if (!ds) return;
    cairo_surface_t *_Nullable dcs = surface_native(ds);
    if (!dcs) return;

    /* Make an alpha-less destination read as opaque for this composite. */
    if (fmt_is_opaque(dst->format)) force_opaque(ds, xd, yd, w, h);

    cairo_t *__single cr = ((cairo_t *__single)(cairo_create(dcs)));
    cairo_save(cr);
    cairo_set_operator(cr, cairo_op(op));
    apply_dst_transform(cr, dst);

    /* Clip to the target rectangle and the picture's clip. */
    cairo_rectangle(cr, xd, yd, w, h);
    cairo_clip(cr);
    apply_dst_clip(cr, dst);

    set_source(d, cr, src, xd, yd, xs, ys);

    if (mask) {
        MwSurface *__single ms = ((MwSurface *__single)(pic_surface(d, mask)));
        cairo_surface_t *_Nullable mcs = ms ? surface_native(ms) : NULL;
        if (mcs) {
            cairo_pattern_t *__single mp = ((cairo_pattern_t *__single)(cairo_pattern_create_for_surface(mcs)));
            if (mp) {
                cairo_matrix_t mm;
                cairo_matrix_init_translate(&mm, xm - xd, ym - yd);
                cairo_pattern_set_matrix(mp, &mm);
                cairo_pattern_set_extend(mp, cairo_extend(mask->repeat));
                cairo_pattern_set_filter(mp, picture_filter(mask));
                cairo_mask(cr, mp);
                cairo_pattern_destroy(mp);
            } else {
                cairo_paint(cr);
            }
        } else {
            cairo_paint(cr);
        }
    } else {
        cairo_paint(cr);
    }

    cairo_restore(cr);
    cairo_destroy(cr);

    if (fmt_is_opaque(dst->format)) force_opaque(ds, xd, yd, w, h);
    mw_surface_mark_dirty(ds);
    MwWindow *__single win = ((MwWindow *__single)(pic_window(d, dst)));
    if (win) mw_window_damage_rect(win, xd, yd, w, h);
 }

/* ---------------------------------------------------- picture construction */

/* Allocates/registers a Render picture in the type-erased display object table. */
static MwRenderPicture *_Nullable new_picture(Display *d, XID id, int format, int kind)
{
    MwRenderPicture *__single p = ((MwRenderPicture *__single)(calloc(1, sizeof *p)));
    if (!p) return NULL;
    p->id = id;
    p->format = format;
    p->kind = kind;
    p->repeat = RepeatNone;
    p->filter = -1;
    p->subwindow_mode = ClipByChildren;
    mw_register_picture(d, id, p);
    if (MW_TRACE_RENDER())
        fprintf(stderr, "MW: RenderCreatePicture id=0x%lx fmt=%d kind=%d\n",
                (unsigned long)id, format, kind);
    return p;
 }

/* `avail` is the number of request bytes after the fixed header; a stop
 * count the request cannot hold is truncated to what it does carry. */
/* Decodes packed gradient stop positions/colors from raw wire request bytes. */
static void parse_stops(MwRenderPicture *p,
                        const unsigned char *__counted_by(avail) base,
                        size_t n, size_t avail)
{
    if (n > avail / 12) n = avail / 12;
    MwStop *__bidi_indexable stops = calloc(n ? n : 1, sizeof(MwStop));
    if (!stops) return;
    p->stops = stops;
    p->nstops = 0;
    /* libXrender sends all n stop positions (CARD32 each) followed by all n
     * xRenderColors (8 bytes each), not interleaved. */
    for (size_t i = 0; i < n; i++) {
        MwStop *st = &stops[i];
        st->pos = (INT32)req_u32_at(base, avail, i * 4);
        size_t co = n * 4 + i * 8;
        st->color.red = (unsigned short)req_i16_at(base, avail, co);
        st->color.green = (unsigned short)req_i16_at(base, avail, co + 2);
        st->color.blue = (unsigned short)req_i16_at(base, avail, co + 4);
        st->color.alpha = (unsigned short)req_i16_at(base, avail, co + 6);
        p->nstops++;
    }
 }

/* Apply a ChangePicture/CreatePicture value list to a picture.  `vals` points
 * at the CARD32 values; returns the number consumed. */
/* Decodes packed CARD32 picture value lists from raw wire request bytes and
 * mutates pixman clip regions. */
static void apply_values(MwRenderPicture *p, CARD32 mask,
                         const unsigned char *__counted_by(avail) vb,
                         size_t avail)
{
    /* Every set bit consumes one CARD32; refuse a mask the request does not
     * carry values for rather than reading past it. */
    mask &= (1u << (CPLastBit + 1)) - 1;
    unsigned nval = (unsigned)__builtin_popcount(mask);
    if ((size_t)nval > avail / 4) return;
    unsigned pos = 0;
#define NEXT() req_u32_at(vb, avail, (size_t)(pos++) * 4)
    if (mask & CPRepeat)          p->repeat = (int)NEXT();
    if (mask & CPAlphaMap)        (void)NEXT();
    if (mask & CPAlphaXOrigin)    (void)NEXT();
    if (mask & CPAlphaYOrigin)    (void)NEXT();
    if (mask & CPClipXOrigin)     p->cm_x = (int)NEXT();
    if (mask & CPClipYOrigin)     p->cm_y = (int)NEXT();
    if (mask & CPClipMask) {
        XID cm = (XID)NEXT();
        /* A clip mask (or None, which cairo uses to clear the clip) replaces
         * any rectangle clip.  A real mask is kept and applied as an alpha
         * multiplier on the source; None drops the rectangle clip too, so a
         * later composite is not clipped to a stale box (glyph runs after a
         * clip-to-None used to lose their text). */
        p->clip_mask = cm;
        p->has_clip_mask = (cm != None);
        if (p->has_clip) {                 /* either way, rectangles go */
            pixman_region32_fini(&p->clip);
            p->has_clip = 0;
        }
    }
    if (mask & CPGraphicsExposure)(void)NEXT();
    if (mask & CPSubwindowMode)   p->subwindow_mode = (int)NEXT();
    if (mask & CPPolyEdge)        p->poly_edge = (int)NEXT();
    if (mask & CPPolyMode)        p->poly_mode = (int)NEXT();
    if (mask & CPDither)          (void)NEXT();
    if (mask & CPComponentAlpha)  p->component_alpha = (int)NEXT();
#undef NEXT
 }

static void free_picture(Display *d, MwRenderPicture *p)
{ 
    if (!p) return;
    if (p->has_clip) pixman_region32_fini(&p->clip);
    free(p->stops);
    mw_unregister(d, p->id);
    free(p);
 }

/* --------------------------------------------------------------- glyphsets */

/* Rehashes the raw open-addressing glyph lookup table. */
static bool glyph_rehash(MwGlyphSet *gs, int ncap)
{
    MwGlyph *__bidi_indexable nt = calloc((size_t)ncap, sizeof *nt);
    if (!nt) return false;
    MwGlyph *__bidi_indexable _Nullable old = gs->tab;
    int oldcap = gs->cap;
    gs->tab = nt;
    gs->cap = ncap;
    if (!old) return true;
    int mask = ncap - 1;
    for (int i = 0; i < oldcap; i++) {
        const MwGlyph *src = &old[i];
        if (!src->used) continue;
        int j = (int)((src->gid * 2654435761u) & (unsigned)mask);
        while (nt[j].used) j = (j + 1) & mask;
        glyph_assign(&nt[j], src);
    }
    free(old);
    return true;
 }

/* Looks up/allocs a slot in the raw open-addressing glyph table. */
static MwGlyph *_Nullable glyph_slot(MwGlyphSet *gs, CARD32 gid, int create)
{
    if (gs->cap == 0) {
        if (!create) return NULL;
        if (!glyph_rehash(gs, 256)) return NULL;
    }
    if (create && (gs->used + 1) * 4 >= gs->cap * 3) {
        if (!glyph_rehash(gs, gs->cap * 2) && gs->used + 1 >= gs->cap)
            return NULL;
    }
    MwGlyph *__bidi_indexable _Nullable tab = gs->tab;
    if (!tab) return NULL;
    int mask = gs->cap - 1;
    int i = (int)((gid * 2654435761u) & (unsigned)mask);
    for (;;) {
        MwGlyph *g = &tab[i];
        if (!g->used) {
            if (!create) return NULL;
            glyph_clear(g);
            g->used = 1; g->gid = gid;
            gs->used++;
            return g;
        }
        if (g->gid == gid) return g;
        i = (i + 1) & mask;
    }
 }

/* Removes a glyph from the raw hash table with backward-shift deletion. */
static void glyph_remove(MwGlyphSet *gs, CARD32 gid)
{
    if (!gs || !gs->tab || gs->cap == 0) return;
    MwGlyph *__bidi_indexable _Nullable tab = gs->tab;
    if (!tab) return;
    int mask = gs->cap - 1;
    int j = (int)((gid * 2654435761u) & (unsigned)mask);
    while (tab[j].used && tab[j].gid != gid)
        j = (j + 1) & mask;
    if (!tab[j].used) return;
    MwSurface *_Nullable surf = tab[j].surface;
    if (surf) mw_surface_destroy(surf);
    gs->used--;
    /* O(1) amortized backward-shift deletion. */
    int hole = j;
    int cur = (hole + 1) & mask;
    while (tab[cur].used) {
        int home = (int)((tab[cur].gid * 2654435761u) & (unsigned)mask);
        if (((hole - home) & mask) < ((cur - home) & mask)) {
            glyph_assign(&tab[hole], &tab[cur]);
            hole = cur;
        }
        cur = (cur + 1) & mask;
    }
    glyph_clear(&tab[hole]);
 }

/* Bytes per row of a glyph image, as the server lays it out: A1 rows are
 * padded to the 32-bit bitmap scanline pad, A8 rows to 4 bytes, and ARGB32
 * is four bytes a pixel. */
static size_t glyph_stride(int format, int w)
{ 
    if (format == FMT_A1) return (size_t)((w + 31) / 32) * 4;
    if (format == FMT_A8) return (size_t)((w + 3) & ~3);
    return (size_t)w * 4;
 }

/* Build an ARGB32 mask surface from a glyph image: A1/A8 become
 * premultiplied white of that coverage, ARGB32 is taken as it is. */
/* Converts raw A1/A8/ARGB glyph image bytes into a raster surface. */
static MwSurface *_Nullable glyph_surface(
    const unsigned char *__counted_by(avail) data, size_t avail,
    int w, int h, int format)
{
    if (w <= 0 || h <= 0) return NULL;
    size_t stride = glyph_stride(format, w);
    if (stride == 0 || stride > avail / (size_t)h) return NULL;
    MwSurface *__single s = ((MwSurface *__single)(mw_surface_create(w, h)));
    if (!s) return NULL;
    uint32_t *__bidi_indexable _Nullable px = surface_pixels(s);
    int ds = mw_surface_stride(s) / 4;
    if (!px || ds <= 0) { mw_surface_destroy(s); return NULL; }
    for (int y = 0; y < h; y++) {
        size_t rowoff = (size_t)y * stride;
        for (int x = 0; x < w; x++) {
            uint32_t v;
            if (format == FMT_A1) {
                unsigned a = (req_byte_at(data, avail, rowoff + (size_t)(x >> 3)) >> (x & 7)) & 1 ? 255 : 0;
                v = a * 0x01010101u;
            } else if (format == FMT_A8) {
                v = req_byte_at(data, avail, rowoff + (size_t)x) * 0x01010101u;
            } else {
                v = req_u32_at(data, avail, rowoff + (size_t)x * 4);
            }
            px[(size_t)y * ds + x] = v;
        }
    }
    mw_surface_mark_dirty(s);
    return s;
 }

/* Drop one ID's reference; the glyphs go with the last one. */
/* Scans/frees raw glyph hash-table entries on the last glyph-set reference. */
static void release_glyphset(Display *d, XID id)
{
    MwGlyphSet *__single gs = ((MwGlyphSet *__single)(glyphset(d, id)));
    if (!gs) return;
    mw_unregister(d, id);
    if (--gs->refs > 0) return;
    MwGlyph *__bidi_indexable _Nullable tab = gs->tab;
    if (tab)
        for (int i = 0; i < gs->cap; i++) {
            MwSurface *_Nullable surf = tab[i].surface;
            if (tab[i].used && surf)
                mw_surface_destroy(surf);
        }
    free(gs->tab);
    free(gs);
 }

/* ----------------------------------------------------------- requests */

static void req_query_version(Display *d)
{ 
    (void)d;   /* reply built in mw_render_reply */
 }

static void req_query_pict_formats(Display *d)
{ 
    (void)d;   /* reply + payload built in mw_render_reply */
 }

static void req_create_picture(Display *d, const unsigned char *__counted_by(len) b, size_t len)
{
    REQ_DECL(xRenderCreatePictureReq, b, len, r);
    if (!r) return;
    MwRenderPicture *__single p = ((MwRenderPicture *__single)(new_picture(d, r->pid, (int)r->format, PK_DRAWABLE)));
    if (!p) return;
    p->drawable = r->drawable;
    if (MW_TRACE_RENDER())
        fprintf(stderr, "MW: createpicture pid=0x%lx drawable=0x%lx win=%p pm=%p\n",
                (unsigned long)r->pid, (unsigned long)r->drawable,
                (void *)mw_window(d, r->drawable),
                (void *)mw_pixmap(d, r->drawable));
    if (len < sz_xRenderCreatePictureReq) return;
    _Slice(const unsigned char, payload, b, sz_xRenderCreatePictureReq,
           len - sz_xRenderCreatePictureReq);
    (void)payload_n;
    apply_values(p, r->mask, payload, payload_n);
 }

static void req_change_picture(Display *d, const unsigned char *__counted_by(len) b, size_t len)
{
    REQ_DECL(xRenderChangePictureReq, b, len, r);
    if (!r) return;
    MwRenderPicture *__single p = ((MwRenderPicture *__single)(pic(d, r->picture)));
    if (!p) return;
    if (len < sz_xRenderChangePictureReq) return;
    _Slice(const unsigned char, payload, b, sz_xRenderChangePictureReq,
           len - sz_xRenderChangePictureReq);
    (void)payload_n;
    apply_values(p, r->mask, payload, payload_n);
 }

static void req_free_picture(Display *d, const unsigned char *__counted_by(len) b, size_t len)
{
    REQ_DECL(xRenderFreePictureReq, b, len, r);
    if (!r) return;
    free_picture(d, pic(d, r->picture));
 }

/* Decodes packed clip-rectangle wire arrays into the picture pixman region. */
static void req_clip_rectangles(Display *d, const unsigned char *__counted_by(len) b, size_t len)
{
    REQ_DECL(xRenderSetPictureClipRectanglesReq, b, len, r);
    if (!r) return;
    MwRenderPicture *__single p = ((MwRenderPicture *__single)(pic(d, r->picture)));
    if (!p) return;
    size_t n = (len - sz_xRenderSetPictureClipRectanglesReq) / 8;
    size_t base = sz_xRenderSetPictureClipRectanglesReq;
    if (MW_TRACE_RENDER()) {
        fprintf(stderr, "MW: SetPictureClipRectangles pic=0x%lx origin=%d,%d n=%zu hdr=%zu",
                (unsigned long)r->picture, r->xOrigin, r->yOrigin, n,
                (size_t)sz_xRenderSetPictureClipRectanglesReq);
        if (n) fprintf(stderr, " first=%d,%d %ux%u",
                       req_i16_at(b, len, base), req_i16_at(b, len, base + 2),
                       (unsigned short)req_i16_at(b, len, base + 4),
                       (unsigned short)req_i16_at(b, len, base + 6));
        fprintf(stderr, "\n");
    }
    if (p->has_clip) { pixman_region32_fini(&p->clip); p->has_clip = 0; }
    p->has_clip_mask = 0;
    p->clip_mask = None;
    pixman_region32_init(&p->clip);
    p->has_clip = 1;
    if (n == 0) return;
    for (size_t i = 0; i < n; i++) {
        size_t off = base + i * 8;
        int x = req_i16_at(b, len, off) + r->xOrigin;
        int y = req_i16_at(b, len, off + 2) + r->yOrigin;
        int w = (unsigned short)req_i16_at(b, len, off + 4);
        int h = (unsigned short)req_i16_at(b, len, off + 6);
        pixman_region32_union_rect(&p->clip, &p->clip, x, y, (unsigned)w, (unsigned)h);
    }
 }

static void req_composite(Display *d, const unsigned char *__counted_by(len) b, size_t len)
{
    REQ_DECL(xRenderCompositeReq, b, len, r);
    if (!r) return;
    do_composite(d, pic(d, r->dst), pic(d, r->src), pic(d, r->mask), r->op,
                 r->xSrc, r->ySrc, r->xMask, r->yMask, r->xDst, r->yDst,
                 r->width, r->height);
 }

/* Decodes packed fill-rectangle wire arrays for composite dispatch. */
static void req_fill_rectangles(Display *d, const unsigned char *__counted_by(len) b, size_t len)
{
    REQ_DECL(xRenderFillRectanglesReq, b, len, r);
    if (!r) return;
    MwRenderPicture *__single dst = pic(d, r->dst);
    if (!dst) return;
    size_t n = (len - sz_xRenderFillRectanglesReq) / 8;
    size_t base = sz_xRenderFillRectanglesReq;
    MwRenderPicture solid;
    memset(&solid, 0, sizeof solid);
    solid.kind = PK_SOLID;
    solid.color = r->color;
    for (size_t i = 0; i < n; i++) {
        size_t off = base + i * 8;
        do_composite(d, dst, &solid, NULL, r->op,
                     0, 0, 0, 0, req_i16_at(b, len, off), req_i16_at(b, len, off + 2),
                     (unsigned short)req_i16_at(b, len, off + 4),
                     (unsigned short)req_i16_at(b, len, off + 6));
    }
 }

static void req_create_solid(Display *d, const unsigned char *__counted_by(len) b, size_t len)
{
    REQ_DECL(xRenderCreateSolidFillReq, b, len, r);
    if (!r) return;
    MwRenderPicture *__single p = ((MwRenderPicture *__single)(new_picture(d, r->pid, FMT_ARGB32, PK_SOLID)));
    if (p) p->color = r->color;
 }

static void req_create_linear(Display *d, const unsigned char *__counted_by(len) b, size_t len)
{
    REQ_DECL(xRenderCreateLinearGradientReq, b, len, r);
    if (!r) return;
    MwRenderPicture *__single p = ((MwRenderPicture *__single)(new_picture(d, r->pid, FMT_ARGB32, PK_LINEAR)));
    if (!p) return;
    p->p1 = r->p1; p->p2 = r->p2;
    if (len < sz_xRenderCreateLinearGradientReq) return;
    _Slice(const unsigned char, payload, b, sz_xRenderCreateLinearGradientReq,
           len - sz_xRenderCreateLinearGradientReq);
    (void)payload_n;
    parse_stops(p, payload, r->nStops, payload_n);
 }

static void req_create_radial(Display *d, const unsigned char *__counted_by(len) b, size_t len)
{
    REQ_DECL(xRenderCreateRadialGradientReq, b, len, r);
    if (!r) return;
    MwRenderPicture *__single p = ((MwRenderPicture *__single)(new_picture(d, r->pid, FMT_ARGB32, PK_RADIAL)));
    if (!p) return;
    p->inner = r->inner; p->outer = r->outer;
    p->inner_radius = r->inner_radius; p->outer_radius = r->outer_radius;
    if (len < sz_xRenderCreateRadialGradientReq) return;
    _Slice(const unsigned char, payload, b, sz_xRenderCreateRadialGradientReq,
           len - sz_xRenderCreateRadialGradientReq);
    (void)payload_n;
    parse_stops(p, payload, r->nStops, payload_n);
 }

static void req_create_conical(Display *d, const unsigned char *__counted_by(len) b, size_t len)
{
    REQ_DECL(xRenderCreateConicalGradientReq, b, len, r);
    if (!r) return;
    MwRenderPicture *__single p = ((MwRenderPicture *__single)(new_picture(d, r->pid, FMT_ARGB32, PK_CONICAL)));
    if (!p) return;
    p->center = r->center; p->angle = r->angle;
    if (len < sz_xRenderCreateConicalGradientReq) return;
    _Slice(const unsigned char, payload, b, sz_xRenderCreateConicalGradientReq,
           len - sz_xRenderCreateConicalGradientReq);
    (void)payload_n;
    parse_stops(p, payload, r->nStops, payload_n);
 }

static void req_set_transform(Display *d, const unsigned char *__counted_by(len) b, size_t len)
{
    REQ_DECL(xRenderSetPictureTransformReq, b, len, r);
    if (!r) return;
    MwRenderPicture *__single p = ((MwRenderPicture *__single)(pic(d, r->picture)));
    if (!p) return;
    p->xf = r->transform;
    p->have_transform = True;
    if (MW_TRACE_RENDER())
        fprintf(stderr, "MW: settransform pic=0x%lx [%.3f %.3f %.3f; %.3f %.3f %.3f]\n",
                (unsigned long)r->picture,
                frac(r->transform.matrix11), frac(r->transform.matrix12), frac(r->transform.matrix13),
                frac(r->transform.matrix21), frac(r->transform.matrix22), frac(r->transform.matrix23));
 }

/* Compares the packed filter-name wire string against known filters. */
static void req_set_filter(Display *d, const unsigned char *__counted_by(len) b, size_t len)
{
    REQ_DECL(xRenderSetPictureFilterReq, b, len, r);
    if (!r) return;
    MwRenderPicture *__single p = ((MwRenderPicture *__single)(pic(d, r->picture)));
    if (!p) return;
    size_t base = sz_xRenderSetPictureFilterReq;
    size_t nb = r->nbytes;
    if (nb > len - base) return;
    if (nb == 7 && req_mem_eq(b, len, base, "nearest", 7)) p->filter = 0;
    else if ((nb == 8 && req_mem_eq(b, len, base, "bilinear", 8)) ||
             (nb == 11 && req_mem_eq(b, len, base, "convolution", 11))) p->filter = 1;
    else p->filter = -1;
 }

static void req_create_glyphset(Display *d, const unsigned char *__counted_by(len) b, size_t len)
{
    REQ_DECL(xRenderCreateGlyphSetReq, b, len, r);
    if (!r) return;
    MwGlyphSet *__single gs = ((MwGlyphSet *__single)(calloc(1, sizeof *gs)));
    if (!gs) return;
    gs->id = r->gsid;
    gs->format = (int)r->format;
    gs->refs = 1;
    mw_register_glyphset(d, gs->id, gs);
 }

/* Another ID for the same glyph set: the glyphs are shared. */
static void req_reference_glyphset(Display *d, const unsigned char *__counted_by(len) b, size_t len)
{
    REQ_DECL(xRenderReferenceGlyphSetReq, b, len, r);
    if (!r) return;
    if (r->gsid == r->existing) return;
    MwGlyphSet *__single gs = ((MwGlyphSet *__single)(glyphset(d, r->existing)));
    if (!gs || gs->refs >= INT_MAX) return;
    gs->refs++;
    mw_register_glyphset(d, r->gsid, gs);
 }

static void req_free_glyphset(Display *d, const unsigned char *__counted_by(len) b, size_t len)
{
    REQ_DECL(xRenderFreeGlyphSetReq, b, len, r);
    if (!r) return;
    release_glyphset(d, r->glyphset);
 }

/* Decodes the packed glyph-id wire array and removes glyphs from the raw
 * glyph-set table. */
static void req_free_glyphs(Display *d, const unsigned char *__counted_by(len) b, size_t len)
{
    REQ_DECL(xRenderFreeGlyphsReq, b, len, r);
    if (!r) return;
    MwGlyphSet *__single gs = ((MwGlyphSet *__single)(glyphset(d, r->glyphset)));
    if (!gs) return;
    size_t n = (len - sz_xRenderFreeGlyphsReq) / 4;
    size_t base = sz_xRenderFreeGlyphsReq;
    for (size_t i = 0; i < n; i++)
        glyph_remove(gs, req_u32_at(b, len, base + i * 4));
 }

/* AddGlyphs carries all glyph ids, then all xGlyphInfos, then all the
 * images (each a whole number of 4-byte units), as libXrender sends them. */
/* Decodes packed glyph ids/info/image buffers from the wire request. */
static void req_add_glyphs(Display *d, const unsigned char *__counted_by(len) b, size_t len)
{
    REQ_DECL(xRenderAddGlyphsReq, b, len, r);
    if (!r) return;
    MwGlyphSet *__single gs = ((MwGlyphSet *__single)(glyphset(d, r->glyphset)));
    if (!gs) return;
    size_t n = r->nglyphs;
    if (n == 0 || (len - sz_xRenderAddGlyphsReq) / 16 < n) return;
    size_t ids_off = sz_xRenderAddGlyphsReq;
    size_t infos_off = ids_off + 4 * n;
    size_t img_off = ids_off + 16 * n;
    for (size_t i = 0; i < n; i++) {
        CARD32 gid = (CARD32)req_u32_at(b, len, ids_off + 4 * i);
        xGlyphInfo info;
        info.width = (CARD16)req_i16_at(b, len, infos_off + 12 * i);
        info.height = (CARD16)req_i16_at(b, len, infos_off + 12 * i + 2);
        info.x = (INT16)req_i16_at(b, len, infos_off + 12 * i + 4);
        info.y = (INT16)req_i16_at(b, len, infos_off + 12 * i + 6);
        info.xOff = (INT16)req_i16_at(b, len, infos_off + 12 * i + 8);
        info.yOff = (INT16)req_i16_at(b, len, infos_off + 12 * i + 10);
        size_t gst = glyph_stride(gs->format, info.width);
        size_t room = img_off <= len ? len - img_off : 0;
        if (info.height && gst > room / info.height) break;
        size_t need = gst * info.height;
        need = (need + 3) & ~(size_t)3;
        if (need > room) break;
        MwGlyph *__single g = ((MwGlyph *__single)(glyph_slot(gs, gid, 1)));
        if (g) {
            MwSurface *_Nullable old = g->surface;
            if (old) mw_surface_destroy(old);
            if (img_off > len || need > len - img_off) break;
            _Slice(const unsigned char, img, b, img_off, need);
            (void)img_n;
            g->surface = glyph_surface(img, img_n, info.width, info.height,
                                       gs->format);
            g->w = info.width; g->h = info.height;
            g->gx = info.xOff; g->gy = info.yOff;   /* advance */
            g->gox = info.x; g->goy = info.y;       /* bearing */
        }
        img_off += need;
    }
 }

/* Composite `src` onto dst through the coverage in `mask` (a surface whose
 * alpha is the coverage), placed with its top-left at (bx,by). */
/* Applies glyph coverage masks over raw Cairo pixel buffers and clip masks. */
static void composite_coverage(Display *d, MwRenderPicture *dst,
                               MwRenderPicture *src, int op,
                               cairo_surface_t *_Nullable mask, int bx, int by,
                               int w, int h, int src_dx, int src_dy,
                               int src_x, int src_y)
{
    MwSurface *__single ds = ((MwSurface *__single)(pic_surface(d, dst)));
    if (!ds) return;
    cairo_surface_t *_Nullable dcs = surface_native(ds);
    if (!dcs || !mask) return;
    if (fmt_is_opaque(dst->format)) force_opaque(ds, bx, by, w, h);
    cairo_t *__single cr = ((cairo_t *__single)(cairo_create(dcs)));
    cairo_save(cr);
    cairo_set_operator(cr, cairo_op(op));
    apply_dst_transform(cr, dst);
    cairo_rectangle(cr, bx, by, w, h);
    cairo_clip(cr);
    apply_dst_clip(cr, dst);
    /* The source is sampled at (xSrc,ySrc) + (pixel - first glyph element's
     * position), as the server does -- not at the destination position. */
    set_source(d, cr, src, src_dx, src_dy, src_x, src_y);
    /* A CPClipMask on the destination scales the coverage. */
    cairo_surface_t *_Nullable cm = clip_mask_image(d, dst, bx, by, w, h);
    if (cm) {
        cairo_surface_flush(mask);
        const uint32_t *__bidi_indexable gp = image_px(mask);
        int gst = cairo_image_surface_get_stride(mask) / 4;
        uint32_t *__bidi_indexable cp = image_px(cm);
        int cst = cairo_image_surface_get_stride(cm) / 4;
        if (gp && cp)
            for (int j = 0; j < h; j++)
                for (int i = 0; i < w; i++) {
                    size_t idx = (size_t)j * (size_t)cst + (size_t)i;
                    uint32_t c = cp[idx] >> 24;
                    uint32_t g = gp[(size_t)j * (size_t)gst + (size_t)i];
                    uint32_t a = (((g >> 24) & 0xff) * c) / 255;
                    cp[idx] = a << 24;
                }
        cairo_surface_mark_dirty(cm);
        cairo_mask_surface(cr, cm, bx, by);
        cairo_surface_destroy(cm);
    } else {
        cairo_mask_surface(cr, mask, bx, by);
    }
    cairo_restore(cr);
    cairo_destroy(cr);
    if (fmt_is_opaque(dst->format)) force_opaque(ds, bx, by, w, h);
    mw_surface_mark_dirty(ds);
    MwWindow *__single win = ((MwWindow *__single)(pic_window(d, dst)));
    if (win) mw_window_damage_rect(win, bx, by, w, h);
 }

/* One glyph of a run, placed: its bitmap's top-left is at (bx,by). */
typedef struct { MwGlyph *_Unchecked _Nullable g; int bx, by; } MwPlacedGlyph;

/* Composite a run's glyphs.  Without a mask format each glyph is composited
 * in turn; with one, the server adds every glyph into a single mask the size
 * of the run and composites that once -- so overlapping glyphs add up rather
 * than painting over each other, and an operator like Src touches the run's
 * box once. */
/* Composites a placed glyph run through raw glyph/surface arrays. */
static void draw_glyph_run(Display *d, MwRenderPicture *dst, MwRenderPicture *src,
                           int op, bool masked,
                           const MwPlacedGlyph *__counted_by_or_null(n) pg, int n,
                           int src_dx, int src_dy, int src_x, int src_y)
{
    if (n <= 0 || !pg) return;
    if (!masked || n == 1) {
        for (int i = 0; i < n; i++) {
            const MwGlyph *g = pg[i].g;
            if (!g) continue;
            MwSurface *_Nullable gs = g->surface;
            if (!gs) continue;
            cairo_surface_t *_Nullable ms = surface_native(gs);
            composite_coverage(d, dst, src, op, ms, pg[i].bx, pg[i].by,
                               g->w, g->h, src_dx, src_dy, src_x, src_y);
        }
        return;
    }
    const MwGlyph *g0 = pg[0].g;
    if (!g0) return;
    int x1 = pg[0].bx, y1 = pg[0].by;
    int x2 = x1 + g0->w, y2 = y1 + g0->h;
    for (int i = 1; i < n; i++) {
        const MwGlyph *g = pg[i].g;
        if (!g) continue;
        if (pg[i].bx < x1) x1 = pg[i].bx;
        if (pg[i].by < y1) y1 = pg[i].by;
        if (pg[i].bx + g->w > x2) x2 = pg[i].bx + g->w;
        if (pg[i].by + g->h > y2) y2 = pg[i].by + g->h;
    }
    /* Keep the mask within the destination (plus the glyph bearings): a run
     * placed far off-picture needs no huge mask. */
    MwSurface *__single ds = ((MwSurface *__single)(pic_surface(d, dst)));
    if (ds && !dst->have_transform) {
        int dw = mw_surface_width(ds), dh = mw_surface_height(ds);
        if (x1 < 0) x1 = 0;
        if (y1 < 0) y1 = 0;
        if (x2 > dw) x2 = dw;
        if (y2 > dh) y2 = dh;
    }
    if (x2 <= x1 || y2 <= y1) return;
    cairo_surface_t *__single mask = ((cairo_surface_t *__single)(cairo_image_surface_create(CAIRO_FORMAT_ARGB32,
                                                       x2 - x1, y2 - y1)));
    if (cairo_surface_status(mask) != CAIRO_STATUS_SUCCESS) {
        cairo_surface_destroy(mask);
        return;
    }
    cairo_t *__single mc = ((cairo_t *__single)(cairo_create(mask)));
    cairo_set_operator(mc, CAIRO_OPERATOR_ADD);
    for (int i = 0; i < n; i++) {
        const MwGlyph *g = pg[i].g;
        if (!g) continue;
        MwSurface *_Nullable gs = g->surface;
        if (!gs) continue;
        cairo_surface_t *_Nullable ms = surface_native(gs);
        if (!ms) continue;
        cairo_set_source_surface(mc, ms, pg[i].bx - x1, pg[i].by - y1);
        cairo_paint(mc);
    }
    cairo_destroy(mc);
    composite_coverage(d, dst, src, op, mask, x1, y1, x2 - x1, y2 - y1,
                       src_dx, src_dy, src_x, src_y);
    cairo_surface_destroy(mask);
 }
/* Decodes packed composite-glyph wire streams and dispatches glyph runs. */
static void req_composite_glyphs(Display *d, const unsigned char *__counted_by(len) b, size_t len,
                                 int glyph_bytes)
{
    if (len < sz_xRenderCompositeGlyphs8Req) return;
    REQ_DECL(xRenderCompositeGlyphsReq, b, len, r);
    if (!r) return;
    MwRenderPicture *__single dst = pic(d, r->dst);
    MwRenderPicture *__single src = pic(d, r->src);
    MwGlyphSet *__single gs = glyphset(d, r->glyphset);
    if (!dst || !src || !gs) return;

    if (MW_TRACE_RENDER())
        fprintf(stderr, "MW: glyphrun dst=0x%lx drawable=0x%lx %dx at %d,%d\n",
                (unsigned long)r->dst, (unsigned long)dst->drawable, glyph_bytes,
                (int)r->xSrc, (int)r->ySrc);
    size_t off = sz_xRenderCompositeGlyphs8Req;   /* 28-byte header */
    /* The X server accumulates the pen from the picture origin: each element
     * adds its (deltax,deltay), then each glyph adds its stored advance; each
     * element's glyph data is padded to a 4-byte boundary. */
    int pen_x = 0, pen_y = 0;
    int total = 0;
    bool first = true;
    int xdst = 0, ydst = 0;                /* the first element's position */
    MwPlacedGlyph stack_placed[128];
    MwPlacedGlyph *__bidi_indexable placed = stack_placed;
    bool heap_placed = false;
    int nplaced = 0, cap = 128;
    while (len - off >= sz_xGlyphElt) {
        xGlyphElt elt;
        _Slice(const unsigned char, eltb, b, off, sizeof elt);
        (void)eltb_n;
        memcpy(&elt, eltb, sizeof elt);
        off += sz_xGlyphElt;
        if (elt.len == 0xff) {
            /* glyphset-change marker: a 4-byte glyphset id follows, no glyphs */
            if (len - off < 4) break;
            XID ng = 0;
            _Slice(const unsigned char, ngb, b, off, 4);
            (void)ngb_n;
            memcpy(&ng, ngb, sizeof ng);
            off += 4;
            MwGlyphSet *__single ngs = glyphset(d, ng);
            if (ngs) gs = ngs;
            continue;
        }
        int count = elt.len;
        size_t need = (size_t)count * glyph_bytes;
        size_t padded = (need + 3) & ~(size_t)3;
        if (len - off < padded) break;
        int px = pen_x + elt.deltax;
        int py = pen_y + elt.deltay;
        if (first) { xdst = px; ydst = py; first = false; }
        if (MW_TRACE_RENDER())
            fprintf(stderr, "MW: glyph elt len=%d dx=%d dy=%d start=%d,%d\n",
                    count, (int)elt.deltax, (int)elt.deltay, px, py);
        for (int i = 0; i < count; i++) {
            CARD32 gid = 0;
            if (glyph_bytes == 1)
                gid = b[off + (size_t)i];
            else if (glyph_bytes == 2) {
                size_t goff = off + (size_t)i * 2;
                gid = (CARD32)b[goff] | ((CARD32)b[goff + 1] << 8);
            } else {
                size_t goff = off + (size_t)i * 4;
                gid = (CARD32)b[goff] |
                      ((CARD32)b[goff + 1] << 8) |
                      ((CARD32)b[goff + 2] << 16) |
                      ((CARD32)b[goff + 3] << 24);
            }
            MwGlyph *__single gp = glyph_slot(gs, gid, 0);
            if (gp) {
                if (gp->surface) {
                    if (nplaced == cap) {
                        int ncap = cap * 2;
                        MwPlacedGlyph *__bidi_indexable np = calloc((size_t)ncap, sizeof *np);
                        if (!np) break;
                        for (int k = 0; k < nplaced; k++) {
                            const MwPlacedGlyph *srcg = &placed[k];
                            MwPlacedGlyph *dstg = &np[k];
                            dstg->g = srcg->g;
                            dstg->bx = srcg->bx;
                            dstg->by = srcg->by;
                        }
                        if (heap_placed) free(placed);
                        placed = np;
                        heap_placed = true;
                        cap = ncap;
                    }
                    MwPlacedGlyph *dstg = &placed[nplaced];
                    dstg->g = gp;
                    dstg->bx = px - gp->gox;
                    dstg->by = py - gp->goy;
                    nplaced++;
                }
                px += gp->gx;
                py += gp->gy;
            }
            total++;
        }
        pen_x = px;
        pen_y = py;
        off += padded;
    }
    draw_glyph_run(d, dst, src, r->op, r->maskFormat != None, placed, nplaced,
                   xdst, ydst, r->xSrc, r->ySrc);
    if (heap_placed) free(placed);
    if (MW_TRACE_RENDER())
        fprintf(stderr, "MW: glyph run total=%d op=%d end=%d,%d\n", total, r->op, pen_x, pen_y);
}

/* --------------------------------------------------- traps / triangles */

/* Render treats triangle/trapezoid geometry as an implicit mask on the source
 * and applies the operator across the whole drawable -- outside the geometry
 * the masked source is transparent, but operators such as Src/Clear still write
 * there.  cairo_fill() only touches the interior, so build one coverage mask
 * for the whole request, merge the shapes into it, then rasterise the source
 * through that mask and composite. */
/* A coverage mask for the polygons' bounding box [bx,bx+bw) x [by,by+bh)
 * (clipped to the drawable), not the whole drawable: cairo-xlib sends many
 * small trapezoid batches.  The context is translated, so paths are built in
 * destination coordinates.  NULL when the box is empty. */
/* Rasterizes raw polygon points into a coverage mask surface. */
static cairo_surface_t *_Nullable poly_mask_new(MwSurface *ds, double x1, double y1,
                                               double x2, double y2,
                                               int *bx, int *by,
                                               cairo_t *_Nullable *out)
{
    int mw = mw_surface_width(ds), mh = mw_surface_height(ds);
    int l = (int)floor(x1), t = (int)floor(y1);
    int r = (int)ceil(x2), b = (int)ceil(y2);
    if (l < 0) l = 0;
    if (t < 0) t = 0;
    if (r > mw) r = mw;
    if (b > mh) b = mh;
    if (r <= l || b <= t) return NULL;
    cairo_surface_t *__single mask = ((cairo_surface_t *__single)(cairo_image_surface_create(CAIRO_FORMAT_A8, r - l, b - t)));
    if (!mask || cairo_surface_status(mask) != CAIRO_STATUS_SUCCESS) {
        if (mask) cairo_surface_destroy(mask);
        return NULL;
    }
    cairo_t *__single c = ((cairo_t *__single)(cairo_create(mask)));
    if (!c || cairo_status(c) != CAIRO_STATUS_SUCCESS) {
        if (c) cairo_destroy(c);
        cairo_surface_destroy(mask);
        return NULL;
    }
    cairo_translate(c, -l, -t);
    cairo_set_source_rgba(c, 1, 1, 1, 1);
    *bx = l; *by = t;
    *out = c;
    return mask;
 }

/* x of a Render line (an infinite line through p1 and p2) at height y. */
/* Computes an x coordinate along a raw polygon edge. */
static double line_x(const xLineFixed *ln, double y)
{
    double x1 = frac(ln->p1.x), y1 = frac(ln->p1.y);
    double x2 = frac(ln->p2.x), y2 = frac(ln->p2.y);
    if (y2 == y1) return x1;
    return x1 + (y - y1) * (x2 - x1) / (y2 - y1);
 }

/* Composite `src` through a polygon coverage mask.  As in the X server, only
 * the polygons' bounding box is touched (with PictOpSrc, the rest of the
 * destination is not cleared), and a source pixel is taken at
 * src + (dst - first vertex). */
/* Applies polygon coverage to raw destination pixel buffers. */
static void apply_poly_mask(Display *d, MwRenderPicture *dst, MwRenderPicture *_Nullable src,
                            int op, cairo_surface_t *mask, cairo_t *mc,
                            int mbx, int mby,
                            int xs, int ys, int xfirst, int yfirst)
{
    double ex1, ey1, ex2, ey2;
    cairo_fill_extents(mc, &ex1, &ey1, &ex2, &ey2);
    cairo_fill(mc);
    cairo_destroy(mc);
    cairo_surface_flush(mask);
    MwSurface *__single ds = ((MwSurface *__single)(pic_surface(d, dst)));
    if (!ds) return;
    cairo_surface_t *_Nullable dcs = surface_native(ds);
    if (!dcs) return;
    int mw = mw_surface_width(ds), mh = mw_surface_height(ds);
    int x0 = (int)floor(ex1), y0 = (int)floor(ey1);
    int x1 = (int)ceil(ex2),  y1 = (int)ceil(ey2);
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > mw) x1 = mw;
    if (y1 > mh) y1 = mh;
    int w = x1 - x0, h = y1 - y0;
    if (w <= 0 || h <= 0) return;

    /* Fast path: standard Porter-Duff Over/Add without clip mask or legacy
     * format can mask directly onto dst with zero intermediate surface. */
    if ((op == PictOpOver || op == PictOpAdd) && !dst->has_clip_mask &&
        !fmt_legacy(dst->format) && !(src && fmt_legacy(src->format)) &&
        !dst->have_transform) {
        if (fmt_is_opaque(dst->format)) force_opaque(ds, x0, y0, w, h);
        cairo_t *__single cr = ((cairo_t *__single)(cairo_create(dcs)));
        cairo_rectangle(cr, x0, y0, w, h);
        cairo_clip(cr);
        apply_dst_clip(cr, dst);
        cairo_set_operator(cr, cairo_op(op));
        set_source(d, cr, src, xfirst, yfirst, xs, ys);
        cairo_mask_surface(cr, mask, mbx, mby);
        cairo_destroy(cr);
        if (fmt_is_opaque(dst->format)) force_opaque(ds, x0, y0, w, h);
        mw_surface_mark_dirty(ds);
        MwWindow *__single win = ((MwWindow *__single)(pic_window(d, dst)));
        if (win) mw_window_damage_rect(win, x0, y0, w, h);
        return;
    }

    cairo_surface_t *__single tmp = ((cairo_surface_t *__single)(cairo_image_surface_create(CAIRO_FORMAT_ARGB32, w, h)));
    if (!tmp || cairo_surface_status(tmp) != CAIRO_STATUS_SUCCESS) {
        if (tmp) cairo_surface_destroy(tmp);
        return;
    }
    cairo_t *__single tc = ((cairo_t *__single)(cairo_create(tmp)));
    cairo_set_operator(tc, CAIRO_OPERATOR_SOURCE);
    set_source(d, tc, src, xfirst - x0, yfirst - y0, xs, ys);
    cairo_mask_surface(tc, mask, mbx - x0, mby - y0);
    cairo_destroy(tc);
    cairo_surface_flush(tmp);
    uint32_t *__bidi_indexable tp = image_px(tmp);
    if (!tp) { cairo_surface_destroy(tmp); return; }
    int tst = cairo_image_surface_get_stride(tmp) / 4;
    /* The destination picture's clip mask scales the masked source. */
    cairo_surface_t *_Nullable ctmp = clip_mask_image(d, dst, x0, y0, w, h);
    if (ctmp) {
        const uint32_t *__bidi_indexable cpp = image_px(ctmp);
        int cst = cairo_image_surface_get_stride(ctmp) / 4;
        if (cpp)
            for (int y = 0; y < h; y++)
                for (int x = 0; x < w; x++) {
                    size_t cidx = (size_t)y * (size_t)cst + (size_t)x;
                    unsigned ca = (cpp[cidx] >> 24) & 0xff;
                    if (ca == 255) continue;
                    size_t tidx = (size_t)y * (size_t)tst + (size_t)x;
                    uint32_t v = tp[tidx];
                    uint32_t a = (((v >> 24) & 0xff) * ca) / 255;
                    uint32_t r = (((v >> 16) & 0xff) * ca) / 255;
                    uint32_t g = (((v >>  8) & 0xff) * ca) / 255;
                    uint32_t bb = (((v      ) & 0xff) * ca) / 255;
                    tp[tidx] = (a << 24) | (r << 16) | (g << 8) | bb;
                }
        cairo_surface_destroy(ctmp);
        cairo_surface_mark_dirty(tmp);
    }
    if (!is_disjoint_op(op) && !fmt_legacy(dst->format) && !dst->have_transform) {
        if (fmt_is_opaque(dst->format)) force_opaque(ds, x0, y0, w, h);
        cairo_t *__single cr = ((cairo_t *__single)(cairo_create(dcs)));
        cairo_rectangle(cr, x0, y0, w, h);
        cairo_clip(cr);
        apply_dst_clip(cr, dst);
        cairo_set_operator(cr, cairo_op(op));
        cairo_set_source_surface(cr, tmp, x0, y0);
        cairo_paint(cr);
        cairo_destroy(cr);
        if (fmt_is_opaque(dst->format)) force_opaque(ds, x0, y0, w, h);
    } else {
        apply_disjoint(d, dst, op, tp, tst, x0, y0, w, h);
    }
    cairo_surface_destroy(tmp);
    mw_surface_mark_dirty(ds);
    MwWindow *__single win = ((MwWindow *__single)(pic_window(d, dst)));
    if (win) mw_window_damage_rect(win, x0, y0, w, h);
 }

/* Decodes packed fixed-point wire records through the checked wire readers. */
static void decode_fixed_point(const unsigned char *__counted_by(len) b, size_t len, size_t off,
                               xPointFixed *p)
{
    p->x = (INT32)req_u32_at(b, len, off);
    p->y = (INT32)req_u32_at(b, len, off + 4);
}
static void decode_fixed_line(const unsigned char *__counted_by(len) b, size_t len, size_t off,
                              xLineFixed *l)
{
    decode_fixed_point(b, len, off, &l->p1);
    decode_fixed_point(b, len, off + sz_xPointFixed, &l->p2);
}
static void decode_trapezoid(const unsigned char *__counted_by(len) b, size_t len, size_t off,
                             xTrapezoid *t)
{
    t->top = (INT32)req_u32_at(b, len, off);
    t->bottom = (INT32)req_u32_at(b, len, off + 4);
    decode_fixed_line(b, len, off + 8, &t->left);
    decode_fixed_line(b, len, off + 8 + sz_xLineFixed, &t->right);
}
static void decode_triangle(const unsigned char *__counted_by(len) b, size_t len, size_t off,
                            xTriangle *t)
{
    decode_fixed_point(b, len, off, &t->p1);
    decode_fixed_point(b, len, off + sz_xPointFixed, &t->p2);
    decode_fixed_point(b, len, off + 2 * sz_xPointFixed, &t->p3);
}

/* Decodes packed trapezoid wire records and composites them. */
static void req_trapezoids(Display *d, const unsigned char *__counted_by(len) b, size_t len)
{
    REQ_DECL(xRenderTrapezoidsReq, b, len, r);
    if (!r) return;
    MwRenderPicture *__single _Nullable dst = pic(d, r->dst), *src = pic(d, r->src);
    if (!dst) return;
    size_t n = (len - sz_xRenderTrapezoidsReq) / sz_xTrapezoid;
    if (n == 0) return;
    if (len < sz_xRenderTrapezoidsReq) return;
    _Slice(const unsigned char, p, b, sz_xRenderTrapezoidsReq,
           len - sz_xRenderTrapezoidsReq);
    (void)p_n;
    size_t plen = n * sz_xTrapezoid;
    if (plen > p_n) return;
    xTrapezoid t0;
    decode_trapezoid(p, plen, 0, &t0);
    if (MW_TRACE_RENDER()) {
        fprintf(stderr, "MW: trapezoids dst=0x%lx src=0x%lx op=%d n=%zu "
                        "top=%.1f bot=%.1f l=%.1f..%.1f r=%.1f..%.1f\n",
                (unsigned long)r->dst, (unsigned long)r->src, r->op, n,
                t0.top/65536.0, t0.bottom/65536.0,
                frac(t0.left.p1.x), frac(t0.left.p2.x),
                frac(t0.right.p1.x), frac(t0.right.p2.x));
    }
    MwSurface *__single ds = ((MwSurface *__single)(pic_surface(d, dst)));
    if (!ds) return;
    /* The edges are lines through p1 and p2, evaluated at top and bottom
     * (cairo-xlib's tessellator shares edges across several trapezoids, so
     * p1.y/p2.y are generally not top/bottom). */
    double bx1 = 1e30, by1 = 1e30, bx2 = -1e30, by2 = -1e30;
    for (size_t i = 0; i < n; i++) {
        xTrapezoid t;
        decode_trapezoid(p, plen, i * sz_xTrapezoid, &t);
        double top = frac(t.top), bot = frac(t.bottom);
        double xs4[4] = { line_x(&t.left, top), line_x(&t.right, top),
                          line_x(&t.right, bot), line_x(&t.left, bot) };
        for (int k = 0; k < 4; k++) {
            if (xs4[k] < bx1) bx1 = xs4[k];
            if (xs4[k] > bx2) bx2 = xs4[k];
        }
        if (top < by1) by1 = top;
        if (bot > by2) by2 = bot;
    }
    cairo_t *_Nullable mc = NULL;
    int mbx = 0, mby = 0;
    cairo_surface_t *_Nullable mask = poly_mask_new(ds, bx1, by1, bx2, by2, &mbx, &mby, &mc);
    if (!mask || !mc) return;
    for (size_t i = 0; i < n; i++) {
        xTrapezoid t;
        decode_trapezoid(p, plen, i * sz_xTrapezoid, &t);
        double top = frac(t.top), bot = frac(t.bottom);
        if (bot <= top) continue;
        cairo_move_to(mc, line_x(&t.left, top),  top);
        cairo_line_to(mc, line_x(&t.right, top), top);
        cairo_line_to(mc, line_x(&t.right, bot), bot);
        cairo_line_to(mc, line_x(&t.left, bot),  bot);
        cairo_close_path(mc);
    }
    apply_poly_mask(d, dst, src, r->op, mask, mc, mbx, mby, r->xSrc, r->ySrc,
                    t0.left.p1.x >> 16, t0.left.p1.y >> 16);
    cairo_surface_destroy(mask);
 }

/* Decodes packed triangle wire records and composites them. */
static void req_triangles(Display *d, const unsigned char *__counted_by(len) b, size_t len)
{
    REQ_DECL(xRenderTrianglesReq, b, len, r);
    if (!r) return;
    MwRenderPicture *__single _Nullable dst = pic(d, r->dst), *src = pic(d, r->src);
    if (!dst) return;
    size_t n = (len - sz_xRenderTrianglesReq) / sz_xTriangle;
    if (n == 0) return;
    if (len < sz_xRenderTrianglesReq) return;
    _Slice(const unsigned char, p, b, sz_xRenderTrianglesReq,
           len - sz_xRenderTrianglesReq);
    (void)p_n;
    size_t plen = n * sz_xTriangle;
    if (plen > p_n) return;
    if (MW_TRACE_RENDER()) {
        static _Thread_local int shown;
        if (shown++ < 4)
            fprintf(stderr, "MW: triangles dst=0x%lx(%p) src=0x%lx(%p) op=%d n=%zu mask=%u\n",
                    (unsigned long)r->dst, (void*)dst, (unsigned long)r->src, (void*)src,
                    r->op, n, (unsigned)r->maskFormat);
    }
    MwSurface *__single ds = ((MwSurface *__single)(pic_surface(d, dst)));
    if (!ds) return;
    double bx1 = 1e30, by1 = 1e30, bx2 = -1e30, by2 = -1e30;
    for (size_t i = 0; i < n; i++) {
        xTriangle t;
        decode_triangle(p, plen, i * sz_xTriangle, &t);
        xPointFixed q[3] = { t.p1, t.p2, t.p3 };
        for (int k = 0; k < 3; k++) {
            double x = frac(q[k].x), y = frac(q[k].y);
            if (x < bx1) bx1 = x;
            if (x > bx2) bx2 = x;
            if (y < by1) by1 = y;
            if (y > by2) by2 = y;
        }
    }
    cairo_t *_Nullable mc = NULL;
    int mbx = 0, mby = 0;
    cairo_surface_t *_Nullable mask = poly_mask_new(ds, bx1, by1, bx2, by2, &mbx, &mby, &mc);
    if (!mask || !mc) return;
    for (size_t i = 0; i < n; i++) {
        xTriangle t;
        decode_triangle(p, plen, i * sz_xTriangle, &t);
        cairo_move_to(mc, frac(t.p1.x), frac(t.p1.y));
        cairo_line_to(mc, frac(t.p2.x), frac(t.p2.y));
        cairo_line_to(mc, frac(t.p3.x), frac(t.p3.y));
        cairo_close_path(mc);
    }
    xTriangle t0;
    decode_triangle(p, plen, 0, &t0);
    apply_poly_mask(d, dst, src, r->op, mask, mc, mbx, mby, r->xSrc, r->ySrc,
                    t0.p1.x >> 16, t0.p1.y >> 16);
    cairo_surface_destroy(mask);
 }

/* Computes a bounding box over raw point coordinates. */
static void points_bbox(const unsigned char *p, size_t n,
                        double *bx1, double *by1, double *bx2, double *by2)
{
    double x1 = 1e30, y1 = 1e30, x2 = -1e30, y2 = -1e30;
    size_t len = n * 8;
    for (size_t i = 0; i < n; i++) {
        INT32 qx = (INT32)req_u32_at(p, len, i * 8);
        INT32 qy = (INT32)req_u32_at(p, len, i * 8 + 4);
        double x = frac(qx), y = frac(qy);
        if (x < x1) x1 = x;
        if (x > x2) x2 = x;
        if (y < y1) y1 = y;
        if (y > y2) y2 = y;
    }
    *bx1 = x1; *by1 = y1; *bx2 = x2; *by2 = y2;
 }
/* Adds a raw triangle coordinate set to the Cairo path. */
static void add_tri_path(cairo_t *mc, xPointFixed p0, xPointFixed p1, xPointFixed p2)
{
    cairo_move_to(mc, frac(p0.x), frac(p0.y));
    cairo_line_to(mc, frac(p1.x), frac(p1.y));
    cairo_line_to(mc, frac(p2.x), frac(p2.y));
    cairo_close_path(mc);
 }

/* TriStrip and TriFan share the Triangles header but take a bare point list and
 * join consecutive points into triangles, as the Render extension (and GL)
 * define them: a fan keeps the first point in every triangle, a strip slides a
 * window along the list with the winding alternating. */
/* Decodes packed triangle-fan wire records and composites them. */
static void req_tri_fan(Display *d, const unsigned char *__counted_by(len) b, size_t len)
{
    REQ_DECL(xRenderTriStripReq, b, len, r);
    if (!r) return;
    MwRenderPicture *__single _Nullable dst = pic(d, r->dst), *src = pic(d, r->src);
    if (!dst) return;
    size_t n = (len - sz_xRenderTriStripReq) / 8;   /* xPointFixed */
    if (n < 3) return;
    if (len < sz_xRenderTriStripReq) return;
    _Slice(const unsigned char, p, b, sz_xRenderTriStripReq,
           len - sz_xRenderTriStripReq);
    (void)p_n;
    MwSurface *__single ds = ((MwSurface *__single)(pic_surface(d, dst)));
    if (!ds) return;
    size_t plen = n * 8;
    if (plen > p_n) return;
    xPointFixed a;
    decode_fixed_point(p, plen, 0, &a);
    double bx1, by1, bx2, by2;
    points_bbox(p, n, &bx1, &by1, &bx2, &by2);
    cairo_t *_Nullable mc = NULL;
    int mbx = 0, mby = 0;
    cairo_surface_t *_Nullable mask = poly_mask_new(ds, bx1, by1, bx2, by2, &mbx, &mby, &mc);
    if (!mask || !mc) return;
    for (size_t i = 1; i + 1 < n; i++) {
        xPointFixed q, c;
        decode_fixed_point(p, plen, i * 8, &q);
        decode_fixed_point(p, plen, (i + 1) * 8, &c);
        add_tri_path(mc, a, q, c);
    }
    apply_poly_mask(d, dst, src, r->op, mask, mc, mbx, mby, r->xSrc, r->ySrc,
                    a.x >> 16, a.y >> 16);
    cairo_surface_destroy(mask);
 }

/* Decodes packed triangle-strip wire records and composites them. */
static void req_tri_strip(Display *d, const unsigned char *__counted_by(len) b, size_t len)
{
    REQ_DECL(xRenderTriStripReq, b, len, r);
    if (!r) return;
    MwRenderPicture *__single _Nullable dst = pic(d, r->dst), *src = pic(d, r->src);
    if (!dst) return;
    size_t n = (len - sz_xRenderTriStripReq) / 8;
    if (n < 3) return;
    if (len < sz_xRenderTriStripReq) return;
    _Slice(const unsigned char, p, b, sz_xRenderTriStripReq,
           len - sz_xRenderTriStripReq);
    (void)p_n;
    MwSurface *__single ds = ((MwSurface *__single)(pic_surface(d, dst)));
    if (!ds) return;
    size_t plen = n * 8;
    if (plen > p_n) return;
    double bx1, by1, bx2, by2;
    points_bbox(p, n, &bx1, &by1, &bx2, &by2);
    cairo_t *_Nullable mc = NULL;
    int mbx = 0, mby = 0;
    cairo_surface_t *_Nullable mask = poly_mask_new(ds, bx1, by1, bx2, by2, &mbx, &mby, &mc);
    if (!mask || !mc) return;
    for (size_t i = 0; i + 2 < n; i++) {
        xPointFixed p0, p1, p2;
        decode_fixed_point(p, plen, i * 8, &p0);
        decode_fixed_point(p, plen, (i + 1) * 8, &p1);
        decode_fixed_point(p, plen, (i + 2) * 8, &p2);
        add_tri_path(mc, p0, p1, p2);
    }
    xPointFixed f0;
    decode_fixed_point(p, plen, 0, &f0);
    apply_poly_mask(d, dst, src, r->op, mask, mc, mbx, mby, r->xSrc, r->ySrc,
                    f0.x >> 16, f0.y >> 16);
    cairo_surface_destroy(mask);
 }

/* --------------------------------------------------------------- replies */

/* Builds the packed QueryPictFormats reply payload from raw reply/format
 * arrays. */
static void build_pict_formats(Display *d,
                               xRenderQueryPictFormatsReply *rep,
                               unsigned char **data, size_t *len)
{
    memset(rep, 0, sizeof *rep);
    rep->type = 1; /* X_Reply */
    /* Xorg/Wayland's Render format list, in server order.  The six formats
     * used by the shim's drawing paths keep their internal FMT_* ids; the
     * remaining direct layouts use ids 7..27 so FindFormat/query callers see
     * the same depth/component table as the real server. */
    static const struct {
        int id, depth;
        unsigned rs, rm, gs, gm, bs, bm, as, am;
    } formats[] = {
        { FMT_A1,      1,  0,   0,  0,   0,  0,   0,  0,   1 },
        { FMT_A8,      8,  0,   0,  0,   0,  0,   0,  0, 255 },
        { FMT_ARGB32, 32, 16, 255,  8, 255,  0, 255, 24, 255 },
        { FMT_XRGB32, 32, 16, 255,  8, 255,  0, 255,  0,   0 },
        { 7,          32,  8, 255, 16, 255, 24, 255,  0, 255 },
        { FMT_XBGR32, 32,  8, 255, 16, 255, 24, 255,  0,   0 },
        { FMT_RGB24,  24, 16, 255,  8, 255,  0, 255,  0,   0 },
        { 8,          24,  0, 255,  8, 255, 16, 255,  0,   0 },
        { 9,          15,  8,  15,  4,  15,  0,  15,  0,   0 },
        { 10,         15,  0,  15,  4,  15,  8,  15,  0,   0 },
        { 11,         15, 10,  31,  5,  31,  0,  31,  0,   0 },
        { 12,         15,  0,  31,  5,  31, 10,  31,  0,   0 },
        { 13,         16,  8,  15,  4,  15,  0,  15,  0,   0 },
        { 14,         16,  0,  15,  4,  15,  8,  15,  0,   0 },
        { 15,         16, 10,  31,  5,  31,  0,  31,  0,   0 },
        { 16,         16,  0,  31,  5,  31, 10,  31,  0,   0 },
        { 17,         16, 10,  31,  5,  31,  0,  31, 15,   1 },
        { 18,         16,  0,  31,  5,  31, 10,  31, 15,   1 },
        { 19,         16, 11,  31,  5,  63,  0,  31,  0,   0 },
        { 20,         16,  0,  31,  5,  31, 11,  31,  0,   0 },
        { 21,         16,  8,  15,  4,  15,  0,  15, 12,  15 },
        { 22,         16,  0,  15,  4,  15,  8,  15, 12,  15 },
        { 23,         32,  0, 255,  8, 255, 16, 255,  0,   0 },
        { 24,         32, 20, 1023, 10, 1023, 0, 1023, 30, 3 },
        { 25,         32, 20, 1023, 10, 1023, 0, 1023,  0, 0 },
        { 26,         32,  0, 1023, 10, 1023, 20, 1023, 30, 3 },
        { 27,         32,  0, 1023, 10, 1023, 20, 1023,  0, 0 },
    };
    size_t nformats = sizeof formats / sizeof formats[0];
    size_t payload = nformats * sz_xPictFormInfo
                   + sz_xPictScreen + 2 * (sz_xPictDepth + sz_xPictVisual)
                   + 4 /* subpixel */;
    unsigned char *__bidi_indexable buf = calloc(1, payload);
    if (!buf) return;
    size_t off = 0;

    xPictFormInfo fi;
    for (size_t i = 0; i < nformats; i++) {
        memset(&fi, 0, sizeof fi);
        fi.id = (CARD32)formats[i].id;
        fi.type = PictTypeDirect;
        fi.depth = (CARD8)formats[i].depth;
        fi.direct.red = (CARD16)formats[i].rs;
        fi.direct.redMask = (CARD16)formats[i].rm;
        fi.direct.green = (CARD16)formats[i].gs;
        fi.direct.greenMask = (CARD16)formats[i].gm;
        fi.direct.blue = (CARD16)formats[i].bs;
        fi.direct.blueMask = (CARD16)formats[i].bm;
        fi.direct.alpha = (CARD16)formats[i].as;
        fi.direct.alphaMask = (CARD16)formats[i].am;
        memcpy(&buf[off], &fi, sizeof fi);
        off += sz_xPictFormInfo;
    }

    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));

    xPictScreen sc; memset(&sc, 0, sizeof sc);
    sc.nDepth = 2; sc.fallback = FMT_RGB24;
    memcpy(&buf[off], &sc, sizeof sc);
    off += sz_xPictScreen;

    /* Depth 24 (the root visual) and depth 32 ARGB (the RGBA visual GDK offers
     * for composited/transparent windows). */
    xPictDepth pd; xPictVisual pv;
    memset(&pd, 0, sizeof pd);
    pd.depth = 24; pd.nPictVisuals = 1;
    memcpy(&buf[off], &pd, sizeof pd);
    off += sz_xPictDepth;
    memset(&pv, 0, sizeof pv);
    pv.visual = dp->visual.visualid; pv.format = FMT_RGB24;
    memcpy(&buf[off], &pv, sizeof pv);
    off += sz_xPictVisual;

    memset(&pd, 0, sizeof pd);
    pd.depth = 32; pd.nPictVisuals = 1;
    memcpy(&buf[off], &pd, sizeof pd);
    off += sz_xPictDepth;
    memset(&pv, 0, sizeof pv);
    pv.visual = dp->visual32.visualid; pv.format = FMT_ARGB32;
    memcpy(&buf[off], &pv, sizeof pv);
    off += sz_xPictVisual;

    CARD32 sub = SubPixelUnknown;
    memcpy(&buf[off], &sub, 4);
    off += 4;

    memset(rep, 0, sizeof *rep);
    rep->type = 1;   /* X_Reply */
    rep->length = (CARD32)(payload / 4);
    rep->numFormats = (CARD32)nformats;
    rep->numScreens = 1;
    rep->numDepths = 2;
    rep->numVisuals = 2;
    rep->numSubpixel = 1;
    *data = buf;
    *len = payload;
 }
/* ------------------------------------------------------------ dispatch */

/* Dispatches packed Render request bytes; reads/queues raw pending-request
 * arrays and legacy wire headers. */
static void handle_request(Display *d, const unsigned char *__counted_by(len) b, size_t len,
                           unsigned long req_seq)
{
    if (len < 4) return;
    int minor = (int)req_byte_at(b, len, 1);
    if (MW_TRACE_RENDER() && minor == X_RenderCompositeGlyphs8) {
        fprintf(stderr, "MW: compositeglyphs8 bytes:");
        for (size_t i = 0; i < len && i < 48; i++)
            fprintf(stderr, " %02x", req_byte_at(b, len, i));
        fprintf(stderr, "\n");
    }
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    if (dp->render_reply_data) {
        free(dp->render_reply_data);
        dp->render_reply_data = NULL;
        dp->render_reply_len = dp->render_reply_off = 0;
    }

    switch (minor) {
    case X_RenderQueryVersion:
    case X_RenderQueryPictFormats:
    case X_RenderQueryFilters:
        /* Queue, don't overwrite: several queries can be drained before their
         * replies are read, and _XReply must answer them in request order. */
        if (dp->render_npending < (int)(sizeof dp->render_pending / sizeof dp->render_pending[0])) {
            dp->render_pending[dp->render_npending] = minor;
            dp->render_pending_seq[dp->render_npending] = req_seq;
            dp->render_npending++;
        }
        if (MW_TRACE_RENDER())
            fprintf(stderr, "MW: query queued minor=%d seq=%lu (npending=%d)\n",
                    minor, req_seq, dp->render_npending);
        break;
    case X_RenderQueryPictIndexValues: {
        /* All Xwayland formats are Direct; QueryPictIndexValues on a Direct
         * format is a BadMatch error in the real server. */
        unsigned fid = len >= 8 ? req_u32_at(b, len, 4) : 0;
        mw_deliver_error(d, BadMatch, mw_render_opcode(),
                         X_RenderQueryPictIndexValues, (XID)fid, 0);
        break;
    }
    case X_RenderCreatePicture:       req_create_picture(d, b, len); break;
    case X_RenderChangePicture:       req_change_picture(d, b, len); break;
    case X_RenderSetPictureClipRectangles: req_clip_rectangles(d, b, len); break;
    case X_RenderFreePicture:         req_free_picture(d, b, len); break;
    case X_RenderComposite:           req_composite(d, b, len); break;
    case X_RenderFillRectangles:      req_fill_rectangles(d, b, len); break;
    case X_RenderCreateSolidFill:     req_create_solid(d, b, len); break;
    case X_RenderCreateLinearGradient:req_create_linear(d, b, len); break;
    case X_RenderCreateRadialGradient:req_create_radial(d, b, len); break;
    case X_RenderCreateConicalGradient:req_create_conical(d, b, len); break;
    case X_RenderSetPictureTransform: req_set_transform(d, b, len); break;
    case X_RenderSetPictureFilter:    req_set_filter(d, b, len); break;
    case X_RenderCreateGlyphSet:      req_create_glyphset(d, b, len); break;
    case X_RenderReferenceGlyphSet:   req_reference_glyphset(d, b, len); break;
    case X_RenderFreeGlyphSet:        req_free_glyphset(d, b, len); break;
    case X_RenderFreeGlyphs:          req_free_glyphs(d, b, len); break;
    case X_RenderAddGlyphs:           req_add_glyphs(d, b, len); break;
    case X_RenderCompositeGlyphs8:    req_composite_glyphs(d, b, len, 1); break;
    case X_RenderCompositeGlyphs16:   req_composite_glyphs(d, b, len, 2); break;
    case X_RenderCompositeGlyphs32:   req_composite_glyphs(d, b, len, 4); break;
    case X_RenderTrapezoids:          req_trapezoids(d, b, len); break;
    case X_RenderTriangles:           req_triangles(d, b, len); break;
    case X_RenderTriStrip:            req_tri_strip(d, b, len); break;
    case X_RenderTriFan:              req_tri_fan(d, b, len); break;
    default:
        if (MW_TRACE_RENDER())
            fprintf(stderr, "MW: Render minor %d ignored (%zu bytes)\n", minor, len);
        break;
    }
    (void)req_query_version;
    (void)req_query_pict_formats;
 }

void mw_render_request(Display *d, const unsigned char *req, size_t len,
                       unsigned long seq)
{
    handle_request(d, req, len, seq);
 }

/* Walks the raw Xlib output buffer request stream and dispatches requests. */
void mw_render_drain(Display *d)
{
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    if (!dp->buffer) return;
    if (dp->render_draining) return;
    dp->render_draining = 1;
    if (!dp->bufptr) { dp->bufptr = dp->buffer; dp->render_draining = 0; return; }
    uintptr_t bufa = (uintptr_t)dp->buffer;
    uintptr_t ptra = (uintptr_t)dp->bufptr;
    if (ptra <= bufa) { dp->bufptr = dp->buffer; dp->render_draining = 0; return; }
    size_t used = (size_t)(ptra - bufa);
    uintptr_t maxa = (uintptr_t)dp->bufmax;
    if (maxa < bufa || used > maxa - bufa) {
        dp->bufptr = dp->buffer;
        dp->render_draining = 0;
        return;
    }
    size_t cap = (size_t)(maxa - bufa);
    const unsigned char *__bidi_indexable buf =
        mw_xlib_text_bytes(dp->buffer, cap);
    long n = 0;
    unsigned long req_seq = dp->buf_first_req;
    if (MW_TRACE_RENDER()) {
        fprintf(stderr, "MW: drain used=%ld first:", (long)used);
        for (size_t i = 0; i < 64 && i < used; i++)
            fprintf(stderr, " %02x", (unsigned)buf[i]);
        fprintf(stderr, "\n");
    }
    size_t off = 0;
    while (off + 4 <= used) {
        unsigned len = (unsigned)(buf[off + 2] | (buf[off + 3] << 8)) * 4;
        if (len < 4 || len > used - off) {
            if (MW_TRACE_RENDER())
                fprintf(stderr, "MW: drain break @%ld len=%u\n",
                        (long)off, len);
            break;
        }
        if (MW_TRACE_RENDER())
            fprintf(stderr, "MW: drain req major=%d minor=%d len=%u\n",
                    buf[off], buf[off + 1], len);
        _Slice(const unsigned char, req_slice, buf, off, len);
        (void)req_slice_n;
        if (mw_ext_dispatch_request(d, req_slice, len, req_seq))
            n++;
        req_seq++;
        off += len;
    }
    if (MW_TRACE_RENDER() && n)
        fprintf(stderr, "MW: render drained %ld requests\n", n);
    dp->bufptr = dp->buffer;
    dp->render_draining = 0;
}

void mw_render_finish(Display *d) {  mw_render_drain(d);  }

/* XCloseDisplay: run what is still buffered (the client's own frees among
 * it), then free the pictures and glyph sets left over. */
/* Releases remaining Render objects from the display object table. */
void mw_render_fini(Display *d)
{
    mw_render_drain(d);
    size_t cap = mw_table_cap(d);
    XID *__bidi_indexable ids = calloc(cap ? cap : 1, sizeof *ids);
    int *__bidi_indexable kinds = calloc(cap ? cap : 1, sizeof *kinds);
    if (!ids || !kinds) { free(ids); free(kinds); return; }
    size_t n = 0;
    for (size_t i = 0; i < cap; i++) {
        MwObjKind kind = MW_OBJ_FREE;
        XID id = 0;
        if (mw_table_entry(d, i, &kind, &id) &&
            (kind == MW_OBJ_PICTURE || kind == MW_OBJ_GLYPHSET)) {
            ids[n] = id;
            kinds[n++] = (int)kind;
        }
    }
    for (size_t i = 0; i < n; i++) {
        if (kinds[i] == MW_OBJ_PICTURE) free_picture(d, pic(d, ids[i]));
        else release_glyphset(d, ids[i]);
    }
    free(ids);
    free(kinds);
 }

/* Fill one Render query reply.  Shared by the awaited reply and by the replies
 * delivered to async handlers. */
/* Fills the raw 32-byte Render reply record. */
static void mw_render_build(Display *d, int minor, void *__sized_by(32) rep)
{
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    unsigned char out[32] = {0};
    out[0] = 1;   /* X_Reply */
    switch (minor) {
    case X_RenderQueryVersion: {
        xRenderQueryVersionReply v = {0};
        v.type = 1;   /* X_Reply */
        v.majorVersion = MW_RENDER_MAJOR;
        v.minorVersion = MW_RENDER_MINOR;
        memcpy(out, &v, sizeof v);
        break;
    }
    case X_RenderQueryPictFormats: {
        xRenderQueryPictFormatsReply v;
        free(dp->render_reply_data);
        dp->render_reply_data = NULL;
        dp->render_reply_len = 0;
        build_pict_formats(d, &v, &dp->render_reply_data, &dp->render_reply_len);
        memcpy(out, &v, sizeof v);
        dp->render_reply_off = 0;
        break;
    }
    case X_RenderQueryFilters: {
        /* Xwayland's filter list and aliases (Render protocol STRING8 list
         * follows the CARD16 alias array). */
        static const unsigned short aliases[6] = {
            0xffff, 0xffff, 0xffff, 0, 1, 1
        };
        static const char filters[6][12] = {
            "nearest", "bilinear", "convolution", "fast", "good", "best"
        };
        size_t payload = 6 * 2;
        for (int i = 0; i < 6; i++) {
            size_t n = 0;
            while (filters[i][n]) n++;
            payload += 1 + n;
        }
        payload = (payload + 3) & ~(size_t)3;
        unsigned char *__bidi_indexable buf = calloc(1, payload);
        if (buf) {
            size_t off = 0;
            for (int i = 0; i < 6; i++) {
                unsigned short a = aliases[i];
                buf[off++] = (unsigned char)(a & 0xff);
                buf[off++] = (unsigned char)(a >> 8);
            }
            for (int i = 0; i < 6; i++) {
                size_t n = 0;
                while (filters[i][n]) n++;
                buf[off++] = (unsigned char)n;
                for (size_t j = 0; j < n; j++)
                    buf[off++] = (unsigned char)filters[i][j];
            }
            free(dp->render_reply_data);
            dp->render_reply_data = buf;
            dp->render_reply_len = payload;
            dp->render_reply_off = 0;
            xRenderQueryFiltersReply v = {0};
            v.type = 1;
            v.length = (CARD32)(payload / 4);
            v.numAliases = 6;
            v.numFilters = 6;
            memcpy(out, &v, sizeof v);
        }
        break;
    }
    case X_RenderQueryPictIndexValues:
        /* No index values; the zeroed reply (out[4..7] is numIndexValues). */
        break;
    default:
        break;
    }
    memcpy(rep, out, sizeof out);
}

/* The reply _XReply is waiting for: the last queued query. */
/* Pops the raw pending-query queue and builds the reply record. */
int mw_render_reply(Display *d, void *__sized_by(32) rep)
{
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    if (dp->render_npending <= 0) return 0;
    int minor = dp->render_pending[0];
    unsigned long seq = dp->render_pending_seq[0];
    dp->render_npending--;
    for (int i = 0; i < dp->render_npending; i++) {
        dp->render_pending[i] = dp->render_pending[i + 1];
        dp->render_pending_seq[i] = dp->render_pending_seq[i + 1];
    }
    dp->last_request_read = seq;
    mw_render_build(d, minor, rep);
    if (MW_TRACE_RENDER())
        fprintf(stderr, "MW: render_reply minor=%d seq=%lu (pending now %d)\n",
                minor, seq, dp->render_npending);
    return 1;
 }

/* Xlib's async-handler list (struct _XInternalAsync in Xlibint.h).  Replies for
 * Render queries the caller is not waiting for are delivered here, matched by
 * request sequence.  libXrender sends QueryVersion and QueryPictFormats back to
 * back and reads only the latter's reply, so the version reaches Xft only
 * through this path -- without it XRenderQueryVersion returns stale info and
 * Xft's feature detection (CreateSolidFill) is wrong, which drops it onto a
 * fallback source picture that does not draw. */

/* Pops pending queries and invokes legacy async handlers. */
void mw_render_dispatch_async(Display *d)
{
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    while (dp->render_npending > 1) {
        int minor = dp->render_pending[0];
        unsigned long seq = dp->render_pending_seq[0];
        dp->render_npending--;
        for (int i = 0; i < dp->render_npending; i++) {
            dp->render_pending[i] = dp->render_pending[i + 1];
            dp->render_pending_seq[i] = dp->render_pending_seq[i + 1];
        }
        unsigned char rep[32];
        mw_render_build(d, minor, rep);
        /* Xlib sets last_request_read to the sequence of the reply it is
         * handing over; the handler matches on it. */
        dp->last_request_read = seq;
        if (MW_TRACE_RENDER())
            fprintf(stderr, "MW: dispatch minor=%d (request=%lu last_read=%lu)\n",
                    minor, dp->request, dp->last_request_read);
        for (MwAsyncHandler *__single h = dp->async_handlers, *next; h; h = next) {
            next = h->next;
            Bool took = h->handler(d, rep, NULL, 0, h->data);
            if (MW_TRACE_RENDER())
                fprintf(stderr, "MW:   handler=%p took=%d\n", (void *)h->handler,
                        (int)took);
            if (took) break;
        }
    }
}

/* Serves raw variable-length reply payload bytes into the caller buffer. */
int mw_render_read(Display *d, char *__sized_by_or_null(size) data, size_t size)
{
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    if (!dp->render_reply_data || dp->render_reply_off >= dp->render_reply_len)
        return -1;
    size_t avail = dp->render_reply_len - dp->render_reply_off;
    size_t n = size < avail ? size : avail;
    if (n && !data) return -1;
    const unsigned char *__bidi_indexable src =
        mw_xlib_text_bytes(dp->render_reply_data, dp->render_reply_len);
    for (size_t i = 0; i < n; i++)
        data[i] = (char)src[dp->render_reply_off + i];
    dp->render_reply_off += n;
    if (dp->render_reply_off >= dp->render_reply_len) {
        free(dp->render_reply_data);
        dp->render_reply_data = NULL;
        dp->render_reply_len = dp->render_reply_off = 0;
    }
    return (int)n;
}
