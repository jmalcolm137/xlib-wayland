/* Helpers around fontconfig's private varargs macros.  The macros expand to
 * unchecked code assigning va_arg() results into struct fields, so keep the
 * expansion in a legacy header for Safe C while the callers stay checked. */
#ifdef __SAFE_C__
#pragma clang safe_c legacy
#endif
#ifndef MW_FC_VAP_H
#define MW_FC_VAP_H
#include <stdarg.h>
#include <fontconfig/fontconfig.h>
#include <fontconfig/fcprivate.h>
struct MwFcListArgs { FcPattern *pat; FcObjectSet *os; };
static inline struct MwFcListArgs mw_fc_list_fonts_args(va_list ap)
{
    struct MwFcListArgs out = { NULL, NULL };
    FcPattern *pat = NULL;
    FcObjectSet *os = NULL;
    const char *first;
    FcPatternVapBuild(pat, NULL, ap);
    if (pat) {
        first = va_arg(ap, const char *);
        FcObjectSetVapBuild(os, first, ap);
    }
    out.pat = pat;
    out.os = os;
    return out;
}
#endif
