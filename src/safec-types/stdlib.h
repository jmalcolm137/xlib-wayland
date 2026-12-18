/* Safe C contracts for stdlib helpers used by checked code. */
#include_next <stdlib.h>
#ifdef __SAFE_C__
#pragma clang safe_c types
char *_Nullable mkdtemp(char *__null_terminated template_path _Noescape);
char *_Nullable secure_getenv(const char *__null_terminated name);
size_t mbstowcs(wchar_t *__sized_by_or_null(n) dst,
                const char *__null_terminated src, size_t n);
#endif
