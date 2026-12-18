/* Safe C contracts for FreeType helpers called from checked Cairo code. */
#include_next <cairo-ft.h>
#ifdef __SAFE_C__
#pragma clang safe_c types
FT_UInt FT_Get_Char_Index(FT_Face face, FT_ULong charcode);
FT_Error FT_Load_Glyph(FT_Face face, FT_UInt glyph_index,
                       FT_Int32 load_flags);
FT_Error FT_Done_Face(FT_Face face);
FT_Error FT_New_Face(FT_Library library,
                     const char *__null_terminated filepath,
                     FT_Long face_index, FT_Face *aface);
FT_Error FT_Set_Pixel_Sizes(FT_Face face, FT_UInt pixel_width,
                            FT_UInt pixel_height);
cairo_font_face_t *cairo_ft_font_face_create_for_ft_face(FT_Face face,
                                                        int load_flags);
#endif
