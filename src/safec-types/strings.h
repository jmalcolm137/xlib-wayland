/* Safe C contracts for the case-insensitive string helpers used here. */
#include_next <strings.h>
#ifdef __SAFE_C__
#pragma clang safe_c types
int strcasecmp(const char *__null_terminated s1,
               const char *__null_terminated s2);
int strncasecmp(const char *__null_terminated s1,
                const char *__null_terminated s2, size_t n);
#endif
