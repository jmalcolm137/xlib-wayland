/* mw_locale.c — read-only locale query for Xlib compatibility.
 *
 * Safe C rejects every checked call to setlocale(): its diagnostic says the
 * function "changes the locale every thread is using; use a small function
 * marked with the Safe C escape attribute that sets it before threads start;
 * 'setlocale(category, NULL)' reads it".  Its types-file mechanism also
 * refuses to redeclare setlocale.  XLocaleOfIM() and the xkbcommon compose
 * table must observe a locale that an application set with libc setlocale(),
 * and returning a guess from the environment would change public Xlib
 * behaviour, so the single read-only query stays in the one audited escape
 * block below.  Locale *setting* for tests uses the checked per-thread
 * newlocale/uselocale helper in mw_safe.h instead of setlocale. */
#include "mw_safe.h"

char *__null_terminated _Nullable mw_current_locale(int category)
{
    char *__null_terminated _Nullable loc = NULL;
    __unsafe {
        const char *raw = setlocale(category, NULL);
        if (raw)
            loc = __unsafe_forge_null_terminated(char *, (void *)(uintptr_t)raw);
    }
    return loc;
}
