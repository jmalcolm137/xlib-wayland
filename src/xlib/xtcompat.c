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

void *XVaCreateNestedList(int dummy, ...)
{
    (void)dummy;
    va_list ap;
    va_start(ap, dummy);

    size_t cap = 8, n = 0;
    MwArg *__bidi_indexable list = malloc(cap * sizeof *list);
    for (;;) {
        char *__single _Nullable name;
        long value = 0;
        /* Xt's ArgList and this public XVaCreateNestedList entry point are an
         * untyped C varargs ABI: real <X11/Intrinsic.h> passes alternating
         * char* names and long XtArgVal values terminated by a NULL name, and
         * Safe C cannot inspect va_arg types or counts.  These two raw reads
         * are the minimal required ABI boundary; the copied entries are used
         * through checked MwArg indexing afterward, with no runtime cost. */
        __unsafe {
            name = __unsafe_forge_single(char *, va_arg(ap, char *));
            if (name) value = va_arg(ap, long);
        }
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
    /* The public Xt/Xlib entry point returns the ArgList as opaque void*;
     * real headers cannot carry the element type, and Safe C rejects returning
     * a pointer-containing MwArg array directly as plain void*.  Preserve the
     * exact Xlib ABI and ownership handoff with this zero-cost pointer retag. */
    __unsafe { return __unsafe_forge_single(void *, list); }
}
