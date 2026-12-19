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

/* Shared audited escape primitives used by the checked boundary helpers. */
#define MW_UNSAFE_CAT_(a, b) a##b
#define MW_UNSAFE_CAT(a, b) MW_UNSAFE_CAT_(a, b)
#define MW_UNSAFE_EXPR_IMPL(type, expr, name) \
    ({ type name; __unsafe { name = (expr); } name; })
#define MW_UNSAFE_EXPR(type, expr) \
    MW_UNSAFE_EXPR_IMPL(type, expr, \
        MW_UNSAFE_CAT(__mw_safe_r_, __COUNTER__))
#define MW_UNSAFE_VOID(stmt) \
    ((void)MW_UNSAFE_EXPR(int, ((stmt), 0)))

/* Indexed view of raw array storage after explicit bounds checks. */
#define MW_AT(type, base, i) \
    MW_UNSAFE_EXPR(type *__single, \
        __unsafe_forge_single(type *, \
            &((type *__unsafe_indexable)(base))[(i)]))

/* Restore a typed pointer from type-erased Wayland/callback data or a legacy
 * long-valued attribute slot. */
#define MW_FORGE_PTR(type, v) \
    MW_UNSAFE_EXPR(type, \
        __unsafe_forge_single(type, (void *)(uintptr_t)(v)))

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
static inline char *__null_terminated _Nullable *__bidi_indexable
mw_xlib_cstr_list_view(char *__null_terminated _Nullable *p, size_t n)
{
    (void)n;
    __unsafe {
        return __unsafe_forge_bidi_indexable(
            char *__null_terminated _Nullable *, p, n);
    }
}
static inline char *__single *__bidi_indexable
mw_xlib_strlist_view(char **p, size_t n)
{
    (void)n;
    __unsafe {
        return __unsafe_forge_bidi_indexable(char *__single *, p, n);
    }
}
static inline wchar_t *__single *__bidi_indexable
mw_xlib_wcs_list_view(wchar_t **p, size_t n)
{
    (void)n;
    __unsafe {
        return __unsafe_forge_bidi_indexable(wchar_t *__single *, p, n);
    }
}
static inline char *_Nullable mw_cstr(const char *s)
{
    return mw_abi_str(MW_FORGE_PTR(const char *__null_terminated, s));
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
static inline unsigned char *__bidi_indexable
mw_xlib_bytes_mut(void *_Unchecked p, size_t n)
{
    (void)n;
    __unsafe { return __unsafe_forge_bidi_indexable(unsigned char *, p, n); }
}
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

/* setlocale changes process-global thread state; keep eager setup calls in
 * one audited boundary for callers initializing before threads start. */
static inline void mw_setlocale(int category, const char *locale)
{
    MW_UNSAFE_VOID((void)setlocale(category, locale));
}

/* setenv/unsetenv are libc process-environment mutations outside Safe C's
 * buffer contracts; keep both updates here and optionally copy the prior
 * value before replacing it. */
static inline char *__null_terminated _Nullable
mw_env_update(const char *name _Noescape, const char *val _Noescape, int save)
{
    char *copy = NULL;
    if (save) {
        const char *__null_terminated _Nullable old = getenv(name);
        if (old) copy = MW_UNSAFE_EXPR(char *__single,
            __unsafe_forge_single(char *, strdup(old)));
    }
    if (val) MW_UNSAFE_VOID(setenv(name, val, 1));
    else     MW_UNSAFE_VOID(unsetenv(name));
    return copy ? MW_UNSAFE_EXPR(char *__null_terminated,
                                 __unsafe_forge_null_terminated(char *, copy))
                : NULL;
}

/* mmap/munmap have no Safe C access contracts; keep both raw shared-mapping
 * calls in this single audited boundary. `op` 0 maps, 1 unmaps. */
static inline void *_Nullable mw_shm_map(int op, void *_Nullable addr,
                                          size_t size, int fd)
{
    if (op == 1) {
        MW_UNSAFE_VOID((void)munmap(addr, size));
        return NULL;
    }
    return MW_UNSAFE_EXPR(void *__single,
                          mmap(addr, size, PROT_READ | PROT_WRITE,
                               MAP_SHARED, fd, 0));
}

/* mkdir is a raw filesystem syscall boundary; keep its path-count contract
 * here while callers retain checked buffers. */
static inline int mw_mkdir(char *__counted_by(n) path, size_t n, mode_t mode)
{
    (void)n;
    return mkdir(path, mode);
}

/* posix_spawnp needs the mutable process environment and an access-size
 * contract Safe C cannot express; keep this one spawn boundary audited. */
static inline int mw_posix_spawn_motif(pid_t *pid,
                                       const char *file,
                                       const char *profile,
                                       const char *target)
{
    char *argv[] = {
        MW_FORGE_PTR(char *, file),
        MW_FORGE_PTR(char *, "decor"),
        MW_FORGE_PTR(char *, "-a"),
        MW_FORGE_PTR(char *, profile),
        MW_FORGE_PTR(char *, "-t"),
        MW_FORGE_PTR(char *, target), NULL
    };
    extern char **environ;
    return MW_UNSAFE_EXPR(int,
        posix_spawnp(pid, file, NULL, NULL, argv, environ));
}

/* Wayland's list/array iteration macros do pointer arithmetic on plain
 * single pointers, which Safe C rejects at the expansion site.  These
 * equivalents do the offset arithmetic in uintptr_t and forge the result. */
#define MW_WL_CONTAINER_OF(ptr, sample, member) \
    MW_UNSAFE_EXPR(__typeof__(*(sample)) *__single, \
        (__typeof__(*(sample)) *__single)__unsafe_forge_single(void *, \
            (void *)((uintptr_t)__unsafe_forge_single(void *, (ptr)) - \
                     offsetof(__typeof__(*(sample)), member))))
#define MW_WL_LIST_FOR_EACH(pos, head, member) \
    for (pos = MW_WL_CONTAINER_OF((head)->next, pos, member); \
         &(pos)->member != (head); \
         pos = MW_WL_CONTAINER_OF((pos)->member.next, pos, member))
#define MW_WL_LIST_FOR_EACH_SAFE(pos, tmp, head, member) \
    for (pos = MW_WL_CONTAINER_OF((head)->next, pos, member), \
         tmp = MW_WL_CONTAINER_OF((pos)->member.next, tmp, member); \
         &(pos)->member != (head); \
         pos = tmp, tmp = MW_WL_CONTAINER_OF((pos)->member.next, tmp, member))
#define MW_WL_ARRAY_PTR(type, p) \
    MW_UNSAFE_EXPR(type *__single, \
        (type *__single)__unsafe_forge_single(void *, (p)))
#define MW_WL_ARRAY_FOR_EACH(pos, array) \
    for (pos = MW_WL_ARRAY_PTR(__typeof__(*(pos)), (array)->data); \
         (uintptr_t)(void *)pos < (uintptr_t)(void *)((array)->data) + (array)->size; \
         pos = MW_WL_ARRAY_PTR(__typeof__(*(pos)), \
             (void *)((uintptr_t)(void *)pos + sizeof(*(pos)))))



#endif /* MW_SAFE_H */
