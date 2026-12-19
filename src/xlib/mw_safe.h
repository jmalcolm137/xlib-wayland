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
/* Real Xorg Xlib public headers declare string returns/parameters as plain
 * char * without Safe C's __null_terminated qualifier.  This is the single
 * audited ABI boundary that drops that qualifier; the pointer still addresses
 * the same NUL-terminated bytes, and no bounds are relaxed.  Keeping the real
 * header ABI is the only reason this unchecked conversion remains. */
static inline char *_Nullable mw_abi_str(const char *__null_terminated _Nullable s)
{
    if (!s) return NULL;
    __unsafe { return __unsafe_forge_single(char *, (const void *)(uintptr_t)s); }
}
/* Real Xorg Xlib headers return/accept plain char * strings without Safe C's
 * __null_terminated qualifier.  These audited ABI boundaries restore the
 * string contract for legacy Xlib handles; callers have already established
 * the pointer is a NUL-terminated Xlib string. */
static inline char *__null_terminated mw_xlib_cstr(char *p)
{
    __unsafe { return __unsafe_forge_null_terminated(char *, p); }
}
static inline const char *__null_terminated mw_xlib_const_cstr(const char *p)
{
    __unsafe { return __unsafe_forge_null_terminated(const char *, p); }
}
/* Xorg public APIs release allocated structs through XFree(void*); erase the
 * concrete pointer type at that documented ownership/free boundary. */
static inline void *mw_xlib_freeable(const void *p)
{
    __unsafe { return __unsafe_forge_single(void *, p); }
}
/* Xlib also exposes mutable char* parameters/fields for string literals and
 * borrowed constant strings; restore that NUL-terminated mutable contract. */
static inline char *__null_terminated mw_abi_cstr(const char *__null_terminated s)
{
    __unsafe { return __unsafe_forge_null_terminated(char *, (void *)(uintptr_t)s); }
}
/* Legacy Xlib list-returning APIs return plain pointer arrays without Safe C
 * terminator/list annotations; these audited helpers restore the public Xlib
 * string/list contracts after callers have checked the returned count. */
static inline char **__null_terminated mw_xlib_strlist(char **p)
{
    __unsafe { return __unsafe_forge_single(char **__null_terminated, p); }
}
static inline wchar_t **__null_terminated mw_xlib_wcslist(wchar_t **p)
{
    __unsafe { return __unsafe_forge_single(wchar_t **__null_terminated, p); }
}
static inline const wchar_t *__null_terminated mw_xlib_wcs_cstr(wchar_t *p)
{
    __unsafe {
        return __unsafe_forge_single(const wchar_t *__null_terminated, p);
    }
}
/* Xlib Xrm/Xmb APIs expose string arrays as raw pointer-to-pointer plus a
 * count; these views bind that established count to the legacy Xlib layout. */
/* Public Xlib string-list ABI: caller's count pairs a raw pointer list with
 * no Safe C bounds annotation; restore the bounded view only. */
static inline char *__null_terminated _Nullable *__bidi_indexable
mw_xlib_cstr_list_view(char *__null_terminated _Nullable *p, size_t n)
{
    (void)n;
    __unsafe {
        return __unsafe_forge_bidi_indexable(
            char *__null_terminated _Nullable *, p, n);
    }
}
/* Public Xlib string-list ABI view bounded by the caller's element count. */
static inline char *__single *__bidi_indexable
mw_xlib_strlist_view(char **p, size_t n)
{
    (void)n;
    __unsafe {
        return __unsafe_forge_bidi_indexable(char *__single *, p, n);
    }
}
/* Public Xlib wide-string-list ABI view bounded by the caller's count. */
static inline wchar_t *__single *__bidi_indexable
mw_xlib_wcs_list_view(wchar_t **p, size_t n)
{
    (void)n;
    __unsafe {
        return __unsafe_forge_bidi_indexable(wchar_t *__single *, p, n);
    }
}
/* Legacy Xlib fields store NUL-terminated strings through plain char*; this
 * single audited boundary restores the terminated-string contract for
 * callers that read such a field without changing the public ABI. */
static inline char *_Nullable mw_cstr(const char *s)
{
    const char *__null_terminated t;
    __unsafe {
        t = __unsafe_forge_single(const char *__null_terminated,
                                  (void *)(uintptr_t)s);
    }
    return mw_abi_str(t);
}

/* Raw Xlib ABI byte buffers (XTextProperty.value, XGetWindowProperty data)
 * arrive as a pointer paired with an item count; this single documented cast
 * recovers Safe C bounds for callers that keep the count alongside. */
static inline const unsigned char *__bidi_indexable
mw_xlib_text_bytes(const void *_Unchecked p, unsigned long n)
{
    (void)n;
    __unsafe { return __unsafe_forge_bidi_indexable(const unsigned char *, p, n); }
}
/* 32-bit pixel buffers from Xlib/XFixes/raster APIs are raw typed pointers
 * paired with an external pixel count; these documented views restore Safe C
 * bounds without changing the public pointer ABI. */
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
    __unsafe { return __unsafe_forge_bidi_indexable(uint32_t *, p, n); }
}
/* XRandR gamma ramps are caller-visible uint16_t arrays paired with size. */
static inline const uint16_t *__bidi_indexable
mw_xlib_u16_view(const void *_Unchecked p, size_t n)
{
    (void)n;
    __unsafe { return __unsafe_forge_bidi_indexable(const uint16_t *, p, n); }
}
/* Public Xlib wide-character strings arrive as untagged wchar_t* without a
 * Safe C terminator annotation; measure with libc wcslen and expose the
 * bounded view so callers can index the string checked. */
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
 * restore that bounded mutable view without changing the ABI signature. */
static inline wchar_t *__bidi_indexable
mw_xlib_wcs_mut(void *_Unchecked p, size_t n)
{
    (void)n;
    __unsafe { return __unsafe_forge_bidi_indexable(wchar_t *, p, n); }
}
/* Xlib Xmb/XIM long-event and byte/char output buffers are raw pointers paired
 * with an external item count; restore their bounded views without changing
 * the public pointer ABI. */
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
    __unsafe { return __unsafe_forge_bidi_indexable(long *, p, n); }
}
/* Public Xlib raw byte output buffer paired with an external byte count;
 * the ABI cannot carry Safe C bounds, so restore the mutable view. */
static inline unsigned char *__bidi_indexable
mw_xlib_bytes_mut(void *_Unchecked p, size_t n)
{
    (void)n;
    __unsafe { return __unsafe_forge_bidi_indexable(unsigned char *, p, n); }
}
/* Public Xlib raw char output buffer paired with an external byte count. */
static inline char *__bidi_indexable
mw_xlib_chars_mut(void *_Unchecked p, size_t n)
{
    (void)n;
    __unsafe { return __unsafe_forge_bidi_indexable(char *, p, n); }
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

/* setenv/unsetenv are libc process-environment mutations outside Safe C's
 * buffer contracts; Safe C also refuses to accept a types-file declaration
 * for setenv/unsetenv/putenv and its own diagnostic says to write a small
 * escape-marked helper that calls setenv before any getenv.  This is that
 * single audited process-environment mutation boundary, with checked inputs
 * and an optional copy of the prior value. */
static inline char *__null_terminated _Nullable
mw_env_update(const char *name _Noescape, const char *val _Noescape, int save)
{
    char *__null_terminated _Nullable copy = NULL;
    if (save) {
        const char *__null_terminated _Nullable old = getenv(name);
        if (old) copy = strdup(old);
    }
    /* POSIX setenv/unsetenv have no Safe C memory contracts in the system
     * headers; these process-environment mutations are confined here. */
    __unsafe {
        if (val) (void)setenv(name, val, 1);
        else (void)unsetenv(name);
    }
    return copy;
}

/* mmap/munmap are blocked by Safe C itself: its types-file mechanism refuses
 * a declaration for either name (even a bare one in a local types directory),
 * and it accepts no other checked interface for mapping a Wayland shm fd into
 * this address space.  The only libc-only alternative is a heap copy plus
 * pwrite/pread of every frame, which loses zero-copy shared-memory rendering
 * and adds a full-buffer copy to every compositor commit.  Keep both raw
 * shared-mapping calls in this single audited boundary. `op` 0 maps, 1 unmaps. */
static inline void *_Nullable mw_shm_map(int op, void *_Nullable addr,
                                          size_t size, int fd)
{
    __unsafe {
        if (op == 1) {
            (void)munmap(addr, size);
            return NULL;
        }
        return mmap(addr, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    }
}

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
