/* Safe C contracts for FreeType helpers called from checked Cairo code. */
#include_next <cairo-ft.h>
#ifdef __SAFE_C__
#pragma clang safe_c types
FT_UInt FT_Get_Char_Index(FT_Face face, FT_ULong charcode);
FT_Error FT_Load_Glyph(FT_Face face, FT_UInt glyph_index,
                       FT_Int32 load_flags);
FT_Error FT_Done_Face(FT_Face face);
#endif
