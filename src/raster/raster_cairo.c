/* raster_cairo.c — cairo backend for the mw_raster_* interface.
 *
 * This is the only translation unit that includes cairo.  Anything Skia (or
 * another backend) would need to reimplement is confined to this file.
 */
#include "mw_safe.h"
#include <stdatomic.h>
#include "raster.h"
#include "trace.h"
#include "mw_font6x13.h"

#include <fontconfig/fontconfig.h>
#include <cairo.h>
#include <cairo-ft.h>
#include <ft2build.h>
#include FT_FREETYPE_H

#include <math.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdlib.h>
#include <time.h>
#include <string.h>
#include <stdio.h>
#include <ctype.h>

/* ------------------------------------------------------------- surfaces */

struct MwSurface {
    cairo_surface_t *_Unchecked _Nullable cs;
    bool             owns_pixels;
    uint32_t        *__counted_by_or_null(words) _Nullable px;
    size_t           words;
    unsigned char   *__sized_by_or_null(bytes) _Nullable raw;
    size_t           bytes;
    int              w, h;    /* LOGICAL size (device-independent units) */
    int              stride;  /* PHYSICAL row pitch in bytes */
    int              scale;   /* device scale, >= 1 */
};

static void surface_pixels_clear(MwSurface *s)
{
    _Set(s->px, s->words, NULL, 0);
    _Set(s->raw, s->bytes, NULL, 0);
}

static bool surface_pixels_alloc(MwSurface *s, size_t words)
{
    if (words == 0 || words > SIZE_MAX / 4) return false;
    size_t bytes = words * 4;
    uint32_t *p = aligned_alloc(4, bytes);
    if (!p) return false;
    _Set(s->px, s->words, p, words);
    _Set(s->raw, s->bytes, (unsigned char *)p, bytes);
    memset(s->raw, 0, s->bytes);
    s->owns_pixels = true;
    return true;
}

static bool surface_pixels_external(
    MwSurface *s, uint32_t *__counted_by_or_null(words) _Nullable px, size_t words)
{
    if (!px || words == 0 || words > SIZE_MAX / 4) return false;
    _Set(s->px, s->words, px, words);
    _Set(s->raw, s->bytes, (unsigned char *)px, words * 4);
    s->owns_pixels = false;
    return true;
}

static void surface_pixels_free(MwSurface *s)
{
    if (!s) return;
    if (s->owns_pixels && s->px) free(s->px);
    surface_pixels_clear(s);
    s->owns_pixels = false;
}

/* Typed temporary A8 mask owning its backing store, so mask reads never go
 * through a forged Cairo getter pointer. */
typedef struct MwMask {
    cairo_surface_t *_Unchecked _Nullable cs;
    unsigned char   *__sized_by_or_null(bytes) _Nullable raw;
    size_t           bytes;
    int              w, h, stride;
} MwMask;

static MwMask *_Nullable mask_new(int w, int h)
{
    if (w <= 0 || h <= 0) return NULL;
    int stride = cairo_format_stride_for_width(CAIRO_FORMAT_A8, w);
    if (stride <= 0 || (size_t)stride > SIZE_MAX / (size_t)h) return NULL;
    size_t bytes = (size_t)stride * (size_t)h;
    size_t alloc_bytes = (bytes + 3u) & ~(size_t)3u;
    unsigned char *p = aligned_alloc(4, alloc_bytes ? alloc_bytes : 4);
    if (!p) return NULL;
    MwMask *m = calloc(1, sizeof *m);
    if (!m) { free(p); return NULL; }
    _Set(m->raw, m->bytes, p, bytes);
    memset(m->raw, 0, m->bytes);
    m->w = w; m->h = h; m->stride = stride;
    _Slice(unsigned char, dv, m->raw, 0, m->bytes);
    (void)dv_n;
    m->cs = cairo_image_surface_create_for_data(dv, CAIRO_FORMAT_A8, w, h, stride);
    if (!m->cs || cairo_surface_status(m->cs) != CAIRO_STATUS_SUCCESS) {
        if (m->cs) cairo_surface_destroy(m->cs);
        free(m->raw);
        free(m);
        return NULL;
    }
    return m;
}

static void mask_destroy(MwMask *m)
{
    if (!m) return;
    if (m->cs) cairo_surface_destroy(m->cs);
    free(m->raw);
    free(m);
}

/* Legacy cairo glyph-array and FreeType metric calls have unsized C ABI
 * pointers; keep those calls at documented audited boundaries. */
static void cairo_draw_glyphs(cairo_t *_Nullable cr, const cairo_glyph_t *g, int n, bool outline)
{
    if (!cr) return;
    if (outline) cairo_glyph_path(cr, g, n);
    else cairo_show_glyphs(cr, g, n);
}
static size_t utf8_input_len(const char *__sized_by(len) s _Noescape, int len)
{
    return len < 0 ? strlen(s) : (size_t)len;
}
static FT_UInt ft_char_index(FT_Face face, FT_ULong ch)
{
    return FT_Get_Char_Index(face, ch);
}
static int ft_load_glyph(FT_Face face, FT_UInt gi, int flags)
{
    return FT_Load_Glyph(face, gi, flags);
}
static uint32_t *__bidi_indexable _Nullable surface_px(MwSurface *s)
{
    if (!s || !s->px || s->stride <= 0 || (s->stride % 4) != 0 ||
        s->h <= 0 || s->scale <= 0)
        return NULL;
    size_t row_px = (size_t)s->stride / 4;
    size_t rows = (size_t)s->h * (size_t)s->scale;
    if (rows > SIZE_MAX / row_px) return NULL;
    size_t need = row_px * rows;
    if (need > s->words) return NULL;
    return s->px;
}
static const uint32_t *__bidi_indexable _Nullable surface_px_const(const MwSurface *s)
{
    if (!s || !s->px || s->stride <= 0 || (s->stride % 4) != 0 ||
        s->h <= 0 || s->scale <= 0)
        return NULL;
    size_t row_px = (size_t)s->stride / 4;
    size_t rows = (size_t)s->h * (size_t)s->scale;
    if (rows > SIZE_MAX / row_px) return NULL;
    size_t need = row_px * rows;
    if (need > s->words) return NULL;
    return s->px;
}

uint32_t *__bidi_indexable _Nullable mw_surface_px_mut(MwSurface *s)
{
    return surface_px(s);
}
const uint32_t *__bidi_indexable _Nullable mw_surface_px_view(const MwSurface *s)
{
    return surface_px_const(s);
}

static cairo_surface_t *_Nullable surface_cs(MwSurface *s)
{
    return s ? (cairo_surface_t *)s->cs : NULL;
}

/* Shared constructor.  `data` is non-null only for an external backing store;
 * owned surfaces allocate aligned typed storage themselves and give it to
 * Cairo through create_for_data so both the pixel and byte views stay
 * checked. */
static MwSurface *_Nullable surface_new(
    uint32_t *__counted_by_or_null(words) _Nullable data, size_t words,
    int w, int h, int stride, int scale, bool owned)
{
    if (w < 1) w = 1;
    if (h < 1) h = 1;
    if (scale < 1) scale = 1;
    /* cairo's image surfaces top out at 32767 pixels a side; beyond that it
     * returns an error surface with no pixel data, which every caller would
     * then dereference. */
    if (scale > 16 || w > 32767 / scale || h > 32767 / scale) return NULL;
    MwSurface *__single s = ((MwSurface *__single)(calloc(1, sizeof *s)));
    if (!s) return NULL;
    s->w = w;
    s->h = h;
    s->scale = scale;
    int pw = w * scale, ph = h * scale;
    if (owned) {
        if (pw <= 0 || ph <= 0 ||
            (size_t)pw > SIZE_MAX / (size_t)ph) { free(s); return NULL; }
        size_t wordsn = (size_t)pw * (size_t)ph;
        if (!surface_pixels_alloc(s, wordsn)) { free(s); return NULL; }
        stride = pw * 4;
    } else {
        if (ph <= 0 || stride <= 0 || (stride % 4) != 0 ||
            (size_t)stride > SIZE_MAX / (size_t)ph) { free(s); return NULL; }
        size_t need_bytes = (size_t)stride * (size_t)ph;
        size_t need_words = need_bytes / 4;
        if (words < need_words || !surface_pixels_external(s, data, words)) {
            free(s);
            return NULL;
        }
    }
    if (!s->raw) { surface_pixels_free(s); free(s); return NULL; }
    _Slice(unsigned char, dv, s->raw, 0, (size_t)stride * (size_t)ph);
    (void)dv_n;
    s->cs = cairo_image_surface_create_for_data(dv, CAIRO_FORMAT_ARGB32,
                                                pw, ph, stride);
    if (!s->cs || cairo_surface_status(s->cs) != CAIRO_STATUS_SUCCESS) {
        if (s->cs) cairo_surface_destroy(s->cs);
        surface_pixels_free(s);
        free(s);
        return NULL;
    }
    if (scale > 1) cairo_surface_set_device_scale(s->cs, scale, scale);
    s->stride = cairo_image_surface_get_stride(s->cs);
    return s;
}
MwSurface *_Nullable mw_surface_create(int w, int h)
{
    return surface_new(NULL, 0, w, h, 0, 1, true);
 }

MwSurface *_Nullable mw_surface_create_scaled(int w, int h, int scale)
{
    return surface_new(NULL, 0, w, h, 0, scale, true);
 }

MwSurface *_Nullable mw_surface_create_for_data_scaled(
    uint32_t *__counted_by_or_null(words) _Nullable data, size_t words,
    int w, int h, int stride, int scale)
{
    return surface_new(data, words, w, h, stride, scale, false);
 }

void mw_surface_destroy(MwSurface *s)
{
    if (!s) return;
    if (s->cs) cairo_surface_destroy(s->cs);
    surface_pixels_free(s);
    free(s);
 }

int  mw_surface_width(const MwSurface *s)  {  return s ? s->w : 0;  }
int  mw_surface_height(const MwSurface *s) {  return s ? s->h : 0;  }
int  mw_surface_stride(const MwSurface *s) {  return s ? s->stride : 0;  }
int  mw_surface_scale(const MwSurface *s)  {  return s ? s->scale : 1;  }

/* Fills the raw pixel backing store through direct row/word indexing. */
void mw_surface_clear(MwSurface *s, uint32_t argb)
{
    if (!s || !s->px) return;
    cairo_surface_flush(s->cs);
    int pw = s->w * s->scale;
    int ph = s->h * s->scale;
    int stride_px = s->stride / 4;
    uint32_t a = (argb >> 24) & 0xffu;
    uint32_t px;
    if (a == 0) {
        px = 0;
    } else if (a == 0xffu) {
        px = argb;
    } else {
        uint32_t r = (((argb >> 16) & 0xffu) * a + 127u) / 255u;
        uint32_t g = (((argb >>  8) & 0xffu) * a + 127u) / 255u;
        uint32_t b = (( argb        & 0xffu) * a + 127u) / 255u;
        px = (a << 24) | (r << 16) | (g << 8) | b;
    }
    uint32_t *__bidi_indexable _Nullable dst = surface_px(s);
    if (!dst) return;
    for (int y = 0; y < ph; y++)
        for (int x = 0; x < pw; x++)
            dst[(size_t)y * (size_t)stride_px + (size_t)x] = px;
    cairo_surface_mark_dirty(s->cs);
 }

void mw_surface_write_png(MwSurface *s, const char *path)
{
    if (s) cairo_surface_write_to_png(s->cs, path);
 }

void mw_surface_mark_dirty(MwSurface *s)
{
    if (s) cairo_surface_mark_dirty(s->cs);
 }

void mw_surface_flush(MwSurface *s)
{
    if (s && s->cs) cairo_surface_flush(s->cs);
 }

struct _cairo_surface *_Nullable mw_surface_cairo(MwSurface *s)
{
    return s ? s->cs : NULL;
 }

/* ------------------------------------------------------------- canvas */

struct MwCanvas {
    cairo_t   *_Unchecked _Nullable cr;
    MwSurface *__single _Nullable surface;
    int        clip_x_origin, clip_y_origin;
    int        gx;
    int        lw;              /* line width */
    double     snap;            /* 0 or 0.5 pixel-grid nudge for strokes */
    bool       thin;            /* line width 0: X's "thin" lines */
    bool       not_last;        /* CapNotLast: a thin line omits its last point */
    uint32_t   plane_mask;      /* X plane mask (RGB bits) */
    uint32_t   fg_argb;         /* current foreground ARGB */
    uint32_t   bg_argb;         /* current background ARGB (LineDoubleDash) */
    bool       has_clip;        /* non-trivial clip installed */
    bool       double_dash;     /* LineDoubleDash: paint odd dashes in bg */
    double    *__bidi_indexable _Nullable bg_dashes;
    int        bg_ndash;
    double     bg_dash_off;
};

/* ----------------------------------------------------- bitwise raster ops
 *
 * cairo only composites, but X GCs combine source and destination bits
 * (GXxor rubber banding, GXinvert highlights) under a plane mask.  GXcopy
 * with every plane enabled goes through cairo; everything else is applied
 * exactly, pixel by pixel: the shape's coverage is rendered into an A8 mask
 * with the same clip and line attributes, then the operation is applied to
 * the covered pixels.  The pixel's alpha byte is left as it was. */
static uint32_t rop_px(int gx, uint32_t s, uint32_t d)
{
    switch (gx) {
    case GXclear:        return 0;
    case GXand:          return s & d;
    case GXandReverse:   return s & ~d;
    case GXcopy:         return s;
    case GXandInverted:  return ~s & d;
    case GXnoop:         return d;
    case GXxor:          return s ^ d;
    case GXor:           return s | d;
    case GXnor:          return ~(s | d);
    case GXequiv:        return ~(s ^ d);
    case GXinvert:       return ~d;
    case GXorReverse:    return s | ~d;
    case GXcopyInverted: return ~s;
    case GXorInverted:   return ~s | d;
    case GXnand:         return ~(s & d);
    case GXset:          return 0xffffffffu;
    default:             return s;
    }
 }

_Atomic size_t mw_rop_mask_peak;

static bool canvas_uses_rop(const MwCanvas *c)
{
    return c->gx != GXcopy || (c->plane_mask & 0xffffff) != 0xffffff;
 }

static inline uint32_t rop_apply_px(const MwCanvas *c, uint32_t s, uint32_t d)
{
    uint32_t m = c->plane_mask & 0xffffff;
    uint32_t r = rop_px(c->gx, s, d);
    return (d & ~m) | (r & m);
 }

/* Physical-pixel bounds of the canvas clip intersected with [x1,x2)x[y1,y2)
 * (user space).  False when empty. */
static bool clip_bounds(MwCanvas *c, double x1, double y1, double x2, double y2,
                        int *px0, int *py0, int *px1, int *py1)
{
    double cx1, cy1, cx2, cy2;
    MwSurface *__single surf = ((MwSurface *__single)(c->surface));
    if (!surf) return false;
    cairo_clip_extents(c->cr, &cx1, &cy1, &cx2, &cy2);
    int sc = surf->scale;
    double l = fmax(x1, cx1), t = fmax(y1, cy1);
    double r = fmin(x2, cx2), b = fmin(y2, cy2);
    int ix0 = (int)floor(l * sc), iy0 = (int)floor(t * sc);
    int ix1 = (int)ceil(r * sc),  iy1 = (int)ceil(b * sc);
    if (ix0 < 0) ix0 = 0;
    if (iy0 < 0) iy0 = 0;
    if (ix1 > surf->w * sc) ix1 = surf->w * sc;
    if (iy1 > surf->h * sc) iy1 = surf->h * sc;
    *px0 = ix0; *py0 = iy0; *px1 = ix1; *py1 = iy1;
    return ix1 > ix0 && iy1 > iy0;
 }

/* Install the canvas clip on another cairo_t (rectangles are all the shim
 * ever clips with; anything else falls back to the clip extents). */
/* Copies Cairo clip rectangles from a raw rectangle-list array. */
static void copy_clip(MwCanvas *c, cairo_t *to)
{
    cairo_rectangle_list_t *__single _Nullable rl =
        cairo_copy_clip_rectangle_list(c->cr);
    if (rl && rl->status == CAIRO_STATUS_SUCCESS) {
        int nr = rl->num_rectangles;
        if (nr > 0 && rl->rectangles) {
            for (int i = 0; i < nr; i++) {
                cairo_rectangle_t r = rl->rectangles[i];
                cairo_rectangle(to, r.x, r.y, r.width, r.height);
            }
        }
    } else {
        double x1, y1, x2, y2;
        cairo_clip_extents(c->cr, &x1, &y1, &x2, &y2);
        cairo_rectangle(to, x1, y1, x2 - x1, y2 - y1);
    }
    if (rl) cairo_rectangle_list_destroy(rl);
    cairo_clip(to);
}

/* Rows of coverage rasterised at a time.  A shape is covered band by band
 * so the mask stays small however large the shape's box is: a diagonal
 * rubber band across a HiDPI window used to allocate the whole box (tens of
 * megabytes) for a one-pixel line. */
#define ROP_BAND_ROWS 64

typedef struct { uint32_t *__bidi_indexable _Nullable px; int stride; uint32_t src; } RopSolid;
typedef struct {
    uint32_t *__bidi_indexable _Nullable px; int stride;
    MwSurface *_Nullable pat; int x_origin, y_origin, fill_style;
    uint32_t fg, bg;
} RopPattern;
typedef struct RopBandCtx {
    RopSolid *_Nullable solid;
    RopPattern *_Nullable pattern;
} RopBandCtx;

/* Called for each band with its A8 coverage: rows [y0,y1), columns [x0,x1)
 * in physical pixels; the mask's row 0 is y0. */
typedef void (*rop_band_fn)(MwCanvas *c, RopBandCtx *ctx, const unsigned char *__bidi_indexable md,
                            int ms, int x0, int y0, int x1, int y1);

/* Rasterise the current path (filled or stroked) with the canvas's clip and
 * line attributes, aliased, and hand each band of coverage to `fn`.
 * Consumes the path. */
/* Rasterises path coverage bands using raw Cairo path/dash arrays and the
 * caller band callback. */
static void path_coverage_bands(MwCanvas *c, bool stroke, rop_band_fn fn, RopBandCtx *ctx)
{
    if (!c) return;
    MwSurface *__single surf = c->surface;
    if (!surf) return;
    MwMask *m = NULL;
    double x1, y1, x2, y2;
    int px0, py0, px1, py1;
    if (stroke) cairo_stroke_extents(c->cr, &x1, &y1, &x2, &y2);
    else        cairo_fill_extents(c->cr, &x1, &y1, &x2, &y2);
    if (!clip_bounds(c, x1, y1, x2, y2, &px0, &py0, &px1, &py1)) {
        cairo_new_path(c->cr);
        return;
    }
    cairo_path_t *__single path = ((cairo_path_t *__single)(cairo_copy_path(c->cr)));
    cairo_new_path(c->cr);
    int sc = surf->scale;
    int nd = stroke ? cairo_get_dash_count(c->cr) : 0;
    double *__single _Nullable dash = NULL;
    double dash_off = 0;
    if (nd > 0) dash = calloc((size_t)nd, sizeof *dash);
    if (dash) cairo_get_dash(c->cr, dash, &dash_off);
    int bh_max = py1 - py0 < ROP_BAND_ROWS ? py1 - py0 : ROP_BAND_ROWS;
    m = mask_new(px1 - px0, bh_max);
    if (!m) goto out;
    cairo_surface_t *__single mcs = ((cairo_surface_t *__single)(m->cs));
    {
        size_t bytes = m->bytes;
        size_t cur = atomic_load_explicit(&mw_rop_mask_peak, memory_order_relaxed);
        while (bytes > cur &&
               !atomic_compare_exchange_weak_explicit(&mw_rop_mask_peak, &cur, bytes,
                                                      memory_order_relaxed, memory_order_relaxed))
            ;
    }
    cairo_surface_set_device_scale(mcs, sc, sc);
    for (int by = py0; by < py1; by += bh_max) {
        int bh = py1 - by < bh_max ? py1 - by : bh_max;
        cairo_surface_set_device_offset(mcs, -px0, -by);
        cairo_t *__single mc = ((cairo_t *__single)(cairo_create(mcs)));
        cairo_set_operator(mc, CAIRO_OPERATOR_CLEAR);
        cairo_paint(mc);
        cairo_set_antialias(mc, CAIRO_ANTIALIAS_NONE);
        copy_clip(c, mc);
        cairo_append_path(mc, path);
        cairo_set_operator(mc, CAIRO_OPERATOR_SOURCE);
        cairo_set_source_rgba(mc, 0, 0, 0, 1);
        if (stroke) {
            cairo_set_line_width(mc, cairo_get_line_width(c->cr));
            cairo_set_line_cap(mc, cairo_get_line_cap(c->cr));
            cairo_set_line_join(mc, cairo_get_line_join(c->cr));
            cairo_set_miter_limit(mc, cairo_get_miter_limit(c->cr));
            if (dash) cairo_set_dash(mc, dash, nd, dash_off);
            cairo_stroke(mc);
        } else {
            cairo_set_fill_rule(mc, cairo_get_fill_rule(c->cr));
            cairo_fill(mc);
        }
        cairo_destroy(mc);
        cairo_surface_flush(mcs);
        if (m->raw) {
            const unsigned char *__bidi_indexable md = m->raw;
            fn(c, ctx, md, m->stride, px0, by, px1, by + bh);
        }
    }
out:
    if (m) mask_destroy(m);
    cairo_path_destroy(path);
    free(dash);
}

/* The destination pixels, ready to be changed in place (NULL if there are
 * none to change). */
/* Returns the checked surface pixel view and physical stride. */
static uint32_t *__bidi_indexable _Nullable rop_target(MwCanvas *c, int *stride)
{
    MwSurface *__single s = c->surface;
    if (!s || !s->px) return NULL;
    cairo_surface_t *_Nullable cs = surface_cs(s);
    if (!cs) return NULL;
    cairo_surface_flush(cs);
    *stride = s->stride / 4;
    return surface_px(s);
 }

/* Applies the raster op over a raw mask/pixel stride band. */
static void rop_solid_band(MwCanvas *c, RopBandCtx *ctx, const unsigned char *__bidi_indexable md,
                           int ms, int x0, int y0, int x1, int y1)
{
    RopSolid *_Nullable r = ctx->solid;
    if (!r || !r->px) return;
    uint32_t *__bidi_indexable px = r->px;
    for (int y = y0; y < y1; y++)
        for (int x = x0; x < x1; x++) {
            if (md[(size_t)(y - y0) * ms + (x - x0)] < 0x80) continue;
            size_t idx = (size_t)y * r->stride + x;
            px[idx] = rop_apply_px(c, r->src, px[idx]);
        }
 }

/* Apply the GC's raster op with a solid source over the covered pixels. */
/* Applies a solid raster-op source over raw target pixel storage. */
static void rop_solid(MwCanvas *c, bool stroke)
{
    RopSolid r;
    r.px = rop_target(c, &r.stride);
    if (!r.px) { cairo_new_path(c->cr); return; }
    double cr, cg, cb, ca;
    cairo_pattern_get_rgba(cairo_get_source(c->cr), &cr, &cg, &cb, &ca);
    r.src = ((uint32_t)lround(cr * 255) << 16) |
            ((uint32_t)lround(cg * 255) << 8) | (uint32_t)lround(cb * 255);
    RopBandCtx ctx;
    ctx.solid = &r;
    ctx.pattern = NULL;
    path_coverage_bands(c, stroke, rop_solid_band, &ctx);
    MwSurface *__single surf = ((MwSurface *__single)(c->surface));
    cairo_surface_t *_Nullable cs = surface_cs(surf);
    if (cs) cairo_surface_mark_dirty(cs);
 }

void mw_set_plane_mask(MwCanvas *c, unsigned long plane_mask)
{
    c->plane_mask = (uint32_t)plane_mask;
 }

static cairo_operator_t gx_to_operator(int gx)
{
    switch (gx) {
    case 0x0: return CAIRO_OPERATOR_CLEAR;
    case 0x1: return CAIRO_OPERATOR_SOURCE;
    case 0x2: return CAIRO_OPERATOR_SOURCE;
    case 0x3: return CAIRO_OPERATOR_SOURCE;
    case 0x4: return CAIRO_OPERATOR_SOURCE;
    case 0x5: return CAIRO_OPERATOR_OVER;
    case 0x6: return CAIRO_OPERATOR_XOR;
    case 0x7: return CAIRO_OPERATOR_ADD;
    case 0x8: return CAIRO_OPERATOR_CLEAR;
    case 0x9: return CAIRO_OPERATOR_XOR;
    case 0xa: return CAIRO_OPERATOR_SOURCE;
    case 0xb: return CAIRO_OPERATOR_ADD;
    case 0xc: return CAIRO_OPERATOR_SOURCE;
    case 0xd: return CAIRO_OPERATOR_ADD;
    case 0xe: return CAIRO_OPERATOR_CLEAR;
    case 0xf: return CAIRO_OPERATOR_SOURCE;
    default:  return CAIRO_OPERATOR_SOURCE;
    }
 }

MwCanvas *_Nullable mw_canvas_begin(MwSurface *s, const XRectangle *_Nullable clip,
                                    int nclip, int clip_x_origin, int clip_y_origin)
{
    if (!s) return NULL;
    MwCanvas *__single c = ((MwCanvas *__single)(calloc(1, sizeof *c)));
    if (!c) return NULL;
    c->surface = s;
    c->cr = cairo_create(s->cs);
    c->clip_x_origin = clip_x_origin;
    c->clip_y_origin = clip_y_origin;
    c->gx = GXcopy;
    c->plane_mask = 0xffffffffu;
    cairo_set_antialias(c->cr, CAIRO_ANTIALIAS_NONE);
    if (clip && nclip > 0)
        mw_clip_rects(c, clip, nclip, clip_x_origin, clip_y_origin);
    return c;
 }

void mw_canvas_end(MwCanvas *c)
{
    if (!c) return;
    cairo_destroy(c->cr);
    if (c->surface) cairo_surface_mark_dirty(c->surface->cs);
    free(c->bg_dashes);
    free(c);
 }

void mw_set_operator(MwCanvas *c, int gx_function)
{
    c->gx = gx_function;
    cairo_set_operator(c->cr, gx_to_operator(gx_function));
 }

void mw_set_source_argb(MwCanvas *c, uint32_t argb)
{
    c->fg_argb = argb;
    double a = ((argb >> 24) & 0xff) / 255.0;
    double r = ((argb >> 16) & 0xff) / 255.0;
    double g = ((argb >>  8) & 0xff) / 255.0;
    double b = ((argb      ) & 0xff) / 255.0;
    cairo_set_source_rgba(c->cr, r, g, b, a);
 }

void mw_set_background_argb(MwCanvas *c, uint32_t argb)
{
    c->bg_argb = argb;
 }

/* Converts the legacy dash byte array into a Cairo dash array. */
void mw_set_line(MwCanvas *c, int width, int line_style, int cap, int join,
                 int dash_offset,
                 const char *__counted_by_or_null(ndash) _Nullable dashes,
                 int ndash)
{
    c->lw = width > 0 ? width : 1;
    cairo_set_line_width(c->cr, width > 0 ? width : 1.0);
    c->thin = width <= 0;
    c->not_last = cap == CapNotLast;

    cairo_line_cap_t lc = CAIRO_LINE_CAP_BUTT;
    switch (cap) {
    case 1: lc = CAIRO_LINE_CAP_BUTT; break;        /* CapButt */
    case 2: lc = CAIRO_LINE_CAP_ROUND; break;       /* CapRound */
    case 3: lc = CAIRO_LINE_CAP_SQUARE; break;      /* CapProjecting */
    default: lc = CAIRO_LINE_CAP_BUTT; break;
    }
    cairo_set_line_cap(c->cr, lc);

    cairo_line_join_t lj = CAIRO_LINE_JOIN_MITER;
    switch (join) {
    case JoinMiter: lj = CAIRO_LINE_JOIN_MITER; break;
    case JoinRound: lj = CAIRO_LINE_JOIN_ROUND; break;
    case JoinBevel: lj = CAIRO_LINE_JOIN_BEVEL; break;
    default: lj = CAIRO_LINE_JOIN_MITER; break;
    }
    cairo_set_line_join(c->cr, lj);

    free(c->bg_dashes);
    c->bg_dashes = NULL;
    c->bg_ndash = 0;
    c->double_dash = false;

    if ((line_style == LineOnOffDash /*2*/ || line_style == LineDoubleDash /*3*/)
        && dashes && ndash > 0) {
        int n = ndash;
        double stack_d[16];
        double *__bidi_indexable _Nullable d = NULL;
        if (n <= 16) {
            _Slice(double, sv, stack_d, 0,
                   sizeof stack_d / sizeof stack_d[0]);
            (void)sv_n;
            d = sv;
        } else {
            d = calloc((size_t)n, sizeof(double));
        }
        if (d) {
            double total = 0, off = dash_offset;
            for (int i = 0; i < n; i++) {
                double v = (double)(unsigned char)dashes[i];
                d[i] = v;
                total += v;
            }
            /* A thin line's path starts half a pixel before its first point
             * (see thin_subpath), so the pattern starts half a pixel early. */
            if (width <= 0 && total > 0) off = fmod(off - 0.5 + total, total);
            cairo_set_dash(c->cr, d, n, off);
            if (line_style == LineDoubleDash && total > 0) {
                /* Rotate the dash pattern by 1 entry (duplicating if odd) so
                 * the odd dashes are stroked disjointly in the background. */
                int bn = (n & 1) ? n * 2 : n;
                double *__bidi_indexable _Nullable bd = calloc((size_t)bn, sizeof(double));
                if (bd) {
                    for (int i = 0; i < bn; i++)
                        bd[i] = d[(i + 1) % n];
                    double btotal = (n & 1) ? total * 2.0 : total;
                    double boff = fmod(off - d[0] + btotal * 2.0, btotal);
                    c->bg_dashes = bd;
                    c->bg_ndash = bn;
                    c->bg_dash_off = boff;
                    c->double_dash = true;
                }
            }
            if (n > 16) free(d);
        }
    } else {
        cairo_set_dash(c->cr, NULL, 0, 0);
    }
}

void mw_set_fill(MwCanvas *c, int fill_style, int fill_rule, int arc_mode)
{
    (void)fill_style;
    cairo_set_fill_rule(c->cr, fill_rule == EvenOddRule
                        ? CAIRO_FILL_RULE_EVEN_ODD : CAIRO_FILL_RULE_WINDING);
    (void)arc_mode;
 }

void mw_clip_rects(MwCanvas *c, const XRectangle *__counted_by(n) r, int n,
                   int x_org, int y_org)
{
    cairo_reset_clip(c->cr);
    c->has_clip = (n > 0);
    if (n <= 0) return;
    for (int i = 0; i < n; i++) {
        cairo_rectangle(c->cr, r[i].x + x_org, r[i].y + y_org,
                        r[i].width, r[i].height);
    }
    cairo_clip(c->cr);
 }

void mw_canvas_save(MwCanvas *c)
{
    if (c) cairo_save(c->cr);
 }

void mw_canvas_restore(MwCanvas *c)
{
    if (c) cairo_restore(c->cr);
 }

void mw_canvas_clip_rect(MwCanvas *c, int x, int y, int w, int h)
{
    if (!c) return;
    c->has_clip = true;
    cairo_rectangle(c->cr, x, y, w, h);
    cairo_clip(c->cr);
 }

void mw_canvas_clip_rects_intersect(MwCanvas *c,
                                    const XRectangle *__counted_by(n) r, int n,
                                    int x_org, int y_org)
{
    if (!c) return;
    c->has_clip = true;
    cairo_new_path(c->cr);
    for (int i = 0; i < n; i++)
        cairo_rectangle(c->cr, r[i].x + x_org, r[i].y + y_org,
                        r[i].width, r[i].height);
    cairo_clip(c->cr);
 }

void mw_canvas_blit_over(MwCanvas *dst, MwSurface *src, int dx, int dy,
                         int w, int h)
{
    if (!dst || !src || w <= 0 || h <= 0) return;
    cairo_save(dst->cr);
    cairo_rectangle(dst->cr, dx, dy, w, h);
    cairo_clip(dst->cr);
    cairo_set_source_surface(dst->cr, src->cs, dx, dy);
    cairo_set_operator(dst->cr, CAIRO_OPERATOR_OVER);
    cairo_paint(dst->cr);
    cairo_restore(dst->cr);
 }

/* Scans raw depth-1 mask pixels into Cairo clip rectangles. */
void mw_clip_mask(MwCanvas *c, MwSurface *mask, int x_org, int y_org)
{
    if (!c || !mask) return;
    int mw = mw_surface_width(mask), mh = mw_surface_height(mask);
    uint32_t *__bidi_indexable _Nullable px = surface_px(mask);
    int stride = mw_surface_stride(mask) / 4;
    if (!px || mw <= 0 || mh <= 0 || stride <= 0) return;
    cairo_surface_t *_Nullable cs = surface_cs(mask);
    if (cs) cairo_surface_flush(cs);
    /* A depth-1 clip mask's logical value is bit 0 of each pixel.  Turn each
     * horizontal run of set bits into a 1-pixel-tall rectangle and clip to
     * their union, intersected with any existing clip.  This is exact (a
     * bounding box was not), and honours the clip-origin alignment.  An empty
     * mask clips everything, as X does. */
    cairo_reset_clip(c->cr);
    c->has_clip = true;
    cairo_new_path(c->cr);
    for (int y = 0; y < mh; y++) {
        int x = 0;
        while (x < mw) {
            if (px[(size_t)y * stride + (size_t)x] & 1u) {
                int x0 = x;
                while (x < mw && (px[(size_t)y * stride + (size_t)x] & 1u)) x++;
                cairo_rectangle(c->cr, x_org + x0, y_org + y, x - x0, 1);
            } else {
                x++;
            }
        }
    }
    cairo_clip(c->cr);
 }

void mw_paint(MwCanvas *c)
{
    cairo_paint(c->cr);
 }

void mw_fill_path(MwCanvas *c)
{
    if (canvas_uses_rop(c)) { rop_solid(c, false); return; }
    cairo_fill(c->cr);
 }

void mw_stroke_path(MwCanvas *c)
{
    if (c->double_dash && c->bg_dashes && c->bg_ndash > 0) {
        cairo_path_t *saved = cairo_copy_path(c->cr);
        if (canvas_uses_rop(c)) rop_solid(c, true);
        else cairo_stroke(c->cr);
        if (saved) {
            uint32_t fg = c->fg_argb;
            cairo_save(c->cr);
            cairo_append_path(c->cr, saved);
            cairo_set_dash(c->cr, c->bg_dashes, c->bg_ndash, c->bg_dash_off);
            mw_set_source_argb(c, c->bg_argb);
            if (canvas_uses_rop(c)) rop_solid(c, true);
            else cairo_stroke(c->cr);
            cairo_restore(c->cr);
            c->fg_argb = fg;
            cairo_path_destroy(saved);
        }
        return;
    }
    if (canvas_uses_rop(c)) { rop_solid(c, true); return; }
    cairo_stroke(c->cr);
 }

/* Applies tiled/stippled raster ops over raw mask, tile and target pixel
 * buffers. */
static void rop_pattern_band(MwCanvas *c, RopBandCtx *ctx, const unsigned char *__bidi_indexable md,
                             int ms, int x0, int y0, int x1, int y1)
{
    RopPattern *_Nullable r = ctx->pattern;
    if (!r || !r->pat || !r->px) return;
    MwSurface *__single pat = r->pat;
    if (!pat->px) return;
    MwSurface *__single csurf = c->surface;
    if (!csurf) return;
    uint32_t *__bidi_indexable px = r->px;
    uint32_t *__bidi_indexable sp = surface_px(pat);
    if (!px || !sp) return;
    int pw = pat->w, ph = pat->h, psc = pat->scale, sc = csurf->scale;
    int ss = pat->stride / 4;
    for (int y = y0; y < y1; y++) {
        int py = ((y / sc - r->y_origin) % ph + ph) % ph;
        for (int x = x0; x < x1; x++) {
            if (md[(size_t)(y - y0) * ms + (x - x0)] < 0x80) continue;
            int qx = ((x / sc - r->x_origin) % pw + pw) % pw;
            uint32_t v = sp[(size_t)(py * psc) * ss + (size_t)(qx * psc)];
            uint32_t src;
            if (r->fill_style == FillTiled) src = v;
            else if (v & 1u)                src = r->fg;
            else if (r->fill_style == FillOpaqueStippled) src = r->bg;
            else continue;
            size_t idx = (size_t)y * r->stride + x;
            px[idx] = rop_apply_px(c, src & 0xffffff, px[idx]);
        }
    }
 }

/* Fill the current path with a stipple or tile.  A stipple is a depth-1
 * pixmap whose logical value is bit 0 of each pixel (as for clip masks):
 * FillStippled paints the foreground through the set bits and leaves the
 * rest alone, FillOpaqueStippled paints clear bits in the background.  A
 * tile paints its own pixels.  The pattern is anchored at the tile/stipple
 * origin. */
/* Copies raw stipple/tile pixels into a Cairo pattern surface and applies
 * the raster op path. */
void mw_fill_pattern(MwCanvas *c, MwSurface *pat, int x_origin, int y_origin,
                     int fill_style, uint32_t fg, uint32_t bg)
{
    if (!c || !pat) return;
    int pw = pat->w, ph = pat->h, psc = pat->scale;
    cairo_surface_t *_Nullable pcs = surface_cs(pat);
    if (!pcs) return;
    if (canvas_uses_rop(c) && pw > 0 && ph > 0) {
        /* A raster op applies to stippled and tiled fills too (Motif draws
         * stippled GXxor highlights): per covered pixel, the pattern gives
         * the source -- the tile's pixel, or fg/bg by the stipple bit, with
         * a FillStippled hole leaving the pixel alone. */
        RopPattern r;
        memset(&r, 0, sizeof r);
        r.pat = pat;
        r.x_origin = x_origin; r.y_origin = y_origin;
        r.fill_style = fill_style; r.fg = fg; r.bg = bg;
        r.px = rop_target(c, &r.stride);
        if (!r.px) { cairo_new_path(c->cr); return; }
        cairo_surface_flush(pcs);
        RopBandCtx ctx;
        ctx.pattern = &r;
        ctx.solid = NULL;
        path_coverage_bands(c, false, rop_pattern_band, &ctx);
        MwSurface *__single surf = c->surface;
        cairo_surface_t *_Nullable dcs = surface_cs(surf);
        if (dcs) cairo_surface_mark_dirty(dcs);
        return;
    }
    MwSurface *__single tmp = mw_surface_create(pw, ph);
    cairo_surface_t *__single tcs = tmp ? surface_cs(tmp) : NULL;
    uint32_t *__bidi_indexable td = surface_px(tmp);
    if (!tmp || !tcs || cairo_surface_status(tcs) != CAIRO_STATUS_SUCCESS || !td) {
        if (tmp) mw_surface_destroy(tmp);
        cairo_new_path(c->cr);
        return;
    }
    int ts = tmp->stride / 4;
    cairo_surface_flush(pcs);
    uint32_t *__bidi_indexable sp = surface_px(pat);
    if (!sp) {
        mw_surface_destroy(tmp);
        return;
    }
    int ss = pat->stride / 4;
    for (int y = 0; y < ph; y++)
        for (int x = 0; x < pw; x++) {
            uint32_t v = sp[(size_t)(y * psc) * ss + (size_t)(x * psc)];
            uint32_t out;
            if (fill_style == FillTiled)
                out = 0xff000000u | (v & 0xffffff);
            else if (v & 1u)
                out = 0xff000000u | (fg & 0xffffff);
            else
                out = fill_style == FillOpaqueStippled
                      ? 0xff000000u | (bg & 0xffffff) : 0;
            td[(size_t)y * ts + x] = out;
        }
    cairo_surface_mark_dirty(tcs);
    cairo_pattern_t *__single p = ((cairo_pattern_t *__single)(cairo_pattern_create_for_surface(tcs)));
    cairo_pattern_set_extend(p, CAIRO_EXTEND_REPEAT);
    cairo_pattern_set_filter(p, CAIRO_FILTER_NEAREST);
    cairo_matrix_t m;
    cairo_matrix_init_translate(&m, -x_origin, -y_origin);
    cairo_pattern_set_matrix(p, &m);
    cairo_save(c->cr);
    cairo_set_source(c->cr, p);
    cairo_set_operator(c->cr, fill_style == FillStippled
                              ? CAIRO_OPERATOR_OVER : CAIRO_OPERATOR_SOURCE);
    cairo_fill(c->cr);
    cairo_restore(c->cr);
    cairo_pattern_destroy(p);
    mw_surface_destroy(tmp);
 }

/* ------------------------------------------------------------- paths */

void mw_rect(MwCanvas *c, double x, double y, double w, double h)
{
    cairo_rectangle(c->cr, x + c->snap, y + c->snap, w, h);
 }

void mw_set_snap(MwCanvas *c, int on)
{
    c->snap = on ? 0.5 : 0.0;
 }

static void arc_path(cairo_t *cr, double x, double y, double w, double h,
                     double a1, double a2, int mode, bool extend)
{
    double cx = x + w / 2.0, cy = y + h / 2.0;
    double rx = w / 2.0, ry = h / 2.0;
    double s = -(a1) * M_PI / (64.0 * 180.0);
    double e = -(a1 + a2) * M_PI / (64.0 * 180.0);
    if (extend && mode == -1 && fabs(a2) < 360.0 * 64.0 - 0.5) {
        long long q = 90LL * 64LL;
        long long sa = (long long)llround(a1);
        long long ea = (long long)llround(a1 + a2);
        bool start_axis = (((sa % q) + q) % q) == 0;
        bool end_axis = (((ea % q) + q) % q) == 0;
        double speed_s = hypot(rx * sin(s), ry * cos(s));
        double speed_e = hypot(rx * sin(e), ry * cos(e));
        double ds = start_axis && speed_s > 0 ? 0.5 / speed_s : 0;
        double de = end_axis && speed_e > 0 ? 0.5 / speed_e : 0;
        if (a2 >= 0) { s += ds; e -= de; }
        else         { s -= ds; e += de; }
    }
    cairo_new_sub_path(cr);
    cairo_save(cr);
    cairo_translate(cr, cx, cy);
    cairo_scale(cr, rx, ry);
    if (a2 >= 0)
        cairo_arc_negative(cr, 0, 0, 1.0, s, e);
    else
        cairo_arc(cr, 0, 0, 1.0, s, e);
    cairo_restore(cr);
    if (mode == ArcChord) {
    } else if (mode == ArcPieSlice) {
    }
 }

void mw_arc(MwCanvas *c, double x, double y, double w, double h,
            double a1, double a2, int mode)
{
    if (w <= 0 || h <= 0) return;
    cairo_t *__single cr = ((cairo_t *__single)(c->cr));
    if (!cr) return;
    /* X11 ellipses are centred on integer pixel coordinates with inclusive
     * extents [x, x+w] x [y, y+h]; Cairo samples at pixel centres. */
    x += 0.5;
    y += 0.5;
    if (mode == ArcPieSlice) {
        double cx = x + w / 2.0, cy = y + h / 2.0;
        cairo_move_to(cr, cx, cy);
        double s = -(a1) * M_PI / (64.0 * 180.0);
        double e = -(a1 + a2) * M_PI / (64.0 * 180.0);
        cairo_save(cr);
        cairo_translate(cr, cx, cy);
        cairo_scale(cr, w / 2.0, h / 2.0);
        if (a2 >= 0) cairo_arc_negative(cr, 0, 0, 1.0, s, e);
        else         cairo_arc(cr, 0, 0, 1.0, s, e);
        cairo_restore(cr);
        cairo_close_path(cr);
    } else {
        arc_path(cr, x, y, w, h, a1, a2, mode, mode == -1 && c->thin);
        if (mode == ArcChord) cairo_close_path(cr);
    }
 }

/* A thin (zero-width) line as a path.  X draws both endpoints of a thin
 * line (CapNotLast leaves out the last); a width-1 butt-capped stroke from
 * point to point puts each endpoint's pixel centre exactly on the stroke's
 * end, where the half-open coverage keeps one end and drops the other
 * depending on the direction.  So the path starts half a pixel before the
 * first point and ends half a pixel past the last (or short of it, for
 * CapNotLast), putting the endpoint pixels clearly in or out.  A closed
 * polyline has no ends: it is closed, so the shared point is drawn once.
 * `xy` holds n absolute points, already snapped. */
/* Computes a thin-line direction from raw absolute point coordinates. */
static void thin_dir(const double *__bidi_indexable xy, int from, int to, int step, double *ux, double *uy)
{
    *ux = 1; *uy = 0;                        /* a single point: any direction */
    for (int k = from + step; k != to + step; k += step) {
        double dx = xy[2 * from] - xy[2 * k];
        double dy = xy[2 * from + 1] - xy[2 * k + 1];
        double len = hypot(dx, dy);
        if (len > 0) { *ux = dx / len; *uy = dy / len; return; }
    }
 }

/* Emits a thin-line subpath from raw point coordinates. */
static void thin_subpath(MwCanvas *c, const double *__bidi_indexable xy, int n)
{
    if (n <= 0) return;
    if (n == 1) { cairo_move_to(c->cr, xy[0], xy[1]); return; }
    if (n > 2 && xy[0] == xy[2 * (n - 1)] && xy[1] == xy[2 * (n - 1) + 1]) {
        cairo_move_to(c->cr, xy[0], xy[1]);
        for (int i = 1; i < n - 1; i++) cairo_line_to(c->cr, xy[2 * i], xy[2 * i + 1]);
        cairo_close_path(c->cr);
        return;
    }
    double ux, uy;
    thin_dir(xy, 0, n - 1, 1, &ux, &uy);          /* pointing back from p0 */
    cairo_move_to(c->cr, xy[0] + 0.5 * ux, xy[1] + 0.5 * uy);
    for (int i = 1; i < n - 1; i++) cairo_line_to(c->cr, xy[2 * i], xy[2 * i + 1]);
    double vx, vy;
    thin_dir(xy, n - 1, 0, -1, &vx, &vy);         /* pointing on past p(n-1) */
    double ext = c->not_last ? -0.5 : 0.5;
    if (vx == 1 && vy == 0 && ux == 1 && uy == 0 &&
        xy[0] == xy[2 * (n - 1)] && xy[1] == xy[2 * (n - 1) + 1]) {
        vx = -1;                                   /* a point: span its pixel */
    }
    cairo_line_to(c->cr, xy[2 * (n - 1)] + ext * vx, xy[2 * (n - 1) + 1] + ext * vy);
 }

/* Emits polygon/polyline paths from a raw XPoint array. */
void mw_polygon(MwCanvas *c, const XPoint *__counted_by_or_null(n) pts, int n, int relative, int filled)
{
    if (!pts || n <= 0) return;
    if (c->thin && !filled) {
        double stack_xy[128];
        bool heap_xy = n > 64;
        double *__bidi_indexable xy = NULL;
        if (heap_xy) {
            if ((size_t)n > SIZE_MAX / (2 * sizeof(double))) return;
            xy = malloc(sizeof *xy * 2 * (size_t)n);
        } else {
            _Slice(double, sv, stack_xy, 0,
                   sizeof stack_xy / sizeof stack_xy[0]);
            (void)sv_n;
            xy = sv;
        }
        if (!xy) return;
        double x = pts[0].x, y = pts[0].y;
        for (int i = 0; i < n; i++) {
            if (i > 0) {
                if (relative) { x += pts[i].x; y += pts[i].y; }
                else          { x = pts[i].x;  y = pts[i].y; }
            }
            xy[2 * i] = x + c->snap;
            xy[2 * i + 1] = y + c->snap;
        }
        thin_subpath(c, xy, n);
        if (heap_xy) free(xy);
        return;
    }
    /* X11 samples filled polygons at integer pixel coordinates; Cairo
     * samples its paths at pixel centres (x+0.5, y+0.5), so shift filled
     * polygon edges by -0.5 to align the two rasterisations. */
    double off = filled ? 0.5 : c->snap;
    double x = pts[0].x + off, y = pts[0].y + off;
    cairo_move_to(c->cr, x, y);
    for (int i = 1; i < n; i++) {
        if (relative) { x += pts[i].x; y += pts[i].y; }
        else          { x = pts[i].x + off; y = pts[i].y + off; }
        cairo_line_to(c->cr, x, y);
    }
    if (filled) cairo_close_path(c->cr);
 }

/* Emits line segments from a raw XSegment array. */
void mw_segments(MwCanvas *c, const XSegment *__counted_by_or_null(n) seg, int n)
{
    if (!seg || n <= 0) return;
    for (int i = 0; i < n; i++) {
        if (c->thin) {
            double xy[4] = { seg[i].x1 + c->snap, seg[i].y1 + c->snap,
                             seg[i].x2 + c->snap, seg[i].y2 + c->snap };
            thin_subpath(c, xy, 2);
            continue;
        }
        cairo_move_to(c->cr, seg[i].x1 + c->snap, seg[i].y1 + c->snap);
        cairo_line_to(c->cr, seg[i].x2 + c->snap, seg[i].y2 + c->snap);
    }
 }

/* Emits rectangles from a raw XRectangle array. */
void mw_rects(MwCanvas *c, const XRectangle *__counted_by_or_null(n) r, int n, int filled)
{
    if (!r || n <= 0) return;
    double s = filled ? 0.0 : c->snap;
    for (int i = 0; i < n; i++)
        cairo_rectangle(c->cr, r[i].x + s, r[i].y + s, r[i].width, r[i].height);
 }

/* ------------------------------------------------------------- pixels */

/* XCopyArea with a raster op: dst = op(src, dst) per physical pixel, inside
 * the clip.  The source is read (snapshotted) before anything is written,
 * so overlapping self-copies work. */
/* Performs raster-op surface copy over raw source/target pixel buffers and
 * temporary mask surfaces. */
static void copy_rop(MwCanvas *dst, MwSurface *src, int sx, int sy,
                     int dx, int dy, int w, int h)
{
    MwSurface *__single ds = ((MwSurface *__single)(dst->surface));
    int x0, y0, x1, y1;
    if (!ds || !clip_bounds(dst, dx, dy, dx + w, dy + h, &x0, &y0, &x1, &y1)) return;
    cairo_surface_t *_Nullable scs = surface_cs(src);
    cairo_surface_t *_Nullable dcs = surface_cs(ds);
    if (!scs || !dcs) return;
    int dsc = ds->scale, ssc = src->scale;
    int bw = x1 - x0, bh = y1 - y0;
    /* Snapshot source in full only on self-copy (overlapping regions);
     * otherwise band in 64-row chunks so peak memory stays O(bw * 64). */
    int band = (src == ds) ? bh : (bh < 64 ? bh : 64);
    if (bw <= 0 || band <= 0) return;
    size_t snap_n = (size_t)bw * (size_t)band;
    if (snap_n > SIZE_MAX / sizeof(uint32_t)) return;
    uint32_t *__bidi_indexable snap = malloc(snap_n * sizeof *snap);
    if (!snap) return;
    cairo_surface_flush(scs);
    cairo_surface_flush(dcs);
    uint32_t *__bidi_indexable _Nullable sp = surface_px(src);
    int sstr = src->stride / 4;
    int spw = src->w * ssc, sph = src->h * ssc;
    uint32_t *__bidi_indexable _Nullable dp = surface_px(ds);
    int dstr = ds->stride / 4;
    if (!sp || !dp) { free(snap); return; }

    for (int by = 0; by < bh; by += band) {
        int cur_h = (bh - by < band) ? (bh - by) : band;
        for (int y = 0; y < cur_h; y++)
            for (int x = 0; x < bw; x++) {
                int lx = (x0 + x) - dx * dsc, ly = (y0 + by + y) - dy * dsc;
                int qx = sx * ssc + lx * ssc / dsc, qy = sy * ssc + ly * ssc / dsc;
                snap[(size_t)y * bw + x] =
                    (qx >= 0 && qy >= 0 && qx < spw && qy < sph)
                    ? sp[(size_t)qy * sstr + qx] : 0;
            }
        MwMask *m = mask_new(bw, cur_h);
        if (!m) break;
        cairo_surface_t *__single mcs = ((cairo_surface_t *__single)(m->cs));
        cairo_surface_set_device_scale(mcs, dsc, dsc);
        cairo_surface_set_device_offset(mcs, -x0, -(y0 + by));
        cairo_t *__single mc = ((cairo_t *__single)(cairo_create(mcs)));
        copy_clip(dst, mc);
        cairo_set_source_rgba(mc, 0, 0, 0, 1);
        cairo_paint(mc);
        cairo_destroy(mc);
        cairo_surface_flush(mcs);
        if (!m->raw) { mask_destroy(m); break; }
        const unsigned char *__bidi_indexable md = m->raw;
        int ms = m->stride;
        for (int y = 0; y < cur_h; y++)
            for (int x = 0; x < bw; x++) {
                if (md[(size_t)y * ms + x] < 0x80) continue;
                size_t pidx = (size_t)(y0 + by + y) * (size_t)dstr + (x0 + x);
                dp[pidx] = rop_apply_px(dst, snap[(size_t)y * bw + x], dp[pidx]);
            }
        mask_destroy(m);
    }
    cairo_surface_mark_dirty(dcs);
    free(snap);
 }

/* Copies surface pixels, including raw self-copy row moves and clipped
 * Cairo snapshot paths. */
void mw_canvas_copy(MwCanvas *dst, MwSurface *src, int sx, int sy,
                    int dx, int dy, int w, int h)
{
    if (!dst || !src || w <= 0 || h <= 0) return;
    if (canvas_uses_rop(dst)) { copy_rop(dst, src, sx, sy, dx, dy, w, h); return; }

    /* Copying a surface onto itself (XCopyArea used for scrolling, which the
     * Motif text widget does constantly) is undefined in cairo.  For an
     * unclipped copy, perform an in-place row memmove with zero allocation. */
    if (src == dst->surface) {
        int ssc = src->scale > 0 ? src->scale : 1;
        /* Offsets beyond the surface copy nothing; rejecting them also keeps
         * the clamp sums below from overflowing. */
        if (sx >= src->w || sy >= src->h || dx >= src->w || dy >= src->h ||
            sx <= -w || sy <= -h || dx <= -w || dy <= -h ||
            w > 65535 || h > 65535)
            return;
        if (!dst->has_clip && src->raw) {
            int x0 = dx < 0 ? -dx : 0;
            int y0 = dy < 0 ? -dy : 0;
            if (sx + x0 < 0) x0 = -sx;
            if (sy + y0 < 0) y0 = -sy;
            int cw = w - x0, ch = h - y0;
            if (dx + x0 + cw > src->w) cw = src->w - (dx + x0);
            if (dy + y0 + ch > src->h) ch = src->h - (dy + y0);
            if (sx + x0 + cw > src->w) cw = src->w - (sx + x0);
            if (sy + y0 + ch > src->h) ch = src->h - (sy + y0);
            if (cw > 0 && ch > 0) {
                cairo_surface_flush(src->cs);
                int stride = src->stride;
                int psx = (sx + x0) * ssc, psy = (sy + y0) * ssc;
                int pdx = (dx + x0) * ssc, pdy = (dy + y0) * ssc;
                int pcw = cw * ssc, pch = ch * ssc;
                size_t row_bytes = (size_t)pcw * 4;
                size_t rows = (size_t)src->h * (size_t)ssc;
                if (stride <= 0 || rows > SIZE_MAX / (size_t)stride) return;
                size_t total = (size_t)stride * rows;
                if (total > src->bytes) return;
                unsigned char *__bidi_indexable base = src->raw;
                if (!base) return;
                bool backward = pdy > psy;
                int row = backward ? pch - 1 : 0;
                int step = backward ? -1 : 1;
                for (int done = 0; done < pch; done++, row += step) {
                    if (row < 0 || row >= pch) break;
                    size_t doff = (size_t)(pdy + row) * (size_t)stride +
                                  (size_t)pdx * 4;
                    size_t soff = (size_t)(psy + row) * (size_t)stride +
                                  (size_t)psx * 4;
                    if (doff > total || soff > total ||
                        row_bytes > total - doff || row_bytes > total - soff)
                        break;
                    _Slice(unsigned char, dsl, base, doff, row_bytes);
                    _Slice(unsigned char, ssl, base, soff, row_bytes);
                    (void)dsl_n;
                    (void)ssl_n;
                    memmove(dsl, ssl, row_bytes);
                }
                cairo_surface_mark_dirty(src->cs);
            }
            return;
        }
        /* Clipped self-copy: snapshot the source region on the same scale grid. */
        cairo_surface_t *__single tmp = ((cairo_surface_t *__single)(cairo_image_surface_create(CAIRO_FORMAT_ARGB32,
                                                          w * ssc, h * ssc)));
        if (!tmp || cairo_surface_status(tmp) != CAIRO_STATUS_SUCCESS) {
            if (tmp) cairo_surface_destroy(tmp);
            return;
        }
        if (ssc > 1) cairo_surface_set_device_scale(tmp, ssc, ssc);
        cairo_t *__single tc = ((cairo_t *__single)(cairo_create(tmp)));
        cairo_set_operator(tc, CAIRO_OPERATOR_SOURCE);
        cairo_set_source_surface(tc, src->cs, -sx, -sy);
        cairo_paint(tc);
        cairo_destroy(tc);
        cairo_surface_flush(tmp);

        cairo_save(dst->cr);
        cairo_rectangle(dst->cr, dx, dy, w, h);
        cairo_clip(dst->cr);
        cairo_set_operator(dst->cr, CAIRO_OPERATOR_SOURCE);
        cairo_set_source_surface(dst->cr, tmp, dx, dy);
        cairo_paint(dst->cr);
        cairo_restore(dst->cr);
        cairo_surface_destroy(tmp);
        return;
    }

    cairo_save(dst->cr);
    cairo_rectangle(dst->cr, dx, dy, w, h);
    cairo_clip(dst->cr);
    cairo_set_source_surface(dst->cr, src->cs, dx - sx, dy - sy);
    cairo_set_operator(dst->cr, CAIRO_OPERATOR_SOURCE);
    cairo_paint(dst->cr);
    cairo_restore(dst->cr);
}

void mw_canvas_put_image(MwCanvas *c, MwSurface *img, int dx, int dy,
                         int sx, int sy, int w, int h)
{
    mw_canvas_copy(c, img, sx, sy, dx, dy, w, h);
 }

/* XCopyPlane: bit `bit` of each source pixel selects the foreground (set) or
 * the background (clear); the result is copied like XCopyArea, so the GC's
 * raster op and clip apply. */
/* Reads raw source pixel bitplanes and writes a temporary pixel surface. */
void mw_canvas_copy_plane(MwCanvas *c, MwSurface *src, int sx, int sy,
                          int dx, int dy, int w, int h, int bit,
                          uint32_t fg, uint32_t bg)
{
    if (!c || !src || w <= 0 || h <= 0 || bit < 0 || bit > 31) return;
    MwSurface *__single tmp = ((MwSurface *__single)(mw_surface_create(w, h)));
    if (!tmp) return;
    cairo_surface_t *_Nullable scs = surface_cs(src);
    if (!scs) { mw_surface_destroy(tmp); return; }
    uint32_t *__bidi_indexable _Nullable td = surface_px(tmp);
    int ts = tmp->stride / 4;
    cairo_surface_flush(scs);
    uint32_t *__bidi_indexable _Nullable sp = surface_px(src);
    int sstride = src->stride / 4;
    int ssc = src->scale > 0 ? src->scale : 1;
    if (!td || !sp) { mw_surface_destroy(tmp); return; }
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            uint32_t px = sp[(size_t)((sy + y) * ssc) * sstride +
                                     (size_t)((sx + x) * ssc)];
            td[(size_t)y * ts + x] = 0xff000000u |
                (((px >> bit) & 1u) ? (fg & 0xffffff) : (bg & 0xffffff));
        }
    mw_surface_mark_dirty(tmp);
    mw_canvas_copy(c, tmp, 0, 0, dx, dy, w, h);
    mw_surface_destroy(tmp);
 }

/* Copies raw surface pixels into the caller output array. */
void mw_surface_get(MwSurface *s, int x, int y, int w, int h,
                    uint32_t *__bidi_indexable out, int out_stride_px)
{
    if (!s || !out || w <= 0 || h <= 0 || out_stride_px <= 0) return;
    cairo_surface_flush(s->cs);
    uint32_t *__bidi_indexable _Nullable sp = surface_px(s);
    int sstride = s->stride / 4;
    int sc = s->scale > 0 ? s->scale : 1;
    int pw = s->w * sc, ph = s->h * sc;
    size_t out_rows = (size_t)h;
    size_t out_stride = (size_t)out_stride_px;
    if (out_rows > SIZE_MAX / out_stride) return;

    /* x,y,w,h are logical (the caller works in drawable coordinates).  On a
     * device-scaled surface each logical pixel covers a sc x sc physical block;
     * return its top-left physical pixel. */
    for (int j = 0; j < h; j++) {
        for (int i = 0; i < w; i++) {
            int sx = (x + i) * sc, sy = (y + j) * sc;
            uint32_t px = 0;
            if (sp && sx >= 0 && sy >= 0 && sx < pw && sy < ph)
                px = sp[(size_t)sy * sstride + (size_t)sx];
            out[(size_t)j * out_stride + (size_t)i] = px;
        }
    }
 }

/* ------------------------------------------------------------- fonts */

struct MwFontCache {
    int wcache[256];
};

struct MwFont {
    cairo_font_face_t  *_Unchecked _Nullable face;
    cairo_scaled_font_t *_Unchecked _Nullable scaled;
    FT_Face             _Unchecked _Nullable ft;      /* owned by cairo (it resizes this face) */
    bool                ft_owned_by_cairo; /* freed with `face` (user data) */
    FT_Face             _Unchecked _Nullable ft_m;    /* private face for stable metrics */
    int                 pixel_size;
    int                 ascent, descent, max_width;
    bool                fixed_bitmap;     /* exact Xorg 6x13 core bitmap font */
    struct MwFontCache *_Nullable cache;   /* lazily computed advance widths */
};

static FT_Library      _Nullable g_ft;
static int             g_ft_ok;
static pthread_once_t  g_ft_once = PTHREAD_ONCE_INIT;
static pthread_mutex_t g_ft_lock = PTHREAD_MUTEX_INITIALIZER;

static void mw_raster_init_once(void)
{
    if (FT_Init_FreeType(&g_ft) != 0) return;
    FcInit();
    g_ft_ok = 1;
 }

int mw_raster_init(void)
{
    pthread_once(&g_ft_once, mw_raster_init_once);
    return g_ft_ok ? 0 : -1;
 }

/* Parse an XLFD's pixel size (field 7) and family (field 2). */
/* Splits the legacy XLFD string with raw field pointer/length arrays. */
static void parse_xlfd(const char *__null_terminated _Nullable pat,
                       char *__counted_by(famsz) family, size_t famsz, int *px)
{
    family[0] = 0; *px = 0;
    /* XLFD: "-foundry-family-weight-slant-setwidth-addstyle-pixelsize-...".
     * Fields may be empty (consecutive '-'), so we must NOT collapse them the
     * way strtok does. */
    if (!pat) return;
    const char *__bidi_indexable s = __null_terminated_to_indexable(pat);
    if (s[0] != '-') {
        /* Not an XLFD: treat the whole string as a family name. */
        size_t len = strlen(pat);
        size_t n = len < famsz ? len : famsz - 1;
        for (size_t i = 0; i < n; i++) family[i] = s[i];
        family[n] = 0;
        return;
    }
    size_t off[14] = {0};
    size_t flen[14] = {0};
    int nf = 0;
    size_t pos = 1;              /* skip leading '-' */
    while (nf < 14) {
        off[nf] = pos;
        size_t q = pos;
        while (s[q] && s[q] != '-') q++;
        flen[nf] = q - pos;
        nf++;
        if (!s[q]) break;
        pos = q + 1;
    }
    /* field[0]=foundry, [1]=family, [6]=pixelsize */
    if (nf > 1 && flen[1] > 0 &&
        !(flen[1] == 1 && s[off[1]] == '*')) {
        size_t n = flen[1] < famsz ? flen[1] : famsz - 1;
        for (size_t i = 0; i < n; i++) family[i] = s[off[1] + i];
        family[n] = 0;
    }
    if (nf > 6 && flen[6] > 0 && !(flen[6] == 1 && s[off[6]] == '*')) {
        char num[32];
        size_t n = flen[6] < sizeof num - 1 ? flen[6] : sizeof num - 1;
        for (size_t i = 0; i < n; i++) num[i] = s[off[6] + i];
        num[n] = 0;
        long v = strtol(num, NULL, 10);
        if (v >= 1 && v <= 200) *px = (int)v;
    }
 }

static FcPattern *_Nullable font_match(FcPattern *pat)
{
    FcConfigSubstitute(NULL, pat, FcMatchPattern);
    FcDefaultSubstitute(pat);
    FcResult res;
    FcPattern *__single _Nullable match =
        ((FcPattern *__single _Nullable)(FcFontMatch(NULL, pat, &res)));
    FcPatternDestroy(pat);
    return match;
 }

/* Build the raster font from a matched fontconfig pattern. */
/* cairo's user-data destructor, for the FT_Face a cairo font face owns.
 * (Casting FT_Done_Face itself calls it through the wrong type.) */
/* FreeType face user-data token for Cairo's void* user-data slot.  Cairo's
 * callback receives the raw token address; a pointerless allocation lets us
 * pass a token without casting a pointerful FT_Face through void*. */
struct FtFaceToken { int unused; };
struct FtFaceRef {
    struct FtFaceToken *token;
    FT_Face face;
    struct FtFaceRef *_Nullable next;
};
static struct FtFaceRef *_Nullable ft_face_refs;

static void *cairo_face_user_data(FT_Face face)
{
    struct FtFaceToken *tok = calloc(1, sizeof *tok);
    struct FtFaceRef *r = calloc(1, sizeof *r);
    if (!tok || !r) {
        free(tok);
        free(r);
        abort();
    }
    r->token = tok;
    r->face = face;
    r->next = ft_face_refs;
    ft_face_refs = r;
    return (void *)tok;
}

static void ft_face_destroy(void *data)
{
    FT_Face face = NULL;
    struct FtFaceRef *del = NULL, *prev = NULL;
    for (struct FtFaceRef *r = ft_face_refs; r; r = r->next) {
        if ((void *)r->token == data) {
            del = r;
            break;
        }
        prev = r;
    }
    if (del) {
        face = del->face;
        if (prev) prev->next = del->next;
        else ft_face_refs = del->next;
        free(del->token);
        free(del);
    }
    pthread_mutex_lock(&g_ft_lock);
    if (face) FT_Done_Face(face);
    pthread_mutex_unlock(&g_ft_lock);
}

/* Builds a raster font from FreeType/Fontconfig/Cairo legacy handles and raw
 * metric tables. */
static MwFont *_Nullable font_from_match(FcPattern *match, int px_hint, int antialias)
{
    if (!match) return NULL;
    int px = px_hint > 0 ? px_hint : 14;

    FcChar8 *__null_terminated _Nullable file = NULL;
    int index = 0;
    FcPatternGetString(match, FC_FILE, 0, &file);
    FcPatternGetInteger(match, FC_INDEX, 0, &index);
    double mpx = px;
    FcPatternGetDouble(match, FC_PIXEL_SIZE, 0, &mpx);
    MwFont *__single _Nullable f = ((MwFont *__single _Nullable)(calloc(1, sizeof *f)));
    if (!f) { FcPatternDestroy(match); return NULL; }
    f->cache = calloc(1, sizeof *f->cache);
    if (!f->cache) { free(f); FcPatternDestroy(match); return NULL; }
    for (int i = 0; i < 256; i++) f->cache->wcache[i] = -1;
    f->pixel_size = (int)(mpx + 0.5);
    pthread_mutex_lock(&g_ft_lock);
    if (file == NULL || FT_New_Face(g_ft, (const char *)file, index, &f->ft) != 0) {
        /* fallback: default sans */
        if (FT_New_Face(g_ft, "/usr/share/fonts/TTF/DejaVuSans.ttf", 0, &f->ft) != 0) {
            /* last resort: whatever fontconfig has, else give up */
        }
    }
    pthread_mutex_unlock(&g_ft_lock);
    if (f->ft) {
        FT_Set_Pixel_Sizes(f->ft, 0, f->pixel_size);
        f->face = cairo_ft_font_face_create_for_ft_face(f->ft, 0);
        /* cairo can keep the font face (and use the FT_Face) after we drop
         * our reference -- its font caches hold faces past the destroy -- so,
         * as cairo documents, the FT_Face is freed when the face itself is,
         * not by mw_font_destroy. */
        static const cairo_user_data_key_t ft_key;
        if (f->face && cairo_font_face_set_user_data(
                f->face, &ft_key, cairo_face_user_data(f->ft),
                ft_face_destroy) == CAIRO_STATUS_SUCCESS)
            f->ft_owned_by_cairo = true;
    } else {
        f->face = cairo_toy_font_face_create("sans", CAIRO_FONT_SLANT_NORMAL,
                                             CAIRO_FONT_WEIGHT_NORMAL);
    }
    /* A private face at exactly pixel_size, never handed to cairo, so wl_ and
     * XTextWidth metrics are stable and correct. */
    if (file) {
        pthread_mutex_lock(&g_ft_lock);
        if (FT_New_Face(g_ft, (const char *)file, index, &f->ft_m) != 0)
            f->ft_m = NULL;
        pthread_mutex_unlock(&g_ft_lock);
    }
    if (!f->ft_m) f->ft_m = f->ft;   /* fallback: shared face */
    if (f->ft_m) FT_Set_Pixel_Sizes(f->ft_m, 0, f->pixel_size);
    FcPatternDestroy(match);

    /* font matrix carries the size; the CTM is identity (our canvases are
     * 1:1), otherwise the effective size becomes pixel_size * pixel_size. */
    cairo_matrix_t fm, ctm;
    cairo_matrix_init_scale(&fm, f->pixel_size, f->pixel_size);
    cairo_matrix_init_identity(&ctm);
    cairo_font_options_t *__single opt = ((cairo_font_options_t *__single)(cairo_font_options_create()));
    /* Hinting would change glyph advances away from the unhinted metrics we
     * report to the client, causing text to drift/overlap when the client
     * positions runs using XTextWidth.  Keep them consistent. */
    cairo_font_options_set_antialias(opt,
        antialias ? CAIRO_ANTIALIAS_GRAY : CAIRO_ANTIALIAS_NONE);
    cairo_font_options_set_hint_style(opt, CAIRO_HINT_STYLE_NONE);
    cairo_font_options_set_hint_metrics(opt, CAIRO_HINT_METRICS_OFF);
    f->scaled = cairo_scaled_font_create(f->face, &fm, &ctm, opt);
    cairo_font_options_destroy(opt);

    if (f->ft_m && f->ft_m->size) {
        f->ascent  = (int)ceil(f->ft_m->size->metrics.ascender / 64.0);
        f->descent = (int)ceil(-f->ft_m->size->metrics.descender / 64.0);
        int mw = 0;
        for (unsigned ch = 32; ch < 127; ch++) {
            FT_UInt gi = FT_Get_Char_Index(f->ft_m, ch);
            if (!gi) continue;
            if (FT_Load_Glyph(f->ft_m, gi, FT_LOAD_NO_HINTING|FT_LOAD_NO_BITMAP) == 0) {
                int adv = (int)ceil(f->ft_m->glyph->metrics.horiAdvance / 64.0);
                if (adv > mw) mw = adv;
            }
        }
        f->max_width = mw > 0 ? mw : f->pixel_size;
    } else {
        cairo_font_extents_t fe;
        cairo_scaled_font_extents(f->scaled, &fe);
        f->ascent  = (int)ceil(fe.ascent);
        f->descent = (int)ceil(fe.descent);
        f->max_width = (int)ceil(fe.max_x_advance);
    }
    if (f->max_width <= 0) f->max_width = f->pixel_size;
    return f;
}

/* Builds a Fontconfig match pattern from a legacy C string pattern. */
MwFont *_Nullable mw_font_create(const char *__null_terminated _Nullable pattern,
                                 int pixel_size_hint)
{
    if (mw_raster_init() < 0) return NULL;
    char family[256]; int px = 0;
    parse_xlfd(pattern, family, sizeof family, &px);
    bool fixed_core = family[0] && (strcasecmp(family, "fixed") == 0 ||
                                    strcasecmp(family, "6x13") == 0 ||
                                    strcasecmp(family, "cursor") == 0);
    bool fixed_bitmap = family[0] && (strcasecmp(family, "fixed") == 0 ||
                                      strcasecmp(family, "6x13") == 0);
    if (fixed_core)
        px = 9;   /* Xorg's built-in 6x13 core fixed advance/height metrics */
    if (px <= 0) px = pixel_size_hint > 0 ? pixel_size_hint : 14;
    if (MW_TRACE())
        fprintf(stderr, "MW: font '%s' -> family='%s' px=%d\n",
                pattern ? pattern : "(null)", family, px);
    FcPattern *__single pat = ((FcPattern *__single)(FcPatternCreate()));
    if (family[0] && strcasecmp(family, "fixed") == 0) {
        char *__null_terminated _Nullable fam = strdup("monospace");
        if (fam) {
            FcPatternAddString(pat, FC_FAMILY, (const FcChar8 *)fam);
            free(fam);
        }
    } else if (family[0]) {
        char *__null_terminated _Nullable fam =
            mw_strdup_bounded(family, sizeof family);
        if (fam) {
            FcPatternAddString(pat, FC_FAMILY, (const FcChar8 *)fam);
            free(fam);
        }
    }
    FcPatternAddDouble(pat, FC_PIXEL_SIZE, (double)px);
    FcPatternAddBool(pat, FC_SCALABLE, FcTrue);
    /* The built-in Xorg fixed font is a 1-bit bitmap, so keep core fixed
     * glyphs un-antialiased; other emulated core fonts default to grayscale
     * antialiasing unless MW_NO_AA=1 is set. */
    int aa = fixed_core ? 0 : (mw_getenv("MW_NO_AA") ? 0 : 1);
    MwFont *__single _Nullable f = font_from_match(font_match(pat), px, aa);
    if (f && fixed_bitmap) {
        f->fixed_bitmap = true;
        f->ascent = 11;
        f->descent = 2;
        f->max_width = 6;
    }
    return f;
 }

/* The Xft path: match the caller's own fontconfig pattern so weight, slant and
 * family are honoured, and keep grayscale smoothing on. */
/* Duplicates/creates a fontconfig pattern from a legacy const void* handle. */
static FcPattern *_Nullable fc_pattern_dup(const FcPattern *_Nullable fcpat)
{
    if (!fcpat) return FcPatternCreate();
    return FcPatternDuplicate(fcpat);
}

MwFont *_Nullable mw_font_create_fc(const FcPattern *_Nullable fcpat, int pixel_size_hint, int antialias)
{
    if (mw_raster_init() < 0) return NULL;
    FcPattern *_Nullable pat = fc_pattern_dup(fcpat);
    if (!pat) return NULL;
    double have = 0;
    if (FcPatternGetDouble(pat, FC_PIXEL_SIZE, 0, &have) != FcResultMatch &&
        pixel_size_hint > 0)
        FcPatternAddDouble(pat, FC_PIXEL_SIZE, (double)pixel_size_hint);
    return font_from_match(font_match(pat), pixel_size_hint, antialias);
 }

/* Releases Cairo/FreeType font handles through their legacy C lifetime APIs. */
void mw_font_destroy(MwFont *f)
{
    if (!f) return;
    if (f->scaled) cairo_scaled_font_destroy(f->scaled);
    if (f->face)   cairo_font_face_destroy(f->face);
    pthread_mutex_lock(&g_ft_lock);
    if (f->ft_m && f->ft_m != f->ft) FT_Done_Face(f->ft_m);
    if (f->ft && !f->ft_owned_by_cairo) FT_Done_Face(f->ft);
    pthread_mutex_unlock(&g_ft_lock);
    free(f->cache);
    free(f);
}

int mw_font_ascent(const MwFont *f)    {  return f ? f->ascent : 0;  }
int mw_font_descent(const MwFont *f)   {  return f ? f->descent : 0;  }
int mw_font_max_width(const MwFont *f) {  return f ? f->max_width : 0;  }

/* Metrics are computed with the TrueType hinting bytecode disabled: it is a
 * significant cost (and needless) for advance widths, and some fonts run it
 * very slowly. Rendering still uses cairo/FreeType with normal hinting. */
/* Loads a FreeType glyph for metrics without hinting. */
static int ft_load_metrics(const MwFont *f, unsigned int ch)
{
    if (!f || !f->ft_m) return 0;
    FT_Face face = f->ft_m;
    if (!face) return 0;
    FT_UInt gi = ft_char_index(face, (FT_ULong)ch);
    if (!gi) return 0;
    return ft_load_glyph(face, gi, FT_LOAD_NO_HINTING | FT_LOAD_NO_BITMAP) == 0;
 }

/* Computes/loads a FreeType glyph advance and caches it in the raw wcache
 * table. */
int mw_font_char_width(const MwFont *f, unsigned int ch)
{
    if (f && f->fixed_bitmap) return 6;
    if (!f || !f->ft_m || !f->cache) return 0;
    if (ch < 256 && f->cache->wcache[ch] >= 0) return f->cache->wcache[ch];
    int adv = 0;
    FT_Face face = f->ft_m;
    if (face && ft_load_metrics(f, ch))
        adv = (int)ceil(face->glyph->metrics.horiAdvance / 64.0);
    if (ch < 256) f->cache->wcache[ch] = adv;
    return adv;
 }

/* Queries a FreeType character index. */
int mw_font_char_index(const MwFont *f, unsigned int ch)
{
    const MwFont *__single m = ((const MwFont *__single)(f));
    if (!m || !m->ft_m) return 0;
    FT_Face face = m->ft_m;
    return face ? (int)ft_char_index(face, ch) : 0;
 }

struct FT_FaceRec_ *_Nullable mw_font_ft_face(const MwFont *f)
{
    return f ? f->ft_m : NULL;
}

/* Loads FreeType glyph metrics and caches the advance in wcache. */
void mw_font_char_metrics(const MwFont *f, unsigned int ch,
                          int *width, int *lbearing, int *rbearing)
{
    int adv = 0, lb = 0, rb = 0;
    FT_Face face = f ? f->ft_m : NULL;
    if (face && f && f->cache && ft_load_metrics(f, ch)) {
        double dadv = face->glyph->metrics.horiAdvance / 64.0;
        double bx   = face->glyph->metrics.horiBearingX / 64.0;
        double bw   = face->glyph->metrics.width / 64.0;
        adv = (int)ceil(dadv);
        lb  = (int)floor(bx);
        rb  = (int)ceil(dadv - bx - bw);
    }
    if (ch < 256 && f && f->cache) f->cache->wcache[ch] = adv;
    if (width)    *width = adv;
    if (lbearing) *lbearing = lb;
    if (rbearing) *rbearing = rb;
 }

int mw_font_text_width_utf8(const MwFont *f,
                            const char *__sized_by(len) s, int len)
{
    const MwFont *m = f;
    if (!m || !s) return 0;
    int n = len < 0 ? (int)strlen(s) : len;
    int total = 0, i = 0;
    while (i < n) {
        unsigned int ch = (unsigned char)s[i++];
        if (ch >= 0xF0 && i + 2 < n) { ch = ((ch & 7) << 18) | ((((unsigned char)s[i]&0x3F)<<12) | (((unsigned char)s[i+1]&0x3F)<<6) | ((unsigned char)s[i+2]&0x3F)); i += 3; }
        else if (ch >= 0xE0 && i + 1 < n) { ch = ((ch & 0xF) << 12) | (((unsigned char)s[i]&0x3F)<<6) | ((unsigned char)s[i+1]&0x3F); i += 2; }
        else if (ch >= 0xC0 && i < n) { ch = ((ch & 0x1F) << 6) | ((unsigned char)s[i]&0x3F); i += 1; }
        total += mw_font_char_width(m, ch);
    }
    return total;
 }

void mw_set_font(MwCanvas *c, MwFont *f)
{
    if (!f || !f->scaled) return;
    cairo_set_scaled_font(c->cr, f->scaled);
 }

/* Decode one UTF-8 character; returns its length in bytes. */
/* Decodes one UTF-8 character by raw byte indexing. */
static int utf8_next(const char *__sized_by(len) s _Noescape, int len, int i, unsigned int *cp)
{
    if (i < 0 || i >= len) { *cp = 0; return 0; }
    unsigned char b = (unsigned char)s[i];
    int n = 1;
    unsigned int v;

    if (b >= 0xF0) { n = 4; v = b & 0x07u; }
    else if (b >= 0xE0) { n = 3; v = b & 0x0Fu; }
    else if (b >= 0xC0) { n = 2; v = b & 0x1Fu; }
    else { *cp = b; return 1; }
    if (i + n > len) { *cp = b; return 1; }
    for (int k = 1; k < n; k++)
        v = (v << 6) | ((unsigned char)s[i + k] & 0x3Fu);
    *cp = v;
    return n;
 }

/* Draw positioned glyphs.  Under a raster op or a partial plane mask the
 * glyphs' outlines become coverage and the op is applied to the covered
 * pixels, as for any other shape (cairo's operators only approximate the
 * bitwise ones and blend antialiased edges). */
/* Draws a raw Cairo glyph array either directly or through outline
 * coverage. */
static void show_glyph_array(MwCanvas *c, cairo_glyph_t *__counted_by_or_null(n) g, int n)
{
    if (n <= 0) return;
    if (!canvas_uses_rop(c)) { cairo_draw_glyphs(c->cr, g, n, false); return; }
    cairo_fill_rule_t fr = cairo_get_fill_rule(c->cr);
    cairo_set_fill_rule(c->cr, CAIRO_FILL_RULE_WINDING);   /* outline rule */
    cairo_new_path(c->cr);
    cairo_draw_glyphs(c->cr, g, n, true);
    rop_solid(c, false);
    cairo_set_fill_rule(c->cr, fr);
 }

/* Builds a Cairo glyph array from UTF-8 text and FreeType glyph indices. */
void mw_show_utf8(MwCanvas *c, MwFont *f, const char *__sized_by(len) s _Noescape,
                  int len, int x, int y)
{
    if (!c || !f || !s) return;

    if (f->fixed_bitmap) {
        /* The core X11 fixed font is one-bit 6x13 glyphs.  Emit each set
         * glyph pixel as an exact 1x1 integer path so the result matches the
         * Xorg server's core text scanlines, including under raster ops. */
        int slen_fixed = (int)utf8_input_len(s, len);
        double px_fixed = x;
        cairo_new_path(c->cr);
        for (int i = 0; i < slen_fixed; ) {
            unsigned int cp = 0;
            int n = utf8_next(s, slen_fixed, i, &cp);
            if (n <= 0) break;
            if (cp < 256) {
                const unsigned char *rows = mw_fixed6x13_rows[cp];
                for (int row = 0; row < 13; row++) {
                    unsigned char bits = rows[row];
                    for (int col = 0; col < 6; col++) {
                        if (bits & (0x80u >> col))
                            cairo_rectangle(c->cr, px_fixed + col,
                                            (double)(y - 11 + row), 1.0, 1.0);
                    }
                }
            }
            px_fixed += 6.0;
            i += n;
        }
        mw_fill_path(c);
        return;
    }

    if (f->scaled) cairo_set_scaled_font(c->cr, f->scaled);
    else { cairo_set_font_face(c->cr, f->face); cairo_set_font_size(c->cr, f->pixel_size); }
    int slen = (int)utf8_input_len(s, len);

    /* Advance one character at a time using the same width XTextWidth()
     * reports.  Letting cairo lay out the whole string itself drifts from that
     * width (cairo uses unhinted advances, XTextWidth rounds each character
     * up), and Motif places the text cursor and its erase boxes from
     * XTextWidth -- so the cursor drifted and deleting a character could leave
     * it behind on screen.
     *
     * The positions are therefore computed here and handed to cairo as one
     * glyph array.  Drawing with one cairo_show_text per character was correct
     * but far too slow: a full-window repaint (which is what a resize causes)
     * issued thousands of calls and blocked the application for seconds. */
    cairo_glyph_t stack_glyphs[256];
    bool heap_glyphs = slen > (int)(sizeof stack_glyphs / sizeof stack_glyphs[0]);
    cairo_glyph_t *__bidi_indexable glyphs = NULL;
    if (heap_glyphs) {
        if ((size_t)slen > SIZE_MAX / sizeof *glyphs) return;
        glyphs = malloc(sizeof *glyphs * (size_t)slen);
    } else {
        _Slice(cairo_glyph_t, gview, stack_glyphs, 0,
               sizeof stack_glyphs / sizeof stack_glyphs[0]);
        (void)gview_n;
        glyphs = gview;
    }
    if (!glyphs) return;
    int ng = 0;
    double px = x;
    for (int i = 0; i < slen; ) {
        unsigned int cp = 0;
        int n = utf8_next(s, slen, i, &cp);
        if (f->ft_m) {
            FT_UInt gi = ft_char_index(f->ft_m, cp);
            if (gi != 0) {
                glyphs[(size_t)ng].index = gi;
                glyphs[(size_t)ng].x = px;
                glyphs[(size_t)ng].y = y;
                ng++;
            }
        }
        px += mw_font_char_width(f, cp);
        i += n;
    }
    show_glyph_array(c, glyphs, ng);
    if (heap_glyphs) free(glyphs);
 }

/* Builds a Cairo glyph array from raw glyph-index and coordinate arrays. */
void mw_show_glyphs(MwCanvas *c, MwFont *f,
                    const unsigned int *__counted_by_or_null(n) glyphs,
                    const int *__counted_by_or_null(n) xs,
                    const int *__counted_by_or_null(n) ys, int n)
{
    if (!c || !f || !glyphs || n <= 0) return;
    if (f->scaled) cairo_set_scaled_font(c->cr, f->scaled);
    else { cairo_set_font_face(c->cr, f->face); cairo_set_font_size(c->cr, f->pixel_size); }

    cairo_glyph_t stack_glyphs[256];
    bool heap_g = n > (int)(sizeof stack_glyphs / sizeof stack_glyphs[0]);
    cairo_glyph_t *__bidi_indexable g = NULL;
    if (heap_g) {
        if ((size_t)n > SIZE_MAX / sizeof *g) return;
        g = malloc(sizeof *g * (size_t)n);
    } else {
        _Slice(cairo_glyph_t, gview, stack_glyphs, 0,
               sizeof stack_glyphs / sizeof stack_glyphs[0]);
        (void)gview_n;
        g = gview;
    }
    if (!g) return;
    int ng = 0;
    for (int i = 0; i < n; i++) {
        if (glyphs[i] == 0) continue;      /* glyph 0 is .notdef */
        g[(size_t)ng].index = glyphs[i];
        g[(size_t)ng].x = xs ? xs[i] : 0.0;
        g[(size_t)ng].y = ys ? ys[i] : 0.0;
        ng++;
    }
    show_glyph_array(c, g, ng);
    if (heap_g) free(g);
 }
