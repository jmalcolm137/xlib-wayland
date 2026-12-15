/* mw_parse.h — checked replacements for atoi()/atol().
 *
 * C leaves the result of atoi()/atol() undefined when the value does not fit
 * in int/long (safecc reports it as "undefined for a number too big").  These
 * use strtol(), which saturates, and clamp to the int range for mw_parse_int.
 * Like atoi(), a missing or non-numeric string gives 0.
 */
#ifndef MW_PARSE_H
#define MW_PARSE_H

#include <limits.h>
#include <stdlib.h>

static inline long mw_parse_long(const char *s)
{__unsafe { 
    return s ? strtol(s, NULL, 10) : 0;
 }}

static inline int mw_parse_int(const char *s)
{__unsafe { 
    long v = mw_parse_long(s);
    if (v > INT_MAX) return INT_MAX;
    if (v < INT_MIN) return INT_MIN;
    return (int)v;
 }}

#endif /* MW_PARSE_H */
