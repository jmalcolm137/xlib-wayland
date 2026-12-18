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
typedef struct { char *_Unchecked _Nullable name; long value; } MwArg;

void *XVaCreateNestedList(int dummy, ...)
{
    (void)dummy;
    va_list ap;
    va_start(ap, dummy);

    size_t cap = 8, n = 0;
    MwArg *__single list = ((MwArg *__single)(malloc(cap * sizeof(MwArg))));
    char *__single name;
    while ((name = MW_UNSAFE_EXPR(char *__single,
                __unsafe_forge_single(char *, va_arg(ap, char *)))) != NULL) {
        long value = MW_UNSAFE_EXPR(long, va_arg(ap, long));
        if (!list) continue;               /* drain the varargs, then fail */
        if (!MW_GROW(list, cap, n + 2)) { free(list); list = NULL; continue; }
        MwArg *__single slot = MW_AT(MwArg, list, n);
        slot->name = name;
        slot->value = value;
        n++;
    }
    va_end(ap);

    if (!list) return NULL;
    MwArg *__single end = MW_AT(MwArg, list, n);
    end->name = NULL;
    end->value = 0;
    return MW_UNSAFE_EXPR(void *__single, __unsafe_forge_single(void *, list));
}
