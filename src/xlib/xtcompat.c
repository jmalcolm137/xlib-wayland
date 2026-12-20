/* xtcompat.c — small compatibility symbols that upstream libraries expect
 * but modern upstream no longer provides.
 *
 * `XVaCreateNestedList` was an Xlib/Xt helper (an X11R5-era entry point) that
 * built an `ArgList` from varargs.  It was removed from modern libXt, but Open
 * Motif's XmIm.c still calls it.  We provide it here so that Motif's libraries
 * link and run against stock libXt.  The returned list must be freed by the
 * caller (Xm does free it).
 */
#include "mw_safe.h"
#include "internal.h"

#include <stdlib.h>
#include <stdarg.h>

/* Matches Xt's Arg: { String name; XtArgVal value; } with XtArgVal == long. */
typedef struct { char *__single _Nullable name; long value; } MwArg;

XVaNestedList _Nullable XVaCreateNestedList(int dummy, ...)
{
    (void)dummy;
    va_list ap;
    va_start(ap, dummy);

    size_t cap = 8, n = 0;
    MwArg *__bidi_indexable list = malloc(cap * sizeof *list);
    for (;;) {
        /* Xt's ArgList and this public XVaCreateNestedList entry point are an
         * untyped C varargs ABI: real <X11/Intrinsic.h> passes alternating
         * char* names and long XtArgVal values terminated by a NULL name.
         * Reuse the single audited varargs reader shared with the XIM
         * attribute ABI; the entries are indexed through checked MwArg views. */
        const char *__null_terminated _Nullable key =
            mw_va_read(&ap, MW_VA_KEY).key;
        char *__single _Nullable name = mw_abi_str(key);
        long value = 0;
        if (name) value = mw_va_read(&ap, MW_VA_LONG).l;
        if (!name) break;
        if (!list) continue;               /* drain the varargs, then fail */
        if (n + 2 > cap) {
            size_t ncap = cap * 2;
            while (ncap < n + 2) ncap *= 2;
            if (ncap <= cap || ncap > SIZE_MAX / sizeof *list) {
                free(list);
                list = NULL;
                continue;
            }
            MwArg *__bidi_indexable nl = malloc(ncap * sizeof *nl);
            if (!nl) { free(list); list = NULL; continue; }
            for (size_t i = 0; i < n; i++) {
                nl[i].name = list[i].name;
                nl[i].value = list[i].value;
            }
            free(list);
            list = nl;
            cap = ncap;
        }
        list[n].name = name;
        list[n].value = value;
        n++;
    }
    va_end(ap);

    if (!list) return NULL;
    list[n].name = NULL;
    list[n].value = 0;
    /* The public Xt/Xlib entry point returns the ArgList as an opaque handle;
     * the checked declaration's const void* return preserves that ownership
     * handoff while the caller passes it only through opaque XIM/Xt APIs. */
    return list;
}
