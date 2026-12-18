/* Safe C contracts for stdlib helpers used by checked code. */
#include_next <stdlib.h>
#ifdef __SAFE_C__
#pragma clang safe_c types
char *_Nullable mkdtemp(char *__null_terminated template_path _Noescape);
char *_Nullable secure_getenv(const char *__null_terminated name);
#endif
