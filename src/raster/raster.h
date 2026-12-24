/* raster.h — backend-neutral drawing interface for Motif/Wayland.
 *
 * No cairo/Skia/pixman types may leak through this header.  The shipped
 * backend is cairo (raster_cairo.c); an alternative backend (e.g. Skia) is a
 * single additional translation unit implementing exactly these symbols.
 *
 * All surfaces are 32-bit ARGB, premultiplied, native-endian (== wl_shm
 * ARGB8888) unless documented otherwise.
 */
#ifndef MW_RASTER_H
#define MW_RASTER_H

#include <stdint.h>
#include <stddef.h>
#pragma GCC visibility push(default)
#include <X11/Xlib.h>   /* for XRectangle / XPoint in the API */
#pragma GCC visibility pop

typedef struct MwSurface MwSurface;
typedef struct MwCanvas  MwCanvas;
typedef struct MwFont    MwFont;
struct FT_FaceRec_;

/* ---------------------------------------------------------------- surfaces */

/* Allocate a new surface owning its pixel memory. */
MwSurface *_Nullable mw_surface_create(int w, int h);

/* HiDPI variants.  w/h and all coordinates passed to the canvas API stay in
 * logical (application) units; the backing store is scale times larger and the
 * cairo device scale is set, so glyphs, lines and arcs are rasterised at
 * physical resolution and the compositor presents them 1:1 instead of stretching
 * a low-resolution buffer.  scale < 1 is treated as 1, i.e. identical to the
 * plain constructor.  For the _for_data variant the caller's memory holds
 * (w*scale) x (h*scale) physical pixels and `stride` is the physical row pitch
 * in bytes. */
MwSurface *_Nullable mw_surface_create_scaled(int w, int h, int scale);
MwSurface *_Nullable mw_surface_create_for_data_scaled(
    uint32_t *__counted_by_or_null(words) _Nullable data, size_t words,
    int w, int h, int stride, int scale);

void mw_surface_destroy(MwSurface *s);

int  mw_surface_width(const MwSurface *s);   /* logical */
int  mw_surface_height(const MwSurface *s);  /* logical */
int  mw_surface_stride(const MwSurface *s);  /* physical row pitch, bytes */
int  mw_surface_scale(const MwSurface *s);   /* device scale, >= 1 */

/* Checked pixel views of the surface's backing storage. */
uint32_t *__bidi_indexable _Nullable mw_surface_px_mut(MwSurface *s);
const uint32_t *__bidi_indexable _Nullable mw_surface_px_view(const MwSurface *s);

/* Fill the whole surface with a pixel. */
void mw_surface_clear(MwSurface *s, uint32_t argb);

/* Write the surface to a PNG (debugging). */
void mw_surface_write_png(MwSurface *s, const char *path);

/* Signal that the pixel backing store was written to directly. */
void mw_surface_mark_dirty(MwSurface *s);
/* Flush any pending backend drawing before reading the pixel backing store. */
void mw_surface_flush(MwSurface *s);

/* ---------------------------------------------------------------- canvases */

/* Begin drawing.  Pushes a saved state and installs the given clip (in
 * surface coordinates).  Region is copied by the backend. */
MwCanvas *_Nullable mw_canvas_begin(MwSurface *s, const XRectangle *_Nullable clip,
                                    int nclip, int clip_x_origin, int clip_y_origin);
void mw_canvas_end(MwCanvas *c);

/* GC state. */
void mw_set_operator(MwCanvas *c, int gx_function);
void mw_set_source_argb(MwCanvas *c, uint32_t argb);
void mw_set_background_argb(MwCanvas *c, uint32_t argb);
void mw_set_line(MwCanvas *c, int width, int line_style, int cap, int join,
                 int dash_offset,
                 const char *__counted_by_or_null(ndash) _Nullable dashes,
                 int ndash);
void mw_set_fill(MwCanvas *c, int fill_style, int fill_rule, int arc_mode);
/* The GC plane mask: only these bits of the destination change. */
void mw_set_plane_mask(MwCanvas *c, unsigned long plane_mask);

/* Clip management, in drawable coordinates. */
void mw_clip_rects(MwCanvas *c, const XRectangle *__counted_by(n) r, int n,
                   int x_org, int y_org);
void mw_clip_mask(MwCanvas *c, MwSurface *mask, int x_org, int y_org);
/* Save/restore canvas state and intersect additional clip rects (used by the
 * window-tree compositor so a single canvas spans the whole frame). */
void mw_canvas_save(MwCanvas *c);
void mw_canvas_restore(MwCanvas *c);
void mw_canvas_clip_rect(MwCanvas *c, int x, int y, int w, int h);
void mw_canvas_clip_rects_intersect(MwCanvas *c,
                                    const XRectangle *__counted_by(n) r, int n,
                                    int x_org, int y_org);
void mw_canvas_blit_over(MwCanvas *dst, MwSurface *src, int dx, int dy,
                         int w, int h);

/* Paint the current clip region with the source. */
void mw_paint(MwCanvas *c);

/* Fill / stroke the current path with the current source/operator. */
void mw_fill_path(MwCanvas *c);
void mw_stroke_path(MwCanvas *c);
/* Offset subsequently constructed path coordinates by half a pixel, to match
 * X's integer pixel grid for odd-width stroked lines. */
void mw_set_snap(MwCanvas *c, int on);
/* Fill the current path with a stipple (FillStippled/FillOpaqueStippled:
 * bit 0 of each pixel selects fg, else nothing/bg) or a tile (FillTiled). */
void mw_fill_pattern(MwCanvas *c, MwSurface *pat, int x_origin, int y_origin,
                     int fill_style, uint32_t fg, uint32_t bg);

/* ------------------------------------------------------------------- paths */

void mw_rect(MwCanvas *c, double x, double y, double w, double h);
/* XArc semantics: x,y,w,h is the bounding box, angles in 1/64 degrees CCW from
 * +x axis, a2 is the sweep.  mode is ArcPieSlice/ArcChord. */
void mw_arc(MwCanvas *c, double x, double y, double w, double h,
            double a1, double a2, int mode);
/* relative != 0 => each point is relative to the previous (polyline). */
void mw_polygon(MwCanvas *c, const XPoint *__counted_by_or_null(n) pts, int n, int relative, int filled);
void mw_segments(MwCanvas *c, const XSegment *__counted_by_or_null(n) seg, int n);
void mw_rects(MwCanvas *c, const XRectangle *__counted_by_or_null(n) r, int n, int filled);

/* ------------------------------------------------------------------ pixels */

/* XCopyArea.  src is sampled at (sx,sy) and written at (dx,dy) for w*h. */
void mw_canvas_copy(MwCanvas *dst, MwSurface *src, int sx, int sy,
                    int dx, int dy, int w, int h);

/* XPutImage: blit an existing ARGB surface (img) into dst. */
void mw_canvas_put_image(MwCanvas *c, MwSurface *img, int dx, int dy,
                         int sx, int sy, int w, int h);

/* XCopyPlane: copy one bitplane of src (bit) into dst using fg/bg. */
void mw_canvas_copy_plane(MwCanvas *c, MwSurface *src, int sx, int sy,
                          int dx, int dy, int w, int h, int bit,
                          uint32_t fg, uint32_t bg);

/* Store a clipping result (XGetImage) — copy surface pixels out. */
void mw_surface_get(MwSurface *s, int x, int y, int w, int h,
                    uint32_t *__bidi_indexable out, int out_stride_px);

/* -------------------------------------------------------------------- fonts */

/* Create a font from an XLFD/Fontconfig pattern (nullable => default). */
MwFont *_Nullable mw_font_create(const char *__null_terminated _Nullable pattern,
                                 int pixel_size_hint);
/* Create a font from a fontconfig pattern (the Xft path).  antialias enables
 * grayscale smoothing; the X core-font path leaves it off so glyph advances
 * stay consistent with the metrics reported through XTextWidth. */
struct _FcPattern;
MwFont *_Nullable mw_font_create_fc(const struct _FcPattern *_Nullable fc_pattern,
                                    int pixel_size_hint, int antialias);
void    mw_font_destroy(MwFont *f);

/* Metrics. */
int mw_font_ascent(const MwFont *f);
int mw_font_descent(const MwFont *f);
int mw_font_max_width(const MwFont *f);
int mw_font_char_width(const MwFont *f, unsigned int ch); /* ch is a UCS-4 code */
/* Fetch width, lbearing, and rbearing in a single FreeType glyph load. */
void mw_font_char_metrics(const MwFont *f, unsigned int ch,
                          int *width, int *lbearing, int *rbearing);
/* FreeType glyph index for a UCS-4 code, and the underlying face (for Xft). */
int mw_font_char_index(const MwFont *f, unsigned int ch);
struct FT_FaceRec_ *_Nullable mw_font_ft_face(const MwFont *f);
/* Advance for a UTF-8 buffer. */
int mw_font_text_width_utf8(const MwFont *f,
                            const char *__sized_by(len) s, int len);

void mw_set_font(MwCanvas *c, MwFont *f);
/* Draw UTF-8 text at baseline (x,y). */
/* The largest raster-op coverage mask allocated so far, in bytes (tests). */
extern _Atomic size_t mw_rop_mask_peak;
void mw_show_utf8(MwCanvas *c, MwFont *f, const char *__sized_by(len) s _Noescape,
                  int len, int x, int y);

/* Draw a run of FreeType glyph indices at explicit baselines.  `glyphs` are
 * indices from the same face as mw_font_char_index(); `xs`/`ys` are length n.
 * This is the glyph-level path Xft's XftDrawGlyphSpec and friends need. */
void mw_show_glyphs(MwCanvas *c, MwFont *f,
                    const unsigned int *__counted_by_or_null(n) glyphs,
                    const int *__counted_by_or_null(n) xs,
                    const int *__counted_by_or_null(n) ys, int n);

/* Initialise/teardown any backend-global state. */
int  mw_raster_init(void);

/* Backend escape hatch for the Render extension: the native cairo surface
 * behind a MwSurface, or NULL when no surface exists.  The Render extension
 * is itself a rasteriser, so render.c translates Render's Composite/Fill/
 * Glyph/Trap operations onto cairo through this typed accessor and the
 * drawing helpers above. */
struct _cairo_surface;
struct _cairo_surface *_Nullable mw_surface_cairo(MwSurface *s);

#endif /* MW_RASTER_H */
