/* Safe C contracts for the POSIX per-thread locale API.
 *
 * Safe C rejects setlocale() itself (it changes every thread's locale), but
 * newlocale()/uselocale() operate on one thread and can be checked.  The
 * annotations say what POSIX guarantees: the locale string is NUL-terminated
 * and borrowed for the call, newlocale returns a null locale_t on failure,
 * and the caller owns the result it frees with freelocale. */
#include_next <locale.h>
#ifdef __SAFE_C__
#pragma clang safe_c types
locale_t newlocale(int category_mask,
                   const char *__null_terminated _Nullable locale,
                   locale_t base);
locale_t uselocale(locale_t locale);
void freelocale(locale_t locale);
#endif
