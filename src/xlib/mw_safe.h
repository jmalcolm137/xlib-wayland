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
#include <spawn.h>
#include <unistd.h>

#include "safec.h"

/* Convert an __unsafe_indexable pointer back to an ordinary single pointer.
 * The cast is checked to be inside __unsafe code by safecc; callers use only
 * after they have established their own bounds. */
__unsafe static inline void *mw_forge(const void *__unsafe_indexable p)
{
    return __unsafe_forge_single(void *, p);
}

/* String-returning libc calls whose results are plain char pointers (the
 * Safe C string qualifiers stay at this boundary). */
__unsafe static inline char *mw_v(void *p)
{
    return __unsafe_forge_single(char *, p);
}
__unsafe static inline char *mw_cstr(const char *s)
{
    return __unsafe_forge_single(char *, s);
}
__unsafe static inline char *mw_strdup(const char *s)
{
    char *r = strdup(s);
    return __unsafe_forge_single(char *, r);
}
__unsafe static inline char *mw_strndup(const char *s, size_t n)
{
    const char *__unsafe_indexable q = (const char *__unsafe_indexable)s;
    size_t k = 0;
    while (k < n && q[k] != 0) k++;
    char *__unsafe_indexable r = (char *__unsafe_indexable)malloc(k + 1);
    if (!r) return NULL;
    for (size_t i = 0; i < k; i++) r[i] = q[i];
    r[k] = 0;
    return __unsafe_forge_single(char *, r);
}
__unsafe static inline char *_Nullable mw_getenv(const char *s)
{
    return __unsafe_forge_single(char *, getenv(s));
}

/* setlocale changes process-global thread state; keep eager setup calls in
 * one audited boundary for callers initializing before threads start. */
__unsafe static inline void mw_setlocale(int category, const char *locale)
{
    (void)setlocale(category, locale);
}

/* setenv/unsetenv are libc process-environment mutations outside Safe C's
 * buffer contracts; keep both updates here and optionally copy the prior
 * value before replacing it. */
__unsafe static inline char *__null_terminated _Nullable
mw_env_update(const char *name _Noescape, const char *val _Noescape, int save)
{
    char *copy = NULL;
    if (save) {
        const char *__single _Nullable old = mw_getenv(name);
        if (old) copy = mw_strdup(old);
    }
    if (val) setenv(name, val, 1);
    else     unsetenv(name);
    return copy ? __unsafe_forge_null_terminated(char *, copy) : NULL;
}

/* mmap/munmap have no Safe C access contracts; keep both raw shared-mapping
 * calls in this single audited boundary. `op` 0 maps, 1 unmaps. */
__unsafe static inline void *mw_shm_map(int op, void *_Nullable addr,
                                        size_t size, int fd)
{
    if (op == 1) {
        (void)munmap(addr, size);
        return NULL;
    }
    return mmap(addr, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
}

/* mkdir is a raw filesystem syscall boundary; keep its path-count contract
 * here while callers retain checked buffers. */
__unsafe static inline int mw_mkdir(char *__counted_by(n) path, size_t n,
                                    mode_t mode)
{
    (void)n;
    return mkdir(path, mode);
}

/* posix_spawnp needs the mutable process environment and an access-size
 * contract Safe C cannot express; keep this one spawn boundary audited. */
__unsafe static inline int mw_posix_spawn_motif(pid_t *pid,
                                                const char *file,
                                                const char *profile,
                                                const char *target)
{
    char *argv[] = {
        __unsafe_forge_single(char *, file),
        __unsafe_forge_single(char *, "decor"),
        __unsafe_forge_single(char *, "-a"),
        __unsafe_forge_single(char *, profile),
        __unsafe_forge_single(char *, "-t"),
        __unsafe_forge_single(char *, target), NULL
    };
    extern char **environ;
    return posix_spawnp(pid, file, NULL, NULL, argv, environ);
}

__unsafe _No_bounds_checks static inline void mw_memcpy_impl(void *dst, const void *src, size_t n)
{
    __builtin_memcpy(dst, src, n);
}
/* Take pointers through __unsafe_forge_single so string literals and
 * __null_terminated arguments are accepted at the call boundary. */
#define mw_memcpy(dst, src, n) \
    mw_memcpy_impl((void *)__unsafe_forge_single(void *, (dst)), \
                   (const void *)__unsafe_forge_single(const void *, (src)), (n))

__unsafe _No_bounds_checks static inline void mw_memset_impl(void *dst, int c, size_t n)
{
    __builtin_memset(dst, c, n);
}
#define mw_memset(dst, c, n) \
    mw_memset_impl((void *)__unsafe_forge_single(void *, (dst)), (c), (n))

__unsafe _No_bounds_checks static inline int mw_memcmp_impl(const void *a, const void *b, size_t n)
{
    return __builtin_memcmp(a, b, n);
}
#define mw_memcmp(a, b, n) \
    mw_memcmp_impl((const void *)__unsafe_forge_single(const void *, (a)), \
                   (const void *)__unsafe_forge_single(const void *, (b)), (n))


/* Wayland's list/array iteration macros do pointer arithmetic on plain
 * single pointers, which Safe C rejects at the expansion site.  These
 * equivalents do the offset arithmetic in uintptr_t and forge the result. */
#define MW_WL_CONTAINER_OF(ptr, sample, member) \
    ({ __typeof__(*(sample)) *__single __mw_r = NULL; \
       __unsafe { __mw_r = (__typeof__(*(sample)) *__single)__unsafe_forge_single(void *, \
           (void *)((uintptr_t)__unsafe_forge_single(void *, (ptr)) - \
                    offsetof(__typeof__(*(sample)), member))); } \
       __mw_r; })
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
    ({ type *__single __mw_r = NULL; \
       __unsafe { __mw_r = (type *__single)__unsafe_forge_single(void *, (p)); } \
       __mw_r; })
#define MW_WL_ARRAY_FOR_EACH(pos, array) \
    for (pos = MW_WL_ARRAY_PTR(__typeof__(*(pos)), (array)->data); \
         (uintptr_t)(void *)pos < (uintptr_t)(void *)((array)->data) + (array)->size; \
         pos = MW_WL_ARRAY_PTR(__typeof__(*(pos)), \
             (void *)((uintptr_t)(void *)pos + sizeof(*(pos)))))

/* Wayland protocol add_listener wrappers take type-erased callback data and
 * generated function-pointer signatures; keep the registration cast boundary
 * here so call sites remain checked. */
#define MW_ADD_LISTENER(fn, proxy, listener, data) do { \
    __unsafe { (void)fn((proxy), (listener), (void *)(uintptr_t)(data)); } \
} while (0)

typedef size_t (*MwFreadFn)(void *, size_t, size_t, FILE *);
__unsafe _No_bounds_checks static inline size_t mw_fread_impl(void *p, size_t sz, size_t n, FILE *f)
{
    MwFreadFn fn = (MwFreadFn)fread;
    return fn(p, sz, n, f);
}
#define mw_fread(p, sz, n, f) \
    mw_fread_impl((void *)__unsafe_forge_single(void *, (p)), (sz), (n), (f))

/* Indexed view of raw array storage after explicit bounds checks. */
#define MW_AT(type, base, i) \
    ({ type *__single __mw_at_r; \
       __unsafe { __mw_at_r = __unsafe_forge_single(type *, &((type *__unsafe_indexable)(base))[(i)]); } \
       __mw_at_r; })

/* Restore a typed pointer from type-erased Wayland/callback data or a legacy
 * long-valued attribute slot. */
#define MW_FORGE_PTR(type, v) \
    ({ type __mw_forge_r; \
       __unsafe { __mw_forge_r = __unsafe_forge_single(type, (void *)(uintptr_t)(v)); } \
       __mw_forge_r; })

#endif /* MW_SAFE_H */
