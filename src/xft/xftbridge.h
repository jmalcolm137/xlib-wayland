/* xftbridge.h — the interface between the Xft shim (libXft) and the raster
 * font/canvas machinery inside libX11.
 *
 * Xft is a separate library from Xlib in a real system, and here too: the Xft
 * shim is built as libXft.so.2 next to the shim.  It needs to rasterise text
 * with the same FreeType/fontconfig/cairo path the shim already uses, so the
 * few operations it needs are exported from libX11 under mw_xft_* names.  The
 * font handle stays opaque (void *) to keep libXft free of shim internals.
 */
#ifndef MW_XFT_BRIDGE_H
#define MW_XFT_BRIDGE_H

#pragma GCC visibility push(default)
#include <X11/Xlib.h>

struct MwFont;
struct FT_FaceRec_;
struct _FcPattern;

/* Open a font from a fontconfig pattern (the pattern is not consumed).
 * antialias enables grayscale smoothing. */
struct MwFont *_Nullable mw_xft_font_open(const struct _FcPattern *_Nullable fc_pattern,
                                         int pixel_size_hint, int antialias);
void  mw_xft_font_close(struct MwFont *font);

int   mw_xft_ascent      (const struct MwFont *font);
int   mw_xft_descent     (const struct MwFont *font);
int   mw_xft_max_advance (const struct MwFont *font);
int   mw_xft_char_width  (const struct MwFont *font, unsigned int ucs4);
int   mw_xft_text_width  (const struct MwFont *font,
                          const char *__sized_by(len) utf8, int len);
unsigned int mw_xft_char_index(const struct MwFont *font, unsigned int ucs4);
struct FT_FaceRec_ *_Nullable mw_xft_face(const struct MwFont *font);

/* Draw UTF-8 text at baseline (x,y) in the given ARGB colour, clipped to
 * `clip` (nclip rectangles, already in drawable coordinates) when non-NULL. */
void  mw_xft_draw_utf8(Display *dpy, Drawable dr, struct MwFont *font, int x, int y,
                       const char *__sized_by(len) utf8, int len,
                       unsigned int argb,
                       const XRectangle *__counted_by_or_null(nclip) _Nullable clip,
                       int nclip);

/* Draw a run of FreeType glyph indices (from the same face as
 * mw_xft_char_index) at explicit baselines xs/ys. */
void  mw_xft_draw_glyphs(Display *dpy, Drawable dr, struct MwFont *font,
                         const unsigned int *__counted_by(n) glyphs,
                         const int *__counted_by(n) xs,
                         const int *__counted_by(n) ys, int n,
                         unsigned int argb,
                         const XRectangle *__counted_by_or_null(nclip) _Nullable clip,
                         int nclip);

/* Fill a rectangle in the given ARGB colour, with the same clip handling. */
void  mw_xft_fill_rect(Display *dpy, Drawable dr, int x, int y,
                       unsigned int w, unsigned int h, unsigned int argb,
                       const XRectangle *__counted_by_or_null(nclip) _Nullable clip,
                       int nclip);

/* Render-level helpers (for the Xft*Render entry points): process any pending
 * Render requests (the shim drains them lazily, but these entry points look the
 * Picture up immediately), then the drawable behind a Picture, and a solid
 * fill's colour as rgba[4].  Return non-zero on success. */
void  mw_render_finish(Display *dpy);
int   mw_render_picture_drawable(Display *dpy, XID picture, unsigned long *drawable);
int   mw_render_picture_solid(Display *dpy, XID picture, unsigned short rgba[4]);
#pragma GCC visibility pop

#endif
