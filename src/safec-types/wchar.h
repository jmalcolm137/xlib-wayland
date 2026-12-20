/* Safe C contracts for wide-string helpers used by checked code. */
#include_next <wchar.h>
#ifdef __SAFE_C__
#pragma clang safe_c types
int wcscmp(const wchar_t *__null_terminated s1,
           const wchar_t *__null_terminated s2);
size_t wcslen(const wchar_t *__null_terminated s);
#endif
