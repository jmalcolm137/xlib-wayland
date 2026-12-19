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
cairo_surface_t *cairo_image_surface_create_for_data(
    unsigned char *__sized_by_or_null((size_t)stride * height) data,
    cairo_format_t format, int width, int height, int stride);
struct _cairo_rectangle_list {
    cairo_status_t status;
    cairo_rectangle_t *__counted_by(num_rectangles) rectangles;
    int num_rectangles;
};
cairo_rectangle_list_t *_Nullable
cairo_copy_clip_rectangle_list(cairo_t *cr);
void cairo_rectangle_list_destroy(cairo_rectangle_list_t *_Nullable list);
void cairo_set_dash(cairo_t *cr,
                    const double *__counted_by_or_null(num_dashes) dashes,
                    int num_dashes, double offset);
void cairo_get_dash(cairo_t *cr, double *dashes, double *offset);
void cairo_append_path(cairo_t *cr, const cairo_path_t *path);
void cairo_path_destroy(cairo_path_t *path);
cairo_status_t cairo_font_face_set_user_data(cairo_font_face_t *font_face,
    const cairo_user_data_key_t *key, void *user_data,
    cairo_destroy_func_t destroy);
#endif
