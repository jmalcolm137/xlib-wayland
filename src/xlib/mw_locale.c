/* mw_locale.c — read-only locale query for Xlib compatibility.
 *
 * Safe C accepts the read-only setlocale(category, NULL) query (its
 * diagnostic about changing locale applies to setting forms); the returned
 * static locale name is retagged as a NUL-terminated string through the
 * shared audited string view builder in mw_safe.h, so this file contains no
 * escape block of its own.  XLocaleOfIM() and the xkbcommon compose table
 * observe the locale an application set with libc setlocale(); locale
 * setting for tests uses the checked per-thread newlocale/uselocale helper. */
#include "mw_safe.h"

char *__null_terminated _Nullable mw_current_locale(int category)
{
    /* Read-only query; the checked ABI view retags the returned static name. */
    const char *raw = setlocale(category, NULL);
    if (!raw) return NULL;
    return mw_abi_views((uintptr_t)raw, 0, false).term_str;
}
