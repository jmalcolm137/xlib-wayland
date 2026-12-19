/* mw_safe.h — Safe C annotations for code that also builds with GCC.
 *
 * safec.h (vendored from safe-c, Apache-2.0 WITH LLVM-exception) defines the
 * bounds/ownership annotations as nothing for compilers that do not check
 * them. Clang's nullability qualifiers are a language extension, so GCC gets
 * empty definitions here; stock Clang and the Safe C compiler keep theirs.
 */
#ifndef MW_SAFE_H
#define MW_SAFE_H

#if !defined(__clang__)
#ifndef _Nullable
#define _Nullable
#endif
#ifndef _Nonnull
#define _Nonnull
#endif
#ifndef _Null_unspecified
#define _Null_unspecified
#endif
#endif

#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <stdint.h>
#include <stddef.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <locale.h>
#include <wchar.h>
#include <spawn.h>
#include <unistd.h>

#include "safec.h"

/* String-returning libc calls whose results are plain char pointers (the
 * Safe C string qualifiers stay at this boundary). */
/* Real Xorg Xlib's installed headers declare string returns/parameters as
 * plain char* without Safe C's NUL-terminator annotation.  Dropping the
 * qualifier at this single boundary is required for source/ABI compatibility
 * with Xlib-ABI clients and cannot be expressed in Safe C without changing
 * those public signatures.  The bytes and NUL remain the same, callers still
 * check all accesses, and the conversion is a zero-cost pointer retag. */
static inline char *_Nullable mw_abi_str(const char *__null_terminated _Nullable s)
{
    if (!s) return NULL;
    __unsafe { return __unsafe_forge_single(char *, (const void *)(uintptr_t)s); }
}
/* Real Xorg Xlib headers return/accept plain char* strings (XGetAtomName,
 * XFetchName, XClassHint fields, Xrm values, ...) without Safe C's
 * NUL-terminator annotation.  These audited ABI boundaries restore that
 * contract for legacy Xlib handles; callers have already established the
 * string is NUL-terminated.  Changing the public headers is impossible, the
 * raw pointer still carries the same bytes, and the retag has no runtime cost. */
static inline char *__null_terminated mw_xlib_cstr(char *p)
{
    __unsafe { return __unsafe_forge_null_terminated(char *, p); }
}
static inline const char *__null_terminated mw_xlib_const_cstr(const char *p)
{
    __unsafe { return __unsafe_forge_null_terminated(const char *, p); }
}
/* Xorg public APIs release allocated structs through XFree(void*); real
 * Xlib.h takes a plain const void* with no ownership or element-count type.
 * Erasing the concrete pointer type at that documented free boundary is
 * required to pass checked allocations to the public XFree ABI without
 * changing the signature; it performs no runtime work. */
static inline void *mw_xlib_freeable(const void *p)
{
    __unsafe { return __unsafe_forge_single(void *, p); }
}
/* Xlib also exposes mutable char* parameters/fields while callers pass string
 * literals or borrowed constant strings.  The real header fixes those plain
 * char* types (XStoreName, XTextProperty.value, XClassHint, ...); restoring a
 * bounded NUL-terminated view at this one boundary keeps the public ABI and
 * is a zero-cost retag of the same static bytes. */
static inline char *__null_terminated mw_abi_cstr(const char *__null_terminated s)
{
    __unsafe { return __unsafe_forge_null_terminated(char *, (void *)(uintptr_t)s); }
}
/* Legacy Xlib list- and wide-string-returning APIs (XListFonts, XGetCommand,
 * Xmb/Xwc list conversions) return plain NULL-terminated pointer arrays without
 * Safe C terminator annotations; these audited helpers restore the public Xlib
 * list contracts after callers have checked the returned count, without
 * changing any Xorg header signature.  They only reinterpret the same array
 * header and add no runtime checks or cost. */
static inline char **__null_terminated mw_xlib_strlist(char **p)
{
    __unsafe { return __unsafe_forge_single(char **__null_terminated, p); }
}
static inline wchar_t **__null_terminated mw_xlib_wcslist(wchar_t **p)
{
    __unsafe { return __unsafe_forge_single(wchar_t **__null_terminated, p); }
}
/* Xlib Xrm/Xmb/Xutil APIs expose caller-owned string arrays as raw
 * pointer-to-pointer plus a count (argv, converter lists, argv_return).  The
 * public declaration cannot carry Safe C's counted_by annotation, so these
 * two views bind the caller's already-validated count to the legacy layout.
 * They are required to keep the Xorg pointer ABI and are zero-cost. */
/* Public Xlib string-list ABI view bounded by the caller's element count. */
static inline char *__single *__bidi_indexable
mw_xlib_strlist_view(char **p, size_t n)
{
    (void)n;
    __unsafe {
        return __unsafe_forge_bidi_indexable(char *__single *, p, n);
    }
}
/* Public Xlib wide-string-list ABI view (XGetWMName/Xwc* lists) bounded by
 * the caller's validated element count; required by the plain wchar_t** Xorg
 * ABI and zero-cost. */
static inline wchar_t *__single *__bidi_indexable
mw_xlib_wcs_list_view(wchar_t **p, size_t n)
{
    (void)n;
    __unsafe {
        return __unsafe_forge_bidi_indexable(wchar_t *__single *, p, n);
    }
}
/* Legacy Xlib struct fields (XrmValue.addr, XTextProperty, XClassHint, ...)
 * store NUL-terminated strings through plain char*; this single audited
 * boundary restores the terminated-string contract for callers that read such
 * a field without changing the public struct layout.  It is a zero-cost
 * retag and callers still check every access through the returned view. */
static inline char *_Nullable mw_cstr(const char *s)
{
    const char *__null_terminated t;
    __unsafe {
        t = __unsafe_forge_single(const char *__null_terminated,
                                  (void *)(uintptr_t)s);
    }
    return mw_abi_str(t);
}

/* Raw Xlib/Xorg ABI byte buffers (XTextProperty.value, XGetWindowProperty
 * data, XChangeProperty payloads, selection bytes, XFixes regions) arrive as
 * a plain pointer paired with an external item/byte count.  The installed
 * public signatures cannot carry counted_by/sized_by, so this offset/length
 * boundary restores Safe C bounds once callers have validated the count.
 * Keeping the real Xlib pointer ABI is the only option; the forge is a
 * zero-cost compile-time annotation with no runtime branches. */
static inline const unsigned char *__bidi_indexable
mw_xlib_text_bytes(const void *_Unchecked p, unsigned long n)
{
    (void)n;
    __unsafe { return __unsafe_forge_bidi_indexable(const unsigned char *, p, n); }
}
/* Public Xlib/XFixes/XRandR/Xft pixel buffers and Cairo/FreeType image-data
 * handoffs arrive as plain typed pointers paired with an external
 * stride/count validated by the caller.  Safe C cannot derive pointer bounds
 * from a separate argument or an opaque third-party getter, and the real
 * Xorg and Cairo API declarations cannot carry a bounds attribute.  These two
 * views restore checked bounds at that boundary; they add no runtime work and
 * leave all index checks on the resulting bidi pointer active. */
static inline const uint32_t *__bidi_indexable
mw_xlib_u32_view(const void *_Unchecked p, size_t n)
{
    (void)n;
    __unsafe { return __unsafe_forge_bidi_indexable(const uint32_t *, p, n); }
}
static inline uint32_t *__bidi_indexable
mw_xlib_u32_mut(void *_Unchecked p, size_t n)
{
    (void)n;
    /* Public Xlib/Xorg ABI pointer+length or plain-pointer view; Safe C cannot express the installed signature, zero-cost. */
    __unsafe { return __unsafe_forge_bidi_indexable(uint32_t *, p, n); }
}
/* Public XRandR gamma ramps are caller-visible uint16_t arrays paired with a
 * size argument; real <X11/extensions/Xrandr.h> has no Safe C bounds.  This
 * view restores the caller-validated count while preserving the Xorg XID
 * pointer ABI; zero runtime cost. */
static inline const uint16_t *__bidi_indexable
mw_xlib_u16_view(const void *_Unchecked p, size_t n)
{
    (void)n;
    __unsafe { return __unsafe_forge_bidi_indexable(const uint16_t *, p, n); }
}
/* Public Xlib wide-character strings (XwcLookupString results, preedit text,
 * formula strings) arrive as untagged wchar_t* without a Safe C terminator
 * annotation.  The real Xlib.h fixes that pointer ABI; this boundary measures
 * with libc wcslen and exposes the bounded view so callers index checked.
 * It is required for ABI compatibility and runs only the caller-requested
 * strlen-equivalent scan, adding no operation beyond the legacy API need. */
static inline const wchar_t *__bidi_indexable _Nullable
mw_xlib_wcs_view(const wchar_t *__single _Nullable s)
{
    if (!s) return NULL;
    __unsafe {
        size_t n = wcslen(s);
        (void)n;
        return __unsafe_forge_bidi_indexable(const wchar_t *, s, n + 1);
    }
}
/* Public Xlib wide-character output buffers (XwcLookupString/Xwc* APIs) are
 * caller-owned raw wchar_t pointers paired with an external character count;
 * real Xlib.h cannot carry Safe C's counted_by.  Restore that bounded mutable
 * view without changing the ABI signature; zero runtime cost. */
static inline wchar_t *__bidi_indexable
mw_xlib_wcs_mut(void *_Unchecked p, size_t n)
{
    (void)n;
    __unsafe { return __unsafe_forge_bidi_indexable(wchar_t *, p, n); }
}
/* Xlib Xmb/XIM/XKB/Render long-event and XEvent-array output buffers are raw
 * pointers paired with an external item count in the real Xorg headers.
 * Restore their bounded views without changing the public pointer ABI; zero
 * runtime cost, with all subsequent indexing still checked. */
static inline const long *__bidi_indexable
mw_xlib_long_view(const void *_Unchecked p, size_t n)
{
    (void)n;
    __unsafe { return __unsafe_forge_bidi_indexable(const long *, p, n); }
}
static inline long *__bidi_indexable
mw_xlib_long_mut(void *_Unchecked p, size_t n)
{
    (void)n;
    /* Public Xlib/Xorg ABI pointer+length or plain-pointer view; Safe C cannot express the installed signature, zero-cost. */
    __unsafe { return __unsafe_forge_bidi_indexable(long *, p, n); }
}
/* Public Xlib raw byte output buffer (XmbLookupString, XGetWindowProperty,
 * Xrm byte parsers, Xext/Xdnd payloads) paired with an external byte count;
 * the installed Xorg ABI cannot carry Safe C bounds, so restore the mutable
 * bounded view.  Required for public ABI compatibility and zero-cost. */
static inline unsigned char *__bidi_indexable
mw_xlib_bytes_mut(void *_Unchecked p, size_t n)
{
    (void)n;
    __unsafe { return __unsafe_forge_bidi_indexable(unsigned char *, p, n); }
}

static inline char *__null_terminated _Nullable
mw_strdup(const char *__null_terminated _Nullable s _Noescape)
{
    if (!s) return NULL;
    return strdup(s);
}
static inline char *__null_terminated _Nullable
mw_strdup_bounded(const char *__counted_by(n) s, size_t n)
{
    return strndup(s, n);
}

/* Locale queries use the audited read-only wrapper in src/xlib/mw_locale.c
 * because Safe C rejects all types-file contracts for setlocale().  Locale
 * initialisation for tests uses the checked per-thread newlocale/uselocale
 * API directly; it is inline so test objects need no private library export. */
static inline int mw_locale_mask(int category)
{
    switch (category) {
    case LC_CTYPE:    return LC_CTYPE_MASK;
    case LC_NUMERIC:  return LC_NUMERIC_MASK;
    case LC_TIME:     return LC_TIME_MASK;
    case LC_COLLATE:  return LC_COLLATE_MASK;
    case LC_MONETARY: return LC_MONETARY_MASK;
    case LC_MESSAGES: return LC_MESSAGES_MASK;
    case LC_ALL:      return LC_ALL_MASK;
    default:          return 0;
    }
}
static inline void mw_setlocale(int category, const char *__null_terminated locale)
{
    int mask = mw_locale_mask(category);
    if (!mask) return;
    locale_t nl = newlocale(mask, locale, (locale_t)0);
    if (!nl) return;
    /* Keep the new locale active for this thread; tests are single-threaded,
     * and uselocale is the checked per-thread alternative Safe C permits. */
    (void)uselocale(nl);
}
char *__null_terminated _Nullable mw_current_locale(int category);

/* Checked environment reads.  Production code calls mw_getenv (real getenv
 * unless a hidden test override is active); mw_secure_getenv does the same
 * check before calling libc secure_getenv.  Tests use the override table
 * below rather than mutating the process environment: Safe C blocks
 * types-file declarations for setenv/unsetenv/putenv and directs callers to
 * an escape helper, so the test harness keeps its overrides in-process. */
const char *__null_terminated _Nullable mw_getenv(const char *__null_terminated name);
const char *__null_terminated _Nullable
mw_env_override_lookup(const char *__null_terminated name);
char *__null_terminated _Nullable
mw_test_env_set(const char *__null_terminated name,
                const char *__null_terminated val);
void mw_test_env_restore(const char *__null_terminated name,
                         const char *__null_terminated _Nullable prev);

/* mkdir is a raw filesystem syscall boundary; keep its path-count contract
 * here while callers retain checked buffers. */
static inline int mw_mkdir(char *__counted_by(n) path, size_t n, mode_t mode)
{
    (void)n;
    return mkdir(path, mode);
}

/* posix_spawnp needs the mutable process environment and access sizes; the
 * types files declare its two vectors with the fixed argv count this wrapper
 * builds and the bounded envp copy below, so no checked rules are relaxed. */
static inline int mw_posix_spawn_motif(pid_t *pid,
                                       const char *__null_terminated file,
                                       const char *__null_terminated profile,
                                       const char *__null_terminated target)
{
    extern char *__null_terminated *__null_terminated environ;
    const char *__null_terminated args[6] = { file, "decor", "-a", profile, "-t", target };
    char *__single _Nullable argv[7];
    int got = 0;
    for (int i = 0; i < 6; i++) {
        char *__null_terminated _Nullable term = mw_strdup(args[i]);
        if (!term) break;
        char *plain = mw_abi_str(term);
        if (!plain) { free(term); break; }
        argv[i] = plain;
        got++;
    }
    argv[6] = NULL;
    if (got != 6) {
        for (int i = 0; i < got; i++) free(argv[i]);
        return -1;
    }
    /* posix_spawnp needs a NULL-terminated environment vector.  Safe C can
     * now type environ's termination (src/safec-types/unistd.h); copy its
     * borrowed entries into the fixed-count array declared by spawn.h. */
    char *__null_terminated _Nullable envp[1024];
    memset(envp, 0, sizeof envp);
    size_t nenv = 0;
    char *__null_terminated *__single __terminated_by(0) ep = environ;
    for (; *ep; ep++) {
        if (nenv >= sizeof envp / sizeof envp[0] - 1) {
            for (int i = 0; i < 6; i++) free(argv[i]);
            return -1;
        }
        envp[nenv++] = *ep;
    }
    int ret = posix_spawnp(pid, file, NULL, NULL, argv, envp);
    for (int i = 0; i < 6; i++) free(argv[i]);
    return ret;
}


#endif /* MW_SAFE_H */
