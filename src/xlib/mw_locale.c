/* mw_locale.c — read-only locale query for Xlib compatibility.
 *
 * Safe C rejects every checked call to setlocale() and its types-file
 * mechanism refuses to redeclare setlocale.  Its diagnostic says the
 * function "changes the locale every thread is using; use a small function
 * marked with the Safe C escape attribute that sets it before threads start;
 * 'setlocale(category, NULL)' reads it".  XLocaleOfIM() is a public Xorg
 * libX11 API and the xkbcommon compose table must observe a locale an
 * application set with libc setlocale(); returning an environment guess
 * would change public Xlib behaviour, so this read-only query is the only
 * way to preserve API behaviour and stays in the one audited escape block.
 * Locale *setting* for tests uses the checked per-thread newlocale/uselocale
 * helper in mw_safe.h instead of setlocale. */
#include "mw_safe.h"

char *__null_terminated _Nullable mw_current_locale(int category)
{
    char *__null_terminated _Nullable loc = NULL;
    /* Read-only setlocale(category,NULL) query required for public XLocaleOfIM; Safe C rejects setlocale contracts (see file header). */
    __unsafe {
        const char *raw = setlocale(category, NULL);
        if (raw)
            loc = __unsafe_forge_null_terminated(char *, (void *)(uintptr_t)raw);
    }
    return loc;
}
