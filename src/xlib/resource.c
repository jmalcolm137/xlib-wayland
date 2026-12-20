/* resource.c — Xlib resource manager (Xrm) for the Motif/Wayland Xlib.
 *
 * This is a self-contained implementation of the public Xrm API declared in
 * <X11/Xresource.h>.  It is intentionally independent of internal.h so that it
 * builds (and links into libX11) without the Wayland/XKB/pixman dependencies.
 *
 * Representation
 * --------------
 * Quarks are interned in a process-global string table.  A resource database
 * (XrmDatabase, i.e. struct _XrmHashBucketRec) is a flat list of complete
 * resource entries.  Each entry carries its own name/class quark list, its
 * tight/loose binding list, a representation type and a copied value.
 *
 * Lookup evaluates every entry against the query name/class lists with full
 * wildcard semantics (tight '.', loose '*', '?'/XrmQANY and class fallback) and
 * picks the entry whose match is "most specific" under the classic Xrm
 * precedence rules.  See the report accompanying this file for the exact
 * behaviours implemented versus approximated.
 *
 * Standard headers only, plus Xlib.h / Xresource.h:
 *     gcc -c -std=gnu11 -Wall -Wextra -I/usr/include resource.c
 */

#include "mw_safe.h"
#include "internal.h"
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <pthread.h>
#include <sys/stat.h>
#include <unistd.h>

#pragma GCC visibility push(default)
#include <X11/Xlib.h>
#include <X11/Xresource.h>
#pragma GCC visibility pop

/* Public Xrm APIs in real <X11/Xresource.h> pass legacy raw arrays without
 * Safe C bounds annotations (XrmQuarkList/XrmBindingList/XrmOptionDescList are
 * plain pointer typedefs).  These typed views restore bounds at that ABI
 * boundary once the caller, sentinel scan or public length argument has
 * established them.  They are required to keep the Xorg Xrm pointer ABI and
 * add no runtime work; indexing through the views stays checked. */
static const XrmQuark *__bidi_indexable
xrm_quark_view(XrmQuarkList q, size_t n)
{
    (void)n;
    __unsafe { return __unsafe_forge_bidi_indexable(const XrmQuark *, q, n); }
}
static XrmQuark *__bidi_indexable
xrm_quark_mut(XrmQuarkList q, size_t n)
{
    (void)n;
    /* Public Xrm raw array/handle ABI view; installed Xresource.h cannot carry Safe C bounds, zero-cost. */
    __unsafe { return __unsafe_forge_bidi_indexable(XrmQuark *, q, n); }
}
/* Public Xrm binding lists also carry no Safe C bounds annotation in the
 * installed Xresource.h; the caller supplies a validated element count and
 * these views restore the typed array contract with zero runtime cost. */
static const XrmBinding *__bidi_indexable
xrm_binding_view(XrmBindingList b, size_t n)
{
    (void)n;
    __unsafe { return __unsafe_forge_bidi_indexable(const XrmBinding *, b, n); }
}
static XrmBinding *__bidi_indexable
xrm_binding_mut(XrmBindingList b, size_t n)
{
    (void)n;
    /* Public Xrm raw array/handle ABI view; installed Xresource.h cannot carry Safe C bounds, zero-cost. */
    __unsafe { return __unsafe_forge_bidi_indexable(XrmBinding *, b, n); }
}
/* Public XrmOptionDescList and argv list ABI bounds come from the caller
 * (XrmParseCommand's table_count and argc); the installed Xorg declarations
 * cannot carry counted_by, so these zero-cost views restore bounds for
 * checked iteration while preserving the public pointer types. */
static XrmOptionDescRec *__bidi_indexable
xrm_options_view(XrmOptionDescList options, size_t n)
{
    (void)n;
    __unsafe {
        return __unsafe_forge_bidi_indexable(XrmOptionDescRec *, options, n);
    }
}
static char *__null_terminated _Nullable *__bidi_indexable
xrm_cstr_array_view(char *__null_terminated _Nullable *argv, size_t n)
{
    (void)n;
    /* Public Xrm raw array/handle ABI view; installed Xresource.h cannot carry Safe C bounds, zero-cost. */
    __unsafe {
        return __unsafe_forge_bidi_indexable(
            char *__null_terminated _Nullable *, argv, n);
    }
}
/* Public Xrm search-list and hash-word ABI conversions: XrmQGetSearchList
 * returns a packed XrmHashTable* where slots encode opaque XrmDatabase and
 * quark pointers as integer/hash words, and XrmQGetSearchResource receives
 * that packed list.  Real Xresource.h has no Safe C representation for this
 * packed layout; these helpers are the single zero-cost ABI conversion needed
 * for checked callers to use the public search-list contract. */
static XrmHashTable *__bidi_indexable
xrm_hash_list_view(XrmHashTable *list, size_t n)
{
    (void)n;
    __unsafe {
        return __unsafe_forge_bidi_indexable(XrmHashTable *, list, n);
    }
}
/* XrmHashTable/XrmDatabase are the public opaque packed handle types stored
 * in XrmHashTable slots; real Xresource.h cannot express the pointer/integer
 * encoding in Safe C.  These single casts preserve that Xorg ABI with zero
 * runtime instructions. */
static XrmHashTable
xrm_hash_from_word(uintptr_t v)
{
    __unsafe { return __unsafe_forge_single(XrmHashTable, (void *)v); }
}
static XrmDatabase
xrm_db_from_hash(XrmHashTable v)
{
    __unsafe { return __unsafe_forge_single(XrmDatabase, (void *)(uintptr_t)v); }
}
/* Legacy resource parsers and command parsing pass substrings as pointers
 * into an existing NUL-terminated buffer (XrmValue/XrmParseCommand storage).
 * Real Xresource.h exposes no length/terminator annotations; after callers
 * bound the offset, these helpers restore the NUL-terminated string contract
 * with a zero-cost pointer retag. */
static char *__null_terminated
xrm_cstr_at(char *__null_terminated s, size_t off)
{
    /* Returns a suffix pointer into an existing NUL-terminated Xrm line at a
     * caller-validated offset; Safe C only permits +1 on a terminated pointer,
     * so this zero-cost retag preserves the Xrm ABI's substring pointers. */
    __unsafe {
        return __unsafe_forge_null_terminated(char *,
            (void *)((uintptr_t)s + off));
    }
}
static const char *__null_terminated
xrm_cstr_at_const(const char *__null_terminated s, size_t off)
{
    /* Const suffix pointer into an existing NUL-terminated Xrm line at a
     * caller-validated offset; Safe C only allows +1 on terminated pointers,
     * so this zero-cost ABI retag keeps the Xrm substring contract. */
    __unsafe {
        return __unsafe_forge_null_terminated(const char *,
            (void *)((uintptr_t)s + off));
    }
}

/* ================================================================== quarks */

typedef struct QuarkNode {
    struct QuarkNode *_Nullable next;
    unsigned long     hash;
    XrmQuark          quark;
    char             *__null_terminated _Nullable name;
} QuarkNode;

#define QUARK_BUCKETS 1024

static pthread_mutex_t quark_lock = PTHREAD_MUTEX_INITIALIZER;
static QuarkNode *quark_buckets[QUARK_BUCKETS];
static char     *__null_terminated _Nullable *__bidi_indexable _Nullable quark_names = NULL;
static int        quark_count = 0;
static int        quark_cap = 0;
static XrmQuark   next_unique = -1;

/* Cached well-known quarks ("String" and "?"). */
static XrmQuark quark_String = NULLQUARK;
static XrmQuark quark_ANY = NULLQUARK;

/* Hashes a legacy C string by byte scan over its plain pointer. */
static unsigned long
hash_string(const char *__null_terminated s)
{
    /* FNV-1a */
    const char *__bidi_indexable si = __null_terminated_to_indexable(s);
    unsigned long h = 1469598103934665603UL;
    for (size_t i = 0; si[i]; i++) {
        h ^= (unsigned char)si[i];
        h *= 1099511628211UL;
    }
    return h;
 }
/* Grows the process-global quark-name table with realloc. */
static Bool
grow_quarks(int need)
{
    int ncap = quark_cap ? quark_cap : 64;
    while (ncap <= need)
        ncap *= 2;
    char *__null_terminated _Nullable *__bidi_indexable nn =
        calloc((size_t)ncap, sizeof(char *));
    if (!nn)
        return False;
    if (quark_names)
        for (int i = 0; i < quark_cap; i++)
            nn[i] = quark_names[i];
    free(quark_names);
    quark_names = nn;
    quark_cap = ncap;
    return True;
 }

/* Interns into the locked global quark table; raw bucket/node/name-pointer
 * mutation stays together at this allocation boundary. */
static XrmQuark
intern(const char *__null_terminated s)
{
    if (!s)
        return NULLQUARK;
    unsigned long h = hash_string(s);
    pthread_mutex_lock(&quark_lock);
    for (QuarkNode *__single n = quark_buckets[h % QUARK_BUCKETS];
         n; n = n->next)
        if (n->hash == h && n->name && strcmp(n->name, s) == 0) {
            XrmQuark q = n->quark;
            pthread_mutex_unlock(&quark_lock);
            return q;
        }

    XrmQuark q = (XrmQuark)(quark_count + 1);
    if (q >= quark_cap && !grow_quarks((int)q)) {
        pthread_mutex_unlock(&quark_lock);
        return NULLQUARK;
    }

    const char *__bidi_indexable si = __null_terminated_to_indexable(s);
    size_t len = 0;
    while (si[len]) len++;
    char *__bidi_indexable copy = malloc(len + 1);
    if (!copy) {
        pthread_mutex_unlock(&quark_lock);
        return NULLQUARK;
    }
    for (size_t i = 0; i <= len; i++)
        copy[i] = si[i];

    QuarkNode *__single _Nullable node = malloc(sizeof *node);
    if (!node) {
        free(copy);
        pthread_mutex_unlock(&quark_lock);
        return NULLQUARK;
    }
    node->hash = h;
    node->quark = q;
    node->name = mw_xlib_cstr(copy);
    node->next = quark_buckets[h % QUARK_BUCKETS];
    quark_buckets[h % QUARK_BUCKETS] = node;
    if (quark_names)
        quark_names[(int)q] = node->name;
    quark_count = (int)q;
    pthread_mutex_unlock(&quark_lock);
    return q;
}

static pthread_once_t xrm_once = PTHREAD_ONCE_INIT;

static void
xrm_init_body(void)
{
    quark_String = intern("String");
    quark_ANY = intern("?");
 }

static void
xrm_init_once(void)
{
    pthread_once(&xrm_once, xrm_init_body);
 }

void
XrmInitialize(void)
{
    xrm_init_once();
 }

XrmQuark
XrmStringToQuark(_Xconst char *__null_terminated name)
{
    return intern(name);
 }

XrmQuark
XrmPermStringToQuark(_Xconst char *__null_terminated name)
{
    /* We always copy; the permanence contract only guarantees the caller's
     * string outlives the quark, which copying trivially satisfies. */
    return intern(name);
 }

XrmQuark
XrmUniqueQuark(void)
{
    pthread_mutex_lock(&quark_lock);
    XrmQuark q = next_unique;
    next_unique--;
    if (next_unique == 0)      /* never hand out NULLQUARK */
        next_unique = -1;
    pthread_mutex_unlock(&quark_lock);
    return q;
 }

/* Looks up a quark string in the process-global table; the returned entry is
 * a copied null-terminated name or NULL for an invalid quark. */
XrmString _Nullable
XrmQuarkToString(XrmQuark quark)
{
    pthread_mutex_lock(&quark_lock);
    char *__single _Nullable res = NULL;
    if (quark > 0 && (int)quark <= quark_count && quark_names) {
        char *__null_terminated _Nullable name = quark_names[(int)quark];
        if (name) res = mw_abi_str(name);
    }
    pthread_mutex_unlock(&quark_lock);
    return res;
}

/* Scans a NULLQUARK-terminated quark list; the public XrmQGetSearch* and
 * XrmPut* signatures carry no element count, so the sentinel terminator is
 * the only available bound and Safe C cannot walk the raw XrmQuark pointer
 * without this single ABI boundary.  The scan performs only the reads the
 * Xrm API itself requires and adds no extra runtime cost. */
static int
quark_list_len(XrmQuarkList q)
{
    if (!q) return 0;
    /* The public list is NULLQUARK-terminated and has no count parameter; scan
     * its terminator at this single raw ABI boundary. */
    int n = 0;
    __unsafe {
        const XrmQuark *p = q;
        while (*p != NULLQUARK) { n++; p++; }
    }
    return n;
 }

/* =========================================== string -> quark list parsing */

/* Tokenizes a C string into the caller quark array. */
void
XrmStringToQuarkList(_Xconst char *__null_terminated _Nullable name,
                     XrmQuarkList quarks)
{
    if (!quarks)
        return;
    size_t cap = name ? strlen(name) + 2 : 1;
    XrmQuark *__bidi_indexable qv = xrm_quark_mut(quarks, cap);
    if (!name) {
        qv[0] = NULLQUARK;
        return;
    }

    const char *__bidi_indexable s = __null_terminated_to_indexable(name);
    int have = 0;
    size_t start = 0;
    for (size_t i = 0;; i++) {
        char c = s[i];
        if (c == '.' || c == '*' || c == '\0') {
            /* Xorg always terminates the final component at the NUL, even
             * when the specifier ends in a separator ("a." -> a, ""). */
            if (i > start || c == '\0') {
                size_t len = i - start;
                char *__null_terminated _Nullable tmp = strndup(&s[start], len);
                if (tmp) {
                    qv[have++] = intern(tmp);
                    free(tmp);
                } else {
                    qv[have++] = NULLQUARK;
                }
            }
            if (c == '\0')
                break;
            start = i + 1;
        }
    }
    qv[have] = NULLQUARK;
 }

/* Tokenizes a C string into caller binding/quark arrays. */
void
XrmStringToBindingQuarkList(_Xconst char *__null_terminated _Nullable name,
                            XrmBindingList bindings, XrmQuarkList quarks)
{
    if (!quarks)
        return;
    if (!bindings) {
        XrmStringToQuarkList(name, quarks);
        return;
    }
    size_t cap = name ? strlen(name) + 2 : 1;
    XrmQuark *__bidi_indexable qv = xrm_quark_mut(quarks, cap);
    if (!name) {
        qv[0] = NULLQUARK;
        return;
    }
    XrmBinding *__bidi_indexable bv = xrm_binding_mut(bindings, cap);

    const char *__bidi_indexable s = __null_terminated_to_indexable(name);
    XrmBinding binding = XrmBindTightly;
    int have = 0;
    size_t start = 0;
    for (size_t i = 0;; i++) {
        char c = s[i];
        if (c == '.' || c == '*' || c == '\0') {
            if (i > start || c == '\0') {
                size_t len = i - start;
                char *__null_terminated _Nullable tmp = strndup(&s[start], len);
                bv[have] = binding;
                if (tmp) {
                    qv[have] = intern(tmp);
                    free(tmp);
                } else {
                    qv[have] = NULLQUARK;
                }
                have++;
                binding = XrmBindTightly;
            }
            if (c == '\0')
                break;
            start = i + 1;
            if (c == '*')
                binding = XrmBindLoosely;
        }
    }
    qv[have] = NULLQUARK;
 }

/* ============================================================== database */

typedef struct RmEntry {
    struct RmEntry *_Nullable next;
    int             n;          /* number of components */
    XrmBinding     *__bidi_indexable _Nullable bindings;   /* [n] */
    XrmQuark       *__bidi_indexable _Nullable quarks;     /* [n] */
    XrmRepresentation type;
    unsigned int    size;       /* value byte count (String values include NUL) */
    char           *__bidi_indexable _Nullable value;
} RmEntry;

struct _XrmHashBucketRec {
    RmEntry          *_Nullable entries;
    RmEntry          *_Nullable tail;
};

static XrmDatabase _Nullable
new_database(void)
{
    return calloc(1, sizeof(struct _XrmHashBucketRec));
 }

static void
free_entry(RmEntry *e)
{
    if (!e)
        return;
    free(e->bindings);
    free(e->quarks);
    free(e->value);
    free(e);
 }

static void
destroy_database(XrmDatabase _Nullable db)
{
    if (!db)
        return;
    RmEntry *__single e = db->entries;
    while (e) {
        RmEntry *__single next = e->next;
        free_entry(e);
        e = next;
    }
    free(db);
 }

/* Compares entry quark/binding arrays. */
static Bool
entry_key_equal(const RmEntry *e, XrmBindingList _Nullable bindings,
                XrmQuarkList _Nullable quarks)
{
    int i;
    if (!quarks || !e->quarks || !e->bindings) return False;
    const XrmQuark *__bidi_indexable qv =
        xrm_quark_view(quarks, (size_t)e->n);
    const XrmBinding *__bidi_indexable bv =
        bindings ? xrm_binding_view(bindings, (size_t)e->n) : NULL;
    for (i = 0; i < e->n; i++)
        if (e->quarks[i] != qv[i])
            return False;
    for (i = 0; i < e->n; i++) {
        XrmBinding b = bv ? bv[i] : XrmBindTightly;
        if (e->bindings[i] != b)
            return False;
    }
    return True;
 }

/* Allocates/copies entry quark, binding and value buffers. */
static void
put_entry(XrmDatabase db, XrmBindingList bindings, XrmQuarkList quarks,
          XrmRepresentation type, XrmValue *value)
{
    int n;
    RmEntry *__single e;
    unsigned int sz;

    if (!db || !quarks)
        return;
    n = quark_list_len(quarks);
    if (n <= 0)
        return;
    const XrmQuark *__bidi_indexable qv =
        xrm_quark_view(quarks, (size_t)n);
    const XrmBinding *__bidi_indexable bv =
        bindings ? xrm_binding_view(bindings, (size_t)n) : NULL;

    for (e = db->entries; e; e = e->next) {
        if (e->n == n && entry_key_equal(e, bindings, quarks)) {
            free(e->value);
            e->value = NULL;
            e->size = 0;
            char *__bidi_indexable _Nullable copy = NULL;
            sz = value ? value->size : 0;
            if (sz && value && value->addr) {
                copy = malloc((size_t)sz + 1);
                if (!copy)
                    return;
                const unsigned char *__bidi_indexable src =
                    mw_xlib_text_bytes(value->addr, sz);
                for (unsigned int i = 0; i < sz; i++)
                    copy[i] = (char)src[i];
                copy[sz] = '\0';
            }
            e->type = type;
            e->size = sz;
            e->value = copy;
            return;
        }
    }

    e = calloc(1, sizeof(*e));
    if (!e)
        return;
    e->n = n;
    e->bindings = malloc((size_t)n * sizeof(XrmBinding));
    e->quarks = malloc((size_t)n * sizeof(XrmQuark));
    if (!e->bindings || !e->quarks) {
        free_entry(e);
        return;
    }
    for (int i = 0; i < n; i++) {
        e->bindings[i] = bv ? bv[i] : XrmBindTightly;
        e->quarks[i] = qv[i];
    }

    sz = value ? value->size : 0;
    if (sz && value && value->addr) {
        char *__bidi_indexable v = malloc((size_t)sz + 1);
        if (!v) {
            free_entry(e);
            return;
        }
        const unsigned char *__bidi_indexable src =
            mw_xlib_text_bytes(value->addr, sz);
        for (unsigned int i = 0; i < sz; i++)
            v[i] = (char)src[i];
        v[sz] = '\0';
        e->value = v;
    }
    e->type = type;
    e->size = sz;

    if (db->tail)
        db->tail->next = e;
    else
        db->entries = e;
    db->tail = e;
 }

/* =============================================================== matching */

/*
 * Match ranks, evaluated at a single query position.  Lower is better; this
 * encodes the classic Xrm preference order (name before class before '?',
 * tight before loose) and the fact that matching an earlier query position
 * always beats skipping it.
 */
#define RANK_SKIP 6

static int
match_rank(XrmQuark v, XrmQuark name, XrmQuark cls, Bool tight)
{
    if (v == name)
        return tight ? 0 : 1;
    if (v == cls)
        return tight ? 2 : 3;
    if (v == quark_ANY)
        return tight ? 4 : 5;
    return -1;
 }

/*
 * Depth-first match of one entry against a complete query.  Choices are
 * explored earliest-position-first, so the first successful alignment found is
 * also the lexicographically most specific one for this entry.
 */
/* Recursive wildcard matcher over entry/query quark lists. */
static Bool
match_rec(const RmEntry *e, int ei, int qi,
          const XrmQuark *__bidi_indexable _Nullable names,
          const XrmQuark *__bidi_indexable _Nullable classes,
          int m, int *__bidi_indexable ranks)
{
    XrmQuark v;
    if (!e->quarks || !e->bindings || !names || !classes || !ranks)
        return False;
    if (ei == e->n)
        return qi == m;
    if (qi > m)
        return False;

    v = e->quarks[ei];
    if (e->bindings[ei] == XrmBindTightly) {
        int r;
        int old;
        if (qi >= m)
            return False;
        r = match_rank(v, names[qi], classes[qi], True);
        if (r < 0)
            return False;
        old = ranks[qi];
        ranks[qi] = r;
        if (match_rec(e, ei + 1, qi + 1, names, classes, m, ranks))
            return True;
        ranks[qi] = old;
        return False;
    } else {
        int j;
        for (j = qi; j < m; j++) {
            int r = match_rank(v, names[j], classes[j], False);
            int old;
            if (r < 0)
                continue;
            old = ranks[j];
            ranks[j] = r;
            if (match_rec(e, ei + 1, j + 1, names, classes, m, ranks))
                return True;
            ranks[j] = old;
        }
        return False;
    }
 }

static int
cmp_ranks(const int *__counted_by(n) a, const int *__counted_by(n) b, int n)
{
    for (int i = 0; i < n; i++)
        if (a[i] != b[i])
            return a[i] - b[i];
    return 0;
 }

/* Evaluates all entries against query/rank arrays. */
static RmEntry *_Nullable
best_match(XrmDatabase db, XrmQuarkList names, XrmQuarkList classes, int m)
{
    RmEntry *__single _Nullable best = NULL;
    int stack_ranks[32], stack_best[32];
    int *__bidi_indexable ranks = stack_ranks;
    int *__bidi_indexable best_ranks = stack_best;
    if (m > 32) {
        ranks = malloc((size_t)m * sizeof(int));
        best_ranks = malloc((size_t)m * sizeof(int));
    }
    RmEntry *__single e;

    xrm_init_once();
    if (!db || m <= 0 || !names || !ranks || !best_ranks) {
        if (ranks != stack_ranks) free(ranks);
        if (best_ranks != stack_best) free(best_ranks);
        return NULL;
    }
    const XrmQuark *__bidi_indexable nv =
        xrm_quark_view(names, (size_t)m);
    const XrmQuark *__bidi_indexable cv =
        classes ? xrm_quark_view(classes, (size_t)m) : NULL;

    XrmQuark last_n = nv[m - 1];
    XrmQuark last_c = cv ? cv[m - 1] : NULLQUARK;

    for (e = db->entries; e; e = e->next) {
        int i;
        if (e->n < 1 || !e->quarks)
            continue;
        /* Fast reject on the leaf quark: in Xrm the final component of a rule
         * must match the final component of the query (name, class, or '?'). */
        XrmQuark eq = e->quarks[e->n - 1];
        if (eq != last_n && eq != last_c && eq != quark_ANY)
            continue;
        for (i = 0; i < m; i++)
            ranks[i] = RANK_SKIP;
        if (!match_rec(e, 0, 0, nv, cv, m, ranks))
            continue;
        if (!best || cmp_ranks(ranks, best_ranks, m) < 0) {
            best = e;
            for (i = 0; i < m; i++)
                best_ranks[i] = ranks[i];
        }
    }

    if (ranks != stack_ranks) free(ranks);
    if (best_ranks != stack_best) free(best_ranks);
    return best;
 }

/* ========================================================== put interface */

void
XrmQPutResource(XrmDatabase _Nullable *pdb, XrmBindingList bindings,
                XrmQuarkList quarks, XrmRepresentation type, XrmValue *value)
{
    if (!pdb)
        return;
    if (!*pdb) {
        *pdb = new_database();
        if (!*pdb)
            return;
    }
    put_entry(*pdb, bindings, quarks, type, value);
 }

void
XrmPutResource(XrmDatabase _Nullable *pdb, _Xconst char *__null_terminated specifier,
               _Xconst char *__null_terminated type, XrmValue *value)
{
    size_t cap;
    XrmBinding *__single bindings;
    XrmQuark *__single quarks;

    if (!pdb || !specifier)
        return;
    cap = strlen(specifier) + 2;
    bindings = (XrmBinding *)malloc(cap * sizeof(XrmBinding));
    quarks = (XrmQuark *)malloc(cap * sizeof(XrmQuark));
    if (!bindings || !quarks) {
        free(bindings);
        free(quarks);
        return;
    }
    XrmStringToBindingQuarkList(specifier, bindings, quarks);
    XrmQPutResource(pdb, bindings, quarks, XrmStringToQuark(type), value);
    free(bindings);
    free(quarks);
 }

void
XrmQPutStringResource(XrmDatabase _Nullable *pdb, XrmBindingList bindings,
                      XrmQuarkList quarks, _Xconst char *__null_terminated str)
{
    XrmValue value;

    xrm_init_once();
    value.addr = (XPointer)mw_abi_str(str);
    value.size = (unsigned int)(strlen(str) + 1);
    XrmQPutResource(pdb, bindings, quarks, quark_String, &value);
 }

void
XrmPutStringResource(XrmDatabase _Nullable *pdb, _Xconst char *__null_terminated specifier,
                     _Xconst char *__null_terminated str)
{
    size_t cap;
    XrmBinding *__single bindings;
    XrmQuark *__single quarks;

    if (!pdb || !specifier || !str)
        return;
    cap = strlen(specifier) + 2;
    bindings = (XrmBinding *)malloc(cap * sizeof(XrmBinding));
    quarks = (XrmQuark *)malloc(cap * sizeof(XrmQuark));
    if (!bindings || !quarks) {
        free(bindings);
        free(quarks);
        return;
    }
    XrmStringToBindingQuarkList(specifier, bindings, quarks);
    XrmQPutStringResource(pdb, bindings, quarks, str);
    free(bindings);
    free(quarks);
 }

/* ======================================================= database parsing */

/* Read one logical line from an already bounded string view at *pos,
 * honouring backslash-newline continuations and stripping the leading
 * whitespace of a continuation.  Returns a malloc'd NUL-terminated string and
 * advances *pos past the consumed input. */
static char *__null_terminated _Nullable
read_logical_line_at(const char *__bidi_indexable p, size_t *pos)
{
    size_t cap = 128, len = 0, i = *pos;
    char *__bidi_indexable b = malloc(cap);
    if (!b)
        return NULL;
    for (;;) {
        unsigned char c = (unsigned char)p[i];
        if (c == '\0') break;
        if (c == '\n') { i++; break; }
        if (c == '\r') { i++; continue; }
        if (c == '\\') {
            if (p[i + 1] == '\n') {
                i += 2;
                continue;
            }
            if (p[i + 1] == '\r' && p[i + 2] == '\n') {
                i += 3;
                continue;
            }
        }
        if (len + 2 > cap) {
            size_t ncap = cap * 2;
            char *__bidi_indexable nb = malloc(ncap);
            if (!nb) {
                free(b);
                *pos = i;
                return NULL;
            }
            for (size_t k = 0; k < len; k++)
                nb[k] = b[k];
            free(b);
            b = nb;
            cap = ncap;
        }
        b[len++] = (char)c;
        i++;
    }
    b[len] = '\0';
    *pos = i;
    return mw_xlib_cstr(b);
}

/* Process backslash escapes in a value in place; returns the same pointer. */
/* Escape expansion with in-place raw read/write character pointers. */
static char *__null_terminated
unescape_inplace(char *__null_terminated s)
{
    char *__bidi_indexable p = __null_terminated_to_indexable(s);
    size_t r = 0, w = 0;
    while (p[r]) {
        if (p[r] == '\\') {
            r++;
            if (p[r] == 'n') {
                p[w++] = '\n';
                r++;
            } else if (p[r] == '\\') {
                p[w++] = '\\';
                r++;
            } else if (p[r] >= '0' && p[r] <= '7') {
                int v = 0, k = 0;
                while (k < 3 && p[r] >= '0' && p[r] <= '7') {
                    v = v * 8 + (p[r] - '0');
                    r++;
                    k++;
                }
                p[w++] = (char)v;
            } else if (p[r] == '\0') {
                break;
            } else {
                p[w++] = p[r++];
            }
        } else {
            p[w++] = p[r++];
        }
    }
    p[w] = '\0';
    return s;
}

/* Destructive resource-line tokenizer using checked in-place trimming. */
static void
parse_one_line(XrmDatabase db, char *__null_terminated line)
{
    char *__bidi_indexable p = __null_terminated_to_indexable(line);
    XrmRepresentation type = NULLQUARK;
    XrmValue value;

    size_t colon = 0;
    while (p[colon] && p[colon] != ':') colon++;
    if (!p[colon]) return;
    p[colon] = '\0';

    size_t lstart = 0;
    while (p[lstart] == ' ' || p[lstart] == '\t') lstart++;
    size_t lend = colon;
    while (lend > lstart && (p[lend - 1] == ' ' || p[lend - 1] == '\t'))
        lend--;
    p[lend] = '\0';
    if (!p[lstart]) return;

    xrm_init_once();
    type = quark_String;

    size_t eq = lstart;
    while (p[eq] && p[eq] != '=') eq++;
    if (p[eq] == '=') {
        p[eq] = '\0';
        size_t tstart = eq + 1;
        while (p[tstart] == ' ' || p[tstart] == '\t') tstart++;
        size_t tend = tstart;
        while (p[tend]) tend++;
        while (tend > tstart && (p[tend - 1] == ' ' || p[tend - 1] == '\t'))
            tend--;
        p[tend] = '\0';
        if (p[tstart])
            type = XrmStringToQuark(xrm_cstr_at(line, tstart));
        lend = eq;
        while (lend > lstart && (p[lend - 1] == ' ' || p[lend - 1] == '\t'))
            lend--;
        p[lend] = '\0';
    }

    size_t rstart = colon + 1;
    while (p[rstart] == ' ' || p[rstart] == '\t') rstart++;
    char *__null_terminated rhs_term = xrm_cstr_at(line, rstart);
    (void)unescape_inplace(rhs_term);
    size_t rlen = 0;
    while (p[rstart + rlen]) rlen++;

    size_t cap = (lend - lstart) + 2;
    XrmBinding *__single _Nullable bindings = malloc(cap * sizeof(XrmBinding));
    XrmQuark *__single _Nullable quarks = malloc(cap * sizeof(XrmQuark));
    if (!bindings || !quarks) {
        free(bindings);
        free(quarks);
        return;
    }
    const char *__null_terminated lhs = xrm_cstr_at(line, lstart);
    XrmStringToBindingQuarkList(lhs, bindings, quarks);

    value.addr = mw_abi_str(xrm_cstr_at(line, rstart));
    value.size = (unsigned int)(rlen + 1);
    put_entry(db, bindings, quarks, type, &value);

    free(bindings);
    free(quarks);
}

static char *__null_terminated _Nullable read_in_file(const char *filename);

/* `#include "file"`: a relative name is taken from the including file's
 * directory (the current directory for a string database), as in libX11. */
static void parse_database_in(XrmDatabase db, const char *data, Bool doall,
                              const char *__null_terminated _Nullable dir,
                              int depth, int *includes);

/* Depth alone does not bound the work: a file that includes itself twice
 * doubles at every level.  Cap the total number of includes per parse. */
#define XRM_MAX_INCLUDES 256
#define XRM_MAX_FILE     (16L << 20)

/* Resolves #include path strings and reads included files. */
static void include_file(XrmDatabase db, const char *__null_terminated line,
                         const char *__null_terminated _Nullable dir,
                         int depth, int *includes)
{
    const char *__bidi_indexable lp = __null_terminated_to_indexable(line);
    size_t q = 0;
    while (lp[q] && lp[q] != '"') q++;
    if (!lp[q]) return;
    size_t e = q + 1;
    while (lp[e] && lp[e] != '"') e++;
    if (!lp[e] || e == q + 1 || depth >= 100 ||
        ++*includes > XRM_MAX_INCLUDES)
        return;
    size_t nlen = e - q - 1;
    size_t dlen = (lp[q + 1] != '/' && dir) ? strlen(dir) : 0;
    char *__bidi_indexable path = malloc(dlen + 1 + nlen + 1);
    if (!path) return;
    if (dlen) {
        const char *__bidi_indexable dp = __null_terminated_to_indexable(dir);
        for (size_t i = 0; i < dlen; i++)
            path[i] = dp[i];
        path[dlen] = '/';
        for (size_t i = 0; i < nlen; i++)
            path[dlen + 1 + i] = lp[q + 1 + i];
        path[dlen + 1 + nlen] = 0;
    } else {
        for (size_t i = 0; i < nlen; i++)
            path[i] = lp[q + 1 + i];
        path[nlen] = 0;
    }
    char *__null_terminated _Nullable text =
        read_in_file(mw_xlib_cstr(path));
    if (text) {
        size_t slash = 0;
        bool have_slash = false;
        size_t plen = dlen + (dlen ? 1 : 0) + nlen;
        for (size_t i = 0; i < plen; i++)
            if (path[i] == '/') { slash = i; have_slash = true; }
        if (have_slash) path[slash] = 0;
        parse_database_in(db, text, True,
                          have_slash ? mw_xlib_cstr(path)
                                     : NULL,
                          depth + 1, includes);
        free(text);
    }
    free(path);
}

/* Wrapper around the audited database text parser. */
static void
parse_database(XrmDatabase db, const char *__null_terminated data, Bool doall)
{
    parse_database_in(db, data, doall, NULL, 0, NULL);
 }

/* Scans resource-database text with bounded directive and logical-line parsing. */
static void
parse_database_in(XrmDatabase db, const char *__null_terminated data, Bool doall,
                  const char *__null_terminated _Nullable dir,
                  int depth, int *includes)
{
    int local_includes = 0;
    if (!db || !data)
        return;
    if (!includes)
        includes = &local_includes;

    const char *__bidi_indexable p = __null_terminated_to_indexable(data);
    size_t pos = 0;
    for (;;) {
        while (p[pos] == ' ' || p[pos] == '\t' || p[pos] == '\n' || p[pos] == '\r')
            pos++;
        if (!p[pos])
            break;
        if (p[pos] == '!') {          /* comment */
            while (p[pos] && p[pos] != '\n')
                pos++;
            continue;
        }
        if (p[pos] == '#') {          /* directive: only #include is known */
            size_t start = pos;
            while (p[pos] && p[pos] != '\n')
                pos++;
            size_t end = pos;
            size_t k = start + 1;
            while (p[k] == ' ' || p[k] == '\t') k++;
            static const char include_kw[] = "include";
            bool is_include = true;
            for (size_t j = 0; j < 7; j++)
                if (p[k + j] != include_kw[j]) { is_include = false; break; }
            if (is_include) {
                size_t l = end - start;
                char *__bidi_indexable line = malloc(l + 1);
                if (line) {
                    for (size_t j = 0; j < l; j++)
                        line[j] = p[start + j];
                    line[l] = 0;
                    include_file(db,
                                 mw_xlib_cstr(line),
                                 dir, depth, includes);
                    free(line);
                }
            }
            continue;
        }
        {
            char *__null_terminated _Nullable line =
                read_logical_line_at(p, &pos);
            if (!line)
                break;
            parse_one_line(db, line);
            free(line);
        }
        if (!doall)
            break;
    }
}

XrmDatabase
XrmGetStringDatabase(const char *__null_terminated data)
{
    XrmDatabase db;

    xrm_init_once();
    db = new_database();
    if (!db)
        return NULL;
    parse_database(db, data, True);
    return db;
 }

/* Opens a bounded regular file and fills a malloc NUL-terminated byte buffer
 * with raw read() offsets; audited file I/O boundary. */
static char *__null_terminated _Nullable
read_in_file(const char *filename)
{
    struct stat st;
    size_t rd = 0;
    int fd;

    if (!filename)
        return NULL;
    /* O_NONBLOCK so a FIFO named in an #include cannot hang the open; only
     * regular files of sane size are read. */
    fd = open(filename, O_RDONLY | O_CLOEXEC | O_NONBLOCK);
    if (fd < 0)
        return NULL;
    if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode) || st.st_size < 0 ||
        st.st_size > XRM_MAX_FILE) {
        close(fd);
        return NULL;
    }
    size_t size = (size_t)st.st_size;
    char *__bidi_indexable buf = malloc(size + 1);
    if (!buf) {
        close(fd);
        return NULL;
    }
    while (rd < size) {
        ssize_t r = read(fd, &buf[rd], size - rd);
        if (r < 0 && errno == EINTR)
            continue;
        if (r <= 0)
            break;
        rd += (size_t)r;
    }
    close(fd);
    buf[rd] = 0;
    char *result = strndup(buf, rd);
    free(buf);
    return result;
 }

/* Loads a resource file and splits its directory via raw string pointers. */
XrmDatabase
XrmGetFileDatabase(_Xconst char *__null_terminated _Nullable filename)
{
    XrmDatabase db;
    if (!filename) return NULL;
    char *__null_terminated _Nullable str = read_in_file(filename);
    if (!str) return NULL;
    db = new_database();
    if (!db) {
        free(str);
        return NULL;
    }
    {
        char *__null_terminated _Nullable dir = strdup(filename);
        if (!dir) { free(str); free(db); return NULL; }
        char *__null_terminated _Nullable slash = strrchr(dir, '/');
        if (slash) slash[0] = 0;
        parse_database_in(db, str, True, slash ? dir : NULL, 0, NULL);
        free(dir);
    }
    free(str);
    return db;
 }

void
XrmPutLineResource(XrmDatabase _Nullable *pdb, const char *__null_terminated line)
{
    XrmDatabase db;

    if (!pdb || !line)
        return;
    if (!*pdb) {
        *pdb = new_database();
        if (!*pdb)
            return;
    }
    db = *pdb;
    parse_database(db, line, False);
 }

/* =========================================================== db management */

void
XrmCombineDatabase(XrmDatabase source, XrmDatabase *_Nullable target, Bool override)
{
    XrmDatabase into;

    if (!target)
        return;
    if (!*target) {
        *target = source;
        return;
    }
    into = *target;
    if (!source || source == into)
        return;

    RmEntry *__single e = ((RmEntry *__single)(source->entries));
    while (e) {
        RmEntry *__single next = ((RmEntry *__single)(e->next));
        RmEntry *__single match = ((RmEntry *__single)(NULL));

        for (RmEntry *__single t = ((RmEntry *__single)(into->entries)); t; t = t->next) {
            if (t->n == e->n && entry_key_equal(t, e->bindings, e->quarks)) {
                match = t;
                break;
            }
        }
        if (match) {
            if (override) {
                free(match->value);
                match->type = e->type;
                match->size = e->size;
                match->value = e->value;
                e->value = NULL;
            }
            free_entry(e);
        } else {
            e->next = NULL;
            if (into->tail)
                into->tail->next = e;
            else
                into->entries = e;
            into->tail = e;
        }
        e = next;
    }
    source->entries = NULL;
    source->tail = NULL;
    destroy_database(source);
 }

void
XrmMergeDatabases(XrmDatabase source, XrmDatabase *_Nullable target)
{
    XrmCombineDatabase(source, target, True);
 }

/* Loads/merges a resource file with raw directory-string handling. */
Status
XrmCombineFileDatabase(_Xconst char *__null_terminated _Nullable filename,
                       XrmDatabase *target, Bool override)
{
    char *__null_terminated _Nullable str;
    XrmDatabase db;

    if (!target || !filename)
        return 0;
    str = read_in_file(filename);
    if (!str)
        return 0;

    if (override) {
        db = *target;
        if (!db) {
            db = new_database();
            if (db) *target = db;
        }
    } else {
        db = new_database();
    }
    if (!db) {
        free(str);
        return 0;
    }
    {
        char *__null_terminated _Nullable dir = strdup(filename);
        if (!dir) { free(str); free(db); return 0; }
        char *__null_terminated _Nullable slash = strrchr(dir, '/');
        if (slash) slash[0] = 0;
        parse_database_in(db, str, True, slash ? dir : NULL, 0, NULL);
        free(dir);
    }
    free(str);

    if (!override)
        XrmCombineDatabase(db, target, False);
    return 1;
 }

/* ================================================================ lookups */

Bool
XrmQGetResource(XrmDatabase db, XrmNameList quark_name,
                XrmClassList quark_class, XrmRepresentation *_Nullable quark_type_return,
                XrmValue *_Nullable value_return)
{
    int m;
    XrmQuark *__bidi_indexable zero_classes = NULL;
    XrmClassList classes = quark_class;

    xrm_init_once();
    m = quark_list_len(quark_name);
    if (classes == NULL && m > 0) {
        zero_classes = calloc((size_t)m, sizeof(XrmQuark));
        if (!zero_classes) {
            if (quark_type_return) *quark_type_return = NULLQUARK;
            if (value_return) { value_return->addr = (XPointer)NULL; value_return->size = 0; }
            return False;
        }
        classes = zero_classes;
    }

    RmEntry *__single e = ((RmEntry *__single)(best_match(db, quark_name, classes, m)));
    free(zero_classes);

    if (e) {
        if (quark_type_return)
            *quark_type_return = e->type;
        if (value_return) {
            value_return->addr = (XPointer)e->value;
            value_return->size = e->size;
        }
        return True;
    }
    if (quark_type_return)
        *quark_type_return = NULLQUARK;
    if (value_return) {
        value_return->addr = (XPointer)NULL;
        value_return->size = 0;
    }
    return False;
 }

Bool
XrmGetResource(XrmDatabase db, _Xconst char *__null_terminated _Nullable name_str,
               _Xconst char *__null_terminated _Nullable class_str,
               char *_Nullable *pType_str, XrmValue *pValue)
{
    XrmQuark *__single names;
    XrmQuark *__single classes;
    XrmRepresentation type = NULLQUARK;
    Bool result;

    xrm_init_once();

    size_t nlen = strlen(name_str ? name_str : "");
    size_t clen = strlen(class_str ? class_str : "");
    size_t qcap = (nlen > clen ? nlen : clen) + 2;
    names = (XrmQuark *)calloc(qcap, sizeof(XrmQuark));
    classes = (XrmQuark *)calloc(qcap, sizeof(XrmQuark));
    if (!names || !classes) {
        free(names);
        free(classes);
        if (pType_str)
            *pType_str = NULLSTRING;
        if (pValue) {
            pValue->addr = (XPointer)NULL;
            pValue->size = 0;
        }
        return False;
    }

    XrmStringToQuarkList(name_str, names);
    XrmStringToQuarkList(class_str, classes);

    result = XrmQGetResource(db, names, classes, &type, pValue);
    if (pType_str)
        *pType_str = XrmQuarkToString(type);

    free(names);
    free(classes);
    return result;
 }

/* The search list is the query itself, kept in the caller's array:
 *   [0] a marker, [1] the database, [2] n, then n names and n classes.
 * As in libX11, False means the array is too short, and Xt grows it and
 * asks again -- so nothing is allocated (one allocation per call used to
 * accumulate on the database for its lifetime). */
static char search_marker;

/* Encodes libX11 search-list entries as forged pointer/word slots in the
 * caller XrmHashTable array; audited ABI layout boundary. */
Bool
XrmQGetSearchList(XrmDatabase db, XrmNameList names, XrmClassList classes,
                  XrmHashTable *list_return, int list_length)
{
    int n = quark_list_len(names);

    if (!list_return || list_length < 1)
        return False;
    XrmHashTable *__bidi_indexable lv =
        xrm_hash_list_view(list_return, (size_t)list_length);
    if (!db) {
        lv[0] = xrm_hash_from_word(0);
        return True;
    }
    if (list_length < 3 + 2 * n)
        return False;
    if (n > 0 && !names)
        return False;
    lv[0] = xrm_hash_from_word((uintptr_t)&search_marker);
    lv[1] = xrm_hash_from_word((uintptr_t)db);
    lv[2] = xrm_hash_from_word((uintptr_t)n);
    if (n > 0) {
        const XrmQuark *__bidi_indexable nv =
            xrm_quark_view(names, (size_t)n);
        const XrmQuark *__bidi_indexable cv =
            classes ? xrm_quark_view(classes, (size_t)n) : NULL;
        for (int i = 0; i < n; i++) {
            lv[3 + i] = xrm_hash_from_word((uintptr_t)nv[i]);
            lv[3 + n + i] = xrm_hash_from_word(
                (uintptr_t)(cv ? cv[i] : NULLQUARK));
        }
    }
    return True;
}

/* Decodes the libX11 search-list pointer/word layout and builds raw quark
 * query arrays. */
Bool
XrmQGetSearchResource(XrmHashTable *searchList, XrmName name, XrmClass class,
                      XrmRepresentation *pType, XrmValue *pValue)
{
    if (!searchList) {
        if (pType)
            *pType = NULLQUARK;
        if (pValue) {
            pValue->addr = (XPointer)NULL;
            pValue->size = 0;
        }
        return False;
    }
    XrmHashTable *__bidi_indexable lv = xrm_hash_list_view(searchList, 3);
    if (lv[0] != xrm_hash_from_word((uintptr_t)&search_marker)) {
        if (pType)
            *pType = NULLQUARK;
        if (pValue) {
            pValue->addr = (XPointer)NULL;
            pValue->size = 0;
        }
        return False;
    }
    XrmDatabase db = xrm_db_from_hash(lv[1]);
    int n = (int)(intptr_t)lv[2];
    if (n < 0 || (size_t)n > (SIZE_MAX - 5) / 2) {
        if (pType) *pType = NULLQUARK;
        if (pValue) {
            pValue->addr = (XPointer)NULL;
            pValue->size = 0;
        }
        return False;
    }
    lv = xrm_hash_list_view(searchList, 3 + 2 * (size_t)n);
    XrmQuark nstack[32], cstack[32];
    XrmQuark *__bidi_indexable qn = nstack, *qc = cstack;
    if (n + 2 > 32) {
        qn = malloc((size_t)(n + 2) * sizeof *qn);
        qc = malloc((size_t)(n + 2) * sizeof *qc);
        if (!qn || !qc) {
            free(qn); free(qc);
            if (pType) *pType = NULLQUARK;
            if (pValue) {
                pValue->addr = (XPointer)NULL;
                pValue->size = 0;
            }
            return False;
        }
    }
    for (int i = 0; i < n; i++) {
        qn[i] = (XrmQuark)(intptr_t)lv[3 + i];
        qc[i] = (XrmQuark)(intptr_t)lv[3 + n + i];
    }
    qn[n] = name;
    qc[n] = class;
    qn[n + 1] = NULLQUARK;
    qc[n + 1] = NULLQUARK;
    Bool result = XrmQGetResource(db, qn, qc, pType, pValue);
    if (n + 2 > 32) { free(qn); free(qc); }
    return result;
}

/* =========================================================== enumeration */

typedef Bool (*XrmEnumProc)(XrmDatabase *, XrmBindingList, XrmQuarkList,
                            XrmRepresentation *, XrmValue *, XPointer);

/* Match a name/class prefix against the start of an entry.  Returns True when
 * the prefix is consumed and the residual length satisfies the mode. */
/* Recursive enumeration-prefix matcher. */
static Bool
enum_match_rec(const RmEntry *e, int ei, int qi,
               const XrmQuark *__bidi_indexable _Nullable names,
               const XrmQuark *__bidi_indexable _Nullable classes,
               int m, int mode, int *remaining)
{
    XrmQuark v;
    if (!e->quarks || !e->bindings || !names || !classes || !remaining)
        return False;
    if (qi == m) {
        int rem = e->n - ei;
        if (mode == XrmEnumAllLevels || rem == 1) {
            *remaining = rem;
            return True;
        }
        return False;
    }
    if (ei >= e->n)
        return False;

    v = e->quarks[ei];
    if (e->bindings[ei] == XrmBindTightly) {
        if (match_rank(v, names[qi], classes[qi], True) < 0)
            return False;
        return enum_match_rec(e, ei + 1, qi + 1, names, classes, m, mode,
                              remaining);
    } else {
        int j;
        for (j = qi; j < m; j++) {
            if (match_rank(v, names[j], classes[j], False) < 0)
                continue;
            if (enum_match_rec(e, ei + 1, j + 1, names, classes, m, mode,
                               remaining))
                return True;
        }
        return False;
    }
 }

/* Walks database entries and invokes the caller callback with copied
 * binding/quark arrays. */
Bool
XrmEnumerateDatabase(XrmDatabase db, XrmNameList name_prefix,
                     XrmClassList class_prefix, int mode, XrmEnumProc proc,
                     XPointer closure)
{
    int m;
    RmEntry *__single e;

    if (!db || !proc)
        return False;
    xrm_init_once();

    m = quark_list_len(name_prefix);
    if (!class_prefix && m > 0) class_prefix = name_prefix;
    const XrmQuark *__bidi_indexable nv =
        name_prefix ? xrm_quark_view(name_prefix, m > 0 ? (size_t)m : 1) : NULL;
    const XrmQuark *__bidi_indexable cv =
        class_prefix ? xrm_quark_view(class_prefix, m > 0 ? (size_t)m : 1) : NULL;
    for (e = db->entries; e; e = e->next) {
        int remaining = 0;

        if (!enum_match_rec(e, 0, 0, nv, cv, m, mode, &remaining))
            continue;
        if (!e->bindings || !e->quarks)
            continue;

        XrmBinding *__bidi_indexable bindings =
            malloc((size_t)(e->n + 1) * sizeof(XrmBinding));
        XrmQuark *__bidi_indexable quarks =
            malloc((size_t)(e->n + 1) * sizeof(XrmQuark));
        if (!bindings || !quarks) {
            free(bindings);
            free(quarks);
            continue;
        }
        for (int i = 0; i < e->n; i++) {
            bindings[i] = e->bindings[i];
            quarks[i] = e->quarks[i];
        }
        bindings[e->n] = XrmBindTightly;
        quarks[e->n] = NULLQUARK;

        XrmValue v;
        v.addr = (XPointer)e->value;
        v.size = e->size;
        XrmRepresentation t = e->type;
        Bool stop = (*proc)(&db, bindings, quarks, &t, &v, closure);

        free(bindings);
        free(quarks);
        if (stop)
            return True;
    }
    return False;
 }

/* ========================================================== file writing */

/* Walks public binding/quark arrays while printing resource names. */
static void
dump_binding_quarks(FILE *f, XrmBindingList bindings, XrmQuarkList quarks)
{
    if (!quarks || !bindings) return;
    int n = quark_list_len(quarks);
    const XrmQuark *__bidi_indexable qv = xrm_quark_view(quarks, (size_t)n + 1);
    const XrmBinding *__bidi_indexable bv =
        xrm_binding_view(bindings, (size_t)n);
    Bool seen = False;
    for (int i = 0; i < n; i++) {
        if (bv[i] == XrmBindLoosely)
            fputc('*', f);
        else if (seen)
            fputc('.', f);
        seen = True;
        XrmString _Nullable qs = XrmQuarkToString(qv[i]);
        if (qs)
            fputs(mw_xlib_cstr(qs), f);
    }
}

/* Prints a resource value from its legacy addr/size pair. */
static void
dump_value(FILE *f, XrmRepresentation type, XrmValue *value)
{
    unsigned int i = value->size;
    if (!value->addr) return;
    const unsigned char *__bidi_indexable s =
        mw_xlib_text_bytes(value->addr, value->size);
    if (type == quark_String) {
        if (i)
            i--;                  /* drop the trailing NUL */
    }
    if (i && (s[0] == ' ' || s[0] == '\t'))
        fputc('\\', f);           /* preserve leading whitespace */
    for (unsigned int k = 0; k < i; k++) {
        unsigned char c = s[k];
        if (c == '\n')
            fputs("\\n", f);
        else if (c == '\\')
            fputs("\\\\", f);
        else if ((c < ' ' && c != '\t') || (c >= 0x7f && c < 0xa0))
            fprintf(f, "\\%03o", c);
        else
            fputc(c, f);
    }
 }

/* The public XrmEnumProc closure is an opaque XPointer slot; XrmPutFile/
 * XrmGetFileDatabase dump callbacks stash the caller's FILE* there.  Real
 * Xresource.h provides no typed closure union, so this dump-only pair is the
 * zero-cost ABI boundary needed to round-trip the FILE* through the callback. */
static FILE *__single xrm_closure_file(XPointer closure)
{
    __unsafe {
        return __unsafe_forge_single(FILE *, (void *)(uintptr_t)closure);
    }
}
static XPointer xrm_file_xpointer(FILE *f)
{
    __unsafe {
        return __unsafe_forge_single(XPointer, (void *)(uintptr_t)f);
    }
}

/* Enumeration callback invoking the value/name dump helpers. */
static Bool
dump_proc(XrmDatabase *db, XrmBindingList bindings, XrmQuarkList quarks,
          XrmRepresentation *type, XrmValue *value, XPointer closure)
{
    FILE *__single f = xrm_closure_file(closure);

    (void)db;
    dump_binding_quarks(f, bindings, quarks);
    if (*type == quark_String)
        fputs(":\t", f);
    else {
        fputc('=', f);
        XrmString _Nullable ts = XrmQuarkToString(*type);
        if (ts) {
            const char *__bidi_indexable tv =
                __null_terminated_to_indexable(mw_xlib_cstr(ts));
            for (size_t i = 0; tv[i]; i++)
                fputc(tv[i], f);
        }
        fputs(":\t", f);
    }
    dump_value(f, *type, value);
    fputc('\n', f);
    return ferror(f) != 0;
}

/* Opens the output file and enumerates raw entries through dump_proc. */
void
XrmPutFileDatabase(XrmDatabase db, const char *__null_terminated fileName _Noescape)
{
    FILE *__single f;
    XrmQuark empty = NULLQUARK;

    if (!db || !fileName)
        return;
    f = fopen(fileName, "w");
    if (!f)
        return;
    xrm_init_once();
    XrmEnumerateDatabase(db, &empty, &empty, XrmEnumAllLevels, dump_proc,
                         xrm_file_xpointer(f));
    fclose(f);
}
/* ========================================================= display hooks */

/* Access the Xlib display's private resource-database slot through the legacy
 * _XPrivDisplay ABI; the public Display type is opaque here. */
static XrmDatabase *xrm_db_slot(Display *display)
{
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(display)));
    return &dp->db;
}


XrmDatabase
XrmGetDatabase(Display *display)
{
    return *xrm_db_slot(display);
 }

void
XrmSetDatabase(Display *display, XrmDatabase database)
{
    *xrm_db_slot(display) = database;
 }

const char *
XrmLocaleOfDatabase(XrmDatabase database)
{
    (void)database;
    return "C";
 }

void
XrmDestroyDatabase(XrmDatabase _Nullable db)
{
    destroy_database(db);
 }

/* ====================================================== command line parse */

/* Builds prefix + specifier binding/quark arrays for command options. */
static void
put_command_resource(XrmDatabase *pdb, XrmQuark prefix,
                     const char *__null_terminated specifier,
                     const char *__null_terminated value)
{
    size_t cap = strlen(specifier ? specifier : "") + 3;
    XrmBinding *__bidi_indexable bindings = malloc(cap * sizeof(XrmBinding));
    XrmQuark *__bidi_indexable quarks = malloc(cap * sizeof(XrmQuark));

    if (!bindings || !quarks) {
        free(bindings);
        free(quarks);
        return;
    }
    bindings[0] = XrmBindTightly;
    quarks[0] = prefix;
    XrmStringToBindingQuarkList(specifier ? specifier : "",
                                bindings + 1, quarks + 1);
    XrmQPutStringResource(pdb, bindings, quarks, value ? value : "");
    free(bindings);
    free(quarks);
 }

/* Checked accessors and compressed-argv store for the legacy argv parser. */
static const char *__null_terminated
opt_name(XrmOptionDescRec *__single opt)
{
    return mw_xlib_cstr(opt->option);
}

static const char *__null_terminated
opt_spec(XrmOptionDescRec *__single opt)
{
    return mw_xlib_cstr(opt->specifier);
}

static const char *__null_terminated _Nullable
opt_value(XrmOptionDescRec *__single opt)
{
    return opt->value
        ? mw_xlib_cstr(opt->value) : NULL;
}

static const char *__null_terminated
argv_arg(char *__null_terminated _Nullable *__bidi_indexable argv, int i)
{
    char *__null_terminated _Nullable v = argv[i];
    return v ? v : "";
}

static int
argv_save(char *__null_terminated _Nullable *__bidi_indexable argv,
          int write, int read)
{
    char *__null_terminated _Nullable v = argv[read];
    argv[write] = v;
    return write + 1;
}

/* Legacy argv parser compressing parsed arguments in place while walking the
 * option descriptor table through checked indexed accesses. */
void
XrmParseCommand(XrmDatabase _Nullable *pdb, XrmOptionDescList options, int num_options,
                _Xconst char *__null_terminated _Nullable prefix, int *argc,
                char *__null_terminated _Nullable *argv)
{
    enum { DontCare, Check, NotSorted, Sorted } table_is_sorted;
    int myargc;
    int ri, ai, endi;
    XrmQuark qprefix;
    int foundOption;
    int matches;
    int i;
    char optchar;
    char argchar = 0;
    const char *__null_terminated _Nullable argP = NULL;

    if (!pdb || !argc || !argv)
        return;

    xrm_init_once();
    if (!*pdb) {
        *pdb = new_database();
        if (!*pdb)
            return;
    }

    myargc = *argc;
    endi = myargc;
    ri = 1; /* keep argv[0] (program name) */
    ai = 1;
    qprefix = XrmStringToName(prefix ? prefix : "");
    size_t options_n = num_options > 0 ? (size_t)num_options : 0;
    XrmOptionDescRec *__bidi_indexable opts =
        (options && options_n) ? xrm_options_view(options, options_n) : NULL;
    size_t argv_n = endi > 0 ? (size_t)endi + 1 : 1;
    char *__null_terminated _Nullable *__bidi_indexable args =
        xrm_cstr_array_view(argv, argv_n);

    table_is_sorted = (myargc > 2) ? Check : DontCare;

    for (--myargc; myargc > 0; --myargc, ++ri) {
        foundOption = 0;
        matches = 0;
        argP = NULL;

        for (i = 0; i < num_options; ++i) {
            if (!opts) break;
            XrmOptionDescRec *opt = &opts[i];
            if (table_is_sorted == Check && i > 0 &&
                strcmp(opt_name(opt), opt_name(&opts[i - 1])) < 0)
                table_is_sorted = NotSorted;

            const char *__null_terminated cur = argv_arg(args, ri);
            const char *__bidi_indexable optv =
                __null_terminated_to_indexable(opt_name(opt));
            const char *__bidi_indexable curv =
                __null_terminated_to_indexable(cur);
            size_t arg_off = 0, opt_off = 0;
            for (;;) {
                optchar = optv[opt_off];
                opt_off++;
                if (!optchar)
                    break;
                argchar = curv[arg_off];
                arg_off++;
                if (!argchar)
                    break;
                if (argchar != optchar)
                    break;
            }
            argP = xrm_cstr_at_const(cur, arg_off);

            if (!optchar) {
                if (!argP || !*argP || opt->argKind == XrmoptionStickyArg ||
                    opt->argKind == XrmoptionIsArg) {
                    matches = 1;
                    foundOption = i;
                    break;
                }
            } else if (!argchar) {
                matches++;
                foundOption = i;
            } else if (table_is_sorted == Sorted && optchar > argchar) {
                break;
            }

            if (table_is_sorted == Check && i > 0 &&
                strcmp(opt_name(opt), opt_name(&opts[i - 1])) < 0)
                table_is_sorted = NotSorted;
        }
        if (table_is_sorted == Check && i >= num_options - 1)
            table_is_sorted = Sorted;

        /* The standard "-xrm resourcestring" request, honoured even when the
         * caller's option table does not list it. */
        const char *__null_terminated curArg = argv_arg(args, ri);
        if (matches != 1 &&
            (strcmp(curArg, "-xrm") == 0 || strcmp(curArg, "+xrm") == 0) &&
            myargc > 1) {
            ++ri;
            --myargc;
            --(*argc);
            --(*argc);
            XrmPutLineResource(pdb, argv_arg(args, ri));
            continue;
        }

        if (matches == 1) {
            i = foundOption;
            if (!opts) return;
            XrmOptionDescRec *opt = &opts[i];
            switch (opt->argKind) {
            case XrmoptionNoArg: {
                const char *__null_terminated _Nullable value = opt_value(opt);
                --(*argc);
                put_command_resource(pdb, qprefix, opt_spec(opt),
                                     value ? value : "");
                break;
            }

            case XrmoptionIsArg:
                --(*argc);
                put_command_resource(pdb, qprefix, opt_spec(opt), curArg);
                break;

            case XrmoptionStickyArg:
                --(*argc);
                put_command_resource(pdb, qprefix, opt_spec(opt),
                                     argP ? argP : "");
                break;

            case XrmoptionSepArg:
                if (myargc > 1) {
                    ++ri;
                    --myargc;
                    --(*argc);
                    --(*argc);
                    put_command_resource(pdb, qprefix, opt_spec(opt),
                                         argv_arg(args, ri));
                } else {
                    ai = argv_save(args, ai, ri);
                }
                break;

            case XrmoptionResArg:
                if (myargc > 1) {
                    ++ri;
                    --myargc;
                    --(*argc);
                    --(*argc);
                    XrmPutLineResource(pdb, argv_arg(args, ri));
                } else {
                    ai = argv_save(args, ai, ri);
                }
                break;

            case XrmoptionSkipArg:
                ai = argv_save(args, ai, ri);
                if (myargc > 1) {
                    --myargc;
                    ++ri;
                    ai = argv_save(args, ai, ri);
                }
                break;

            case XrmoptionSkipLine:
                for (; myargc > 0; myargc--) {
                    ai = argv_save(args, ai, ri);
                    ++ri;
                }
                break;

            case XrmoptionSkipNArgs: {
                int j = 1 + (int)(intptr_t)opt->value;
                if (j > myargc)
                    j = myargc;
                for (; j > 0; j--) {
                    ai = argv_save(args, ai, ri);
                    ++ri;
                    myargc--;
                }
                --ri; /* the loop increment steps one too far */
                myargc++;
                break;
            }

            default:
                ai = argv_save(args, ai, ri);
                break;
            }
        } else {
            ai = argv_save(args, ai, ri);   /* compress arglist */
        }
    }

    if (ai < endi)
        args[ai] = NULL;
}
