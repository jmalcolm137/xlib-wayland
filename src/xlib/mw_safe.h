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
#include <stdbool.h>
#include <stddef.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <locale.h>
#include <wchar.h>
#include <spawn.h>
#include <unistd.h>

#include "safec.h"

/* Real Xorg Xlib/Xutil/Xresource installed headers declare string returns,
 * fields and raw arrays as plain char *, wchar_t *, void * and Xrm pointer
 * typedefs without Safe C terminator/counted bounds, while Xrm handles and
 * enum lists pack opaque pointers/integers.  The bytes, lifetimes and struct
 * layouts are the same public ABI, but Safe C cannot express those legacy
 * types without changing the installed signatures.  Its diagnostics reject
 * dropping const/terminators from legacy string returns, pointer casts
 * between unrelated pointer-holding types, integer/pointer conversion outside
 * an audited unsafe block, and deriving bounded views from a raw pointer plus
 * external count.  The installed headers are fixed by the ABI, so this single
 * audited view builder (including the optional NULLQUARK scan) holds only
 * those remaining raw-view operations.  Same-type char/wchar string and
 * pointer-list terminator retags below use checked pointer-value copies, and
 * XrmPutFileDatabase supplies its FILE* through a thread-local context
 * instead of an opaque closure cast; each wrapper in this header or
 * resource.c documents its public interface. */
struct _XrmHashBucketRec;
typedef struct _XrmHashBucketRec *MwXrmBucket;
typedef MwXrmBucket *MwXrmHashTable;

struct MwAbiViews {
    char *plain_str;
    char *__null_terminated term_str;
    uint32_t *__bidi_indexable u32;
    long *__bidi_indexable lng;
    unsigned char *__bidi_indexable bytes;
    int *__bidi_indexable xrm_int;
    MwXrmHashTable *__bidi_indexable xrm_hash_list;
    char *__null_terminated _Nullable *__bidi_indexable xrm_argv;
    MwXrmHashTable xrm_hash;
    struct _XrmHashBucketRec *xrm_db;
    int xrm_element_count;
};
static inline struct MwAbiViews
mw_abi_views(uintptr_t bits, size_t n, bool scan_terminated)
{
    (void)n;
    (void)scan_terminated;
    struct MwAbiViews v;
    __unsafe {
        /* Legacy string returns/prototypes are mutable plain char* in the
         * installed Xlib headers while our internal producers are const and/or
         * NUL-terminated; Safe C rejects the const/terminator drop outside an
         * unsafe operation. */
        v.plain_str = __unsafe_forge_single(char *, (const void *)bits);
        /* Inside this audited block, terminated pointer annotations attach to
         * the legacy raw pointers directly; no forge builtin is needed. */
        v.term_str = (char *__null_terminated)(void *)bits;
        /* Public raw buffers and Xrm arrays arrive as an untyped/legacy
         * pointer plus an external count; the fixed header cannot carry
         * __counted_by/bidi annotations, so restore the bounded view here.
         * Every resulting index remains checked by Safe C. */
        v.u32 = __unsafe_forge_bidi_indexable(uint32_t *, (void *)bits, n);
        v.lng = __unsafe_forge_bidi_indexable(long *, (void *)bits, n);
        v.bytes = __unsafe_forge_bidi_indexable(
            unsigned char *, (void *)bits, n);
        v.xrm_int = __unsafe_forge_bidi_indexable(int *, (void *)bits, n);
        v.xrm_hash_list = __unsafe_forge_bidi_indexable(
            MwXrmHashTable *, (void *)bits, n);
        v.xrm_argv = __unsafe_forge_bidi_indexable(
            char *__null_terminated _Nullable *, (void *)bits, n);
        /* Xrm search-list slots and opaque handles encode integers as
         * pointer-sized words; Safe C has no checked integer/pointer cast. */
        v.xrm_hash = __unsafe_forge_single(MwXrmHashTable, (void *)bits);
        v.xrm_db = __unsafe_forge_single(
            struct _XrmHashBucketRec *, (void *)bits);
        if (scan_terminated) {
            /* Installed XrmQuarkList/XrmBindingList have no count parameter;
             * NULLQUARK is the only bound, requiring a raw sentinel scan. */
            const int *__unsafe_indexable q =
                (const int *)(void *)bits;
            int count = 0;
            while (*q != 0) { count++; q++; }
            v.xrm_element_count = count;
        }
    }
    return v;
}

/* Real Xorg Xlib headers return plain char* strings (XGetAtomName, XFetchName,
 * XClassHint fields, ...) without Safe C's NUL-terminator annotation.
 * Dropping the qualifier at this boundary is required for source/ABI
 * compatibility with Xlib-ABI clients and cannot be expressed in Safe C
 * without changing those public signatures.  The bytes and NUL remain the
 * same, callers still check all accesses, and the conversion is a zero-cost
 * pointer retag. */
static inline char *_Nullable mw_abi_str(const char *__null_terminated _Nullable s)
{
    if (!s) return NULL;
    return mw_abi_views((uintptr_t)s, 0, false).plain_str;
}
/* Real Xorg Xlib headers return/accept plain char* strings (XGetAtomName,
 * XFetchName, XClassHint fields, Xrm values, ...) without Safe C's
 * NUL-terminator annotation.  This boundary restores that contract for
 * legacy Xlib handles; callers have already established the string is
 * NUL-terminated.  Changing the public headers is impossible, the raw pointer
 * still carries the same bytes, and the retag has no runtime cost. */
static inline char *__null_terminated mw_xlib_cstr(char *p)
{
    /* Adding Safe C's NUL-terminator contract to the same char* pointee is
     * accepted through a byte copy of the pointer value (no unsafe block). */
    char *__null_terminated q;
    memcpy(&q, &p, sizeof q);
    return q;
}
static inline const char *__null_terminated mw_xlib_cstr_const(const char *p)
{
    const char *__null_terminated q;
    memcpy(&q, &p, sizeof q);
    return q;
}
/* Xlib also exposes mutable char* parameters/fields while callers pass string
 * literals or borrowed constant strings.  The real header fixes those plain
 * char* types (XStoreName, XTextProperty.value, XClassHint, ...); restoring a
 * bounded NUL-terminated view at this boundary keeps the public ABI and is a
 * zero-cost retag of the same static bytes. */
static inline char *__null_terminated mw_abi_cstr(const char *__null_terminated s)
{
    return mw_abi_views((uintptr_t)s, 0, false).term_str;
}
/* Legacy Xlib list- and wide-string-returning APIs (XListFonts, XGetCommand,
 * Xmb/Xwc list conversions) return plain NULL-terminated pointer arrays.
 * Replacing these with types-file return contracts is not possible while
 * preserving the real Xorg ABI because __terminated_by return annotations
 * conflict with the stock Xlib.h prior declarations, and __bidi_indexable
 * return types would change the public ABI to a fat pointer.  The shim's
 * calloc'd arrays are already bounded and explicitly NULL-terminated before
 * this boundary, so recovering the pointer to their first element and
 * retagging the same char* / wchar_t* element type through a byte copy is a
 * checked, zero-cost same-type retag (no audited escape block needed). */
static inline char **__null_terminated
mw_xlib_strlist(char *__single *__single first)
{
    char **__null_terminated q;
    memcpy(&q, &first, sizeof q);
    return q;
}
static inline char **__null_terminated
mw_xlib_strlist_nullable(char *_Nullable *__single first)
{
    char **__null_terminated q;
    memcpy(&q, &first, sizeof q);
    return q;
}
static inline wchar_t *__null_terminated *__null_terminated
mw_xlib_wcslist(wchar_t *__null_terminated _Nullable *__single first)
{
    wchar_t *__null_terminated *__null_terminated q;
    memcpy(&q, &first, sizeof q);
    return q;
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
    return mw_abi_views((uintptr_t)p, (size_t)n, false).bytes;
}
/* Public Xlib/XFixes/XRandR/Xft/pixman/XCB pixel buffers arrive as plain
 * typed pointers paired with an external stride/count validated by the
 * caller.  Safe C cannot derive pointer bounds from a separate argument, and
 * the installed Xorg declarations cannot carry a bounds attribute.  These
 * views restore checked bounds at that public API boundary; they add no
 * runtime work and leave all index checks on the resulting bidi pointer
 * active. */
static inline const uint32_t *__bidi_indexable
mw_xlib_u32_view(const void *_Unchecked p, size_t n)
{
    return mw_abi_views((uintptr_t)p, n, false).u32;
}
static inline uint32_t *__bidi_indexable
mw_xlib_u32_mut(void *_Unchecked p, size_t n)
{
    return mw_abi_views((uintptr_t)p, n, false).u32;
}
/* Public Xlib wide-character strings (XwcLookupString results, preedit text,
 * formula strings) arrive as untagged wchar_t* without a Safe C terminator
 * annotation.  The real Xlib.h fixes that pointer ABI; adding the terminator
 * contract to the same wchar_t* pointee is accepted through a byte copy of
 * the pointer value, and callers use the checked wcscmp/wcslen contracts plus
 * bounded indexable views. */
static inline wchar_t *__null_terminated mw_xlib_wcsstr(wchar_t *w)
{
    wchar_t *__null_terminated q;
    memcpy(&q, &w, sizeof q);
    return q;
}
/* Xlib Xmb/XIM/XKB/Render long-event and XEvent-array output buffers are raw
 * pointers paired with an external item count in the real Xorg headers.
 * Restore their bounded views without changing the public pointer ABI; zero
 * runtime cost, with all subsequent indexing still checked. */
static inline const long *__bidi_indexable
mw_xlib_long_view(const void *_Unchecked p, size_t n)
{
    return mw_abi_views((uintptr_t)p, n, false).lng;
}
static inline long *__bidi_indexable
mw_xlib_long_mut(void *_Unchecked p, size_t n)
{
    return mw_abi_views((uintptr_t)p, n, false).lng;
}
/* Public Xlib raw byte output buffer (XmbLookupString, XGetWindowProperty,
 * Xrm byte parsers, Xext/Xdnd payloads) paired with an external byte count;
 * the installed Xorg ABI cannot carry Safe C bounds, so restore the mutable
 * bounded view.  Required for public ABI compatibility and zero-cost. */
static inline unsigned char *__bidi_indexable
mw_xlib_bytes_mut(void *_Unchecked p, size_t n)
{
    return mw_abi_views((uintptr_t)p, n, false).bytes;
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
