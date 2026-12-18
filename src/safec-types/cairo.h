/* Safe C contracts for Cairo entry points called from checked raster code. */
#include_next <cairo.h>
#ifdef __SAFE_C__
#pragma clang safe_c types
void cairo_show_glyphs(cairo_t *cr,
                       const cairo_glyph_t *__counted_by(num_glyphs) glyphs,
                       int num_glyphs);
void cairo_glyph_path(cairo_t *cr,
                      const cairo_glyph_t *__counted_by(num_glyphs) glyphs,
                      int num_glyphs);
#endif
