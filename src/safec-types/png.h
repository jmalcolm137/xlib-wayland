/* Safe C contract for libpng simplified image write. */
#include_next <png.h>
#ifdef __SAFE_C__
#pragma clang safe_c types
int png_image_write_to_file(png_imagep image,
                            const char *__null_terminated file,
                            int convert_to_8bit,
                            const void *buffer,
                            png_int_32 row_stride,
                            const void *_Nullable colormap);
#endif
